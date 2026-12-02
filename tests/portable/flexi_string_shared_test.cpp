// Corvid: A general-purpose modern C++ library extending std.
// https://github.com/stevensudit/Corvid
//
// Copyright 2022-2026 Steven Sudit
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include <algorithm>
#include <array>
#include <compare>
#include <concepts>
#include <cstddef>
#include <format>
#include <functional>
#include <iomanip>
#include <iterator>
#include <map>
#include <memory>
#include <ranges>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <catch2/catch_template_test_macros.hpp>

#include "corvid/containers/core/opt_find.h"
#include "corvid/containers/core/transparent.h"
#include "corvid/containers/utils/interval.h"
#include "corvid/strings/flexi/flexi_string.h"
#include "catch2_main.h"
#include "string_test_helpers.h"

using namespace corvid;
using namespace corvid::tests;

// The shared string suite covers the interface that `flexi_string` and
// `readonly_string` have in common with `std::basic_string`.
//
// Every test here is typed, and `std::basic_string` is the oracle. A test
// passes on `std::string` by construction, so a failure on another type in
// the list is a difference from `std::string`. Anything about null, storage
// categories, borrowing or allocation is outside the overlap and lives in the
// suites for those types.
//
// Two rules keep a test inside the overlap. A default-constructed string is
// only ever asked for what null and empty agree on, which rules out `data()`,
// `s[0]` and any particular capacity. A moved-from string is never read.

#pragma region Type lists

// The strings that every test of non-editing members runs against.
//
// These tests construct with braces or parentheses and never with `=`, and
// they assign only from another string of the same type, because that is all
// the read-only family allows.
#define READABLE_STRINGS                                                      \
  std::string, std::u16string, std::u32string, basic_flexi_string<char>,      \
      basic_flexi_string<char16_t>, basic_flexi_string<char32_t>,             \
      basic_flexi_string<const char>, basic_flexi_string<const char16_t>,     \
      basic_flexi_string<const char32_t>

// The strings that also take the tests of members that edit in place.
#define MUTABLE_STRINGS                                                       \
  std::string, std::u16string, std::u32string, basic_flexi_string<char>,      \
      basic_flexi_string<char16_t>, basic_flexi_string<char32_t>

// The subsets with a `char` character type, for streams and `std::format`.
#define NARROW_READABLE_STRINGS                                               \
  std::string, basic_flexi_string<char>, basic_flexi_string<const char>
#define NARROW_MUTABLE_STRINGS std::string, basic_flexi_string<char>

#pragma endregion
#pragma region Helpers

template<typename S>
using char_of = S::value_type;

template<typename S>
using view_of = std::basic_string_view<char_of<S>>;

template<typename S>
using oracle_of = std::basic_string<char_of<S>>;

// A string literal in the character type of the test's `TestType`.
#define TXT(text) TXT_AS(char_of<TestType>, text)

// A character in the character type of the test's `TestType`.
#define CHR(ch) static_cast<char_of<TestType>>(ch)

// Whether `s` has the value `expected`, with its size, capacity and
// terminator all consistent with that.
//
// The terminator is read through `c_str()`, which is valid on every string.
template<typename S>
[[nodiscard]] constexpr bool holds(const S& s, view_of<S> expected) {
  return (view_of<S>{s} == expected) && (s.size() == expected.size()) &&
         (s.length() == expected.size()) && (s.empty() == expected.empty()) &&
         (s.capacity() >= s.size()) && (s.max_size() >= s.capacity()) &&
         (s.c_str()[s.size()] == char_of<S>{});
}

// Whether a string that is built, copied, moved and assigned ends up holding
// `text`.
template<typename S>
[[nodiscard]] constexpr bool round_trips(view_of<S> text) {
  const S built{text};
  S copy{built};
  S moved{std::move(copy)};
  S assigned;
  assigned = moved;
  S adopted{text.substr(0, text.size() / 2)};
  adopted = std::move(moved);
  return holds(built, text) && holds(assigned, text) && holds(adopted, text) &&
         (built == assigned);
}

// Whether a string that is appended to, one character at a time, ends up
// holding `text`.
template<typename S>
[[nodiscard]] constexpr bool grows_into(view_of<S> text) {
  S s;
  for (const auto ch : text) s.push_back(ch);
  s.insert(s.size() / 2, text);
  s.erase(s.size() / 4, text.size());
  return holds(s, text);
}

#pragma endregion

// NOLINTBEGIN(readability-function-cognitive-complexity)
// NOLINTBEGIN(readability-function-size)

// The suite calls every member in every form on purpose, including the forms
// that these checks would have a caller avoid.
//
// NOLINTBEGIN(readability-string-compare, readability-redundant-string-cstr)
// NOLINTBEGIN(performance-unnecessary-copy-initialization)
// NOLINTBEGIN(performance-inefficient-string-concatenation)
// NOLINTBEGIN(performance-inefficient-vector-operation)
// NOLINTBEGIN(bugprone-string-constructor)
// NOLINTBEGIN(bugprone-suspicious-stringview-data-usage)

#pragma region Type properties

TEMPLATE_TEST_CASE("Type properties", "[FlexiStringSharedTest]",
    READABLE_STRINGS) {
  using S = TestType;
  using char_t = char_of<S>;
  using view_t = view_of<S>;

  static_assert(std::same_as<char_t, std::remove_cv_t<char_t>>);
  static_assert(
      std::same_as<typename S::traits_type, std::char_traits<char_t>>);
  static_assert(std::same_as<typename S::size_type, size_t>);
  static_assert(std::same_as<typename S::difference_type, ptrdiff_t>);
  static_assert(std::same_as<typename S::const_reference, const char_t&>);
  static_assert(std::same_as<typename S::const_pointer, const char_t*>);
  static_assert(S::npos == static_cast<size_t>(-1));

  static_assert(std::regular<S>);
  static_assert(std::totally_ordered<S>);
  static_assert(std::three_way_comparable<S, std::strong_ordering>);
  static_assert(std::is_nothrow_default_constructible_v<S>);
  static_assert(std::is_nothrow_move_constructible_v<S>);
  static_assert(std::is_nothrow_move_assignable_v<S>);
  static_assert(std::is_nothrow_swappable_v<S>);

  static_assert(std::contiguous_iterator<typename S::const_iterator>);
  static_assert(std::ranges::contiguous_range<const S>);
  static_assert(std::ranges::sized_range<const S>);
  static_assert(
      std::same_as<std::ranges::range_reference_t<const S>, const char_t&>);

  // A string converts to a view implicitly. A view converts to a string only
  // explicitly.
  static_assert(std::is_convertible_v<const S&, view_t>);
  static_assert(std::is_constructible_v<S, view_t>);
  static_assert(!std::is_convertible_v<view_t, S>);
  static_assert(std::is_constructible_v<S, const char_t*>);
  SUCCEED();
}

TEMPLATE_TEST_CASE("Type properties of mutable strings",
    "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;
  using char_t = char_of<S>;
  using view_t = view_of<S>;

  static_assert(std::same_as<typename S::value_type, char_t>);
  static_assert(std::same_as<typename S::reference, char_t&>);
  static_assert(std::same_as<typename S::pointer, char_t*>);
  static_assert(std::contiguous_iterator<typename S::iterator>);
  static_assert(std::same_as<std::ranges::range_reference_t<S>, char_t&>);

  // A character pointer converts implicitly. A view is implicit only in
  // assignment.
  static_assert(std::is_convertible_v<const char_t*, S>);
  static_assert(std::is_assignable_v<S&, const char_t*>);
  static_assert(std::is_assignable_v<S&, view_t>);
  static_assert(std::is_assignable_v<S&, char_t>);
  static_assert(std::is_assignable_v<S&, const oracle_of<S>&>);
  SUCCEED();
}

#pragma endregion
#pragma region Construction

TEMPLATE_TEST_CASE("Construction", "[FlexiStringSharedTest]",
    READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  const S source{TXT("hello world")};

  // Default.
  if (true) {
    const S s;
    CHECK(holds(s, {}));
    CHECK(s.begin() == s.end());
  }
  // From a character pointer.
  if (true) {
    const S s{TXT("abc")};
    CHECK(holds(s, TXT("abc")));
    const S empty{TXT("")};
    CHECK(holds(empty, TXT("")));
    CHECK(empty.data());
    CHECK(empty[0] == CHR('\0'));
    const S large{fox.data()};
    CHECK(holds(large, fox));
  }
  // From a view.
  if (true) {
    const S s{view_t{TXT("abc")}};
    CHECK(holds(s, TXT("abc")));
    const S large{fox};
    CHECK(holds(large, fox));
    const S part{fox.substr(4, 5)};
    CHECK(holds(part, TXT("quick")));
  }
  // From a `std::basic_string`.
  if (true) {
    const oracle_of<S> text{fox};
    const S s{text};
    CHECK(holds(s, fox));
    CHECK(text == fox);
  }
  // From anything else that converts to a view.
  if (true) {
    const viewable<char_of<S>> source{fox};
    const S s{source};
    CHECK(holds(s, fox));
  }
  // A count of one character.
  if (true) {
    const S s(3, CHR('x'));
    CHECK(holds(s, TXT("xxx")));
    const S none(0, CHR('x'));
    CHECK(holds(none, TXT("")));
    const S large(100, CHR('x'));
    CHECK(holds(large, oracle_of<S>(100, CHR('x'))));
  }
  // A pointer and a length.
  if (true) {
    const S s(TXT("a\0bc"), 3);
    CHECK(holds(s, whole(TXT("a\0b"))));
    const S braced = {TXT("a\0bc"), 3};
    CHECK(holds(braced, whole(TXT("a\0b"))));
  }
  // A pair of iterators.
  if (true) {
    const std::vector chars{CHR('x'), CHR('y'), CHR('z')};
    const S s(chars.begin(), chars.end());
    CHECK(holds(s, TXT("xyz")));
  }
  // An initializer list.
  if (true) {
    const S s{CHR('a'), CHR('b')};
    CHECK(holds(s, TXT("ab")));
    const S braced = {CHR('a'), CHR('b')};
    CHECK(holds(braced, TXT("ab")));
  }
  // Part of another string.
  if (true) {
    CHECK(holds(S(source, 6), TXT("world")));
    CHECK(holds(S(source, 0, 5), TXT("hello")));
    CHECK(holds(S(source, 6, 100), TXT("world")));
    CHECK(holds(S(source, 11), TXT("")));
    CHECK(holds(S(S{source}, 6), TXT("world")));
    CHECK(holds(S(S{source}, 0, 5), TXT("hello")));
    CHECK_THROWS_AS(S(source, 12), std::out_of_range);
    CHECK_THROWS_AS(S(source, 12, 1), std::out_of_range);
  }
  // Part of a view.
  if (true) {
    CHECK(holds(S(view_t{source}, 6, 5), TXT("world")));
    CHECK(holds(S(view_t{source}, 6, 100), TXT("world")));
    CHECK_THROWS_AS(S(view_t{source}, 12, 1), std::out_of_range);
  }
#ifdef __cpp_lib_containers_ranges
  // A range.
  if (true) {
    const std::vector chars{CHR('x'), CHR('y'), CHR('z')};
    const S s(std::from_range, chars);
    CHECK(holds(s, TXT("xyz")));
  }
#endif
  // Copy.
  if (true) {
    const S small{TXT("abc")};
    const S small_copy{small};
    CHECK(holds(small_copy, TXT("abc")));
    CHECK(holds(small, TXT("abc")));
    CHECK(small_copy.data() != small.data());

    const S large{fox};
    const S large_copy{large};
    CHECK(holds(large_copy, fox));
    CHECK(holds(large, fox));
    CHECK(large_copy.data() != large.data());
  }
  // Move.
  if (true) {
    S small{TXT("abc")};
    const S small_moved{std::move(small)};
    CHECK(holds(small_moved, TXT("abc")));

    S large{fox};
    const S large_moved{std::move(large)};
    CHECK(holds(large_moved, fox));
  }
}

TEMPLATE_TEST_CASE("Construction of mutable strings",
    "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;

  // Implicitly from a character pointer.
  if (true) {
    const S s = TXT("abc");
    CHECK(holds(s, TXT("abc")));
  }
}

#pragma endregion
#pragma region Assignment

TEMPLATE_TEST_CASE("Assignment", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  const S large{fox};
  const S small{TXT("abc")};

  // Copy assignment, in every pairing of small and large.
  if (true) {
    S s{TXT("xyz")};
    CHECK(&(s = small) == &s);
    CHECK(holds(s, TXT("abc")));
    s = large;
    CHECK(holds(s, fox));
    s = large;
    CHECK(holds(s, fox));
    s = small;
    CHECK(holds(s, TXT("abc")));
    CHECK(holds(small, TXT("abc")));
    CHECK(holds(large, fox));

    const S none;
    s = none;
    CHECK(holds(s, {}));
    s = large;
    CHECK(holds(s, fox));
  }
  // Braced assignment, which builds a temporary and moves it in.
  if (true) {
    S s{TXT("xyz")};
    s = {TXT("a\0bc"), 3};
    CHECK(holds(s, whole(TXT("a\0b"))));
    s = {CHR('a'), CHR('b')};
    CHECK(holds(s, TXT("ab")));
    s = {};
    CHECK(holds(s, {}));
  }
  // Move assignment, in every pairing of small and large.
  if (true) {
    S s{TXT("xyz")};
    CHECK(&(s = S{TXT("abc")}) == &s);
    CHECK(holds(s, TXT("abc")));
    s = S{fox};
    CHECK(holds(s, fox));
    s = S{fox.substr(4)};
    CHECK(holds(s, fox.substr(4)));
    s = S{TXT("abc")};
    CHECK(holds(s, TXT("abc")));
    s = S{};
    CHECK(holds(s, {}));
  }
  // Self-assignment.
  if (true) {
    S s{fox};
    const auto& same = s;
    s = same;
    CHECK(holds(s, fox));
    s.assign(same);
    CHECK(holds(s, fox));
  }
  // The `assign` overloads.
  if (true) {
    const std::vector chars{CHR('x'), CHR('y'), CHR('z')};
    S s;
    CHECK(&s.assign(large) == &s);
    CHECK(holds(s, fox));
    s.assign(S{TXT("temp")});
    CHECK(holds(s, TXT("temp")));
    s.assign(large, 4, 5);
    CHECK(holds(s, TXT("quick")));
    s.assign(large, 40);
    CHECK(holds(s, TXT("dog")));
    s.assign(TXT("a\0bc"), 3);
    CHECK(holds(s, whole(TXT("a\0b"))));
    s.assign(TXT("ptr"));
    CHECK(holds(s, TXT("ptr")));
    s.assign(4, CHR('z'));
    CHECK(holds(s, TXT("zzzz")));
    s.assign(chars.begin(), chars.end());
    CHECK(holds(s, TXT("xyz")));
    s.assign({CHR('i'), CHR('l')});
    CHECK(holds(s, TXT("il")));
    s.assign(fox);
    CHECK(holds(s, fox));
    s.assign(fox, 10, 5);
    CHECK(holds(s, TXT("brown")));
    s.assign(viewable<char_of<S>>{fox});
    CHECK(holds(s, fox));
#ifdef __cpp_lib_containers_ranges
    s.assign_range(chars);
    CHECK(holds(s, TXT("xyz")));
#endif
  }
  // A failed `assign` changes nothing.
  if (true) {
    S s{TXT("abc")};
    CHECK_THROWS_AS(s.assign(large, 44, 1), std::out_of_range);
    CHECK_THROWS_AS(s.assign(fox, 44, 1), std::out_of_range);
    CHECK(holds(s, TXT("abc")));
  }
  // Assigning a string part of its own value.
  if (true) {
    S s{TXT("hello world")};
    s.assign(view_t{s}.substr(6));
    CHECK(holds(s, TXT("world")));
    s.assign(s, 1, 3);
    CHECK(holds(s, TXT("orl")));
    s.assign(s.data() + 1);
    CHECK(holds(s, TXT("rl")));
  }
  // `clear`.
  if (true) {
    S s{fox};
    s.clear();
    CHECK(holds(s, TXT("")));
    s = small;
    CHECK(holds(s, TXT("abc")));
    s.clear();
    CHECK(holds(s, TXT("")));
    S none;
    none.clear();
    CHECK(holds(none, TXT("")));
  }
}

TEMPLATE_TEST_CASE("Assignment to mutable strings", "[FlexiStringSharedTest]",
    MUTABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  S s;
  CHECK(&(s = TXT("abc")) == &s);
  CHECK(holds(s, TXT("abc")));
  s = CHR('c');
  CHECK(holds(s, TXT("c")));
  s = {CHR('a'), CHR('b')};
  CHECK(holds(s, TXT("ab")));
  s = fox;
  CHECK(holds(s, fox));
  s = view_t{TXT("abc")};
  CHECK(holds(s, TXT("abc")));
  s = oracle_of<S>{fox};
  CHECK(holds(s, fox));
  s = viewable<char_of<S>>{TXT("xyz")};
  CHECK(holds(s, TXT("xyz")));
  s = fox.data();
  CHECK(holds(s, fox));

  // Assigning a string part of its own value.
  s = view_t{s}.substr(4, 5);
  CHECK(holds(s, TXT("quick")));
  s = s.data() + 2;
  CHECK(holds(s, TXT("ick")));
}

#pragma endregion
#pragma region Swapping

TEMPLATE_TEST_CASE("Swapping", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  using std::swap;

  // Small with small.
  if (true) {
    S a{TXT("abc")}, b{TXT("xy")};
    a.swap(b);
    CHECK(holds(a, TXT("xy")));
    CHECK(holds(b, TXT("abc")));
    swap(a, b);
    CHECK(holds(a, TXT("abc")));
    CHECK(holds(b, TXT("xy")));
  }
  // Small with large.
  if (true) {
    S a{TXT("abc")}, b{fox};
    a.swap(b);
    CHECK(holds(a, fox));
    CHECK(holds(b, TXT("abc")));
    swap(a, b);
    CHECK(holds(a, TXT("abc")));
    CHECK(holds(b, fox));
  }
  // Large with large.
  if (true) {
    S a{fox}, b{fox.substr(4)};
    const auto* const a_data = a.data();
    const auto* const b_data = b.data();
    a.swap(b);
    CHECK(holds(a, fox.substr(4)));
    CHECK(holds(b, fox));
    CHECK(a.data() == b_data);
    CHECK(b.data() == a_data);
  }
  // With a default-constructed string, and with itself.
  if (true) {
    S a{fox}, b;
    a.swap(b);
    CHECK(holds(a, {}));
    CHECK(holds(b, fox));
    b.swap(b);
    CHECK(holds(b, fox));
  }
}

#pragma endregion
#pragma region Element access

TEMPLATE_TEST_CASE("Element access", "[FlexiStringSharedTest]",
    READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  const S s{TXT("hello")};

  CHECK(s[0] == CHR('h'));
  CHECK(s[4] == CHR('o'));
  CHECK(s[5] == CHR('\0'));
  CHECK(s.at(1) == CHR('e'));
  CHECK_THROWS_AS((void)s.at(5), std::out_of_range);
  CHECK(s.front() == CHR('h'));
  CHECK(s.back() == CHR('o'));
  CHECK(&s.front() == s.data());
  CHECK(&s.back() == s.data() + 4);
  CHECK(s.data() == s.c_str());
  CHECK(std::to_address(s.begin()) == s.data());
  CHECK(*s.data() == CHR('h'));

  // The view is of the string's own characters.
  const view_t implicit = s;
  CHECK(implicit == TXT("hello"));
  CHECK(implicit.data() == s.data());

  // `copy` writes no terminator.
  if (true) {
    std::array<char_of<S>, 8> buffer{};
    buffer.fill(CHR('#'));
    CHECK(s.copy(buffer.data(), 3, 1) == 3);
    CHECK(view_t(buffer.data(), 4) == TXT("ell#"));
    CHECK(s.copy(buffer.data(), 100, 3) == 2);
    CHECK(view_t(buffer.data(), 4) == TXT("lol#"));
    CHECK(s.copy(buffer.data(), 1, 5) == 0);
    CHECK_THROWS_AS((void)s.copy(buffer.data(), 1, 6), std::out_of_range);
  }
}

TEMPLATE_TEST_CASE("Element access to mutable strings",
    "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;
  S s{TXT("hello")};

  s[0] = CHR('j');
  CHECK(holds(s, TXT("jello")));
  s.at(4) = CHR('y');
  CHECK(holds(s, TXT("jelly")));
  CHECK_THROWS_AS(s.at(5) = CHR('!'), std::out_of_range);
  s.front() = CHR('b');
  s.back() = CHR('e');
  CHECK(holds(s, TXT("belle")));
  s.data()[1] = CHR('i');
  CHECK(holds(s, TXT("bille")));
  *(s.begin() + 2) = CHR('k');
  CHECK(holds(s, TXT("bikle")));

  // The terminator can be overwritten with itself.
  s[s.size()] = CHR('\0');
  CHECK(holds(s, TXT("bikle")));
}

#pragma endregion
#pragma region Iterators

TEMPLATE_TEST_CASE("Iterators", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  const S s{TXT("abc")};

  CHECK(static_cast<size_t>(s.end() - s.begin()) == s.size());
  CHECK(*s.begin() == CHR('a'));
  CHECK(*(s.end() - 1) == CHR('c'));
  CHECK(*s.rbegin() == CHR('c'));
  CHECK(*(s.rend() - 1) == CHR('a'));
  CHECK(s.cbegin() == s.begin());
  CHECK(s.cend() == s.end());
  CHECK(s.crbegin() == s.rbegin());
  CHECK(s.crend() == s.rend());
  CHECK(std::ranges::equal(s, view_t{TXT("abc")}));

  const oracle_of<S> reversed(s.rbegin(), s.rend());
  CHECK(reversed == TXT("cba"));

  oracle_of<S> walked;
  for (const auto ch : s) walked.push_back(ch);
  CHECK(walked == TXT("abc"));

  const S empty{TXT("")};
  CHECK(empty.begin() == empty.end());
  CHECK(empty.rbegin() == empty.rend());
  const S none;
  CHECK(none.begin() == none.end());
  CHECK(none.rbegin() == none.rend());
}

TEMPLATE_TEST_CASE("Iterators over mutable strings", "[FlexiStringSharedTest]",
    MUTABLE_STRINGS) {
  using S = TestType;
  S s{TXT("abc")};

  std::ranges::reverse(s);
  CHECK(holds(s, TXT("cba")));
  for (auto& ch : s) ch = CHR('x');
  CHECK(holds(s, TXT("xxx")));
  *s.rbegin() = CHR('z');
  CHECK(holds(s, TXT("xxz")));
  std::ranges::sort(s, std::greater{});
  CHECK(holds(s, TXT("zxx")));
}

#pragma endregion
#pragma region Capacity

TEMPLATE_TEST_CASE("Capacity", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // `shrink_to_fit` keeps the value, whatever it does to the capacity.
  for (const auto count : boundary_counts) {
    INFO(count);
    const auto text = make_text<char_of<S>>(count);
    S s{fox};
    s = S{text};
    s.shrink_to_fit();
    CHECK(holds(s, text));
    s.shrink_to_fit();
    CHECK(holds(s, text));
  }

  S none;
  none.shrink_to_fit();
  CHECK(holds(none, {}));
}

TEMPLATE_TEST_CASE("Capacity of mutable strings", "[FlexiStringSharedTest]",
    MUTABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // `reserve` keeps the value and provides at least what was asked for.
  if (true) {
    S s{TXT("abc")};
    s.reserve(2);
    CHECK(holds(s, TXT("abc")));
    s.reserve(100);
    CHECK(s.capacity() >= 100);
    CHECK(holds(s, TXT("abc")));
    s.reserve(10);
    CHECK(s.capacity() >= 100);
    CHECK(holds(s, TXT("abc")));
  }
  // Within the reserved capacity, no edit relocates the characters.
  if (true) {
    S s{TXT("abc")};
    s.reserve(100);
    const auto* const data = s.data();
    const auto capacity = s.capacity();
    s.append(capacity - s.size(), CHR('x'));
    CHECK(s.size() == capacity);
    CHECK(s.data() == data);
    s.erase(1, 50);
    s.insert(1, fox);
    s.resize(10);
    s.clear();
    s = fox;
    CHECK(s.data() == data);
    CHECK(s.capacity() == capacity);
    CHECK(holds(s, fox));
  }
  // Reserving on a default-constructed string.
  if (true) {
    S s;
    s.reserve(0);
    CHECK(holds(s, {}));
    s.reserve(5);
    CHECK(s.capacity() >= 5);
    CHECK(holds(s, TXT("")));
    s.reserve(500);
    CHECK(s.capacity() >= 500);
    CHECK(holds(s, TXT("")));
  }
  // `shrink_to_fit` after a large reservation.
  if (true) {
    S s{fox};
    s.reserve(5000);
    s.shrink_to_fit();
    CHECK(holds(s, fox));
    s = TXT("abc");
    s.shrink_to_fit();
    CHECK(holds(s, TXT("abc")));
  }
  // A size that no string can have.
  if (true) {
    S s{TXT("abc")};
    CHECK_THROWS_AS(s.reserve(S::npos), std::length_error);
    CHECK_THROWS_AS(s.resize(S::npos), std::length_error);
    CHECK(holds(s, TXT("abc")));
  }
}

#pragma endregion
#pragma region Appending

TEMPLATE_TEST_CASE("Appending", "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  const std::vector chars{CHR('x'), CHR('y'), CHR('z')};

  // The `append` overloads.
  if (true) {
    S s{TXT("a")};
    CHECK(&s.append(S{TXT("b")}) == &s);
    CHECK(holds(s, TXT("ab")));
    s.append(S{TXT("xcdx")}, 1, 2);
    CHECK(holds(s, TXT("abcd")));
    s.append(S{TXT("xe")}, 1);
    CHECK(holds(s, TXT("abcde")));
    s.append(TXT("fgxx"), 2);
    CHECK(holds(s, TXT("abcdefg")));
    s.append(TXT("h"));
    CHECK(holds(s, TXT("abcdefgh")));
    s.append(2, CHR('i'));
    CHECK(holds(s, TXT("abcdefghii")));
    s.append(chars.begin(), chars.end());
    CHECK(holds(s, TXT("abcdefghiixyz")));
    s.append({CHR('!'), CHR('?')});
    CHECK(holds(s, TXT("abcdefghiixyz!?")));
    s.append(view_t{TXT("01")});
    CHECK(holds(s, TXT("abcdefghiixyz!?01")));
    s.append(view_t{TXT("x23x")}, 1, 2);
    CHECK(holds(s, TXT("abcdefghiixyz!?0123")));
    s.append(viewable<char_of<S>>{TXT("4")});
    CHECK(holds(s, TXT("abcdefghiixyz!?01234")));
#ifdef __cpp_lib_containers_ranges
    s.append_range(chars);
    CHECK(holds(s, TXT("abcdefghiixyz!?01234xyz")));
#endif
    CHECK_THROWS_AS(s.append(S{TXT("abc")}, 4, 1), std::out_of_range);
    CHECK_THROWS_AS(s.append(view_t{TXT("abc")}, 4, 1), std::out_of_range);
  }
  // `operator+=`.
  if (true) {
    S s;
    CHECK(&(s += S{TXT("ab")}) == &s);
    s += TXT("cd");
    s += CHR('e');
    s += {CHR('f'), CHR('g')};
    s += view_t{TXT("hi")};
    CHECK(holds(s, TXT("abcdefghi")));
  }
  // `push_back` and `pop_back`, through every boundary.
  if (true) {
    const auto text = make_text<char_of<S>>(200);
    S s;
    for (const auto ndx : iota(text.size())) {
      s.push_back(text[ndx]);
      REQUIRE(holds(s, view_t{text}.substr(0, ndx + 1)));
    }
    for (const auto ndx : iota(text.size())) {
      s.pop_back();
      REQUIRE(holds(s, view_t{text}.substr(0, text.size() - ndx - 1)));
    }
  }
  // Appending a string to itself.
  if (true) {
    S s{TXT("ab")};
    s.append(s);
    CHECK(holds(s, TXT("abab")));
    s += s;
    CHECK(holds(s, TXT("abababab")));
    s.append(s, 1, 2);
    CHECK(holds(s, TXT("ababababba")));
    for (const auto pass : iota(4)) {
      const oracle_of<S> before{s};
      s += s;
      INFO(pass);
      REQUIRE(holds(s, before + before));
    }
  }
}

#pragma endregion
#pragma region Insertion

TEMPLATE_TEST_CASE("Insertion", "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  const std::vector chars{CHR('x'), CHR('y'), CHR('z')};

  // By position.
  if (true) {
    S s{TXT("ad")};
    CHECK(&s.insert(1, 2, CHR('-')) == &s);
    CHECK(holds(s, TXT("a--d")));
    s.insert(1, TXT("bc"));
    CHECK(holds(s, TXT("abc--d")));
    s.insert(6, TXT("efg"), 2);
    CHECK(holds(s, TXT("abc--def")));
    s.insert(0, S{TXT(">")});
    CHECK(holds(s, TXT(">abc--def")));
    s.insert(1, S{TXT("0123")}, 1, 2);
    CHECK(holds(s, TXT(">12abc--def")));
    s.insert(0, view_t{TXT("[")});
    CHECK(holds(s, TXT("[>12abc--def")));
    s.insert(s.size(), view_t{TXT("x]y")}, 1, 1);
    CHECK(holds(s, TXT("[>12abc--def]")));
    CHECK_THROWS_AS(s.insert(s.size() + 1, TXT("x")), std::out_of_range);
    CHECK_THROWS_AS(s.insert(1, S{TXT("abc")}, 4, 1), std::out_of_range);
    CHECK(holds(s, TXT("[>12abc--def]")));
  }
  // By iterator.
  if (true) {
    S s{TXT("ad")};
    auto at = s.insert(s.begin() + 1, CHR('b'));
    CHECK(holds(s, TXT("abd")));
    CHECK((at - s.begin()) == 1);
    at = s.insert(s.begin() + 2, 2, CHR('c'));
    CHECK(holds(s, TXT("abccd")));
    CHECK((at - s.begin()) == 2);
    at = s.insert(s.end(), chars.begin(), chars.end());
    CHECK(holds(s, TXT("abccdxyz")));
    CHECK((at - s.begin()) == 5);
    at = s.insert(s.begin(), {CHR('<'), CHR('<')});
    CHECK(holds(s, TXT("<<abccdxyz")));
    CHECK(at == s.begin());
#ifdef __cpp_lib_containers_ranges
    at = s.insert_range(s.begin() + 2, chars);
    CHECK(holds(s, TXT("<<xyzabccdxyz")));
    CHECK((at - s.begin()) == 2);
#endif
  }
  // Inserting a string into itself.
  if (true) {
    S s{TXT("abcd")};
    s.insert(2, s);
    CHECK(holds(s, TXT("ababcdcd")));
    s.insert(1, s, 6, 2);
    CHECK(holds(s, TXT("acdbabcdcd")));
  }
  // Insertion that outgrows the buffer, at each end and in the middle.
  if (true) {
    const auto text = make_text<char_of<S>>(100);
    oracle_of<S> expected{TXT("[]")};
    S s{TXT("[]")};
    s.insert(1, text);
    expected.insert(1, text);
    CHECK(holds(s, expected));
    s.insert(0, text);
    expected.insert(0, text);
    CHECK(holds(s, expected));
    s.insert(s.size(), text);
    expected.insert(expected.size(), text);
    CHECK(holds(s, expected));
  }
}

#pragma endregion
#pragma region Erasure

TEMPLATE_TEST_CASE("Erasure", "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;

  // The `erase` overloads.
  if (true) {
    S s{TXT("hello world")};
    CHECK(&s.erase(5, 1) == &s);
    CHECK(holds(s, TXT("helloworld")));
    s.erase(5);
    CHECK(holds(s, TXT("hello")));
    auto at = s.erase(s.begin());
    CHECK(holds(s, TXT("ello")));
    CHECK(at == s.begin());
    at = s.erase(s.begin() + 1, s.begin() + 3);
    CHECK(holds(s, TXT("eo")));
    CHECK((at - s.begin()) == 1);
    s.erase(1, 100);
    CHECK(holds(s, TXT("e")));
    s.erase(1);
    CHECK(holds(s, TXT("e")));
    s.erase();
    CHECK(holds(s, TXT("")));
    CHECK_THROWS_AS(s.erase(1), std::out_of_range);
    CHECK(holds(s, TXT("")));
  }
  // The free `erase` and `erase_if`.
  if (true) {
    S s{TXT("banana")};
    CHECK(erase(s, CHR('a')) == 3);
    CHECK(holds(s, TXT("bnn")));
    CHECK(erase_if(s, [](auto ch) { return (ch == CHR('n')); }) == 2);
    CHECK(holds(s, TXT("b")));
    CHECK(erase(s, CHR('z')) == 0);
    CHECK(holds(s, TXT("b")));
  }
  // Erasing nothing.
  if (true) {
    S s{TXT("abc")};
    s.erase(1, 0);
    s.erase(3);
    s.erase(s.begin(), s.begin());
    CHECK(holds(s, TXT("abc")));
  }
}

#pragma endregion
#pragma region Replacement

TEMPLATE_TEST_CASE("Replacement", "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  const std::vector chars{CHR('x'), CHR('y'), CHR('z')};

  // The `replace` overloads.
  if (true) {
    S s{TXT("hello world")};
    CHECK(&s.replace(0, 5, S{TXT("HELLO")}) == &s);
    CHECK(holds(s, TXT("HELLO world")));
    s.replace(s.begin(), s.begin() + 5, S{TXT("bye")});
    CHECK(holds(s, TXT("bye world")));
    s.replace(4, 5, S{TXT("a moon b")}, 2, 4);
    CHECK(holds(s, TXT("bye moon")));
    s.replace(0, 3, TXT("hi!!"), 2);
    CHECK(holds(s, TXT("hi moon")));
    s.replace(s.begin(), s.begin() + 2, TXT("yo??"), 2);
    CHECK(holds(s, TXT("yo moon")));
    s.replace(3, 4, TXT("sun"));
    CHECK(holds(s, TXT("yo sun")));
    s.replace(s.begin(), s.begin() + 2, TXT("oh"));
    CHECK(holds(s, TXT("oh sun")));
    s.replace(2, 1, 3, CHR('-'));
    CHECK(holds(s, TXT("oh---sun")));
    s.replace(s.begin() + 2, s.begin() + 5, 1, CHR(' '));
    CHECK(holds(s, TXT("oh sun")));
    s.replace(s.begin(), s.begin() + 2, chars.begin(), chars.end());
    CHECK(holds(s, TXT("xyz sun")));
    s.replace(s.begin(), s.begin() + 3, {CHR('a')});
    CHECK(holds(s, TXT("a sun")));
    s.replace(2, 3, view_t{TXT("moon")});
    CHECK(holds(s, TXT("a moon")));
    s.replace(s.begin(), s.begin() + 1, view_t{TXT("the")});
    CHECK(holds(s, TXT("the moon")));
    s.replace(4, S::npos, view_t{TXT("a star b")}, 2, 4);
    CHECK(holds(s, TXT("the star")));
#ifdef __cpp_lib_containers_ranges
    s.replace_with_range(s.begin(), s.begin() + 3, chars);
    CHECK(holds(s, TXT("xyz star")));
#endif
    CHECK_THROWS_AS(s.replace(9, 1, TXT("x")), std::out_of_range);
    CHECK_THROWS_AS(s.replace(0, 1, S{TXT("abc")}, 4, 1), std::out_of_range);
    CHECK(s.size() == 8);
  }
  // A replacement that grows, shrinks or removes its range.
  if (true) {
    const auto text = make_text<char_of<S>>(100);
    S s{TXT("[ab]")};
    s.replace(1, 2, text);
    CHECK(s.size() == 102);
    CHECK(view_t{s}.substr(1, 100) == text);
    s.replace(1, 100, TXT("ab"));
    CHECK(holds(s, TXT("[ab]")));
    s.replace(1, 2, TXT(""));
    CHECK(holds(s, TXT("[]")));
    s.replace(1, 0, TXT("ab"));
    CHECK(holds(s, TXT("[ab]")));
    s.replace(4, 0, TXT("!"));
    CHECK(holds(s, TXT("[ab]!")));
  }
  // Replacing part of a string with the whole of it.
  if (true) {
    S s{TXT("abcd")};
    s.replace(1, 2, s);
    CHECK(holds(s, TXT("aabcdd")));
    s.replace(0, 2, s, 4, 2);
    CHECK(holds(s, TXT("ddbcdd")));
  }
}

#pragma endregion
#pragma region Resizing

TEMPLATE_TEST_CASE("Resizing", "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;

  // `resize`.
  if (true) {
    S s{TXT("abc")};
    s.resize(5);
    CHECK(holds(s, whole(TXT("abc\0\0"))));
    s.resize(2);
    CHECK(holds(s, TXT("ab")));
    s.resize(4, CHR('z'));
    CHECK(holds(s, TXT("abzz")));
    s.resize(4);
    CHECK(holds(s, TXT("abzz")));
    s.resize(0);
    CHECK(holds(s, TXT("")));
    s.resize(100, CHR('q'));
    CHECK(holds(s, oracle_of<S>(100, CHR('q'))));
    s.resize(1);
    CHECK(holds(s, TXT("q")));
    S none;
    none.resize(0);
    CHECK(holds(none, TXT("")));
  }
#ifdef __cpp_lib_string_resize_and_overwrite
  // `resize_and_overwrite`.
  if (true) {
    S s{TXT("ab")};
    s.resize_and_overwrite(50, [](char_of<S>* buffer, size_t count) {
      buffer[2] = CHR('c');
      buffer[3] = CHR('d');
      return (count == 50) ? 4UZ : 0UZ;
    });
    CHECK(holds(s, TXT("abcd")));
    CHECK(s.capacity() >= 50);
    s.resize_and_overwrite(2, [](char_of<S>*, size_t count) { return count; });
    CHECK(holds(s, TXT("ab")));
    s.resize_and_overwrite(0, [](char_of<S>*, size_t) { return 0UZ; });
    CHECK(holds(s, TXT("")));
  }
#endif
}

#pragma endregion
#pragma region Searching

TEMPLATE_TEST_CASE("Searching", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr auto npos = S::npos;
  const S s{TXT("abracadabra")};
  const S bra{TXT("bra")};
  const S none;

  // `find`.
  if (true) {
    CHECK(s.find(bra) == 1);
    CHECK(s.find(bra, 2) == 8);
    CHECK(s.find(bra, 9) == npos);
    CHECK(s.find(TXT("cad")) == 4);
    CHECK(s.find(TXT("cad"), 5) == npos);
    CHECK(s.find(TXT("abx"), 1, 2) == 7);
    CHECK(s.find(CHR('c')) == 4);
    CHECK(s.find(CHR('a'), 1) == 3);
    CHECK(s.find(view_t{TXT("dab")}) == 6);
    CHECK(s.find(view_t{TXT("zzz")}) == npos);
    CHECK(s.find(TXT("")) == 0);
    CHECK(s.find(TXT(""), 11) == 11);
    CHECK(s.find(TXT(""), 12) == npos);
    CHECK(none.find(CHR('a')) == npos);
    CHECK(none.find(TXT("")) == 0);
  }
  // `rfind`.
  if (true) {
    CHECK(s.rfind(bra) == 8);
    CHECK(s.rfind(bra, 7) == 1);
    CHECK(s.rfind(bra, 0) == npos);
    CHECK(s.rfind(TXT("a")) == 10);
    CHECK(s.rfind(TXT("a"), 9) == 7);
    CHECK(s.rfind(TXT("abx"), npos, 2) == 7);
    CHECK(s.rfind(CHR('c')) == 4);
    CHECK(s.rfind(CHR('a'), 9) == 7);
    CHECK(s.rfind(view_t{TXT("abra")}) == 7);
    CHECK(s.rfind(view_t{TXT("zzz")}) == npos);
    CHECK(s.rfind(TXT("")) == 11);
    CHECK(none.rfind(CHR('a')) == npos);
    CHECK(none.rfind(TXT("")) == 0);
  }
  // `find_first_of`.
  if (true) {
    CHECK(s.find_first_of(S{TXT("cd")}) == 4);
    CHECK(s.find_first_of(S{TXT("cd")}, 5) == 6);
    CHECK(s.find_first_of(TXT("dc"), 5) == 6);
    CHECK(s.find_first_of(TXT("xbz"), 0, 2) == 1);
    CHECK(s.find_first_of(CHR('r')) == 2);
    CHECK(s.find_first_of(CHR('r'), 3) == 9);
    CHECK(s.find_first_of(view_t{TXT("r")}, 3) == 9);
    CHECK(s.find_first_of(view_t{TXT("xyz")}) == npos);
    CHECK(s.find_first_of(TXT("")) == npos);
    CHECK(none.find_first_of(TXT("abc")) == npos);
  }
  // `find_last_of`.
  if (true) {
    CHECK(s.find_last_of(S{TXT("cd")}) == 6);
    CHECK(s.find_last_of(S{TXT("cd")}, 5) == 4);
    CHECK(s.find_last_of(TXT("cd"), 5) == 4);
    CHECK(s.find_last_of(TXT("bxz"), npos, 1) == 8);
    CHECK(s.find_last_of(CHR('r')) == 9);
    CHECK(s.find_last_of(CHR('r'), 8) == 2);
    CHECK(s.find_last_of(view_t{TXT("c")}) == 4);
    CHECK(s.find_last_of(view_t{TXT("xyz")}) == npos);
    CHECK(none.find_last_of(TXT("abc")) == npos);
  }
  // `find_first_not_of`.
  if (true) {
    CHECK(s.find_first_not_of(S{TXT("ab")}) == 2);
    CHECK(s.find_first_not_of(S{TXT("ab")}, 3) == 4);
    CHECK(s.find_first_not_of(TXT("abr"), 3) == 4);
    CHECK(s.find_first_not_of(TXT("abz"), 0, 1) == 1);
    CHECK(s.find_first_not_of(CHR('a')) == 1);
    CHECK(s.find_first_not_of(CHR('a'), 10) == npos);
    CHECK(s.find_first_not_of(view_t{TXT("abrcd")}) == npos);
    CHECK(s.find_first_not_of(view_t{TXT("")}) == 0);
    CHECK(none.find_first_not_of(TXT("abc")) == npos);
  }
  // `find_last_not_of`.
  if (true) {
    CHECK(s.find_last_not_of(S{TXT("a")}) == 9);
    CHECK(s.find_last_not_of(S{TXT("ar")}, 9) == 8);
    CHECK(s.find_last_not_of(TXT("ar"), 9) == 8);
    CHECK(s.find_last_not_of(TXT("arz"), npos, 1) == 9);
    CHECK(s.find_last_not_of(CHR('a')) == 9);
    CHECK(s.find_last_not_of(CHR('a'), 0) == npos);
    CHECK(s.find_last_not_of(view_t{TXT("abrcd")}) == npos);
    CHECK(s.find_last_not_of(view_t{TXT("")}) == 10);
    CHECK(none.find_last_not_of(TXT("abc")) == npos);
  }
  // Prefixes, suffixes and containment.
  if (true) {
    CHECK(s.starts_with(view_t{TXT("abra")}));
    CHECK(s.starts_with(TXT("abra")));
    CHECK(s.starts_with(CHR('a')));
    CHECK_FALSE(s.starts_with(TXT("bra")));
    CHECK_FALSE(s.starts_with(CHR('b')));
    CHECK(s.starts_with(TXT("")));
    CHECK(s.ends_with(view_t{TXT("abra")}));
    CHECK(s.ends_with(TXT("bra")));
    CHECK(s.ends_with(CHR('a')));
    CHECK_FALSE(s.ends_with(TXT("abr")));
    CHECK_FALSE(s.ends_with(CHR('r')));
    CHECK(s.ends_with(TXT("")));
    CHECK(none.starts_with(TXT("")));
    CHECK_FALSE(none.starts_with(CHR('a')));
    CHECK(none.ends_with(TXT("")));
    CHECK_FALSE(none.ends_with(TXT("a")));
#ifdef __cpp_lib_string_contains
    CHECK(s.contains(view_t{TXT("cad")}));
    CHECK(s.contains(TXT("cad")));
    CHECK(s.contains(CHR('d')));
    CHECK_FALSE(s.contains(TXT("dac")));
    CHECK_FALSE(s.contains(CHR('z')));
    CHECK(none.contains(TXT("")));
#endif
  }
}

#pragma endregion
#pragma region Substrings

TEMPLATE_TEST_CASE("Substrings", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  const S s{TXT("hello world")};

  CHECK(holds(s.substr(), TXT("hello world")));
  CHECK(holds(s.substr(6), TXT("world")));
  CHECK(holds(s.substr(0, 5), TXT("hello")));
  CHECK(holds(s.substr(6, 100), TXT("world")));
  CHECK(holds(s.substr(11), TXT("")));
  CHECK(holds(s.substr(3, 0), TXT("")));
  CHECK_THROWS_AS((void)s.substr(12), std::out_of_range);
  CHECK(holds(s, TXT("hello world")));

  // Of a large string, and of a temporary.
  const S large{fox};
  CHECK(holds(large.substr(4, 5), TXT("quick")));
  CHECK(holds(large.substr(4), fox.substr(4)));
  CHECK(holds(S{fox}.substr(4, 5), TXT("quick")));
  CHECK(holds(S{fox}.substr(4), fox.substr(4)));
  CHECK(holds(S{fox}.substr(), fox));
  CHECK_THROWS_AS((void)S{fox}.substr(44), std::out_of_range);

  // Of a default-constructed string.
  const S none;
  CHECK(holds(none.substr(), {}));
  CHECK_THROWS_AS((void)none.substr(1), std::out_of_range);

#ifdef __cpp_lib_string_subview
  CHECK(s.subview() == TXT("hello world"));
  CHECK(s.subview(6) == TXT("world"));
  CHECK(s.subview(0, 5) == TXT("hello"));
  CHECK(s.subview(6).data() == s.data() + 6);
  CHECK(s.subview(11).empty());
  CHECK_THROWS_AS((void)s.subview(12), std::out_of_range);
  static_assert(std::same_as<decltype(s.subview()), view_t>);
#endif
}

#pragma endregion
#pragma region Comparison

TEMPLATE_TEST_CASE("Comparison", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  const S abc{TXT("abc")};
  const S same{TXT("abc")};
  const S abd{TXT("abd")};
  const S ab{TXT("ab")};
  const S empty{TXT("")};
  const S none;

  // Between two strings.
  if (true) {
    CHECK(abc == same);
    CHECK_FALSE(abc != same);
    CHECK(abc != abd);
    CHECK(abc != ab);
    CHECK(abc < abd);
    CHECK(ab < abc);
    CHECK(abd > abc);
    CHECK(abc <= same);
    CHECK(abc >= same);
    CHECK(abc <= abd);
    CHECK(abd >= abc);
    CHECK((abc <=> same) == std::strong_ordering::equal);
    CHECK((abc <=> abd) == std::strong_ordering::less);
    CHECK((abc <=> ab) == std::strong_ordering::greater);
    CHECK(none == empty);
    CHECK(empty == none);
    CHECK(none < abc);
    CHECK((none <=> empty) == std::strong_ordering::equal);
  }
  // With a character pointer, in both orders.
  if (true) {
    CHECK(abc == TXT("abc"));
    CHECK(TXT("abc") == abc);
    CHECK(abc != TXT("abd"));
    CHECK(TXT("abd") != abc);
    CHECK(abc < TXT("abd"));
    CHECK(TXT("abd") > abc);
    CHECK(TXT("ab") < abc);
    CHECK(abc >= TXT("ab"));
    CHECK((abc <=> TXT("abd")) == std::strong_ordering::less);
    CHECK((TXT("abd") <=> abc) == std::strong_ordering::greater);
    CHECK(none == TXT(""));
    CHECK(TXT("") == none);
  }
  // With a view, in both orders.
  if (true) {
    CHECK(abc == view_t{TXT("abc")});
    CHECK(view_t{TXT("abc")} == abc);
    CHECK(abc != view_t{TXT("abd")});
    CHECK(view_t{TXT("abd")} != abc);
    CHECK(abc < view_t{TXT("abd")});
    CHECK(view_t{TXT("abd")} > abc);
    CHECK((abc <=> view_t{TXT("abd")}) == std::strong_ordering::less);
    CHECK((view_t{TXT("abd")} <=> abc) == std::strong_ordering::greater);
    CHECK(none == view_t{});
    CHECK(view_t{} == none);
    CHECK(empty == view_t{});
  }
  // The `compare` overloads.
  if (true) {
    const S s{TXT("hello world")};
    CHECK(s.compare(S{TXT("hello world")}) == 0);
    CHECK(s.compare(S{TXT("hello z")}) < 0);
    CHECK(s.compare(S{TXT("hello")}) > 0);
    CHECK(s.compare(6, 5, S{TXT("world")}) == 0);
    CHECK(s.compare(6, 100, S{TXT("world")}) == 0);
    CHECK(s.compare(0, 5, S{TXT("say hello")}, 4, 5) == 0);
    CHECK(s.compare(0, 5, S{TXT("say hello")}, 4) == 0);
    CHECK(s.compare(TXT("hello world")) == 0);
    CHECK(s.compare(TXT("hello")) > 0);
    CHECK(s.compare(6, 5, TXT("world")) == 0);
    CHECK(s.compare(6, 5, TXT("worldly"), 5) == 0);
    CHECK(s.compare(6, 5, TXT("worldly"), 6) < 0);
    CHECK(s.compare(view_t{TXT("hello")}) > 0);
    CHECK(s.compare(0, 5, view_t{TXT("hello")}) == 0);
    CHECK(s.compare(0, 5, view_t{TXT("say hello")}, 4, 5) == 0);
    CHECK(s.compare(11, 0, TXT("")) == 0);
    CHECK_THROWS_AS((void)s.compare(12, 1, TXT("x")), std::out_of_range);
    CHECK_THROWS_AS((void)s.compare(0, 1, S{TXT("abc")}, 4, 1),
        std::out_of_range);
    CHECK(none.compare(empty) == 0);
    CHECK(none.compare(TXT("")) == 0);
    CHECK(none.compare(abc) < 0);
  }
}

#pragma endregion
#pragma region Concatenation

TEMPLATE_TEST_CASE("Concatenation", "[FlexiStringSharedTest]",
    READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  const S hello{TXT("hello")};
  const S world{TXT("world")};

  // With every operand an lvalue.
  if (true) {
    CHECK(holds(hello + world, TXT("helloworld")));
    CHECK(holds(hello + TXT(", "), TXT("hello, ")));
    CHECK(holds(TXT("oh ") + hello, TXT("oh hello")));
    CHECK(holds(hello + CHR('!'), TXT("hello!")));
    CHECK(holds(CHR('>') + hello, TXT(">hello")));
    CHECK(holds(hello + world + hello, TXT("helloworldhello")));
    CHECK(holds(hello, TXT("hello")));
    CHECK(holds(world, TXT("world")));
  }
  // With a temporary on either side, or both.
  if (true) {
    CHECK(holds(S{TXT("hello")} + world, TXT("helloworld")));
    CHECK(holds(hello + S{TXT("world")}, TXT("helloworld")));
    CHECK(holds(S{TXT("hello")} + S{TXT("world")}, TXT("helloworld")));
    CHECK(holds(S{TXT("hello")} + TXT(", "), TXT("hello, ")));
    CHECK(holds(TXT("oh ") + S{TXT("hello")}, TXT("oh hello")));
    CHECK(holds(S{TXT("hello")} + CHR('!'), TXT("hello!")));
    CHECK(holds(CHR('>') + S{TXT("hello")}, TXT(">hello")));
  }
  // With large and empty operands.
  if (true) {
    const S large{fox};
    const S none;
    const oracle_of<S> twice = oracle_of<S>{fox} + oracle_of<S>{fox};
    CHECK(holds(large + large, twice));
    CHECK(holds(S{fox} + large, twice));
    CHECK(holds(large + S{fox}, twice));
    CHECK(holds(S{fox} + S{fox}, twice));
    CHECK(holds(large + none, fox));
    CHECK(holds(none + large, fox));
    CHECK(holds(none + none, {}));
    CHECK(holds(none + TXT(""), TXT("")));
  }
#if defined(__cpp_lib_string_view) && (__cpp_lib_string_view >= 202403L)
  // With a view.
  if (true) {
    CHECK(holds(hello + view_t{TXT("world")}, TXT("helloworld")));
    CHECK(holds(view_t{TXT("hello")} + world, TXT("helloworld")));
    CHECK(holds(S{TXT("hello")} + view_t{TXT("world")}, TXT("helloworld")));
    CHECK(holds(view_t{TXT("hello")} + S{TXT("world")}, TXT("helloworld")));
  }
#endif
}

#pragma endregion
#pragma region Hashing and containers

TEMPLATE_TEST_CASE("Hashing", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // The hash of a string is the hash of its view.
  for (const view_t text :
      {view_t{}, view_t{TXT("")}, view_t{TXT("abc")}, fox, whole(TXT("a\0b"))})
  {
    const S s{text};
    CHECK(std::hash<S>{}(s) == std::hash<view_t>{}(text));
  }
  CHECK(std::hash<S>{}(S{}) == std::hash<view_t>{}(view_t{}));
}

TEMPLATE_TEST_CASE("Containers", "[FlexiStringSharedTest]", READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // A vector, through growth and sorting.
  if (true) {
    std::vector<S> strings;
    for (const auto count : boundary_counts)
      strings.emplace_back(make_text<char_of<S>>(count));
    strings.emplace_back(fox);
    strings.emplace_back(TXT("pear"));
    strings.emplace_back(TXT("apple"));

    std::ranges::sort(strings, std::greater{});
    CHECK(std::ranges::is_sorted(strings, std::greater{}));
    CHECK(holds(strings.front(), fox));
    CHECK(holds(strings.back(), TXT("")));
    std::ranges::sort(strings);
    CHECK(std::ranges::is_sorted(strings));
    CHECK(holds(strings.back(), fox));
    CHECK(std::ranges::binary_search(strings, S{TXT("pear")}));
  }
  // An ordered map, looked up by view.
  if (true) {
    std::map<S, int, basic_transparent_less<char_of<S>>> numbers;
    numbers.emplace(TXT("one"), 1);
    numbers.emplace(TXT("two"), 2);
    numbers.emplace(fox, 43);
    numbers.try_emplace(S{TXT("two")}, 22);
    CHECK(numbers.size() == 3);
    CHECK(find_opt(numbers, view_t{TXT("two")}).value_or(-1) == 2);
    CHECK(find_opt(numbers, fox).value_or(-1) == 43);
    CHECK(find_opt(numbers, view_t{TXT("three")}).value_or(-1) == -1);
    CHECK(numbers.begin()->first == TXT("one"));
  }
  // An unordered map, looked up by view.
  if (true) {
    using hash_equal_t = basic_transparent_hash_equal<char_of<S>>;
    std::unordered_map<S, int, hash_equal_t, hash_equal_t> numbers;
    numbers.emplace(TXT("one"), 1);
    numbers.emplace(TXT("two"), 2);
    numbers.emplace(fox, 43);
    for (const auto count : boundary_counts)
      numbers.emplace(make_text<char_of<S>>(count), static_cast<int>(count));
    CHECK(numbers.size() == boundary_counts.size() + 3);
    CHECK(find_opt(numbers, view_t{TXT("two")}).value_or(-1) == 2);
    CHECK(find_opt(numbers, fox).value_or(-1) == 43);
    CHECK(find_opt(numbers, view_t{TXT("abcdefg")}).value_or(-1) == 7);
    CHECK(find_opt(numbers, view_t{TXT("three")}).value_or(-1) == -1);
  }
  // A set.
  if (true) {
    std::set<S> words;
    words.emplace(TXT("pear"));
    words.emplace(TXT("apple"));
    words.emplace(TXT("pear"));
    CHECK(words.size() == 2);
    CHECK(*words.begin() == TXT("apple"));
  }
}

#pragma endregion
#pragma region Embedded zeros

TEMPLATE_TEST_CASE("Embedded zeros", "[FlexiStringSharedTest]",
    READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t text = whole(TXT("a\0b\0c"));
  const S s{text};

  CHECK(holds(s, text));
  CHECK(s.size() == 5);
  CHECK(s == S{text});
  CHECK(s != S{whole(TXT("a\0b\0d"))});
  CHECK(s != S{TXT("a")});
  CHECK(s > S{whole(TXT("a\0b"))});
  CHECK(s.compare(TXT("a")) > 0);
  CHECK(s.find(CHR('\0')) == 1);
  CHECK(s.rfind(CHR('\0')) == 3);
  CHECK(s.find(whole(TXT("\0c"))) == 3);
  CHECK(holds(s.substr(2), whole(TXT("b\0c"))));
  CHECK(holds(S{s}, text));
  CHECK(holds(s + s, whole(TXT("a\0b\0ca\0b\0c"))));

  // A string of nothing but zeros.
  const S zeros{whole(TXT("\0\0\0"))};
  CHECK(holds(zeros, whole(TXT("\0\0\0"))));
  CHECK(zeros != S{TXT("")});
  CHECK(zeros.find_first_not_of(CHR('\0')) == S::npos);
}

#pragma endregion
#pragma region Size boundaries

TEMPLATE_TEST_CASE("Size boundaries", "[FlexiStringSharedTest]",
    READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  for (const auto count : boundary_counts) {
    INFO(count);
    const auto text = make_text<char_of<S>>(count);

    const S s{text};
    REQUIRE(holds(s, text));
    const S from_pointer{text.c_str()};
    CHECK(holds(from_pointer, text));

    const S copy{s};
    CHECK(holds(copy, text));
    S source{text};
    const S moved{std::move(source)};
    CHECK(holds(moved, text));

    // Assigned over a small value and over a large one.
    for (const view_t before : {view_t{TXT("x")}, fox}) {
      S copied{before};
      copied = s;
      CHECK(holds(copied, text));
      S adopted{before};
      adopted = S{text};
      CHECK(holds(adopted, text));
      S assigned{before};
      assigned.assign(text);
      CHECK(holds(assigned, text));
      S swapped{before};
      S other{text};
      swapped.swap(other);
      CHECK(holds(swapped, text));
      CHECK(holds(other, before));
    }

    CHECK(holds(s.substr(count / 2), view_t{text}.substr(count / 2)));
    CHECK(holds(s + s, text + text));
    CHECK(s == copy);
  }
}

TEMPLATE_TEST_CASE("Size boundaries of mutable strings",
    "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;

  for (const auto count : boundary_counts) {
    INFO(count);
    const auto text = make_text<char_of<S>>(count);
    const auto longer = make_text<char_of<S>>(count + 1);

    // Grow by one character, then shrink by one.
    S s{text};
    s.push_back(longer.back());
    CHECK(holds(s, longer));
    s.pop_back();
    CHECK(holds(s, text));

    S resized;
    resized.resize(count, CHR('q'));
    CHECK(holds(resized, oracle_of<S>(count, CHR('q'))));

    S reserved;
    reserved.reserve(count);
    CHECK(reserved.capacity() >= count);
    reserved = text;
    CHECK(holds(reserved, text));

    S inserted{CHR('['), CHR(']')};
    inserted.insert(1, text);
    CHECK(inserted.size() == (count + 2));
    CHECK(inserted.substr(1, count) == text);
    inserted.erase(1, count);
    CHECK(holds(inserted, TXT("[]")));
  }
}

#pragma endregion
#pragma region Constant evaluation

TEMPLATE_TEST_CASE("Constant evaluation", "[FlexiStringSharedTest]",
    READABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  static_assert(round_trips<S>(TXT("")));
  static_assert(round_trips<S>(TXT("abc")));
  static_assert(round_trips<S>(fox));
  static_assert(S{TXT("abc")}.find(CHR('c')) == 2);
  static_assert(S{fox}.substr(4, 5) == view_t{TXT("quick")});
  static_assert(S{}.empty());

  CHECK(round_trips<S>(TXT("")));
  CHECK(round_trips<S>(TXT("abc")));
  CHECK(round_trips<S>(fox));
}

TEMPLATE_TEST_CASE("Constant evaluation of mutable strings",
    "[FlexiStringSharedTest]", MUTABLE_STRINGS) {
  using S = TestType;
  using view_t = view_of<S>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  static_assert(grows_into<S>(TXT("")));
  static_assert(grows_into<S>(TXT("abc")));
  static_assert(grows_into<S>(fox));

  CHECK(grows_into<S>(TXT("")));
  CHECK(grows_into<S>(TXT("abc")));
  CHECK(grows_into<S>(fox));
}

#pragma endregion
#pragma region Streams and formatting

TEMPLATE_TEST_CASE("Stream insertion and formatting",
    "[FlexiStringSharedTest]", NARROW_READABLE_STRINGS) {
  using S = TestType;
  const S s{"hello"};
  const S none;

  // `operator<<`, which honors the width, the fill and the alignment.
  if (true) {
    std::ostringstream out;
    out << s << ' ' << none << '|';
    CHECK(out.str() == "hello |");
    out.str({});
    out << std::setw(8) << s << '|' << std::setw(2) << s << '|';
    CHECK(out.str() == "   hello|hello|");
    out.str({});
    out << std::left << std::setfill('.') << std::setw(8) << s << s;
    CHECK(out.str() == "hello...hello");
  }
  // `std::format`.
  if (true) {
    CHECK(std::format("{}", s) == "hello");
    CHECK(std::format("[{}]", none) == "[]");
    CHECK(std::format("{:>8}", s) == "   hello");
    CHECK(std::format("{:*<8}", s) == "hello***");
    CHECK(std::format("{:^9}", s) == "  hello  ");
    CHECK(std::format("{:.3}", s) == "hel");
    CHECK(std::format("{} {}", s, S{"world"}) == "hello world");
  }
}

TEMPLATE_TEST_CASE("Stream extraction", "[FlexiStringSharedTest]",
    NARROW_MUTABLE_STRINGS) {
  using S = TestType;

  std::istringstream in{"  alpha beta\tthe-quick-brown-fox-jumps-over  xyz"};
  S s{"before"};
  in >> s;
  CHECK(holds(s, "alpha"));
  in >> s;
  CHECK(holds(s, "beta"));
  in >> s;
  CHECK(holds(s, "the-quick-brown-fox-jumps-over"));

  // The width limits how much one extraction takes.
  in >> std::setw(2) >> s;
  CHECK(holds(s, "xy"));
  in >> s;
  CHECK(holds(s, "z"));

  // An extraction that finds the stream exhausted leaves the string alone.
  in >> s;
  CHECK(in.fail());
  CHECK(holds(s, "z"));
}

TEMPLATE_TEST_CASE("Line extraction", "[FlexiStringSharedTest]",
    NARROW_MUTABLE_STRINGS) {
  using S = TestType;

  std::istringstream in{
      "alpha beta\n\nthe quick brown fox jumps over the lazy dog\nlast"};
  S s{"before"};
  getline(in, s);
  CHECK(holds(s, "alpha beta"));

  // An empty line is a success.
  getline(in, s);
  CHECK(holds(s, ""));
  CHECK(in.good());
  getline(in, s);
  CHECK(holds(s, "the quick brown fox jumps over the lazy dog"));

  // A last line with no newline is a success that also ends the stream.
  getline(in, s);
  CHECK(holds(s, "last"));
  CHECK(in.eof());
  CHECK_FALSE(in.fail());

  // A read that finds the stream exhausted fails and leaves the string alone.
  getline(in, s);
  CHECK(in.fail());
  CHECK(holds(s, "last"));

  // Any character can end a line, and it is taken but not stored.
  std::istringstream fields{"a,bc,,d"};
  getline(fields, s, ',');
  CHECK(holds(s, "a"));
  getline(fields, s, ',');
  CHECK(holds(s, "bc"));
  getline(fields, s, ',');
  CHECK(holds(s, ""));
  getline(fields, s, ',');
  CHECK(holds(s, "d"));
  CHECK(fields.eof());

  // A stream that is a temporary is accepted.
  getline(std::istringstream{"one\ntwo"}, s);
  CHECK(holds(s, "one"));
  getline(std::istringstream{"one;two"}, s, ';');
  CHECK(holds(s, "one"));

  // A stream with nothing in it fails.
  std::istringstream nothing{""};
  getline(nothing, s);
  CHECK(nothing.fail());
  CHECK(nothing.eof());
}

#pragma endregion

// NOLINTEND(bugprone-suspicious-stringview-data-usage)
// NOLINTEND(bugprone-string-constructor)
// NOLINTEND(performance-inefficient-vector-operation)
// NOLINTEND(performance-inefficient-string-concatenation)
// NOLINTEND(performance-unnecessary-copy-initialization)
// NOLINTEND(readability-string-compare, readability-redundant-string-cstr)
// NOLINTEND(readability-function-size)
// NOLINTEND(readability-function-cognitive-complexity)
