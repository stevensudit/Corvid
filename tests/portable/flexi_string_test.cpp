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
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <random>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <catch2/catch_template_test_macros.hpp>

#include "corvid/containers/core/opt_find.h"
#include "corvid/containers/core/transparent.h"
#include "corvid/containers/utils/interval.h"
#include "corvid/strings/cstring_view.h"
#include "corvid/strings/flexi/flexi_string.h"
#include "allocation_counter.h"
#include "catch2_main.h"
#include "string_test_helpers.h"

// The suites for what `flexi_string` and `readonly_string` do that
// `std::basic_string` does not: null, storage categories, borrowing, buffer
// exchange and the allocation guarantees.
//
// The interface the two share with `std::basic_string` is covered by
// "flexi_string_shared_test.cpp". Every claim tested here comes from
// "flexi_string_design.md", and the tests are grouped by its sections.
//
// Storage is observed from outside. `ownership` names a string's state, and
// the allocation counter reports what an operation allocated and released, so
// the tests hold for any layout.

using namespace std::literals;
using namespace corvid;
using namespace corvid::literals;
using namespace corvid::tests;

#pragma region Type lists

// The character types that every typed test runs for.
#define STRING_CHARS char, char16_t, char32_t

// The mutable strings, the read-only strings, and both together.
#define FLEXI_STRINGS                                                         \
  basic_flexi_string<char>, basic_flexi_string<char16_t>,                     \
      basic_flexi_string<char32_t>
#define READONLY_STRINGS                                                      \
  basic_flexi_string<const char>, basic_flexi_string<const char16_t>,         \
      basic_flexi_string<const char32_t>
#define ALL_STRINGS FLEXI_STRINGS, READONLY_STRINGS

#pragma endregion
#pragma region Helpers

template<typename CharT>
using fs_of = basic_flexi_string<CharT>;

template<typename CharT>
using rs_of = basic_flexi_string<const CharT>;

template<typename CharT>
using view_of = std::basic_string_view<CharT>;

template<typename CharT>
using cview_of = basic_cstring_view<std::basic_string_view<CharT>>;

template<typename CharT>
using oracle_of = std::basic_string<CharT>;

// A string literal in the test's character type, which each test names `C`.
#define TXT(text) TXT_AS(C, text)

// A character in the test's character type.
#define CHR(ch) static_cast<C>(ch)

constexpr auto readonly_categories = std::to_array({string_ownership::null_ptr,
    string_ownership::inline_buffer, string_ownership::dynamic_buffer,
    string_ownership::static_borrow, string_ownership::unchecked_borrow});

constexpr auto flexi_categories = std::to_array({string_ownership::null_ptr,
    string_ownership::inline_buffer, string_ownership::dynamic_buffer});

// Make a `readonly_string` that holds `text` in the category `where`.
//
// `text` must be terminated and must outlive the result, as a literal does.
// For `inline_buffer`, it must fit the inline buffer. For `null_ptr`, it is
// ignored.
template<typename CharT>
[[nodiscard]] rs_of<CharT>
make_readonly(string_ownership where, const CharT* text) {
  using RS = rs_of<CharT>;
  switch (where) {
  case string_ownership::null_ptr: return RS{};
  case string_ownership::inline_buffer: return RS{text};
  case string_ownership::dynamic_buffer: return RS{text}.make_dynamic();
  case string_ownership::static_borrow: return RS{borrow_static(text)};
  case string_ownership::unchecked_borrow: return RS{borrow_unchecked(text)};
  }
  std::unreachable();
}

// Make a `flexi_string` that holds `text` in the category `where`, which is
// not permitted to be a borrow.
template<typename CharT>
[[nodiscard]] fs_of<CharT>
make_flexi(string_ownership where, const CharT* text) {
  using FS = fs_of<CharT>;
  switch (where) {
  case string_ownership::null_ptr: return FS{};
  case string_ownership::inline_buffer: return FS{text};
  case string_ownership::dynamic_buffer: return FS{text}.make_dynamic();
  default: break;
  }
  std::unreachable();
}

// Whether `s` has the value `expected`, with its size, capacity, terminator
// and null state all consistent with that.
template<typename S>
[[nodiscard]] constexpr bool
holds(const S& s, std::basic_string_view<typename S::value_type> expected) {
  using view_t = std::basic_string_view<typename S::value_type>;
  using char_t = S::value_type;
  return (view_t{s} == expected) && (s.size() == expected.size()) &&
         (s.empty() == expected.empty()) && (s.capacity() >= s.size()) &&
         (s.null() == !s.data()) && (s.c_str()[s.size()] == char_t{}) &&
         (s.null() || (s.data()[s.size()] == char_t{}));
}

// The members that edit a string in place, each as a concept, for showing
// that the read-only family has none of them.
template<typename S>
concept can_push_back = requires(S s, S::value_type ch) { s.push_back(ch); };
template<typename S>
concept can_pop_back = requires(S s) { s.pop_back(); };
template<typename S>
concept can_append = requires(S s, const S& other) { s.append(other); };
template<typename S>
concept can_add_assign = requires(S s, const S& other) { s += other; };
template<typename S>
concept can_insert = requires(S s, const S& other) { s.insert(0, other); };
template<typename S>
concept can_erase = requires(S s) { s.erase(0, 1); };
template<typename S>
concept can_replace = requires(S s, const S& other) {
  s.replace(0, 1, other);
};
template<typename S>
concept can_resize = requires(S s) { s.resize(1); };
template<typename S>
concept can_reserve = requires(S s) { s.reserve(1); };
template<typename S>
concept can_promote_unchecked = requires(S s) { s.promote_unchecked(); };
template<typename S>
concept can_resize_uninitialized = requires(S s) {
  s.resize_uninitialized(1);
};
template<typename S>
concept can_resize_and_overwrite = requires(S s) {
  s.resize_and_overwrite(1, [](S::value_type*, size_t count) {
    return count;
  });
};

// Whether a `T` can be borrowed, by each of the two wrappers.
template<typename T>
concept can_borrow_static = requires(T&& source) {
  borrow_static(std::forward<T>(source));
};
template<typename T>
concept can_borrow_unchecked = requires(T&& source) {
  borrow_unchecked(std::forward<T>(source));
};

// Whether an `S` can adopt a `Buffer`.
template<typename S, typename Buffer>
concept can_attach = requires(S s, Buffer buffer) {
  s.attach(std::move(buffer));
};

// Whether `T` can be the character type of a string, or of a buffer.
template<typename T>
concept can_be_string_char = requires { typename basic_flexi_string<T>; };
template<typename T>
concept can_be_buffer_char = requires { typename string_buffer<T>; };

// Whether a `Buffer` can be allocated through `make`.
template<typename Buffer>
concept can_make = requires { Buffer::make(size_t{}); };

// Whether the text of a `Buffer` can be written through `overwrite`.
template<typename Buffer>
concept can_overwrite = requires(Buffer buffer) {
  buffer.overwrite([](auto) { return size_t{}; });
};

// Whether an `L` can be compared with an `R`.
template<typename L, typename R>
concept can_compare = requires(const L& l, const R& r) { l == r; };

// Whether a literal 0, which is a null pointer constant, builds an `S` or
// converts to one.
template<typename S>
concept can_construct_from_zero = requires { S(0); };
template<typename S>
concept can_convert_from_zero = requires(void (*take)(S)) { take(0); };

// Whether a literal 0 is accepted by a member of `S` that takes a character
// pointer.
template<typename S>
concept can_assign_zero = requires(S s) { s.assign(0); };
template<typename S>
concept can_append_zero = requires(S s) { s.append(0); };
template<typename S>
concept can_insert_zero = requires(S s) { s.insert(0, 0); };
template<typename S>
concept can_replace_with_zero = requires(S s) {
  s.replace(0, 0, 0);
} || requires(S s) { s.replace(s.begin(), s.end(), 0); };
template<typename S>
concept can_compare_with_zero = requires(const S& s) {
  s.compare(0);
} || requires(const S& s) { s.compare(0, 0, 0); };

// Whether `nullptr` is accepted as the text that a searching member of `S`
// looks for.
template<typename S>
concept can_search_for_nullptr = requires(const S& s) {
  s.find(nullptr);
} || requires(const S& s) { s.rfind(nullptr); } || requires(const S& s) {
  s.find_first_of(nullptr);
} || requires(const S& s) {
  s.find_last_of(nullptr);
} || requires(const S& s) {
  s.find_first_not_of(nullptr);
} || requires(const S& s) {
  s.find_last_not_of(nullptr);
} || requires(const S& s) { s.starts_with(nullptr); } || requires(const S& s) {
  s.ends_with(nullptr);
} || requires(const S& s) { s.contains(nullptr); } || requires(const S& s) {
  s.find(nullptr, 0);
};

// An overload set that takes a view with or without a terminator, to show
// which strings can be passed to one without saying which is meant.
constexpr int count_terminators(std::string_view) { return 0; }
constexpr int count_terminators(cstring_view) { return 1; }
template<typename T>
concept can_count_terminators = requires(const T& text) {
  count_terminators(text);
};

// Make a buffer of `buffer_size` elements that starts with `text`, with the
// rest filled with a visible character and no terminator.
template<typename CharT>
[[nodiscard]] string_buffer<CharT>
make_buffer(std::basic_string_view<CharT> text, size_t buffer_size) {
  auto data = std::make_unique<CharT[]>(buffer_size);
  std::fill_n(data.get(), buffer_size, static_cast<CharT>('#'));
  std::copy_n(text.data(), text.size(), data.get());
  return {std::move(data), text.size(), buffer_size};
}

#pragma endregion

// NOLINTBEGIN(readability-function-cognitive-complexity)
// NOLINTBEGIN(readability-function-size)

// The suite copies strings to see what a copy does, reads strings it has moved
// from to see that they are null, and passes `data()` where termination is the
// thing under test.
//
// NOLINTBEGIN(performance-unnecessary-copy-initialization)
// NOLINTBEGIN(bugprone-use-after-move, clang-analyzer-cplusplus.Move)
// NOLINTBEGIN(bugprone-suspicious-stringview-data-usage)

#pragma region Type properties

TEMPLATE_TEST_CASE("Type properties", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;

  // Both families have the unqualified character type as their value type.
  static_assert(std::same_as<typename FS::value_type, C>);
  static_assert(std::same_as<typename RS::value_type, C>);
  static_assert(std::same_as<typename FS::size_type, size_t>);
  static_assert(std::same_as<typename RS::size_type, size_t>);
  static_assert(std::same_as<typename FS::traits_type, std::char_traits<C>>);
  static_assert(std::same_as<typename RS::traits_type, std::char_traits<C>>);

  // The default layout is 32 bytes on a 64-bit target, with a 16-byte inline
  // buffer.
  static_assert(sizeof(FS) == 4 * sizeof(size_t));
  static_assert(sizeof(RS) == sizeof(FS));
  static_assert(FS::inline_buffer_capacity == (16 / sizeof(C)) - 1);
  static_assert(RS::inline_buffer_capacity == FS::inline_buffer_capacity);

  // Moves cannot throw, which is what lets a `std::vector` move its elements
  // when it grows.
  static_assert(std::is_nothrow_default_constructible_v<FS>);
  static_assert(std::is_nothrow_default_constructible_v<RS>);
  static_assert(std::is_nothrow_move_constructible_v<FS>);
  static_assert(std::is_nothrow_move_constructible_v<RS>);
  static_assert(std::is_nothrow_move_assignable_v<FS>);
  static_assert(std::is_nothrow_move_assignable_v<RS>);
  static_assert(std::is_nothrow_swappable_v<FS>);
  static_assert(std::is_nothrow_swappable_v<RS>);
  static_assert(std::is_nothrow_constructible_v<RS, FS&&>);
  static_assert(std::is_nothrow_assignable_v<RS&, FS&&>);
  static_assert(!std::is_trivially_copyable_v<FS>);
  static_assert(!std::is_trivially_copyable_v<RS>);

  // Iterators are contiguous in both families.
  static_assert(std::contiguous_iterator<typename FS::iterator>);
  static_assert(std::contiguous_iterator<typename FS::const_iterator>);
  static_assert(std::contiguous_iterator<typename RS::iterator>);
  static_assert(std::ranges::contiguous_range<FS>);
  static_assert(std::ranges::contiguous_range<RS>);

  // Each is a sized, common range, and converts to a span as
  // `std::basic_string` does, with only a `flexi_string` giving a mutable one.
  static_assert(std::ranges::sized_range<FS>);
  static_assert(std::ranges::sized_range<RS>);
  static_assert(std::ranges::common_range<FS>);
  static_assert(std::ranges::common_range<RS>);
  static_assert(std::convertible_to<FS&, std::span<C>>);
  static_assert(std::convertible_to<const FS&, std::span<const C>>);
  static_assert(std::convertible_to<RS&, std::span<const C>>);
  static_assert(!std::convertible_to<RS&, std::span<C>>);

  // A `flexi_string` gives mutable access to its characters.
  static_assert(std::same_as<decltype(std::declval<FS&>().data()), C*>);
  static_assert(std::same_as<decltype(std::declval<FS&>()[0]), C&>);
  static_assert(
      std::same_as<std::iter_reference_t<typename FS::iterator>, C&>);

  // A `readonly_string` gives only const access, const object or not.
  static_assert(std::same_as<decltype(std::declval<RS&>().data()), const C*>);
  static_assert(std::same_as<decltype(std::declval<RS&>()[0]), const C&>);
  static_assert(std::same_as<decltype(std::declval<RS&>().at(0)), const C&>);
  static_assert(std::same_as<decltype(std::declval<RS&>().front()), const C&>);
  static_assert(std::same_as<decltype(std::declval<RS&>().back()), const C&>);
  static_assert(
      std::same_as<std::iter_reference_t<typename RS::iterator>, const C&>);
  static_assert(
      std::same_as<decltype(*std::declval<RS&>().begin()), const C&>);

  // Views.
  static_assert(std::convertible_to<const FS&, view_of<C>>);
  static_assert(std::convertible_to<const RS&, view_of<C>>);
  static_assert(std::convertible_to<const FS&, cview_of<C>>);
  static_assert(std::convertible_to<const RS&, cview_of<C>>);
  static_assert(is_terminated_string_v<FS> && is_terminated_string_v<RS>);
  static_assert(
      std::same_as<decltype(std::declval<const RS&>().view()), view_of<C>>);
  static_assert(
      std::same_as<decltype(std::declval<const RS&>().c_view()), cview_of<C>>);

  // The two families are unrelated types.
  static_assert(!std::derived_from<FS, RS>);
  static_assert(!std::derived_from<RS, FS>);
  static_assert(!std::convertible_to<FS&, RS&>);
  SUCCEED();
}

#pragma endregion
#pragma region Rejected forms

TEMPLATE_TEST_CASE("Rejected forms", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  using oracle_t = oracle_of<C>;
  using static_wrapper_t = decltype(borrow_static(std::declval<const C*>()));
  using unchecked_wrapper_t =
      decltype(borrow_unchecked(std::declval<const C*>()));

  // A `readonly_string` is built from one foreign source only explicitly.
  static_assert(std::constructible_from<RS, const C*>);
  static_assert(!std::convertible_to<const C*, RS>);
  static_assert(std::constructible_from<RS, view_t>);
  static_assert(!std::convertible_to<view_t, RS>);
  static_assert(std::constructible_from<RS, const oracle_t&>);
  static_assert(!std::convertible_to<const oracle_t&, RS>);
  static_assert(std::constructible_from<RS, cview_of<C>>);
  static_assert(!std::convertible_to<cview_of<C>, RS>);
  static_assert(std::constructible_from<RS, const FS&>);
  static_assert(!std::convertible_to<const FS&, RS>);
  static_assert(std::constructible_from<RS, std::optional<oracle_t>>);
  static_assert(!std::convertible_to<std::optional<oracle_t>, RS>);

  // A borrow wrapper converts implicitly, and a moved `flexi_string` is
  // accepted.
  static_assert(std::convertible_to<static_wrapper_t, RS>);
  static_assert(std::convertible_to<unchecked_wrapper_t, RS>);
  static_assert(std::constructible_from<RS, FS&&>);

  // Either family is built from `nullptr` explicitly and assigned it, and
  // neither converts from it.
  static_assert(std::constructible_from<RS, std::nullptr_t>);
  static_assert(std::constructible_from<FS, std::nullptr_t>);
  static_assert(!std::convertible_to<std::nullptr_t, RS>);
  static_assert(!std::convertible_to<std::nullptr_t, FS>);
  static_assert(std::is_assignable_v<RS&, std::nullptr_t>);
  static_assert(std::is_assignable_v<FS&, std::nullptr_t>);

  // A literal 0 is a null pointer too, and it neither builds a string nor
  // converts to one.
  static_assert(!can_construct_from_zero<FS> && !can_convert_from_zero<FS>);
  static_assert(!can_construct_from_zero<RS> && !can_convert_from_zero<RS>);

  // Nor is it accepted by a member that takes a character pointer, where
  // `std::basic_string` accepts it and then reads through a null pointer.
  static_assert(!can_assign_zero<FS> && !can_assign_zero<RS>);
  static_assert(!can_compare_with_zero<FS> && !can_compare_with_zero<RS>);
  static_assert(!can_append_zero<FS>);
  static_assert(!can_insert_zero<FS>);
  static_assert(!can_replace_with_zero<FS>);

  // The searching members reject `nullptr`.
  static_assert(!can_search_for_nullptr<FS> && !can_search_for_nullptr<RS>);

  // A string of another character type is rejected, not accepted and then
  // found not to compile.
  static_assert(!std::constructible_from<FS, const std::wstring&>);
  static_assert(!std::constructible_from<RS, const std::wstring&>);
  static_assert(!std::is_assignable_v<FS&, const std::wstring&>);
  static_assert(!std::constructible_from<FS, const wchar_t*>);

  // Its constructors of more than one argument are not explicit.
  static_assert(std::is_convertible_v<std::initializer_list<C>, RS>);

  // Assignment to a `readonly_string` that would hide a deep copy is rejected.
  static_assert(!std::is_assignable_v<RS&, view_t>);
  static_assert(!std::is_assignable_v<RS&, const oracle_t&>);
  static_assert(!std::is_assignable_v<RS&, const C*>);
  static_assert(!std::is_assignable_v<RS&, const FS&>);
  static_assert(!std::is_assignable_v<RS&, FS&>);
  static_assert(!std::is_assignable_v<RS&, cview_of<C>>);
  static_assert(std::is_assignable_v<RS&, const RS&>);
  static_assert(std::is_assignable_v<RS&, RS&&>);
  static_assert(std::is_assignable_v<RS&, FS&&>);
  static_assert(std::is_assignable_v<RS&, static_wrapper_t>);
  static_assert(std::is_assignable_v<RS&, unchecked_wrapper_t>);

  // A `flexi_string` converts from a pointer, is built explicitly from a
  // view, and is assigned from either.
  static_assert(std::convertible_to<const C*, FS>);
  static_assert(std::constructible_from<FS, view_t>);
  static_assert(!std::convertible_to<view_t, FS>);
  static_assert(std::constructible_from<FS, const oracle_t&>);
  static_assert(!std::convertible_to<const oracle_t&, FS>);
  static_assert(std::is_assignable_v<FS&, view_t>);
  static_assert(std::is_assignable_v<FS&, const oracle_t&>);
  static_assert(std::is_assignable_v<FS&, const C*>);
  static_assert(std::constructible_from<FS, const RS&>);
  static_assert(std::constructible_from<FS, RS&&>);
  static_assert(std::is_assignable_v<FS&, const RS&>);
  static_assert(std::is_assignable_v<FS&, RS&&>);

  // A `flexi_string` never borrows.
  static_assert(!std::constructible_from<FS, static_wrapper_t>);
  static_assert(!std::constructible_from<FS, unchecked_wrapper_t>);
  static_assert(!std::is_assignable_v<FS&, static_wrapper_t>);
  static_assert(!std::is_assignable_v<FS&, unchecked_wrapper_t>);

  // Only a terminated source that will outlive the call can be borrowed.
  static_assert(can_borrow_static<const C*>);
  static_assert(can_borrow_static<cview_of<C>>);
  static_assert(can_borrow_static<const oracle_t&>);
  static_assert(can_borrow_static<oracle_t&>);
  static_assert(can_borrow_static<const FS&>);
  static_assert(can_borrow_static<const RS&>);
  static_assert(!can_borrow_static<view_t>);
  static_assert(!can_borrow_static<const view_t&>);
  static_assert(!can_borrow_static<oracle_t>);
  static_assert(!can_borrow_static<FS>);
  static_assert(can_borrow_unchecked<const C*>);
  static_assert(can_borrow_unchecked<cview_of<C>>);
  static_assert(can_borrow_unchecked<const oracle_t&>);
  static_assert(can_borrow_unchecked<oracle_t&>);
  static_assert(can_borrow_unchecked<const FS&>);
  static_assert(can_borrow_unchecked<const RS&>);
  static_assert(!can_borrow_unchecked<view_t>);
  static_assert(!can_borrow_unchecked<const view_t&>);
  static_assert(!can_borrow_unchecked<oracle_t>);
  static_assert(!can_borrow_unchecked<FS>);

  // The members that edit in place exist on a `flexi_string` only.
  static_assert(can_push_back<FS> && !can_push_back<RS>);
  static_assert(can_pop_back<FS> && !can_pop_back<RS>);
  static_assert(can_append<FS> && !can_append<RS>);
  static_assert(can_add_assign<FS> && !can_add_assign<RS>);
  static_assert(can_insert<FS> && !can_insert<RS>);
  static_assert(can_erase<FS> && !can_erase<RS>);
  static_assert(can_replace<FS> && !can_replace<RS>);
  static_assert(can_resize<FS> && !can_resize<RS>);
  static_assert(can_reserve<FS> && !can_reserve<RS>);

  // Only a `readonly_string` can hold an Unchecked borrow to promote.
  static_assert(can_promote_unchecked<RS> && !can_promote_unchecked<FS>);
  static_assert(can_resize_uninitialized<FS> && !can_resize_uninitialized<RS>);
  static_assert(can_resize_and_overwrite<FS> && !can_resize_and_overwrite<RS>);
  static_assert(!std::constructible_from<RS, decltype(reserve_capacity(1))>);

  // Const never becomes mutable through a buffer.
  static_assert(can_attach<FS, string_buffer<C>>);
  static_assert(!can_attach<FS, string_buffer<const C>>);
  static_assert(can_attach<RS, string_buffer<C>>);
  static_assert(can_attach<RS, string_buffer<const C>>);
  static_assert(
      std::same_as<decltype(std::declval<FS&>().detach()), string_buffer<C>>);
  static_assert(std::same_as<decltype(std::declval<RS&>().detach()),
      string_buffer<const C>>);
  static_assert(std::convertible_to<string_buffer<C>, string_buffer<const C>>);
  static_assert(
      !std::convertible_to<string_buffer<const C>, string_buffer<C>>);
  static_assert(!std::constructible_from<FS, string_buffer<const C>>);
  static_assert(std::constructible_from<FS, string_buffer<C>>);
  static_assert(!std::convertible_to<string_buffer<C>, FS>);

  // A buffer is a source like any view, so one that is kept is copied from,
  // by either family and whatever it owns.
  static_assert(BasicStringViewLike<string_buffer<C>, C>);
  static_assert(BasicStringViewLike<string_buffer<const C>, C>);
  static_assert(BasicStringViewLike<string_buffer_unowned<C>, C>);
  static_assert(std::constructible_from<FS, const string_buffer<C>&>);
  static_assert(std::constructible_from<FS, const string_buffer<const C>&>);
  static_assert(std::constructible_from<RS, const string_buffer<C>&>);
  static_assert(std::constructible_from<FS, const string_buffer_unowned<C>&>);
  static_assert(!std::convertible_to<const string_buffer<C>&, FS>);
  static_assert(!can_borrow_static<string_buffer<C>>);
  static_assert(!can_borrow_unchecked<string_buffer<C>>);

  // An unowned buffer never becomes an owning one, nor the reverse, so
  // neither family adopts one.
  static_assert(std::convertible_to<string_buffer_unowned<C>,
      string_buffer_unowned<const C>>);
  static_assert(!std::convertible_to<string_buffer_unowned<const C>,
      string_buffer_unowned<C>>);
  static_assert(
      !std::convertible_to<string_buffer_unowned<C>, string_buffer<C>>);
  static_assert(
      !std::convertible_to<string_buffer_unowned<C>, string_buffer<const C>>);
  static_assert(
      !std::convertible_to<string_buffer<C>, string_buffer_unowned<C>>);
  static_assert(
      !std::convertible_to<string_buffer<C>, string_buffer_unowned<const C>>);
  static_assert(!can_attach<FS, string_buffer_unowned<C>>);
  static_assert(!can_attach<RS, string_buffer_unowned<C>>);
  static_assert(!can_attach<RS, string_buffer_unowned<const C>>);
  static_assert(
      std::same_as<decltype(std::declval<string_buffer<C>&>().release()),
          string_buffer_unowned<C>>);
  static_assert(std::same_as<decltype(string_buffer<const C>::adopt(
                                 string_buffer_unowned<const C>{})),
      string_buffer<const C>>);

  // Only a mutable buffer that frees its allocation can be made.
  static_assert(can_make<string_buffer<C>>);
  static_assert(!can_make<string_buffer<const C>>);
  static_assert(!can_make<string_buffer_unowned<C>>);

  // The text of a const buffer cannot be written.
  static_assert(can_overwrite<string_buffer<C>>);
  static_assert(can_overwrite<string_buffer_unowned<C>>);
  static_assert(!can_overwrite<string_buffer<const C>>);

  // The character type is one that `std::char_traits` supports, and may be
  // const.
  //
  // Naming `basic_flexi_string<int>` is rejected with "constraints not
  // satisfied for class template 'basic_flexi_string' [with CharT = int ...]",
  // and `string_buffer<int>` likewise.
  static_assert(can_be_string_char<C> && can_be_string_char<const C>);
  static_assert(can_be_buffer_char<C> && can_be_buffer_char<const C>);
  static_assert(!can_be_string_char<int> && !can_be_buffer_char<int>);
  static_assert(!can_be_string_char<unsigned char>);
  static_assert(!can_be_buffer_char<unsigned char>);
  static_assert(!can_be_string_char<C*> && !can_be_buffer_char<C*>);

  // Both families compare for equality with `nullptr` and `std::nullopt`
  // themselves, and are not ordered against either.
  static_assert(can_compare<FS, std::nullptr_t>);
  static_assert(can_compare<RS, std::nullptr_t>);
  static_assert(can_compare<FS, std::nullopt_t>);
  static_assert(can_compare<RS, std::nullopt_t>);
  static_assert(!std::three_way_comparable_with<FS, std::nullptr_t>);
  static_assert(!std::three_way_comparable_with<RS, std::nullopt_t>);
  static_assert(can_compare<FS, const C*>);
  static_assert(can_compare<RS, const C*>);
  SUCCEED();
}

#pragma endregion
#pragma region Concepts

TEST_CASE("Concepts", "[FlexiStringTest]") {
  // `FlexiString` and `ReadOnlyString` name the two `char` families.
  static_assert(FlexiString<flexi_string>);
  static_assert(!FlexiString<readonly_string>);
  static_assert(ReadOnlyString<readonly_string>);
  static_assert(!ReadOnlyString<flexi_string>);

  // They look through cv-qualifiers and references.
  static_assert(FlexiString<const flexi_string>);
  static_assert(FlexiString<flexi_string&>);
  static_assert(FlexiString<const flexi_string&>);
  static_assert(FlexiString<flexi_string&&>);
  static_assert(FlexiString<volatile flexi_string>);
  static_assert(ReadOnlyString<const readonly_string&>);
  static_assert(ReadOnlyString<readonly_string&&>);

  // Other character types and strings outside the family do not match.
  static_assert(!FlexiString<basic_flexi_string<char16_t>>);
  static_assert(!ReadOnlyString<basic_flexi_string<const char16_t>>);
  static_assert(!FlexiString<std::string>);
  static_assert(!ReadOnlyString<std::string>);
  static_assert(!FlexiString<std::string_view>);
  static_assert(!ReadOnlyString<cstring_view>);
  static_assert(!FlexiString<const char*>);

  // The general forms take the unqualified character type.
  static_assert(FlexiStringOf<flexi_string, char>);
  static_assert(FlexiStringOf<basic_flexi_string<char16_t>, char16_t>);
  static_assert(FlexiStringOf<const basic_flexi_string<char32_t>&, char32_t>);
  static_assert(!FlexiStringOf<flexi_string, char16_t>);
  static_assert(!FlexiStringOf<readonly_string, char>);
  static_assert(!FlexiStringOf<std::u16string, char16_t>);
  static_assert(ReadOnlyStringOf<readonly_string, char>);
  static_assert(
      ReadOnlyStringOf<basic_flexi_string<const char16_t>, char16_t>);
  static_assert(
      ReadOnlyStringOf<basic_flexi_string<const char32_t>&&, char32_t>);
  static_assert(!ReadOnlyStringOf<readonly_string, char16_t>);
  static_assert(!ReadOnlyStringOf<flexi_string, char>);
  static_assert(!ReadOnlyStringOf<std::string, char>);

  // They constrain a parameter.
  constexpr auto size_of = [](const FlexiString auto& s) { return s.size(); };
  CHECK(size_of(flexi_string{"abc"}) == 3);
  static_assert(!std::invocable<decltype(size_of), readonly_string>);

  // A string converts to a view and to a `cstring_view` alike, so an overload
  // set that takes both needs `view()` or `c_view()` to choose. This is as
  // true of `std::string`.
  static_assert(!can_count_terminators<std::string>);
  static_assert(!can_count_terminators<flexi_string>);
  static_assert(!can_count_terminators<readonly_string>);
  static_assert(count_terminators(""_rs.view()) == 0);
  static_assert(count_terminators(""_rs.c_view()) == 1);
}

#pragma endregion
#pragma region Null

TEMPLATE_TEST_CASE("Null", "[FlexiStringTest]", ALL_STRINGS) {
  using S = TestType;
  using C = S::value_type;
  using view_t = view_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // A default-constructed string is null, and behaves as empty.
  if (true) {
    const S s;
    CHECK(s.null());
    CHECK(s.empty());
    CHECK(s.size() == 0);
    CHECK(s.capacity() == 0);
    CHECK_FALSE(s.data());
    CHECK(s.begin() == s.end());
    CHECK(holds(s, {}));
    CHECK_FALSE(s.is_inline_buffer());
    CHECK_FALSE(s.is_dynamic_buffer());
    CHECK(is_null_string(s));
  }
  // `c_str` is never null, and for a null string it is an empty string.
  if (true) {
    const S s;
    REQUIRE(s.c_str());
    CHECK(s.c_str()[0] == C{});
    CHECK(s.c_str() == S{}.c_str());
  }
  // The views of a null string are null.
  if (true) {
    const S s;
    const view_t converted = s;
    CHECK_FALSE(converted.data());
    CHECK_FALSE(s.view().data());
    CHECK(s.c_view().null());
    CHECK(s.c_view().c_str());
  }
  // Every null source gives a null string.
  if (true) {
    const C* const null_pointer{};
    CHECK(S{nullptr}.null());
    CHECK(S{null_pointer}.null());
    CHECK(S{view_t{}}.null());
    CHECK(S{cview_of<C>{}}.null());
    CHECK(S{std::optional<oracle_of<C>>{}}.null());
    CHECK(S{S{}}.null());
    // Comparison with `nullptr` or `std::nullopt` itself asks whether the
    // string is null, so an empty string is unequal to both. A pointer that
    // happens to be null is a string, and compares as empty.
    const S null_string;
    const S empty_string{TXT("")};
    CHECK(null_string == nullptr);
    CHECK(nullptr == null_string);
    CHECK(null_string == std::nullopt);
    CHECK(empty_string != nullptr);
    CHECK(empty_string != std::nullopt);
    CHECK(S{fox} != nullptr);
    CHECK(empty_string == null_pointer);
    CHECK(empty_string == null_string);

    CHECK(S{std::nullopt}.null());
    static_assert(!std::is_convertible_v<std::nullopt_t, S>);
    S assigned{fox};
    assigned = std::nullopt;
    CHECK(assigned.null());
    assigned.assign(fox);
    assigned.assign(std::nullopt);
    CHECK(assigned.null());
    assigned.assign(fox);
    assigned = nullptr;
    CHECK(assigned.null());
    assigned.assign(fox);
    static_assert(noexcept(assigned.assign(nullptr)));
    assigned.assign(nullptr);
    CHECK(assigned.null());
    assigned.assign(fox);
    assigned.assign(view_t{});
    CHECK(assigned.null());
    assigned.assign(fox);
    assigned.assign(null_pointer);
    CHECK(assigned.null());
    assigned.assign(fox);
    assigned = S{};
    CHECK(assigned.null());
  }
  // An empty source gives a string that is empty and not null.
  if (true) {
    const S from_pointer{TXT("")};
    CHECK_FALSE(from_pointer.null());
    CHECK(holds(from_pointer, TXT("")));
    REQUIRE(from_pointer.data());
    CHECK(from_pointer.data()[0] == C{});
    CHECK_FALSE(is_null_string(from_pointer));
    CHECK_FALSE(S{view_t{TXT("")}}.null());
    CHECK_FALSE(S{oracle_of<C>{}}.null());
    CHECK_FALSE(S{std::optional<oracle_of<C>>{std::in_place}}.null());
  }
  // A list or a pair of iterators with nothing in it is an empty source, not
  // a null one, even though its pointer may be null.
  if (true) {
    const std::vector<C> no_chars;
    CHECK_FALSE(S{std::initializer_list<C>{}}.null());
    CHECK_FALSE(S(no_chars.begin(), no_chars.end()).null());
    S assigned{TXT("abc")};
    assigned.assign(std::initializer_list<C>{});
    CHECK_FALSE(assigned.null());
    CHECK(holds(assigned, TXT("")));
    assigned = S{TXT("abc")};
    assigned.assign(no_chars.begin(), no_chars.end());
    CHECK_FALSE(assigned.null());
    CHECK(holds(assigned, TXT("")));
  }
  // A `cstring_view` takes either family as it takes a `std::basic_string`,
  // with no copy, and a null string gives a null view.
  if (true) {
    const S s{fox};
    const cview_of<C> converted = s;
    CHECK(converted.data() == s.data());
    CHECK(converted.size() == s.size());
    CHECK(converted.c_str() == s.c_str());
    const S none;
    const cview_of<C> from_null = none;
    CHECK(from_null.null());
  }
  // The optional-style interface treats null as the absent state.
  if (true) {
    const S absent;
    const S present{TXT("abc")};
    CHECK_FALSE(absent.has_value());
    CHECK_FALSE(absent);
    CHECK(present.has_value());
    CHECK(present);
    CHECK(S{TXT("")}.has_value());
    CHECK_THROWS_AS((void)absent.value(), std::bad_optional_access);
    CHECK(present.value() == TXT("abc"));
    CHECK(absent.value_or(view_t{TXT("xyz")}) == TXT("xyz"));
    CHECK(present.value_or(view_t{TXT("xyz")}) == TXT("abc"));

    // A fallback that is terminated by type gives a terminated result.
    static_assert(std::same_as<decltype(absent.value_or(view_t{})), view_t>);
    static_assert(
        std::same_as<decltype(absent.value_or(TXT("xyz"))), cview_of<C>>);
    static_assert(
        std::same_as<decltype(absent.value_or(oracle_of<C>{})), cview_of<C>>);
    static_assert(
        std::same_as<decltype(absent.value_or(present)), cview_of<C>>);
    CHECK(absent.value_or(TXT("xyz")) == TXT("xyz"));
    CHECK(present.value_or(TXT("xyz")) == TXT("abc"));
    CHECK(present.value_or(TXT("xyz")).c_str() == present.c_str());
    CHECK((*present).size() == 3);
    CHECK(present->size() == 3);
  }
  // Comparison and hashing ignore nullness, and `same` does not.
  if (true) {
    const S null_string;
    const S empty{TXT("")};
    const C* const null_pointer{};
    CHECK(null_string == empty);
    CHECK((null_string <=> empty) == 0);
    CHECK(std::hash<S>{}(null_string) == std::hash<S>{}(empty));
    CHECK(null_string.same(S{}));
    CHECK(empty.same(S{TXT("")}));
    CHECK_FALSE(null_string.same(empty));
    CHECK_FALSE(empty.same(null_string));
    CHECK(null_string == null_pointer);
    CHECK(empty == null_pointer);
    CHECK(null_pointer == null_string);
    CHECK_FALSE(S{TXT("abc")} == null_pointer);
    CHECK((S{TXT("abc")} <=> null_pointer) > 0);
    CHECK(null_string.compare(null_pointer) == 0);
    CHECK(empty.compare(null_pointer) == 0);
    CHECK(S{TXT("abc")}.compare(null_pointer) > 0);
    CHECK(S{TXT("abc")}.compare(1, 0, null_pointer) == 0);
    CHECK(S{TXT("abc")}.compare(1, 2, null_pointer) > 0);
    CHECK(S{TXT("abc")}.compare(1, 2, null_pointer, 5) > 0);
    CHECK(null_string == view_t{});
    CHECK(null_string == TXT(""));
  }
  // A substring of a null string is null. One that is empty for any other
  // reason is not.
  if (true) {
    const S null_string;
    const S text{TXT("abc")};
    CHECK(null_string.substr().null());
    CHECK(null_string.substr(0, 5).null());
    CHECK(S{}.substr().null());
    CHECK_FALSE(null_string.subview().data());
    CHECK_FALSE(text.substr(3).null());
    CHECK(text.substr(3).empty());
    CHECK_FALSE(text.substr(1, 0).null());
    CHECK(text.subview(3).data());
    CHECK_FALSE(S{TXT("abc")}.substr(3).null());
  }
  // `reset` and being moved from both leave a string null.
  if (true) {
    S s{fox};
    s.reset();
    CHECK(s.null());
    CHECK(holds(s, {}));
    S source{fox};
    const S target{std::move(source)};
    // NOLINTNEXTLINE(bugprone-use-after-move, clang-analyzer-cplusplus.Move)
    CHECK(source.null());
    S small{TXT("abc")};
    const S small_target{std::move(small)};
    // NOLINTNEXTLINE(bugprone-use-after-move, clang-analyzer-cplusplus.Move)
    CHECK(small.null());
  }
  // `shrink_to_fit` leaves a null string null, and `clear` does not.
  if (true) {
    S s;
    s.shrink_to_fit();
    CHECK(s.null());
    s.clear();
    CHECK_FALSE(s.null());
    CHECK(holds(s, TXT("")));
  }
  // A null string becomes an empty `std::basic_string`.
  if (true) {
    const S null_string;
    const oracle_of<C> built{null_string};
    CHECK(built.empty());
    oracle_of<C> assigned{fox};
    assigned = null_string;
    CHECK(assigned.empty());
  }
}

TEMPLATE_TEST_CASE("Null and the mutators", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using view_t = view_of<C>;
  const C* const null_pointer{};

  // Adding a null source to a null string leaves it null.
  if (true) {
    FS s;
    s.append(FS{});
    CHECK(s.null());
    s.append(view_t{});
    CHECK(s.null());
    s.append(null_pointer);
    CHECK(s.null());
    s += FS{};
    CHECK(s.null());
    s += view_t{};
    CHECK(s.null());
    s.insert(0, FS{});
    CHECK(s.null());
    s.insert(0, view_t{});
    CHECK(s.null());
  }
  // Every other mutator leaves it empty and not null, even one that changes
  // nothing.
  if (true) {
    const auto not_null_after = [](auto&& edit) {
      FS s;
      edit(s);
      return !s.null() && holds(s, TXT(""));
    };
    CHECK(not_null_after([](FS& s) { s.append(TXT("")); }));
    CHECK(not_null_after([](FS& s) { s += view_t{TXT("")}; }));
    CHECK(not_null_after([](FS& s) { s.insert(0, TXT("")); }));
    CHECK(not_null_after([](FS& s) { s.erase(0, 0); }));
    CHECK(not_null_after([](FS& s) { s.replace(0, 0, view_t{}); }));
    CHECK(not_null_after([](FS& s) { s.resize(0); }));
    CHECK(not_null_after([](FS& s) { s.resize_uninitialized(0); }));
    CHECK(not_null_after([](FS& s) { s.clear(); }));
    CHECK(not_null_after([](FS& s) { s.reserve(1); }));
    CHECK(not_null_after([](FS& s) { s.reserve(1000); }));
  }
  // The calls that only concern capacity leave it null.
  if (true) {
    FS s;
    s.reserve(0);
    CHECK(s.null());
    s.shrink_to_fit();
    CHECK(s.null());
  }
  // A null string that grows enters inline mode when the result fits.
  if (true) {
    FS s;
    CHECK(allocations_in([&] { s.push_back(CHR('a')); }) == 0);
    CHECK(s.is_inline_buffer());
    CHECK(holds(s, TXT("a")));
    FS reserved;
    CHECK(allocations_in([&] { reserved.reserve(2); }) == 0);
    CHECK(reserved.is_inline_buffer());
  }
  // An empty list is an empty source, so appending one leaves a null string
  // empty.
  if (true) {
    FS s;
    s.append(std::initializer_list<C>{});
    CHECK_FALSE(s.null());
    CHECK(s.empty());
  }
  // Appending a null source to a string that is not null changes nothing.
  if (true) {
    FS s{TXT("abc")};
    s.append(FS{});
    s += null_pointer;
    CHECK(holds(s, TXT("abc")));
  }
}

// A 0 passed where a member takes a character is the NUL character, and is
// never taken for a null pointer.
TEMPLATE_TEST_CASE("Zero as a character", "[FlexiStringTest]", ALL_STRINGS) {
  using S = TestType;
  using C = S::value_type;
  using view_t = view_of<C>;
  constexpr C with_nul[] = {C{'a'}, C{}, C{'b'}};

  // Searching for 0 finds the NUL character, as searching for '\0' does.
  if (true) {
    const S s{view_t(with_nul, 3)};
    REQUIRE(s.size() == 3);
    CHECK(s.find(0) == 1);
    CHECK(s.find('\0') == 1);
    CHECK(s.find(C{}) == 1);
    CHECK(s.find(0, 2) == S::npos);
    CHECK(s.rfind(0) == 1);
    CHECK(s.contains(0));
    CHECK_FALSE(s.starts_with(0));
    CHECK(S{view_t(with_nul + 1, 2)}.starts_with(0));

    // The terminator is not part of the value.
    CHECK(S{TXT("ab")}.find(0) == S::npos);
    CHECK(S{}.find(0) == S::npos);

    // It gives the length that `strlen` would.
    CHECK(s.find('\0') == std::char_traits<C>::length(s.data()));
  }
  // Filling with 0 fills with the NUL character.
  if (true) {
    S s{TXT("abc")};
    s.assign(4, '\0');
    CHECK(s.view() == oracle_of<C>(4, C{}));
    s.assign(2, 0);
    CHECK(s.view() == oracle_of<C>(2, C{}));
    CHECK_FALSE(s.null());
  }
}

#pragma endregion
#pragma region Ownership

// `ownership` names the state, and agrees with what the other queries and a
// copy show from outside.
TEMPLATE_TEST_CASE("Ownership", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using RS = rs_of<C>;

  // A copy shares the buffer of a Static string and of no other.
  for (const auto where : readonly_categories) {
    CAPTURE(where);
    const auto ro = make_readonly<C>(where, TXT("abc"));
    CHECK(ro.ownership() == where);
    CHECK(ro.null() == (where == string_ownership::null_ptr));
    CHECK(ro.is_inline_buffer() == (where == string_ownership::inline_buffer));
    CHECK(
        ro.is_dynamic_buffer() == (where == string_ownership::dynamic_buffer));
    const RS copy{ro};
    const auto is_shared = !ro.null() && (copy.data() == ro.data());
    CHECK(is_shared == (where == string_ownership::static_borrow));
  }
  for (const auto where : flexi_categories) {
    CAPTURE(where);
    const auto fs = make_flexi<C>(where, TXT("abc"));
    CHECK(fs.ownership() == where);
    CHECK(fs.null() == (where == string_ownership::null_ptr));
    CHECK(fs.is_inline_buffer() == (where == string_ownership::inline_buffer));
    CHECK(
        fs.is_dynamic_buffer() == (where == string_ownership::dynamic_buffer));
  }
}

#pragma endregion
#pragma region Construction

TEMPLATE_TEST_CASE("Construction of a read-only string", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;
  constexpr view_t tiny = TXT("abc");
  const allocation_counts none{0, 0};

  // A Static borrow points at the source and allocates nothing.
  if (true) {
    const auto* const text = TXT("the quick brown fox");
    std::optional<RS> ro;
    CHECK(counts_in([&] { ro.emplace(borrow_static(text)); }) == none);
    CHECK(ro->data() == text);
    CHECK(ro->ownership() == string_ownership::static_borrow);
    CHECK(ro->capacity() == ro->size());
    CHECK(holds(*ro, TXT("the quick brown fox")));
    RS assigned{fox};
    assigned = borrow_static(text);
    CHECK(assigned.data() == text);
    CHECK(assigned.ownership() == string_ownership::static_borrow);
    // The buffer that held the old value is freed, and nothing is allocated.
    RS by_name{fox};
    REQUIRE(by_name.ownership() == string_ownership::dynamic_buffer);
    CHECK(counts_in([&] {
      by_name.assign(borrow_static(text));
    }) == allocation_counts{0, 1});
    CHECK(by_name.data() == text);
    CHECK(by_name.ownership() == string_ownership::static_borrow);
  }
  // An Unchecked borrow does too.
  if (true) {
    const oracle_of<C> source{fox};
    std::optional<RS> ro;
    CHECK(counts_in([&] { ro.emplace(borrow_unchecked(source)); }) == none);
    CHECK(ro->data() == source.data());
    CHECK(ro->ownership() == string_ownership::unchecked_borrow);
    CHECK(ro->capacity() == ro->size());
    CHECK(holds(*ro, fox));
    RS assigned;
    assigned = borrow_unchecked(source);
    CHECK(assigned.data() == source.data());
    CHECK(assigned.ownership() == string_ownership::unchecked_borrow);
    RS by_name;
    CHECK(
        counts_in([&] { by_name.assign(borrow_unchecked(source)); }) == none);
    CHECK(by_name.data() == source.data());
    CHECK(by_name.ownership() == string_ownership::unchecked_borrow);
  }
  // A borrow from a string whose address was stabilized first survives a
  // move of that string, which a borrow from its inline buffer would not.
  if (true) {
    RS name{TXT("abc")};
    REQUIRE(name.ownership() == string_ownership::inline_buffer);
    const RS key{borrow_unchecked(name.stabilize_address())};
    const RS moved{std::move(name)};
    CHECK(key.data() == moved.data());
    CHECK(holds(key, TXT("abc")));
  }
  // Every terminated source can be borrowed.
  if (true) {
    const oracle_of<C> text{fox};
    const cview_of<C> c_view{text};
    const FS fs{fox};
    const RS rs{fox};
    CHECK(RS{borrow_unchecked(text.c_str())}.data() == text.data());
    CHECK(RS{borrow_unchecked(c_view)}.data() == text.data());
    CHECK(RS{borrow_unchecked(fs)}.data() == fs.data());
    CHECK(RS{borrow_unchecked(rs)}.data() == rs.data());
    CHECK(RS{borrow_static(text.c_str())}.data() == text.data());
    CHECK(RS{borrow_static(c_view)}.data() == text.data());
    CHECK(RS{borrow_static(fs)}.data() == fs.data());
    CHECK(RS{borrow_static(rs)}.data() == rs.data());
  }
  // A borrow of a null source is a null string, not a borrow.
  if (true) {
    const C* const null_pointer{};
    CHECK(RS{borrow_static(null_pointer)}.null());
    CHECK(RS{borrow_unchecked(null_pointer)}.null());
    CHECK(RS{borrow_static(cview_of<C>{})}.null());
    CHECK(RS{borrow_unchecked(cview_of<C>{})}.null());
    const RS null_string;
    CHECK(RS{borrow_unchecked(null_string)}.null());
    CHECK(RS{borrow_static(null_string)}.null());
  }
  // Without a wrapper, the string owns: inline when the value fits, and in
  // one dynamic buffer when it does not.
  if (true) {
    const oracle_of<C> text{fox};
    const cview_of<C> c_view{text};
    std::optional<RS> ro;
    CHECK(counts_in([&] { ro.emplace(tiny); }) == none);
    CHECK(ro->ownership() == string_ownership::inline_buffer);
    CHECK(holds(*ro, tiny));
    CHECK(allocations_in([&] { ro.emplace(fox); }) == 1);
    CHECK(ro->ownership() == string_ownership::dynamic_buffer);
    CHECK(holds(*ro, fox));
    CHECK(allocations_in([&] { ro.emplace(text); }) == 1);
    CHECK(ro->ownership() == string_ownership::dynamic_buffer);
    CHECK(ro->data() != text.data());
    CHECK(allocations_in([&] { ro.emplace(c_view); }) == 1);
    CHECK(ro->ownership() == string_ownership::dynamic_buffer);
    CHECK(ro->data() != text.data());
    CHECK(allocations_in([&] { ro.emplace(text.c_str()); }) == 1);
    CHECK(ro->ownership() == string_ownership::dynamic_buffer);
    CHECK(ro->data() != text.data());
  }
  // The inline buffer holds exactly `inline_buffer_capacity` characters.
  if (true) {
    const auto fits = make_text<C>(RS::inline_buffer_capacity);
    const auto spills = make_text<C>(RS::inline_buffer_capacity + 1);
    const RS inline_string{fits};
    const RS owned_string{spills};
    CHECK(inline_string.ownership() == string_ownership::inline_buffer);
    CHECK(inline_string.capacity() == RS::inline_buffer_capacity);
    CHECK(owned_string.ownership() == string_ownership::dynamic_buffer);
    CHECK(holds(inline_string, fits));
    CHECK(holds(owned_string, spills));
  }
  // An empty value is a Static borrow of the shared empty string.
  if (true) {
    std::optional<RS> ro;
    CHECK(counts_in([&] { ro.emplace(TXT("")); }) == none);
    CHECK(ro->ownership() == string_ownership::static_borrow);
    CHECK(ro->data() == RS{}.c_str());
    CHECK(counts_in([&] { ro.emplace(view_t{TXT("")}); }) == none);
    CHECK(ro->data() == RS{}.c_str());
    const FS empty_mutable{TXT("")};
    CHECK(counts_in([&] { ro.emplace(empty_mutable); }) == none);
    CHECK(ro->data() == RS{}.c_str());
  }
  // A `flexi_string` lvalue is always deep-copied.
  if (true) {
    const FS large{fox};
    const FS small{tiny};
    std::optional<RS> ro;
    CHECK(allocations_in([&] { ro.emplace(large); }) == 1);
    CHECK(ro->data() != large.data());
    CHECK(holds(*ro, fox));
    CHECK(holds(large, fox));
    CHECK(counts_in([&] { ro.emplace(small); }) == allocation_counts{0, 1});
    CHECK(ro->ownership() == string_ownership::inline_buffer);
    CHECK(holds(small, tiny));
  }
  // A `flexi_string` rvalue gives up its dynamic buffer, and is left null.
  if (true) {
    FS large{fox};
    const auto* const data = large.data();
    const auto capacity = large.capacity();
    std::optional<RS> ro;
    CHECK(counts_in([&] { ro.emplace(std::move(large)); }) == none);
    CHECK(ro->data() == data);
    CHECK(ro->capacity() == capacity);
    CHECK(ro->ownership() == string_ownership::dynamic_buffer);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(large.null());

    FS small{tiny};
    const RS from_small{std::move(small)};
    CHECK(from_small.ownership() == string_ownership::inline_buffer);
    CHECK(holds(from_small, tiny));
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(small.null());

    FS assigned_from{fox};
    const auto* const assigned_data = assigned_from.data();
    RS target{fox};
    CHECK(counts_in([&] {
      target = std::move(assigned_from);
    }) == allocation_counts{0, 1});
    CHECK(target.data() == assigned_data);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(assigned_from.null());
  }
  // `assign` always stores an owned copy.
  if (true) {
    RS ro;
    ro.assign(tiny);
    CHECK(ro.ownership() == string_ownership::inline_buffer);
    ro.assign(fox);
    CHECK(ro.ownership() == string_ownership::dynamic_buffer);
    CHECK(ro.data() != fox_text);
    ro.assign(5, CHR('x'));
    CHECK(holds(ro, TXT("xxxxx")));
    ro.assign(fox_text, 3);
    CHECK(holds(ro, TXT("the")));
    ro.assign(fox, 4, 5);
    CHECK(holds(ro, TXT("quick")));
    ro.assign({CHR('a'), CHR('b')});
    CHECK(holds(ro, TXT("ab")));
    CHECK(ro.ownership() == string_ownership::dynamic_buffer);
  }
}

TEMPLATE_TEST_CASE("Construction of a mutable string", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t tiny = TXT("abc");
  const allocation_counts none{0, 0};

  // A value that fits goes inline, and a larger one into a dynamic buffer.
  if (true) {
    std::optional<FS> fs;
    CHECK(counts_in([&] { fs.emplace(tiny); }) == none);
    CHECK(fs->ownership() == string_ownership::inline_buffer);
    CHECK(allocations_in([&] { fs.emplace(fox); }) == 1);
    CHECK(fs->ownership() == string_ownership::dynamic_buffer);
    const FS empty{TXT("")};
    CHECK(empty.ownership() == string_ownership::inline_buffer);
    CHECK(empty.data() != FS{}.c_str());
  }
  // Building one from a `readonly_string` always copies, whatever the
  // category and whether or not the source is an rvalue. An rvalue source is
  // left null all the same.
  if (true) {
    for (const auto where : readonly_categories) {
      CAPTURE(where);
      if (where == string_ownership::null_ptr) continue;
      const auto* const text =
          (where == string_ownership::inline_buffer)
              ? TXT("abc")
              : TXT("the quick brown fox jumps");
      auto ro = make_readonly<C>(where, text);
      const auto* const data = ro.data();
      const FS copied{ro};
      CHECK(copied.data() != data);
      CHECK(copied == ro);
      CHECK(ro.data() == data);
      CHECK(copied.ownership() != string_ownership::static_borrow);
      CHECK(copied.ownership() != string_ownership::unchecked_borrow);
      const FS moved{std::move(ro)};
      CHECK(moved.data() != data);
      CHECK(moved == copied);
      // NOLINTNEXTLINE(bugprone-use-after-move)
      CHECK(ro.null());
    }
    CHECK(FS{RS{}}.null());
  }
  // A capacity can be asked for at construction.
  if (true) {
    const FS reserved{reserve_capacity(100)};
    CHECK_FALSE(reserved.null());
    CHECK(reserved.empty());
    CHECK(reserved.capacity() >= 100);
    CHECK(reserved.ownership() == string_ownership::dynamic_buffer);
    FS by_hand;
    by_hand.reserve(100);
    CHECK(reserved.capacity() == by_hand.capacity());

    const FS small{reserve_capacity(2)};
    CHECK(small.ownership() == string_ownership::inline_buffer);
    CHECK(holds(small, TXT("")));
    CHECK(FS{reserve_capacity(0)}.null());

    std::vector<FS> strings;
    strings.emplace_back(reserve_capacity(256));
    CHECK(strings.back().capacity() >= 256);
  }
}

TEST_CASE("Literal operators", "[FlexiStringTest]") {
  const allocation_counts none{0, 0};

  // `_rs` is a Static borrow of the literal.
  if (true) {
    std::optional<readonly_string> ro;
    CHECK(counts_in([&] { ro.emplace("the quick brown fox"_rs); }) == none);
    CHECK(ro->ownership() == string_ownership::static_borrow);
    CHECK(*ro == "the quick brown fox");
    static_assert(std::same_as<decltype("abc"_rs), readonly_string>);
    static_assert("abc"_rs.size() == 3);
    CHECK(""_rs.ownership() == string_ownership::static_borrow);
    CHECK_FALSE(""_rs.null());
  }
  // `_fs` is a copy.
  if (true) {
    static_assert(std::same_as<decltype("abc"_fs), flexi_string>);
    const auto small = "abc"_fs;
    const auto large = "the quick brown fox"_fs;
    CHECK(small.ownership() == string_ownership::inline_buffer);
    CHECK(large.ownership() == string_ownership::dynamic_buffer);
    CHECK(large == "the quick brown fox");
  }
  // Both keep embedded zeros, and so do the other character types.
  if (true) {
    CHECK("a\0b"_rs.size() == 3);
    CHECK("a\0b"_fs.size() == 3);
    CHECK("a\0b"_rs == "a\0b"sv);
    CHECK("a\0b"_fs == "a\0b"sv);
    CHECK(u"a\0b"_rs == u"a\0b"sv);
    CHECK(U"a\0b"_fs == U"a\0b"sv);
    static_assert(
        std::same_as<decltype(u"abc"_rs), basic_flexi_string<const char16_t>>);
    static_assert(
        std::same_as<decltype(U"abc"_fs), basic_flexi_string<char32_t>>);
  }
}

#pragma endregion
#pragma region Move

TEMPLATE_TEST_CASE("Move", "[FlexiStringTest]", ALL_STRINGS) {
  using S = TestType;
  using C = S::value_type;
  using view_t = view_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t tiny = TXT("abc");
  const allocation_counts none{0, 0};

  // Move construction transfers a dynamic buffer: same address, same
  // capacity, no allocation, and a null source.
  if (true) {
    S source{fox};
    const auto* const data = source.data();
    const auto capacity = source.capacity();
    std::optional<S> target;
    CHECK(counts_in([&] { target.emplace(std::move(source)); }) == none);
    CHECK(target->data() == data);
    CHECK(target->capacity() == capacity);
    CHECK(holds(*target, fox));
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(source.null());
  }
  // Move assignment does the same, and releases what the target held.
  if (true) {
    S source{fox};
    const auto* const data = source.data();
    const auto capacity = source.capacity();
    S inline_target{tiny};
    const auto to_inline = counts_in([&] {
      inline_target = std::move(source);
    });
    CHECK(to_inline == none);
    CHECK(inline_target.data() == data);
    CHECK(inline_target.capacity() == capacity);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(source.null());

    S owned_target{make_text<C>(100)};
    const auto to_owned = counts_in([&] {
      owned_target = std::move(inline_target);
    });
    CHECK(to_owned == allocation_counts{0, 1});
    CHECK(owned_target.data() == data);
    CHECK(owned_target.capacity() == capacity);
    CHECK(holds(owned_target, fox));
  }
  // A short value in a dynamic buffer stays there when moved.
  if (true) {
    S source{tiny};
    source.make_dynamic();
    REQUIRE(source.is_dynamic_buffer());
    const auto* const data = source.data();
    const S constructed{std::move(source)};
    CHECK(constructed.data() == data);
    CHECK(constructed.is_dynamic_buffer());

    S again{tiny};
    again.make_dynamic();
    const auto* const again_data = again.data();
    S assigned;
    assigned = std::move(again);
    CHECK(assigned.data() == again_data);
    CHECK(assigned.is_dynamic_buffer());
  }
  // An inline source is copied into the target's inline buffer, even when
  // the target held a dynamic buffer.
  if (true) {
    S source{tiny};
    S target{fox};
    const auto counts = counts_in([&] { target = std::move(source); });
    CHECK(counts == allocation_counts{0, 1});
    CHECK(target.is_inline_buffer());
    CHECK(holds(target, tiny));
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(source.null());
  }
  // `swap` exchanges buffers.
  if (true) {
    S left{fox};
    S right{make_text<C>(100)};
    const auto* const left_data = left.data();
    const auto* const right_data = right.data();
    const auto left_capacity = left.capacity();
    const auto right_capacity = right.capacity();
    CHECK(counts_in([&] { left.swap(right); }) == none);
    CHECK(left.data() == right_data);
    CHECK(right.data() == left_data);
    CHECK(left.capacity() == right_capacity);
    CHECK(right.capacity() == left_capacity);

    S small{tiny};
    swap(small, right);
    CHECK(small.data() == left_data);
    CHECK(right.is_inline_buffer());
    CHECK(holds(right, tiny));

    S null_string;
    swap(null_string, small);
    CHECK(small.null());
    CHECK(null_string.data() == left_data);
  }
  // Moving or swapping a string with itself changes nothing.
  if (true) {
    S large{fox};
    S small{tiny};
    auto& same_large = large;
    auto& same_small = small;
    const auto* const data = large.data();
    large = std::move(same_large);
    small = std::move(same_small);
    CHECK(large.data() == data);
    CHECK(holds(large, fox));
    CHECK(holds(small, tiny));
    large.swap(same_large);
    small.swap(same_small);
    CHECK(large.data() == data);
    CHECK(holds(small, tiny));
  }
  // A growing `std::vector` moves its strings, so no buffer changes address.
  if (true) {
    std::vector<S> strings;
    std::vector<const C*> addresses;
    for (const auto ndx : iota(100)) {
      strings.emplace_back(make_text<C>(40 + ndx));
      addresses.push_back(strings.back().data());
    }
    for (const auto ndx : iota(strings.size()))
      CHECK(strings[ndx].data() == addresses[ndx]);
  }
}

TEMPLATE_TEST_CASE("Move between categories", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using RS = rs_of<C>;
  const allocation_counts none{0, 0};

  // The text each source holds. The inline one must fit every inline buffer.
  const auto text_for = [](string_ownership where) {
    return (where == string_ownership::inline_buffer)
               ? TXT("abc")
               : TXT("the quick brown fox jumps");
  };

  // A move gives the target the source's category and, unless the source
  // was inline, its buffer. The source is left null.
  for (const auto target_was : readonly_categories) {
    for (const auto source_was : readonly_categories) {
      CAPTURE(target_was, source_was);
      auto target = make_readonly<C>(target_was, TXT("xyz"));
      auto source = make_readonly<C>(source_was, text_for(source_was));
      const auto expected = source;
      const auto* const data = source.data();
      const auto released =
          static_cast<size_t>(target_was == string_ownership::dynamic_buffer);
      const auto counts = counts_in([&] { target = std::move(source); });
      CHECK(counts == allocation_counts{0, released});
      CHECK(target.ownership() == source_was);
      CHECK(target.same(expected));
      if (source_was != string_ownership::inline_buffer)
        CHECK(target.data() == data);
      // NOLINTNEXTLINE(bugprone-use-after-move)
      CHECK(source.null());
    }
  }
  // Move construction does the same.
  for (const auto source_was : readonly_categories) {
    CAPTURE(source_was);
    auto source = make_readonly<C>(source_was, text_for(source_was));
    const auto* const data = source.data();
    std::optional<RS> target;
    CHECK(counts_in([&] { target.emplace(std::move(source)); }) == none);
    CHECK(target->ownership() == source_was);
    if (source_was != string_ownership::inline_buffer)
      CHECK(target->data() == data);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(source.null());
  }
  // A swap exchanges categories.
  for (const auto left_was : readonly_categories) {
    for (const auto right_was : readonly_categories) {
      CAPTURE(left_was, right_was);
      auto left = make_readonly<C>(left_was, text_for(left_was));
      auto right = make_readonly<C>(right_was, text_for(right_was));
      const auto left_before = left;
      const auto right_before = right;
      CHECK(counts_in([&] { swap(left, right); }) == none);
      CHECK(left.ownership() == right_was);
      CHECK(right.ownership() == left_was);
      CHECK(left.same(right_before));
      CHECK(right.same(left_before));
    }
  }
}

#pragma endregion
#pragma region Copy

TEMPLATE_TEST_CASE("Copy assignment to a read-only string",
    "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;

  // What the state table of section 6 gives for a source value that fits the
  // inline buffer.
  const auto expected_for_short =
      [](string_ownership target_was, string_ownership source_was) {
        if (source_was == string_ownership::null_ptr)
          return string_ownership::null_ptr;
        if (source_was == string_ownership::static_borrow)
          return string_ownership::static_borrow;
        const bool target_is_free =
            (target_was == string_ownership::null_ptr) ||
            (target_was == string_ownership::inline_buffer);
        return target_is_free ? string_ownership::inline_buffer
                              : string_ownership::dynamic_buffer;
      };

  // Every cell of the table, for a short value.
  for (const auto target_was : readonly_categories) {
    for (const auto source_was : readonly_categories) {
      CAPTURE(target_was, source_was);
      auto target = make_readonly<C>(target_was, TXT("xyz"));
      const auto source = make_readonly<C>(source_was, TXT("abc"));
      const auto* const source_data = source.data();
      const auto expected = expected_for_short(target_was, source_was);
      const auto allocated =
          static_cast<size_t>(expected == string_ownership::dynamic_buffer);
      const auto released =
          static_cast<size_t>(target_was == string_ownership::dynamic_buffer);

      const auto counts = counts_in([&] { target = source; });

      CHECK(counts == allocation_counts{allocated, released});
      CHECK(target.ownership() == expected);
      CHECK(target.same(source));
      CHECK(source.data() == source_data);
      CHECK(source.ownership() == source_was);
      if (expected == string_ownership::static_borrow)
        CHECK(target.data() == source_data);
      else if (expected != string_ownership::null_ptr)
        CHECK(target.data() != source_data);
      // A fresh buffer is the smallest the layout allows for the value.
      if (expected == string_ownership::dynamic_buffer)
        CHECK(target.capacity() == 3);
    }
  }
  // Every cell again, for a value that does not fit the inline buffer.
  for (const auto target_was : readonly_categories) {
    for (const auto source_was : readonly_categories) {
      if (source_was == string_ownership::inline_buffer) continue;
      CAPTURE(target_was, source_was);
      auto target = make_readonly<C>(target_was, TXT("xyz"));
      const auto source = make_readonly<C>(source_was, fox_text);
      const bool shares = (source_was == string_ownership::static_borrow);
      const bool is_null = (source_was == string_ownership::null_ptr);
      const auto allocated = static_cast<size_t>(!shares && !is_null);
      const auto released =
          static_cast<size_t>(target_was == string_ownership::dynamic_buffer);

      const auto counts = counts_in([&] { target = source; });

      CHECK(counts == allocation_counts{allocated, released});
      CHECK(target.same(source));
      if (is_null)
        CHECK(target.null());
      else if (shares)
        CHECK(target.data() == source.data());
      else
        CHECK(target.ownership() == string_ownership::dynamic_buffer);
    }
  }
  // `assign` given a string of the same type does what copy assignment does
  // in every cell, so it shares a Static source too.
  for (const auto target_was : readonly_categories) {
    for (const auto source_was : readonly_categories) {
      if (source_was == string_ownership::inline_buffer) continue;
      CAPTURE(target_was, source_was);
      auto target = make_readonly<C>(target_was, TXT("xyz"));
      auto assigned = make_readonly<C>(target_was, TXT("xyz"));
      const auto source = make_readonly<C>(source_was, fox_text);

      target = source;
      assigned.assign(source);

      CHECK(assigned.ownership() == target.ownership());
      CHECK(assigned.same(target));
      if (source_was == string_ownership::static_borrow)
        CHECK(assigned.data() == source.data());
    }
  }
  // An empty source that is not null gives the shared empty string in every
  // row, and so does `clear`.
  for (const auto target_was : readonly_categories) {
    CAPTURE(target_was);
    const auto released =
        static_cast<size_t>(target_was == string_ownership::dynamic_buffer);
    const RS empty{TXT("")};

    auto assigned = make_readonly<C>(target_was, TXT("xyz"));
    CHECK(counts_in([&] {
      assigned = empty;
    }) == allocation_counts{0, released});
    CHECK(assigned.ownership() == string_ownership::static_borrow);
    CHECK(assigned.data() == RS{}.c_str());
    CHECK(holds(assigned, TXT("")));

    auto cleared = make_readonly<C>(target_was, TXT("xyz"));
    CHECK(
        counts_in([&] { cleared.clear(); }) == allocation_counts{0, released});
    CHECK(cleared.ownership() == string_ownership::static_borrow);
    CHECK(cleared.data() == RS{}.c_str());

    auto by_assign = make_readonly<C>(target_was, TXT("xyz"));
    CHECK(counts_in([&] {
      by_assign.assign(view_t{TXT("")});
    }) == allocation_counts{0, released});
    CHECK(by_assign.data() == RS{}.c_str());
  }
  // Copy construction follows the first row of the table.
  for (const auto source_was : readonly_categories) {
    CAPTURE(source_was);
    const auto source = make_readonly<C>(source_was, TXT("abc"));
    const RS copy{source};
    CHECK(copy.ownership() ==
          expected_for_short(string_ownership::null_ptr, source_was));
    CHECK(copy.same(source));
  }
  // A string assigned to itself is untouched, and an Unchecked one is not
  // promoted.
  for (const auto where : readonly_categories) {
    CAPTURE(where);
    auto ro = make_readonly<C>(where, TXT("abc"));
    const auto& same_string = ro;
    const auto* const data = ro.data();
    CHECK(counts_in([&] { ro = same_string; }) == allocation_counts{0, 0});
    CHECK(ro.data() == data);
    CHECK(ro.ownership() == where);
  }
  // A short value lands in a dynamic buffer after `clear`, and in the
  // inline buffer after `reset`.
  if (true) {
    const RS source{TXT("abc")};
    RS cleared{TXT("xyz")};
    cleared.clear();
    cleared = source;
    CHECK(cleared.ownership() == string_ownership::dynamic_buffer);
    RS reset{fox};
    reset.reset();
    reset = source;
    CHECK(reset.ownership() == string_ownership::inline_buffer);
  }
  // The three ways to ask for the inline buffer back.
  if (true) {
    const RS source{TXT("abc")};
    RS by_reset{fox};
    by_reset.reset();
    by_reset = source;
    CHECK(by_reset.ownership() == string_ownership::inline_buffer);
    RS by_move{fox};
    by_move = RS{TXT("abc")};
    CHECK(by_move.ownership() == string_ownership::inline_buffer);
    RS by_temporary{fox};
    by_temporary = RS{source};
    CHECK(by_temporary.ownership() == string_ownership::inline_buffer);
  }
}

TEMPLATE_TEST_CASE("Copy assignment to a mutable string", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using view_t = view_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // Every cell of the table in section 6.
  for (const auto target_was : flexi_categories) {
    CAPTURE(target_was);
    const bool was_owned = (target_was == string_ownership::dynamic_buffer);
    const auto released = static_cast<size_t>(was_owned);

    // A null source.
    const FS null_source;
    auto target = make_flexi<C>(target_was, TXT("xyz"));
    CHECK(counts_in([&] {
      target = null_source;
    }) == allocation_counts{0, released});
    CHECK(target.null());

    // A value that fits the inline buffer. A dynamic buffer is kept.
    const FS small{TXT("abc")};
    target = make_flexi<C>(target_was, TXT("xyz"));
    const auto* const data = target.data();
    CHECK(counts_in([&] { target = small; }) == allocation_counts{0, 0});
    CHECK(target.ownership() ==
          (was_owned ? string_ownership::dynamic_buffer
                     : string_ownership::inline_buffer));
    if (was_owned) CHECK(target.data() == data);
    CHECK(holds(target, TXT("abc")));

    // A larger value, which the target's buffer cannot hold.
    const FS large{fox};
    target = make_flexi<C>(target_was, TXT("xyz"));
    CHECK(
        counts_in([&] { target = large; }) == allocation_counts{1, released});
    CHECK(target.ownership() == string_ownership::dynamic_buffer);
    CHECK(target.data() != large.data());
    CHECK(holds(target, fox));
    CHECK(holds(large, fox));
  }
  // A dynamic buffer is reused whenever the value fits it.
  if (true) {
    FS target{make_text<C>(100)};
    const auto* const data = target.data();
    const auto capacity = target.capacity();
    const FS large{fox};
    CHECK(counts_in([&] { target = large; }) == allocation_counts{0, 0});
    CHECK(target.data() == data);
    CHECK(target.capacity() == capacity);
    CHECK(holds(target, fox));
    CHECK(counts_in([&] {
      target = view_t{TXT("abc")};
    }) == allocation_counts{0, 0});
    CHECK(target.data() == data);
    CHECK(counts_in([&] {
      target.assign(TXT("xyz"));
    }) == allocation_counts{0, 0});
    CHECK(target.data() == data);
  }
  // Copying a short value out of a dynamic buffer goes inline.
  if (true) {
    const auto source =
        make_flexi<C>(string_ownership::dynamic_buffer, TXT("abc"));
    const FS copy{source};
    CHECK(copy.ownership() == string_ownership::inline_buffer);
    FS assigned;
    assigned = source;
    CHECK(assigned.ownership() == string_ownership::inline_buffer);
  }
  // Assignment from a `readonly_string` copies the characters, whatever its
  // category and whether or not it is an rvalue, and follows the same table.
  for (const auto source_was : readonly_categories) {
    CAPTURE(source_was);
    const auto* const text =
        (source_was == string_ownership::inline_buffer)
            ? TXT("abc")
            : TXT("the quick brown fox jumps");
    const bool is_null = (source_was == string_ownership::null_ptr);
    auto source = make_readonly<C>(source_was, text);
    const auto* const source_data = source.data();

    // Into a null string, which takes one buffer for a value that does not
    // fit inline.
    FS fresh;
    const auto fresh_allocations = allocations_in([&] { fresh = source; });
    CHECK(fresh.same(source));
    CHECK(source.data() == source_data);
    CHECK(source.ownership() == source_was);
    if (!is_null) {
      CHECK(fresh.data() != source_data);
      CHECK(fresh.is_inline_buffer() == (fresh.size() <= 3));
      CHECK(fresh_allocations == static_cast<size_t>(fresh.size() > 3));
    }

    // Into a dynamic buffer that the value fits, which is kept.
    FS roomy{make_text<C>(100)};
    const auto* const data = roomy.data();
    const auto released = static_cast<size_t>(is_null);
    CHECK(
        counts_in([&] { roomy = source; }) == allocation_counts{0, released});
    CHECK(roomy.same(source));
    if (!is_null) CHECK(roomy.data() == data);

    // From an rvalue, which gives up nothing but is left null, as by any move.
    FS from_rvalue{make_text<C>(100)};
    const auto source_released =
        static_cast<size_t>(source_was == string_ownership::dynamic_buffer);
    CHECK(counts_in([&] {
      from_rvalue = std::move(source);
    }) == allocation_counts{0, source_released + released});
    CHECK(from_rvalue == fresh);
    if (!is_null) CHECK(from_rvalue.data() != source_data);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(source.null());

    // `assign` does the same, leaving its source null too.
    auto assigned_source = make_readonly<C>(source_was, text);
    FS assigned{make_text<C>(100)};
    assigned.assign(std::move(assigned_source));
    CHECK(assigned == fresh);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(assigned_source.null());
  }
  // A string assigned to itself is untouched.
  if (true) {
    FS s{fox};
    const auto& same_string = s;
    const auto* const data = s.data();
    CHECK(counts_in([&] { s = same_string; }) == allocation_counts{0, 0});
    CHECK(s.data() == data);
    CHECK(holds(s, fox));
  }
}

#pragma endregion
#pragma region Dynamic buffer mode

TEMPLATE_TEST_CASE("Dynamic buffer mode", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;
  const allocation_counts none{0, 0};

  // A `flexi_string` in dynamic mode keeps its buffer through every edit
  // that fits it.
  if (true) {
    FS s{fox};
    const auto* const data = s.data();
    const auto capacity = s.capacity();
    const auto kept = [&] {
      return (s.data() == data) && (s.capacity() == capacity) &&
             s.is_dynamic_buffer();
    };
    CHECK(counts_in([&] { s.erase(3); }) == none);
    CHECK(kept());
    CHECK(holds(s, TXT("the")));
    CHECK(counts_in([&] { s.resize(1); }) == none);
    CHECK(kept());
    CHECK(counts_in([&] { s.clear(); }) == none);
    CHECK(kept());
    CHECK(holds(s, TXT("")));
    CHECK(counts_in([&] { s = TXT("abc"); }) == none);
    CHECK(kept());
    CHECK(counts_in([&] { s.pop_back(); }) == none);
    CHECK(kept());
    CHECK(holds(s, TXT("ab")));
  }
  // `shrink_to_fit` moves a short value to the inline buffer.
  if (true) {
    FS fs{fox};
    fs = TXT("abc");
    REQUIRE(fs.is_dynamic_buffer());
    CHECK(counts_in([&] { fs.shrink_to_fit(); }) == allocation_counts{0, 1});
    CHECK(fs.is_inline_buffer());
    CHECK(holds(fs, TXT("abc")));

    auto rs = make_readonly<C>(string_ownership::dynamic_buffer, TXT("abc"));
    CHECK(counts_in([&] { rs.shrink_to_fit(); }) == allocation_counts{0, 1});
    CHECK(rs.is_inline_buffer());
    CHECK(holds(rs, TXT("abc")));
  }
  // An empty value goes where a new string would keep it: the inline buffer
  // of a `flexi_string`, and the shared empty string for a `readonly_string`.
  if (true) {
    FS fs{reserve_capacity(100)};
    REQUIRE(fs.is_dynamic_buffer());
    CHECK(counts_in([&] { fs.shrink_to_fit(); }) == allocation_counts{0, 1});
    CHECK(fs.ownership() == string_ownership::inline_buffer);
    CHECK(holds(fs, TXT("")));

    RS rs{FS{reserve_capacity(100)}};
    REQUIRE(rs.is_dynamic_buffer());
    CHECK(counts_in([&] { rs.shrink_to_fit(); }) == allocation_counts{0, 1});
    CHECK(rs.ownership() == string_ownership::static_borrow);
    CHECK(holds(rs, TXT("")));
  }
  // It replaces a badly oversized dynamic buffer with a smaller one.
  if (true) {
    FS fs{reserve_capacity(10'000)};
    fs = fox;
    CHECK(counts_in([&] { fs.shrink_to_fit(); }) == allocation_counts{1, 1});
    CHECK(fs.is_dynamic_buffer());
    CHECK(fs.capacity() < 10'000);
    CHECK(holds(fs, fox));

    FS donor{reserve_capacity(10'000)};
    donor = fox;
    RS rs{std::move(donor)};
    REQUIRE(rs.capacity() >= 10'000);
    CHECK(counts_in([&] { rs.shrink_to_fit(); }) == allocation_counts{1, 1});
    CHECK(rs.is_dynamic_buffer());
    CHECK(rs.capacity() < 10'000);
    CHECK(holds(rs, fox));
  }
  // It does nothing to a string that is inline, borrowing or null, or whose
  // buffer already fits.
  if (true) {
    for (const auto where : readonly_categories) {
      if (where == string_ownership::dynamic_buffer) continue;
      CAPTURE(where);
      auto rs = make_readonly<C>(where, TXT("abc"));
      const auto* const data = rs.data();
      CHECK(counts_in([&] { rs.shrink_to_fit(); }) == none);
      CHECK(rs.data() == data);
      CHECK(rs.ownership() == where);
    }
    FS snug{fox};
    const auto* const data = snug.data();
    CHECK(counts_in([&] { snug.shrink_to_fit(); }) == none);
    CHECK(snug.data() == data);
  }
  // Becoming null releases the buffer.
  if (true) {
    FS fs{fox};
    CHECK(counts_in([&] { fs.reset(); }) == allocation_counts{0, 1});
    CHECK(fs.null());
    fs = fox;
    CHECK(counts_in([&] { fs = nullptr; }) == allocation_counts{0, 1});
    CHECK(fs.null());
    RS rs{fox};
    CHECK(counts_in([&] { rs.reset(); }) == allocation_counts{0, 1});
    CHECK(rs.null());
    RS borrowed{borrow_static(fox_text)};
    CHECK(counts_in([&] { borrowed.reset(); }) == none);
    CHECK(borrowed.null());
  }
  // Destruction releases an owned buffer and nothing else.
  if (true) {
    for (const auto where : readonly_categories) {
      CAPTURE(where);
      const auto released =
          static_cast<size_t>(where == string_ownership::dynamic_buffer);
      std::optional<RS> rs{make_readonly<C>(where, TXT("abc"))};
      CHECK(counts_in([&] { rs.reset(); }) == allocation_counts{0, released});
    }
  }
}

// The stream functions read into the buffer that a string already has.
TEST_CASE("Stream extraction into a buffer", "[FlexiStringTest]") {
  const allocation_counts none{0, 0};

  // A string in dynamic mode keeps its buffer, and a line that fits it costs
  // no allocation.
  if (true) {
    flexi_string s{reserve_capacity(100)};
    const auto* const data = s.data();
    std::istringstream in{"the quick brown fox\njumps over\nthe lazy dog"};
    CHECK(counts_in([&] { getline(in, s); }) == none);
    CHECK(holds(s, "the quick brown fox"));
    CHECK(s.data() == data);
    CHECK(counts_in([&] { in >> s; }) == none);
    CHECK(holds(s, "jumps"));
    CHECK(s.data() == data);
    CHECK(s.capacity() == 100);
  }
  // A null string becomes empty even when the line is empty, and a short
  // line lands in the inline buffer.
  if (true) {
    flexi_string s;
    std::istringstream in{"\nabc\n"};
    getline(in, s);
    CHECK_FALSE(s.null());
    CHECK(s.empty());
    CHECK(counts_in([&] { getline(in, s); }) == none);
    CHECK(holds(s, "abc"));
    CHECK(s.is_inline_buffer());
  }
  // A line longer than the buffer grows it, and every character arrives.
  if (true) {
    const std::string line(1000, 'x');
    flexi_string s;
    std::istringstream in{line + "\nrest"};
    getline(in, s);
    CHECK(holds(s, line));
    CHECK(s.is_dynamic_buffer());
    getline(in, s);
    CHECK(holds(s, "rest"));
  }
  // A stream that has already reported its end leaves the string alone.
  if (true) {
    flexi_string s;
    std::istringstream in{"only"};
    getline(in, s);
    CHECK(in.eof());
    s = "before";
    getline(in, s);
    CHECK(in.fail());
    CHECK(holds(s, "before"));
  }
}

#pragma endregion
#pragma region Capacity

TEMPLATE_TEST_CASE("Capacity", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;

  // Growth by appending enlarges the capacity every time, and reaches a
  // large size in few steps.
  if (true) {
    FS s;
    size_t growths{};
    const allocation_counter counter;
    for (const auto ndx : iota(10'000)) {
      const auto before = s.capacity();
      s.push_back(CHR('a' + (ndx % 26)));
      const auto after = s.capacity();
      if (after == before) continue;
      ++growths;
      CHECK(after > before);
    }
    const auto allocations = counter.allocations();
    CHECK(allocations == growths - 1);
    CHECK(growths <= 40);
    CHECK(holds(s, make_text<C>(10'000)));
  }
  // An append within capacity allocates nothing and keeps the address.
  if (true) {
    FS s{reserve_capacity(100)};
    const auto* const data = s.data();
    CHECK(allocations_in([&] {
      for (const auto ch : fox) s.push_back(ch);
      s.append(fox);
      s.insert(0, TXT("abc"));
      s.replace(0, 3, TXT("xy"));
      s.resize(100, CHR('z'));
    }) == 0);
    CHECK(s.data() == data);
    CHECK(s.size() == 100);
  }
  // `reserve` is eager, and never shrinks.
  if (true) {
    FS s{TXT("abc")};
    CHECK(allocations_in([&] { s.reserve(1000); }) == 1);
    CHECK(s.capacity() >= 1000);
    const auto capacity = s.capacity();
    CHECK(counts_in([&] { s.reserve(10); }) == allocation_counts{0, 0});
    CHECK(s.capacity() == capacity);
    CHECK(holds(s, TXT("abc")));
    FS small{TXT("abc")};
    CHECK(allocations_in([&] {
      small.reserve(FS::inline_buffer_capacity);
    }) == 0);
    CHECK(small.is_inline_buffer());
  }
  // A borrow has no spare capacity, and a null string has none at all.
  if (true) {
    CHECK(RS{borrow_static(fox_text)}.capacity() == fox.size());
    CHECK(RS{borrow_unchecked(fox_text)}.capacity() == fox.size());
    CHECK(RS{}.capacity() == 0);
    CHECK(RS{TXT("")}.capacity() == 0);
    CHECK(FS{TXT("")}.capacity() == FS::inline_buffer_capacity);
  }
}

#pragma endregion
#pragma region Promotion

TEMPLATE_TEST_CASE("Promotion", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;
  const allocation_counts none{0, 0};

  // Each call returns the string, as an lvalue or an rvalue to match.
  static_assert(
      std::same_as<decltype(std::declval<RS&>().promote_unchecked()), RS&>);
  static_assert(
      std::same_as<decltype(std::declval<RS&>().stabilize_address()), RS&>);
  static_assert(
      std::same_as<decltype(std::declval<RS&>().make_dynamic()), RS&>);
  static_assert(
      std::same_as<decltype(std::declval<RS>().promote_unchecked()), RS&&>);
  static_assert(
      std::same_as<decltype(std::declval<RS>().stabilize_address()), RS&&>);
  static_assert(
      std::same_as<decltype(std::declval<RS>().make_dynamic()), RS&&>);
  static_assert(
      std::same_as<decltype(std::declval<FS&>().stabilize_address()), FS&>);
  static_assert(
      std::same_as<decltype(std::declval<FS&>().make_dynamic()), FS&>);
  static_assert(
      std::same_as<decltype(std::declval<FS>().stabilize_address()), FS&&>);
  static_assert(
      std::same_as<decltype(std::declval<FS>().make_dynamic()), FS&&>);

  // Run `promote` on a string of each category, and report what it became
  // and whether it kept its value. A call that changes nothing must not
  // allocate or move the value.
  const auto after =
      [&](string_ownership where, const C* text, auto&& promote) {
        auto ro = make_readonly<C>(where, text);
        const auto expected = ro;
        const auto* const data = ro.data();
        const auto counts = counts_in([&] { promote(ro); });
        const auto result = ro.ownership();
        if (result == where) {
          CHECK(counts == none);
          CHECK(ro.data() == data);
        } else {
          CHECK(counts.allocations <= 1);
          CHECK(ro.data() != data);
        }
        CHECK(ro.same(expected));
        return result;
      };
  const auto promote_unchecked = [](RS& ro) { ro.promote_unchecked(); };
  const auto stabilize_address = [](RS& ro) { ro.stabilize_address(); };
  const auto make_dynamic = [](RS& ro) { ro.make_dynamic(); };

  // `promote_unchecked` turns an Unchecked borrow into an owned value and
  // leaves everything else alone.
  if (true) {
    CHECK(after(string_ownership::unchecked_borrow, fox_text,
              promote_unchecked) == string_ownership::dynamic_buffer);
    const auto short_result = after(string_ownership::unchecked_borrow,
        TXT("abc"), promote_unchecked);
    CHECK(((short_result == string_ownership::dynamic_buffer) ||
           (short_result == string_ownership::inline_buffer)));
    CHECK(after(string_ownership::static_borrow, TXT("abc"),
              promote_unchecked) == string_ownership::static_borrow);
    CHECK(after(string_ownership::dynamic_buffer, TXT("abc"),
              promote_unchecked) == string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::inline_buffer, TXT("abc"),
              promote_unchecked) == string_ownership::inline_buffer);
    CHECK(after(string_ownership::null_ptr, TXT("abc"), promote_unchecked) ==
          string_ownership::null_ptr);
  }
  // `stabilize_address` moves an inline value to a dynamic buffer and leaves
  // everything else alone.
  if (true) {
    CHECK(after(string_ownership::inline_buffer, TXT("abc"),
              stabilize_address) == string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::unchecked_borrow, TXT("abc"),
              stabilize_address) == string_ownership::unchecked_borrow);
    CHECK(after(string_ownership::static_borrow, TXT("abc"),
              stabilize_address) == string_ownership::static_borrow);
    CHECK(after(string_ownership::dynamic_buffer, TXT("abc"),
              stabilize_address) == string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::null_ptr, TXT("abc"), stabilize_address) ==
          string_ownership::null_ptr);
  }
  // `make_dynamic` leaves everything but null in a buffer the string owns.
  if (true) {
    CHECK(after(string_ownership::inline_buffer, TXT("abc"), make_dynamic) ==
          string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::unchecked_borrow, TXT("abc"),
              make_dynamic) == string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::static_borrow, TXT("abc"), make_dynamic) ==
          string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::static_borrow, fox_text, make_dynamic) ==
          string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::dynamic_buffer, TXT("abc"), make_dynamic) ==
          string_ownership::dynamic_buffer);
    CHECK(after(string_ownership::null_ptr, TXT("abc"), make_dynamic) ==
          string_ownership::null_ptr);
  }
  // On a `flexi_string`, the two calls it has are the same call.
  if (true) {
    FS stabilized{TXT("abc")};
    CHECK(allocations_in([&] { stabilized.stabilize_address(); }) == 1);
    CHECK(stabilized.is_dynamic_buffer());
    CHECK(counts_in([&] { stabilized.stabilize_address(); }) == none);
    FS dynamic{TXT("abc")};
    CHECK(allocations_in([&] { dynamic.make_dynamic(); }) == 1);
    CHECK(dynamic.is_dynamic_buffer());
    CHECK(holds(dynamic, TXT("abc")));
    FS null_string;
    CHECK(counts_in([&] { null_string.make_dynamic(); }) == none);
    CHECK(null_string.null());
  }
  // The calls chain, and the address they leave survives a move.
  if (true) {
    const oracle_of<C> source{TXT("abc")};
    RS key{borrow_unchecked(source)};
    key.promote_unchecked().stabilize_address();
    CHECK(key.ownership() == string_ownership::dynamic_buffer);
    CHECK(key.data() != source.data());
    const auto* const data = key.data();
    const RS moved{std::move(key)};
    CHECK(moved.data() == data);
  }
  // A promoted rvalue goes straight to whatever stores it.
  if (true) {
    std::map<RS, int, basic_transparent_less<C>> numbers;
    const oracle_of<C> source{fox};
    RS key{borrow_unchecked(source)};
    numbers.emplace(std::move(key).promote_unchecked(), 1);
    const auto& stored = numbers.begin()->first;
    CHECK(stored.data() != source.data());
    CHECK(stored.ownership() == string_ownership::dynamic_buffer);
    CHECK(find_opt(numbers, fox).value_or(-1) == 1);
  }
}

#pragma endregion
#pragma region Borrowing

TEMPLATE_TEST_CASE("Borrowing", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;

  // A copy of an Unchecked borrow owns the characters as they were when it
  // was taken.
  if (true) {
    oracle_of<C> source{fox};
    const RS borrower{borrow_unchecked(source)};
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const RS before{borrower};
    source[0] = CHR('T');
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const RS after{borrower};
    CHECK(before == fox);
    CHECK(after == source);
    CHECK(after != fox);
    CHECK(borrower.data() == source.data());
    CHECK(before.data() != source.data());
    CHECK(after.data() != source.data());
    CHECK(before.ownership() == string_ownership::dynamic_buffer);
    RS assigned;
    assigned = borrower;
    CHECK(assigned.data() != source.data());
    CHECK(assigned == source);
  }
  // A move keeps an Unchecked borrow as it is.
  if (true) {
    const oracle_of<C> source{fox};
    RS borrower{borrow_unchecked(source)};
    RS moved{std::move(borrower)};
    CHECK(moved.data() == source.data());
    CHECK(moved.ownership() == string_ownership::unchecked_borrow);
    RS assigned;
    assigned = std::move(moved);
    CHECK(assigned.data() == source.data());
    CHECK(assigned.ownership() == string_ownership::unchecked_borrow);
  }
  // A copy of a Static borrow shares the buffer.
  if (true) {
    const RS original{borrow_static(fox_text)};
    std::optional<RS> copy;
    CHECK(
        counts_in([&] { copy.emplace(original); }) == allocation_counts{0, 0});
    CHECK(copy->data() == fox_text);
    RS assigned{TXT("xyz")};
    CHECK(counts_in([&] { assigned = original; }) == allocation_counts{0, 0});
    CHECK(assigned.data() == fox_text);
  }
  // A string can be assigned from one that borrows its own buffer.
  if (true) {
    RS owner{fox};
    const RS borrower{borrow_unchecked(owner.data() + 4)};
    owner = borrower;
    CHECK(holds(owner, fox.substr(4)));

    RS inline_owner{TXT("abc")};
    const RS inline_borrower{borrow_unchecked(inline_owner.data() + 1)};
    inline_owner = inline_borrower;
    CHECK(holds(inline_owner, TXT("bc")));
  }
  // A `flexi_string` never borrows, whatever it is built from.
  if (true) {
    const RS borrowed{borrow_static(fox_text)};
    const FS built{borrowed};
    CHECK(built.is_dynamic_buffer());
    CHECK(built.data() != fox_text);
    const FS from_unchecked{RS{borrow_unchecked(fox_text)}};
    CHECK(from_unchecked.is_dynamic_buffer());
    CHECK(from_unchecked.data() != fox_text);
    FS assigned;
    assigned = borrowed;
    CHECK(assigned.is_dynamic_buffer());
    CHECK(assigned.data() != fox_text);
    assigned = RS{borrow_unchecked(fox_text)};
    CHECK(assigned.is_dynamic_buffer());
    CHECK(assigned.data() != fox_text);
    const FS from_short{RS{borrow_static(TXT("abc"))}};
    CHECK(from_short.is_inline_buffer());
  }
  // A map keyed by `readonly_string` pays no buffer for a literal key.
  if (true) {
    std::map<RS, int, basic_transparent_less<C>> numbers;
    CHECK(allocations_in([&] {
      numbers.emplace(borrow_static(TXT("the first key in the map")), 1);
      numbers.emplace(borrow_static(TXT("the second key in the map")), 2);
    }) == 0);
    const oracle_of<C> runtime_key{TXT("a key that was built at runtime")};
    CHECK(allocations_in([&] { numbers.emplace(runtime_key, 3); }) == 1);
    CHECK(numbers.size() == 3);
    CHECK(find_opt(numbers, view_t{TXT("the second key in the map")})
              .value_or(-1) == 2);
    CHECK(find_opt(numbers, view_t{runtime_key}).value_or(-1) == 3);
  }
}

#pragma endregion
#pragma region Aliasing

TEMPLATE_TEST_CASE("Aliasing", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using view_t = view_of<C>;
  using oracle_t = oracle_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // Apply `edit` to a string and to a `std::basic_string` that is handed a
  // separate copy of the same part, and compare. The part is a view of the
  // string's own characters, taken at `pos` for `count`.
  const auto matches_oracle =
      [&](view_t start, size_t pos, size_t count, auto&& edit) {
        FS s{start};
        oracle_t oracle{start};
        const oracle_t part{start.substr(pos, count)};
        edit(s, view_t{s}.substr(pos, count));
        edit(oracle, view_t{part});
        return holds(s, oracle);
      };

  // Every edit runs on an inline value, on a dynamic one, and on one that
  // must grow.
  for (const view_t start : {view_t{TXT("abc")}, fox}) {
    const auto last = start.size() - 1;
    CHECK(matches_oracle(start, 0, start.size(), [](auto& s, view_t part) {
      s.append(part);
    }));
    CHECK(matches_oracle(start, 0, start.size(), [](auto& s, view_t part) {
      s += part;
    }));
    CHECK(matches_oracle(start, 1, 2, [](auto& s, view_t part) {
      s.assign(part);
    }));
    CHECK(matches_oracle(start, 1, 2, [](auto& s, view_t part) { s = part; }));
    CHECK(matches_oracle(start, 1, 2, [](auto& s, view_t part) {
      s.insert(0, part);
    }));
    CHECK(matches_oracle(start, 0, 2, [](auto& s, view_t part) {
      s.insert(1, part);
    }));
    CHECK(matches_oracle(start, 0, start.size(), [](auto& s, view_t part) {
      s.insert(1, part);
    }));
    CHECK(matches_oracle(start, 1, 2, [](auto& s, view_t part) {
      s.replace(0, 1, part);
    }));
    CHECK(matches_oracle(start, 0, 2, [&](auto& s, view_t part) {
      s.replace(last, 1, part);
    }));
    CHECK(matches_oracle(start, 0, start.size(), [](auto& s, view_t part) {
      s.replace(1, 1, part);
    }));
  }
  // The same, from the string itself and from a pointer into it.
  if (true) {
    FS s{fox};
    s.append(s);
    CHECK(s.size() == 2 * fox.size());
    CHECK(s.starts_with(fox));
    CHECK(s.ends_with(fox));
    s = fox;
    s += s;
    CHECK(s.size() == 2 * fox.size());
    s = fox;
    s.assign(s.data() + 4);
    CHECK(holds(s, fox.substr(4)));
    s = fox;
    s.insert(0, s.data() + 40);
    CHECK(s.starts_with(TXT("dogthe quick")));
    s = fox;
    s.insert(0, s);
    CHECK(s.size() == 2 * fox.size());
    s = fox;
    s.push_back(s.front());
    CHECK(s.back() == CHR('t'));
  }
}

#pragma endregion
#pragma region Uninitialized resizing

// Use a string as a buffer by claiming its capacity, filling part of it and
// trimming to what was filled.
template<typename FS>
[[nodiscard]] constexpr bool
fills_as_buffer(std::basic_string_view<typename FS::value_type> text) {
  FS s;
  s.reserve(text.size() * 2);
  s.resize_uninitialized(s.capacity());
  if (s.size() != s.capacity()) return false;
  for (const auto ndx : iota(text.size())) s[ndx] = text[ndx];
  s.resize_uninitialized(text.size());
  return holds(s, text);
}

TEMPLATE_TEST_CASE("Uninitialized resizing", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;

  // Shrinking keeps the prefix and writes the terminator.
  if (true) {
    FS s{fox};
    const auto* const data = s.data();
    s.resize_uninitialized(9);
    CHECK(holds(s, TXT("the quick")));
    CHECK(s.data() == data);
    s.resize_uninitialized(0);
    CHECK(holds(s, TXT("")));
    CHECK_FALSE(s.null());
  }
  // Growing keeps the prefix too, and terminates at the new size.
  if (true) {
    FS s{TXT("abc")};
    s.resize_uninitialized(1000);
    CHECK(s.size() == 1000);
    CHECK(s.capacity() >= 1000);
    CHECK(view_t{s}.substr(0, 3) == TXT("abc"));
    CHECK(s.data()[1000] == C{});
    CHECK(s.is_dynamic_buffer());
  }
  // Within capacity it allocates nothing and keeps the address.
  if (true) {
    FS s{reserve_capacity(100)};
    const auto* const data = s.data();
    CHECK(allocations_in([&] {
      s.resize_uninitialized(s.capacity());
      s.resize_uninitialized(10);
      s.resize_uninitialized(100);
    }) == 0);
    CHECK(s.data() == data);
    CHECK(s.size() == 100);
  }
  // Claiming the capacity, filling part of it and trimming gives what was
  // filled, at compile time as at runtime.
  if (true) {
    static_assert(fills_as_buffer<FS>(TXT("abc")));
    static_assert(
        fills_as_buffer<FS>(TXT("the quick brown fox jumps over the dog")));
    CHECK(fills_as_buffer<FS>(TXT("abc")));
    CHECK(fills_as_buffer<FS>(fox));
  }
  // `resize_and_overwrite` keeps what its callback wrote.
  if (true) {
    FS s{TXT("abc")};
    s.resize_and_overwrite(100, [&](C* data, size_t count) {
      CHECK(count == 100);
      CHECK(view_t(data, 3) == TXT("abc"));
      std::copy_n(fox_text, fox.size(), data);
      return fox.size();
    });
    CHECK(holds(s, fox));
    s.resize_and_overwrite(3, [](C*, size_t count) { return count; });
    CHECK(holds(s, TXT("the")));
  }
}

#pragma endregion
#pragma region Concatenation

TEMPLATE_TEST_CASE("Concatenation", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  const FS fs{TXT("mutable")};
  const RS rs{TXT("readonly")};

  // The result is a `flexi_string` for every mix of the two families.
  static_assert(std::same_as<decltype(fs + fs), FS>);
  static_assert(std::same_as<decltype(fs + rs), FS>);
  static_assert(std::same_as<decltype(rs + fs), FS>);
  static_assert(std::same_as<decltype(rs + rs), FS>);
  static_assert(std::same_as<decltype(RS{} + RS{}), FS>);
  static_assert(std::same_as<decltype(FS{} + RS{}), FS>);
  static_assert(std::same_as<decltype(RS{} + FS{}), FS>);

  // An operand from outside the family does not change that.
  static_assert(std::same_as<decltype(rs + TXT("abc")), FS>);
  static_assert(std::same_as<decltype(TXT("abc") + rs), FS>);
  static_assert(std::same_as<decltype(rs + CHR('x')), FS>);
  static_assert(std::same_as<decltype(CHR('x') + rs), FS>);
  static_assert(std::same_as<decltype(rs + view_t{}), FS>);
  static_assert(std::same_as<decltype(view_t{} + rs), FS>);
  static_assert(std::same_as<decltype(fs + view_t{}), FS>);
  static_assert(std::same_as<decltype(TXT("abc") + fs), FS>);

  // Values, in both orders.
  if (true) {
    CHECK(holds(fs + rs, TXT("mutablereadonly")));
    CHECK(holds(rs + fs, TXT("readonlymutable")));
    CHECK(holds(rs + rs, TXT("readonlyreadonly")));
    CHECK(holds(rs + TXT("!"), TXT("readonly!")));
    CHECK(holds(TXT("!") + rs, TXT("!readonly")));
    CHECK(holds(rs + CHR('!'), TXT("readonly!")));
    CHECK(holds(CHR('!') + rs, TXT("!readonly")));
    CHECK(holds(rs + view_t{TXT("!")}, TXT("readonly!")));
    CHECK(holds(view_t{TXT("!")} + rs, TXT("!readonly")));
    CHECK(holds(RS{borrow_static(TXT("static"))} + rs, TXT("staticreadonly")));
    CHECK(holds(rs + TXT("a") + fs + CHR('b'), TXT("readonlyamutableb")));
  }
  // An rvalue `flexi_string` donates its buffer.
  if (true) {
    FS donor{reserve_capacity(200)};
    donor = fox;
    const auto* const data = donor.data();
    std::optional<FS> sum;
    const auto donated = allocations_in([&] {
      sum.emplace(std::move(donor) + rs);
    });
    CHECK(donated == 0);
    CHECK(sum->data() == data);
    CHECK(sum->starts_with(fox));
    CHECK(sum->ends_with(TXT("readonly")));

    FS right_donor{reserve_capacity(200)};
    right_donor = fox;
    const auto* const right_data = right_donor.data();
    const auto right_sum = rs + std::move(right_donor);
    CHECK(right_sum.data() == right_data);
    CHECK(right_sum.starts_with(TXT("readonly")));
    CHECK(right_sum.ends_with(fox));
  }
  // An rvalue `readonly_string` never does.
  if (true) {
    FS reserved{reserve_capacity(200)};
    reserved = fox;
    RS source{std::move(reserved)};
    const auto* const data = source.data();
    const auto sum = std::move(source) + TXT("!");
    CHECK(sum.data() != data);
    CHECK(sum.starts_with(fox));
  }
  // The result is null only when both operands are.
  if (true) {
    CHECK((FS{} + FS{}).null());
    CHECK((RS{} + RS{}).null());
    CHECK((FS{} + RS{}).null());
    CHECK((RS{} + FS{}).null());
    CHECK_FALSE((RS{} + RS{TXT("")}).null());
    CHECK_FALSE((FS{TXT("")} + RS{}).null());
    CHECK_FALSE((RS{} + TXT("")).null());
    CHECK(holds(RS{} + RS{TXT("")}, TXT("")));
    CHECK(holds(RS{} + rs, TXT("readonly")));
  }
}

#pragma endregion
#pragma region Buffer exchange

TEMPLATE_TEST_CASE("Buffer exchange", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");
  const allocation_counts none{0, 0};

  // `attach` adopts a buffer in place: same address, dynamic mode, and a
  // terminator written at the size.
  if (true) {
    auto buffer = make_buffer<C>(TXT("abc"), 64);
    const auto* const data = buffer.data.get();
    FS s{fox};
    bool in_place{};
    CHECK(counts_in([&] {
      in_place = s.attach(std::move(buffer));
    }) == allocation_counts{0, 1});
    CHECK(in_place);
    CHECK(s.data() == data);
    CHECK(s.is_dynamic_buffer());
    CHECK(s.capacity() == 63);
    CHECK(holds(s, TXT("abc")));
    CHECK_FALSE(buffer.data);
  }
  // `detach` hands an owned buffer back without allocating, and leaves the
  // string null.
  if (true) {
    FS s{fox};
    const auto* const data = s.data();
    const auto capacity = s.capacity();
    string_buffer<C> buffer;
    CHECK(counts_in([&] { buffer = s.detach(); }) == none);
    CHECK(s.null());
    CHECK(buffer.data.get() == data);
    CHECK(buffer.string_size == fox.size());
    CHECK(buffer.buffer_size == capacity + 1);
    CHECK(buffer.data[buffer.string_size] == C{});
    CHECK(view_t(buffer.data.get(), buffer.string_size) == fox);
  }
  // `make` allocates room for a capacity and a terminator, and can copy a
  // text in.
  if (true) {
    string_buffer<C> made;
    CHECK(counts_in([&] {
      made = string_buffer<C>::make(10);
    }) == allocation_counts{1, 0});
    CHECK(made.data);
    CHECK(made.string_size == 0);
    CHECK(made.buffer_size == 11);

    auto copied = string_buffer<C>::make(fox.size(), fox);
    const auto* const data = copied.data.get();
    CHECK(copied.string_size == fox.size());
    CHECK(copied.buffer_size == fox.size() + 1);
    CHECK(view_t(data, fox.size()) == fox);
    CHECK(data[fox.size()] == C{});

    const RS s{std::move(copied)};
    CHECK(s.data() == data);
    CHECK(holds(s, fox));
  }
  // `release` gives up the allocation. The buffer is left null, and what it
  // returns describes the allocation without freeing it. `adopt` is the way
  // back, and what it returns frees the allocation.
  if (true) {
    auto buffer = make_buffer<C>(fox, 64);
    auto* const data = buffer.data.get();
    string_buffer_unowned<C> unowned;
    CHECK(counts_in([&] {
      const string_buffer_unowned<C> dropped{.data{data}};
      unowned = buffer.release();
    }) == none);
    CHECK_FALSE(buffer.data);
    CHECK(unowned.data.get() == data);
    CHECK(unowned.string_size == fox.size());
    CHECK(unowned.buffer_size == 64);
    CHECK(counts_in([&] {
      const auto owner = string_buffer<C>::adopt(std::move(unowned));
      buffer.string_size = owner.string_size;
    }) == allocation_counts{0, 1});
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK_FALSE(unowned.data);
    CHECK(buffer.string_size == fox.size());
  }
  // `overwrite` writes the text and its terminator, from a view or through a
  // callable that is handed all the room and returns how much of it was used.
  if (true) {
    auto buffer = make_buffer<C>(TXT("abc"), 8);
    buffer.overwrite(fox.substr(0, 3));
    CHECK(buffer.string_size == 3);
    CHECK(buffer.buffer_size == 8);
    CHECK(view_t(buffer.data.get(), 3) == TXT("the"));
    CHECK(buffer.data[3] == C{});

    size_t offered{};
    buffer.overwrite([&](std::span<C> room) {
      offered = room.size();
      std::ranges::fill(room, CHR('x'));
      return room.size();
    });
    CHECK(offered == 7);
    CHECK(buffer.string_size == 7);
    CHECK(view_t(buffer.data.get(), 7) == TXT("xxxxxxx"));
    CHECK(buffer.data[7] == C{});

    buffer.overwrite([&](std::span<C> room) {
      room[0] = CHR('y');
      return 1UZ;
    });
    CHECK(buffer.string_size == 1);
    CHECK(buffer.data[0] == CHR('y'));
    CHECK(buffer.data[1] == C{});

    buffer.overwrite(view_t{});
    CHECK(buffer.string_size == 0);
    CHECK(buffer.data[0] == C{});
  }
  // A buffer goes around: out of one string, into another, and into the
  // other family.
  if (true) {
    FS first{fox};
    const auto* const data = first.data();
    FS second;
    CHECK(second.attach(first.detach()));
    CHECK(second.data() == data);
    RS third;
    CHECK(counts_in([&] { (void)third.attach(second.detach()); }) == none);
    CHECK(third.data() == data);
    CHECK(third.ownership() == string_ownership::dynamic_buffer);
    CHECK(holds(third, fox));
    string_buffer<const C> last = third.detach();
    CHECK(last.data.get() == data);
    CHECK(third.null());
    RS fourth{std::move(last)};
    CHECK(fourth.data() == data);
    CHECK(holds(fourth, fox));
  }
  // The explicit constructor is `attach`.
  if (true) {
    auto buffer = make_buffer<C>(fox, 100);
    const auto* const data = buffer.data.get();
    const FS s{std::move(buffer)};
    CHECK(s.data() == data);
    CHECK(s.capacity() == 99);
    CHECK(holds(s, fox));
  }
  // Detaching a string that owns no buffer allocates one that can be
  // attached in place.
  if (true) {
    for (const auto where : readonly_categories) {
      if (where == string_ownership::null_ptr) continue;
      CAPTURE(where);
      auto source = make_readonly<C>(where, TXT("a"));
      const bool owned = (where == string_ownership::dynamic_buffer);
      string_buffer<const C> buffer;
      CHECK(allocations_in([&] {
        buffer = source.detach();
      }) == static_cast<size_t>(!owned));
      CHECK(source.null());
      REQUIRE(buffer.data);
      CHECK(buffer.string_size == 1);
      CHECK(buffer.buffer_size >= 3);
      CHECK(buffer.data[0] == CHR('a'));
      CHECK(buffer.data[1] == C{});
      const auto* const data = buffer.data.get();
      RS target;
      const auto is_in_place = target.attach(std::move(buffer));
      CHECK(is_in_place);
      CHECK(target.data() == data);
    }
    FS small{TXT("abc")};
    auto buffer = small.detach();
    CHECK(small.null());
    CHECK(buffer.buffer_size >= 4);
    CHECK(view_t(buffer.data.get(), buffer.string_size) == TXT("abc"));
  }
  // A buffer converts to a view of its text, and one that is kept is a
  // source to copy from, not to adopt.
  if (true) {
    auto buffer = make_buffer<C>(fox, 64);
    const auto* const data = buffer.data.get();
    CHECK_FALSE(buffer.null());
    const view_t text = buffer;
    CHECK(text.data() == data);
    CHECK(text == fox);

    const FS copied{buffer};
    CHECK(copied.data() != data);
    CHECK(holds(copied, fox));
    CHECK(buffer.data.get() == data);

    const string_buffer<const C> frozen = std::move(buffer);
    const RS copied_frozen{frozen};
    CHECK(copied_frozen.data() != data);
    CHECK(holds(copied_frozen, fox));
    CHECK(copied == frozen);
  }
  // A null buffer is a null source, whatever its sizes say.
  if (true) {
    const string_buffer<C> null_buffer{nullptr, 5, 3};
    CHECK(null_buffer.null());
    const view_t text = null_buffer;
    CHECK_FALSE(text.data());
    CHECK(text.empty());
    CHECK(is_null_string(null_buffer));
    const FS s{null_buffer};
    CHECK(s.null());
    CHECK(null_buffer.c_view().null());
  }
  // `c_view` promises a terminator, so it gives a null view when there is
  // none.
  if (true) {
    auto buffer = make_buffer<C>(TXT("abc"), 8);
    static_assert(noexcept(buffer.c_view()));
    CHECK(buffer.c_view().null());
    buffer.overwrite(view_t{TXT("abc")});
    const auto terminated = buffer.c_view();
    CHECK(terminated.c_str() == buffer.data.get());
    CHECK(terminated.size() == 3);
  }
  // A null string detaches as a null buffer, and a null buffer attaches as
  // a null string, a moved-from one included.
  if (true) {
    FS null_string;
    const auto null_buffer = null_string.detach();
    CHECK_FALSE(null_buffer.data);

    FS s{fox};
    CHECK(s.attach(string_buffer<C>{}));
    CHECK(s.null());

    auto buffer = make_buffer<C>(fox, 100);
    const FS taker{std::move(buffer)};
    s = fox;
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(s.attach(std::move(buffer)));
    CHECK(s.null());

    string_buffer<C> sized_null{nullptr, 5, 3};
    s = fox;
    const auto is_in_place = s.attach(std::move(sized_null));
    CHECK(is_in_place);
    CHECK(s.null());
  }
  // A buffer too small to own is copied, and `attach` says so.
  if (true) {
    FS s{fox};
    bool in_place = true;
    CHECK(counts_in([&] {
      in_place = s.attach(make_buffer<C>(TXT("a"), 2));
    }) == allocation_counts{1, 2});
    CHECK_FALSE(in_place);
    CHECK(s.is_inline_buffer());
    CHECK(holds(s, TXT("a")));

    CHECK_FALSE(s.attach(make_buffer<C>(TXT(""), 1)));
    CHECK(holds(s, TXT("")));
    CHECK_FALSE(s.null());

    RS rs;
    CHECK_FALSE(rs.attach(make_buffer<C>(TXT("a"), 2)));
    CHECK(holds(rs, TXT("a")));
    CHECK(rs.attach(make_buffer<C>(TXT("a"), 3)));
    CHECK(rs.is_dynamic_buffer());
    CHECK(rs.capacity() == 2);
  }
  // A buffer with no room for a terminator is refused, and stays with the
  // caller.
  if (true) {
    auto full = make_buffer<C>(TXT("abcd"), 4);
    auto overfull = make_buffer<C>(TXT("abc"), 8);
    overfull.string_size = 9;
    const auto* const full_data = full.data.get();
    FS s{fox};
    const auto* const data = s.data();
    CHECK_THROWS_AS((void)s.attach(std::move(full)), std::invalid_argument);
    CHECK_THROWS_AS((void)s.attach(std::move(overfull)),
        std::invalid_argument);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK_THROWS_AS(FS{std::move(full)}, std::invalid_argument);
    // NOLINTBEGIN(bugprone-use-after-move)
    CHECK(full.data.get() == full_data);
    CHECK(full.data[3] == CHR('d'));
    CHECK(overfull.data);
    // NOLINTEND(bugprone-use-after-move)
    CHECK(s.data() == data);
    CHECK(holds(s, fox));
  }
  // A const buffer cannot be written, so it must arrive terminated.
  if (true) {
    string_buffer<const C> unterminated = make_buffer<C>(TXT("abc"), 8);
    auto terminated_source = make_buffer<C>(TXT("abc"), 8);
    terminated_source.data[3] = C{};
    string_buffer<const C> terminated = std::move(terminated_source);
    const auto* const data = terminated.data.get();
    RS rs{fox};
    CHECK_THROWS_AS((void)rs.attach(std::move(unterminated)),
        std::invalid_argument);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(unterminated.data);
    CHECK(holds(rs, fox));
    const auto is_in_place = rs.attach(std::move(terminated));
    CHECK(is_in_place);
    CHECK(rs.data() == data);
    CHECK(holds(rs, TXT("abc")));
  }
  // A mutable buffer need not be terminated, in either family.
  if (true) {
    auto buffer = make_buffer<C>(TXT("abc"), 8);
    REQUIRE(buffer.data[3] != C{});
    RS rs;
    const auto is_in_place = rs.attach(std::move(buffer));
    CHECK(is_in_place);
    CHECK(holds(rs, TXT("abc")));
  }
  // Embedded zeros pass through.
  if (true) {
    FS s{make_buffer<C>(whole(TXT("a\0b")), 8)};
    CHECK(holds(s, whole(TXT("a\0b"))));
    const auto buffer = s.detach();
    CHECK(buffer.string_size == 3);
  }
}

#pragma endregion
#pragma region Storing through a writer

TEMPLATE_TEST_CASE("Storing through a writer", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using help = implementation::flexi_string_helpers<const C,
      flexi_string_policy::basic>;
  using storage_t = help::storage_t;

  // The writer records the room it was offered and fills three characters
  // of it, or fewer when there is less room.
  size_t offered{};
  const auto write_three = [&](std::span<C> room) {
    offered = room.size();
    const auto to = room.first(std::min(room.size(), 3UZ));
    std::ranges::fill(to, CHR('x'));
    return to.size();
  };

  // More room than the inline buffer has gives a dynamic buffer of that
  // capacity, of which the writer uses what it wishes.
  if (true) {
    storage_t st;
    CHECK(counts_in([&] {
      help::store(st, 128, write_three);
    }) == allocation_counts{1, 0});
    CHECK(offered == 128);
    CHECK(st.is_owned());
    CHECK(st.capacity() == 128);
    CHECK(st.view() == TXT("xxx"));
    CHECK(st.data()[3] == C{});
    help::dealloc_owned(st);
  }
  // Room that fits the inline buffer of a null string gives all of that
  // buffer, so the writer may use more than was asked for.
  if (true) {
    storage_t st;
    CHECK(counts_in([&] {
      help::store(st, 1, write_three);
    }) == allocation_counts{0, 0});
    CHECK(offered == help::inline_buffer_capacity);
    CHECK(st.is_inline());
    CHECK(st.view() == TXT("xxx"));
    CHECK(st.data()[3] == C{});
  }
  // A writer that produces nothing leaves a borrow of the shared empty
  // string, and the buffer it was offered is freed.
  if (true) {
    const auto write_nothing = [](std::span<C>) { return 0UZ; };
    storage_t st;
    CHECK(counts_in([&] {
      help::store(st, 128, write_nothing);
    }) == allocation_counts{1, 1});
    CHECK(st.is_static());
    CHECK(st.size() == 0);

    storage_t small;
    help::store(small, 1, write_nothing);
    CHECK(small.is_static());
  }
  // With no room asked for, the writer is not called.
  if (true) {
    auto is_called = false;
    storage_t st;
    help::store(st, 0, [&](std::span<C>) {
      is_called = true;
      return 0UZ;
    });
    CHECK_FALSE(is_called);
    CHECK(st.is_static());
  }
}

#pragma endregion
#pragma region Replacing from the same buffer

TEMPLATE_TEST_CASE("Replacing from the same buffer", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using help =
      implementation::flexi_string_helpers<C, flexi_string_policy::basic>;
  using view_t = std::basic_string_view<C>;

  // Every part of a short string is replaced by every part of the same
  // string, which covers text that lies before, across, and after each of
  // the removed part and the tail, for results that are shorter, longer, and
  // the same length. A `std::basic_string` given a copy of the text is the
  // oracle.
  constexpr auto size = 8UZ;
  const auto original = make_text<C>(size);
  size_t mismatches{};
  size_t cases{};
  for (const auto pos : iota(size + 1)) {
    for (const auto removed_count : iota(size - pos + 1)) {
      for (const auto from : iota(size + 1)) {
        for (const auto inserted_count : iota(size - from + 1)) {
          auto expected = original;
          expected.replace(pos, removed_count,
              original.substr(from, inserted_count));

          std::array<C, (2 * size) + 1> buffer{};
          std::ranges::copy(original, buffer.begin());
          const std::span whole(buffer.data(), size);
          help::replace_from_self(whole, whole.subspan(pos, removed_count),
              view_t(buffer.data() + from, inserted_count));

          ++cases;
          if (view_t(buffer.data(), expected.size()) != expected) ++mismatches;
        }
      }
    }
  }
  CHECK(cases == 2025);
  CHECK(mismatches == 0);
}

#pragma region Storage buffers

TEMPLATE_TEST_CASE("Storage buffers", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using help = implementation::flexi_string_helpers<const C,
      flexi_string_policy::basic>;
  using storage_t = help::storage_t;
  using cview_t = help::cview_t;
  using implementation::borrow_type;

  static_assert(
      std::same_as<decltype(std::declval<const storage_t&>().buffer()),
          string_buffer_unowned<const C>>);
  static_assert(std::same_as<decltype(std::declval<storage_t&>().detach()),
      string_buffer<const C>>);

  const cview_t text{TXT("abc")};

  // A null string has a null buffer.
  if (true) {
    const storage_t st;
    const auto [buffer, ownership] = st.buffer_and_ownership();
    CHECK(buffer.null());
    CHECK(buffer.string_size == 0);
    CHECK(buffer.buffer_size == 0);
    CHECK(ownership == string_ownership::null_ptr);
  }
  // The buffer of an inline string is all of the inline buffer.
  if (true) {
    storage_t st;
    help::store(st, 1, [](std::span<C> room) {
      room[0] = CHR('x');
      return 1UZ;
    });
    const auto [buffer, ownership] = st.buffer_and_ownership();
    CHECK(buffer.data.get() == st.data());
    CHECK(buffer.string_size == 1);
    CHECK(buffer.buffer_size == help::inline_buffer_capacity + 1);
    CHECK(ownership == string_ownership::inline_buffer);
  }
  // The buffer of a borrowed string is its characters and their terminator,
  // and the ownership tells the two promises apart.
  if (true) {
    storage_t st;
    st.become_borrowed(text, borrow_type::unchecked_borrow);
    const auto [buffer, ownership] = st.buffer_and_ownership();
    CHECK(buffer.data.get() == text.data());
    CHECK(buffer.string_size == text.size());
    CHECK(buffer.buffer_size == text.size() + 1);
    CHECK(buffer.c_view() == text);
    CHECK(ownership == string_ownership::unchecked_borrow);

    st.become_borrowed(text, borrow_type::static_borrow);
    CHECK(st.buffer().data.get() == text.data());
    CHECK(st.ownership() == string_ownership::static_borrow);
  }
  // Borrowing a null view gives a null string, and borrowing an empty one
  // does not.
  if (true) {
    storage_t st;
    st.become_borrowed(text, borrow_type::static_borrow);
    st.become_borrowed(cview_t{}, borrow_type::static_borrow);
    CHECK(st.is_null());

    st.become_borrowed(cview_t{TXT("")}, borrow_type::static_borrow);
    CHECK(st.is_static());
    CHECK(st.size() == 0);
    CHECK(st.buffer().buffer_size == 1);
  }
  // A borrow keeps its promise when another storage takes it.
  if (true) {
    storage_t st;
    st.become_borrowed(text, borrow_type::unchecked_borrow);
    storage_t taker;
    taker.take(st);
    CHECK(st.is_null());
    CHECK(taker.is_unchecked());
    CHECK(taker.data() == text.data());
    CHECK(taker.size() == text.size());
  }
  // `attach` takes the allocation from an owning buffer, which is left null,
  // and `detach` hands it back as one, leaving the storage null. The
  // allocation is freed once, by the buffer that `detach` returned.
  if (true) {
    auto fresh = help::allocate(64, text);
    const auto* const data = fresh.data.get();
    storage_t st;
    CHECK(counts_in([&] {
      st.attach(std::move(fresh));
    }) == allocation_counts{0, 0});
    // NOLINTNEXTLINE(bugprone-use-after-move)
    CHECK(fresh.null());

    const auto [buffer, ownership] = st.buffer_and_ownership();
    CHECK(buffer.data.get() == data);
    CHECK(buffer.string_size == text.size());
    CHECK(buffer.buffer_size == 65);
    CHECK(ownership == string_ownership::dynamic_buffer);

    string_buffer<const C> released;
    CHECK(
        counts_in([&] { released = st.detach(); }) == allocation_counts{0, 0});
    CHECK(st.is_null());
    CHECK(released.data.get() == data);
    CHECK(released.string_size == text.size());
    CHECK(released.buffer_size == 65);
    CHECK(
        counts_in([&] { released.data.reset(); }) == allocation_counts{0, 1});
  }
}

#pragma endregion
#pragma region Exception safety

TEMPLATE_TEST_CASE("Exception safety", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  constexpr const C* fox_text =
      TXT("the quick brown fox jumps over the lazy dog");
  constexpr view_t fox = fox_text;

  // Whether `operation` throws when its allocation fails, and leaves `s`
  // exactly as it was.
  const auto fails_cleanly = [](auto& s, auto&& operation) {
    const auto before = s;
    const auto* const data = s.data();
    const auto capacity = s.capacity();
    const auto where = s.ownership();
    bool threw{};
    if (true) {
      const allocation_failure failure;
      try {
        operation(s);
      }
      catch (const std::bad_alloc&) {
        threw = true;
      }
    }
    return threw && s.same(before) && (s.data() == data) &&
           (s.capacity() == capacity) && (s.ownership() == where);
  };

  // Growth.
  for (const view_t start : {view_t{TXT("abc")}, fox}) {
    FS grown{start};
    const auto large = make_text<C>(1000);
    CHECK(fails_cleanly(grown, [&](FS& s) { s.append(large); }));
    CHECK(fails_cleanly(grown, [&](FS& s) { s += large; }));
    CHECK(fails_cleanly(grown, [&](FS& s) { s.insert(1, large); }));
    CHECK(fails_cleanly(grown, [&](FS& s) { s.replace(0, 1, large); }));
    CHECK(fails_cleanly(grown, [](FS& s) { s.resize(1000); }));
    CHECK(fails_cleanly(grown, [](FS& s) { s.resize_uninitialized(1000); }));
    CHECK(fails_cleanly(grown, [](FS& s) { s.reserve(1000); }));
    CHECK(fails_cleanly(grown, [&](FS& s) { s.assign(large); }));
    CHECK(fails_cleanly(grown, [&](FS& s) { s = FS{large}; }));
    CHECK(fails_cleanly(grown, [&](FS& s) { s = s + large; }));
  }
  // Copy assignment and `assign`, into every category.
  for (const auto where : readonly_categories) {
    CAPTURE(where);
    auto rs = make_readonly<C>(where, TXT("abc"));
    const RS large{borrow_unchecked(fox_text)};
    CHECK(fails_cleanly(rs, [&](RS& s) { s = large; }));
    CHECK(fails_cleanly(rs, [&](RS& s) { s.assign(fox); }));
    CHECK(fails_cleanly(rs, [&](RS& s) { s = RS{fox}; }));
  }
  for (const auto where : flexi_categories) {
    CAPTURE(where);
    auto fs = make_flexi<C>(where, TXT("abc"));
    const FS large{fox};
    CHECK(fails_cleanly(fs, [&](FS& s) { s = large; }));
    CHECK(fails_cleanly(fs, [&](FS& s) { s = fox; }));
  }
  // Promotion.
  if (true) {
    auto unchecked =
        make_readonly<C>(string_ownership::unchecked_borrow, fox_text);
    auto borrowed =
        make_readonly<C>(string_ownership::static_borrow, fox_text);
    auto small = make_readonly<C>(string_ownership::inline_buffer, TXT("abc"));
    CHECK(fails_cleanly(unchecked, [](RS& s) { s.promote_unchecked(); }));
    CHECK(fails_cleanly(unchecked, [](RS& s) { s.make_dynamic(); }));
    CHECK(fails_cleanly(borrowed, [](RS& s) { s.make_dynamic(); }));
    CHECK(fails_cleanly(small, [](RS& s) { s.stabilize_address(); }));
    CHECK(fails_cleanly(small, [](RS& s) { s.make_dynamic(); }));
    FS fs{TXT("abc")};
    CHECK(fails_cleanly(fs, [](FS& s) { s.make_dynamic(); }));
  }
  // `detach` from a string that owns no buffer.
  if (true) {
    auto small = make_readonly<C>(string_ownership::inline_buffer, TXT("abc"));
    auto borrowed =
        make_readonly<C>(string_ownership::static_borrow, fox_text);
    auto unchecked =
        make_readonly<C>(string_ownership::unchecked_borrow, fox_text);
    CHECK(fails_cleanly(small, [](RS& s) { (void)s.detach(); }));
    CHECK(fails_cleanly(borrowed, [](RS& s) { (void)s.detach(); }));
    CHECK(fails_cleanly(unchecked, [](RS& s) { (void)s.detach(); }));
  }
  // A constructor that fails leaves its source alone.
  if (true) {
    const RS source{fox};
    const allocation_failure failure;
    CHECK_THROWS_AS(RS{source}, std::bad_alloc);
    CHECK(holds(source, fox));
  }
}

#pragma endregion
#pragma region Size boundaries

TEMPLATE_TEST_CASE("Size boundaries", "[FlexiStringTest]", ALL_STRINGS) {
  using S = TestType;
  using C = S::value_type;
  constexpr auto inline_capacity = S::inline_buffer_capacity;

  // The inline capacity is one of the sizes the shared table straddles.
  CHECK(std::ranges::contains(boundary_counts, inline_capacity - 1));
  CHECK(std::ranges::contains(boundary_counts, inline_capacity));
  CHECK(std::ranges::contains(boundary_counts, inline_capacity + 1));

  // A value is inline exactly when it fits, and is terminated either way.
  for (const auto count : boundary_counts) {
    CAPTURE(count);
    const auto text = make_text<C>(count);
    const S s{text};
    CHECK(holds(s, text));
    if (count == 0) continue;
    CHECK(s.is_inline_buffer() == (count <= inline_capacity));
    CHECK(s.is_dynamic_buffer() == (count > inline_capacity));
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const S copy{s};
    CHECK(copy.is_inline_buffer() == (count <= inline_capacity));
    CHECK(holds(copy, text));
    CHECK(copy.substr(count / 2).size() == count - (count / 2));
  }
}

TEMPLATE_TEST_CASE("Size boundaries of a mutable string", "[FlexiStringTest]",
    STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  constexpr auto inline_capacity = FS::inline_buffer_capacity;

  // A string that grows one character at a time leaves the inline buffer
  // exactly when it is full, and is terminated at every step.
  if (true) {
    FS s;
    for (const auto ndx : iota(inline_capacity * 3)) {
      s.push_back(CHR('a' + (ndx % 26)));
      CHECK(s.data()[s.size()] == C{});
      CHECK(s.is_inline_buffer() == (s.size() <= inline_capacity));
    }
    CHECK(holds(s, make_text<C>(inline_capacity * 3)));
    while (!s.empty()) {
      s.pop_back();
      CHECK(s.data()[s.size()] == C{});
      CHECK(s.is_dynamic_buffer());
    }
  }
  // The largest inline value allocates nothing, and one more character
  // allocates once.
  if (true) {
    FS s;
    CHECK(allocations_in([&] { s.assign(inline_capacity, CHR('x')); }) == 0);
    CHECK(s.is_inline_buffer());
    CHECK(allocations_in([&] { s.push_back(CHR('y')); }) == 1);
    CHECK(s.is_dynamic_buffer());
    CHECK(s.size() == inline_capacity + 1);
    CHECK(s.back() == CHR('y'));
  }
  // A size that cannot be represented throws, and changes nothing.
  if (true) {
    FS s{TXT("abc")};
    const auto too_large = s.max_size() + 1;
    CHECK(s.max_size() < FS::npos);
    CHECK_THROWS_AS(s.reserve(too_large), std::length_error);
    CHECK_THROWS_AS(s.reserve(FS::npos), std::length_error);
    CHECK_THROWS_AS(s.resize(FS::npos), std::length_error);
    CHECK_THROWS_AS(s.resize(too_large, CHR('x')), std::length_error);
    CHECK_THROWS_AS(s.resize_uninitialized(FS::npos), std::length_error);
    CHECK_THROWS_AS(s.append(FS::npos, CHR('x')), std::length_error);
    CHECK_THROWS_AS(s.append(s.max_size(), CHR('x')), std::length_error);
    CHECK_THROWS_AS(s.insert(0, FS::npos, CHR('x')), std::length_error);
    CHECK_THROWS_AS(s.replace(0, 1, FS::npos, CHR('x')), std::length_error);
    CHECK_THROWS_AS(s.assign(FS::npos, CHR('x')), std::length_error);
    CHECK_THROWS_AS(FS(FS::npos, CHR('x')), std::length_error);
    CHECK_THROWS_AS(FS{reserve_capacity(FS::npos)}, std::length_error);
    CHECK(holds(s, TXT("abc")));
    CHECK(s.is_inline_buffer());
  }
}

#pragma endregion
#pragma region Embedded zeros

TEMPLATE_TEST_CASE("Embedded zeros", "[FlexiStringTest]", ALL_STRINGS) {
  using S = TestType;
  using C = S::value_type;
  using view_t = view_of<C>;
  constexpr view_t zeros = whole(TXT("a\0b\0"));
  constexpr view_t long_zeros =
      whole(TXT("the quick\0brown fox\0jumps over the lazy dog\0"));

  for (const view_t text : {zeros, long_zeros}) {
    const S s{text};
    CHECK(holds(s, text));
    CHECK(s == text);
    CHECK(s != S{text.data()});
    CHECK(std::hash<S>{}(s) == std::hash<view_t>{}(text));
    CHECK(S{s} == text);
    CHECK(holds(s.substr(1), text.substr(1)));
    CHECK(s.subview(1) == text.substr(1));
    CHECK(s.find(C{}) == text.find(C{}));
    CHECK(s.c_view().size() == text.size());
    S assigned;
    assigned.assign(text);
    CHECK(holds(assigned, text));
  }
  // A borrow by pointer stops at the first zero, and one by view does not.
  if (true) {
    using RS = rs_of<C>;
    const oracle_of<C> source{long_zeros};
    CHECK(RS{borrow_unchecked(source)}.size() == long_zeros.size());
    CHECK(
        RS{borrow_unchecked(cview_of<C>{source})}.size() == long_zeros.size());
    CHECK(RS{borrow_unchecked(source.c_str())}.size() == 9);
  }
}

#pragma endregion
#pragma region Comparison

// Check `==` and `<=>` between a family string and another operand, in both
// orders. `equal` holds the same text as `low`, and `high` text that sorts
// after it.
template<typename L, typename R>
void check_comparisons(const L& low, const R& equal, const R& high) {
  CHECK(low == equal);
  CHECK(equal == low);
  CHECK_FALSE(low != equal);
  CHECK_FALSE(equal != low);
  CHECK(low != high);
  CHECK(high != low);
  CHECK((low <=> equal) == 0);
  CHECK((equal <=> low) == 0);
  CHECK((low <=> high) < 0);
  CHECK((high <=> low) > 0);
  CHECK(low < high);
  CHECK(high > low);
  CHECK(low <= equal);
  CHECK(equal >= low);
}

TEMPLATE_TEST_CASE("Comparison", "[FlexiStringTest]", ALL_STRINGS) {
  using S = TestType;
  using C = S::value_type;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using view_t = view_of<C>;
  const oracle_of<C> equal_text{TXT("the quick brown fox")};
  const oracle_of<C> high_text{TXT("the quick brown fox jumps")};
  const S low{equal_text};

  // Against every operand type that holds text.
  check_comparisons(low, FS{equal_text}, FS{high_text});
  check_comparisons(low, RS{equal_text}, RS{high_text});
  check_comparisons(low, RS{borrow_unchecked(equal_text)},
      RS{borrow_unchecked(high_text)});
  check_comparisons(low, equal_text, high_text);
  check_comparisons(low, view_t{equal_text}, view_t{high_text});
  check_comparisons(low, cview_of<C>{equal_text}, cview_of<C>{high_text});
  check_comparisons(low, equal_text.c_str(), high_text.c_str());
  check_comparisons(low, viewable<C>{equal_text}, viewable<C>{high_text});
  CHECK(low == TXT("the quick brown fox"));
  CHECK(TXT("the quick brown fox") == low);
  CHECK(low < TXT("the quick brown fox jumps"));
  CHECK(TXT("the quick brown fox jumps") > low);

  // Two strings that share a buffer are equal.
  if (true) {
    const RS first{borrow_static(equal_text)};
    // NOLINTNEXTLINE(performance-unnecessary-copy-initialization)
    const RS second{first};
    REQUIRE(first.data() == second.data());
    CHECK(first == second);
    CHECK(first.same(second));
  }
  // The result of `<=>` is a strong ordering, as it is for a view.
  static_assert(std::same_as<decltype(low <=> low), std::strong_ordering>);
  static_assert(std::three_way_comparable_with<S, view_t>);
}

#pragma endregion
#pragma region Containers

TEMPLATE_TEST_CASE("Containers", "[FlexiStringTest]", ALL_STRINGS) {
  using S = TestType;
  using C = S::value_type;
  using view_t = view_of<C>;
  constexpr view_t fox = TXT("the quick brown fox jumps over the lazy dog");

  // The hash is the hash of the view, which transparent lookup depends on.
  if (true) {
    CHECK(std::hash<S>{}(S{fox}) == std::hash<view_t>{}(fox));
    CHECK(std::hash<S>{}(S{TXT("abc")}) == std::hash<view_t>{}(TXT("abc")));
    CHECK(std::hash<S>{}(S{}) == std::hash<view_t>{}(view_t{}));
  }
  // An ordered map and an unordered one, both looked up by view.
  if (true) {
    using hash_equal_t = basic_transparent_hash_equal<C>;
    std::map<S, int, basic_transparent_less<C>> ordered;
    std::unordered_map<S, int, hash_equal_t, hash_equal_t> unordered;
    for (const auto count : boundary_counts) {
      ordered.emplace(make_text<C>(count), static_cast<int>(count));
      unordered.emplace(make_text<C>(count), static_cast<int>(count));
    }
    CHECK(ordered.size() == boundary_counts.size());
    CHECK(unordered.size() == boundary_counts.size());
    for (const auto count : boundary_counts) {
      const auto text = make_text<C>(count);
      CHECK(find_opt(ordered, view_t{text}).value_or(-1) ==
            static_cast<int>(count));
      CHECK(find_opt(unordered, view_t{text}).value_or(-1) ==
            static_cast<int>(count));
    }
    CHECK(find_opt(ordered, view_t{TXT("missing")}).value_or(-1) == -1);
    CHECK(find_opt(unordered, view_t{TXT("missing")}).value_or(-1) == -1);
    CHECK(std::ranges::is_sorted(ordered | std::views::keys));
  }
  // Sorting a vector moves the strings, so every buffer survives.
  if (true) {
    std::vector<S> strings;
    strings.reserve(boundary_counts.size());
    for (const auto count : boundary_counts)
      strings.emplace_back(make_text<C>(1000 - count));
    const allocation_counter counter;
    std::ranges::sort(strings);
    const auto counts = counter.counts();
    CHECK(counts == allocation_counts{0, 0});
    CHECK(std::ranges::is_sorted(strings));
    CHECK(strings.size() == boundary_counts.size());
  }
}

#pragma endregion
#pragma region Constant evaluation

// Namespace-scope constants in the two states a `constexpr` variable can have.
constexpr readonly_string static_constant = "a constant"_rs;
constexpr readonly_string null_constant;
constexpr flexi_string null_mutable_constant;
constexpr basic_flexi_string<const char16_t> wide_constant =
    borrow_static(u"a wide constant"_csv);

// Whether a string that is built, copied, moved and assigned ends up holding
// `text`.
template<typename S>
[[nodiscard]] constexpr bool
round_trips(std::basic_string_view<typename S::value_type> text) {
  const S built{text};
  S copy{built};
  S moved{std::move(copy)};
  S assigned;
  assigned = moved;
  S adopted{text.substr(0, text.size() / 2)};
  adopted = std::move(moved);
  return holds(built, text) && holds(assigned, text) && holds(adopted, text) &&
         (built == assigned) && (built.substr(1).size() == text.size() - 1);
}

// Whether a string built by an owning constructor owns its value.
template<typename RS>
[[nodiscard]] constexpr bool
owns_its_value(std::basic_string_view<typename RS::value_type> text) {
  const RS s{text};
  return (s.is_inline_buffer() || s.is_dynamic_buffer()) &&
         (s.data() != text.data());
}

// Take one string through the inline, dynamic, borrowed and null states.
//
// `small` must fit the inline buffer, and `large` must not. Both must be
// terminated.
template<typename CharT>
[[nodiscard]] constexpr bool
visits_every_state(const CharT* small, const CharT* large) {
  using RS = rs_of<CharT>;
  RS s;
  if (!s.null()) return false;
  s = RS{small};
  if (!s.is_inline_buffer() || (s != small)) return false;
  s = RS{large};
  if (!s.is_dynamic_buffer() || (s != large)) return false;
  s = borrow_static(large);
  if ((s.data() != large) || s.is_dynamic_buffer()) return false;
  s = borrow_unchecked(small);
  if ((s.data() != small) || s.is_inline_buffer()) return false;
  const RS promoted{s};
  if (promoted.data() == small) return false;
  s.clear();
  if (s.null() || !s.empty()) return false;
  s.reset();
  return s.null();
}

TEMPLATE_TEST_CASE("Constant evaluation", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  constexpr const C* small = TXT("abc");
  constexpr const C* large =
      TXT("the quick brown fox jumps over the lazy dog");

  // A `constexpr` variable is Static or Null, at namespace scope or as a
  // local.
  if (true) {
    static_assert(static_constant == "a constant");
    static_assert(!static_constant.null());
    static_assert(null_constant.null());
    static_assert(null_mutable_constant.null());
    static_assert(wide_constant.size() == 15);
    CHECK(static_constant.ownership() == string_ownership::static_borrow);

    constexpr RS local = borrow_static(large);
    constexpr RS null_local;
    constexpr FS null_mutable_local;
    static constexpr RS static_local = borrow_static(small);
    static_assert(local.size() == 43);
    static_assert(local.data() == large);
    static_assert(null_local.null());
    static_assert(null_mutable_local.null());
    static_assert(static_local == small);
    CHECK(local.ownership() == string_ownership::static_borrow);
    CHECK(local.data() == large);
  }
  // A function that builds, copies and returns strings gives the same
  // answer at compile time and at runtime.
  if (true) {
    static_assert(round_trips<FS>(small));
    static_assert(round_trips<FS>(large));
    static_assert(round_trips<RS>(small));
    static_assert(round_trips<RS>(large));
    CHECK(round_trips<FS>(small));
    CHECK(round_trips<FS>(large));
    CHECK(round_trips<RS>(small));
    CHECK(round_trips<RS>(large));
  }
  // An owning constructor owns at compile time too.
  if (true) {
    static_assert(owns_its_value<RS>(small));
    static_assert(owns_its_value<RS>(large));
    static_assert(owns_its_value<FS>(small));
    CHECK(owns_its_value<RS>(small));
    CHECK(owns_its_value<RS>(large));
  }
  // One function takes a string through every state.
  if (true) {
    static_assert(visits_every_state<C>(small, large));
    CHECK(visits_every_state<C>(small, large));
  }
}

#pragma endregion
#pragma region Differential

TEMPLATE_TEST_CASE("Differential", "[FlexiStringTest]", STRING_CHARS) {
  using C = TestType;
  using FS = fs_of<C>;
  using RS = rs_of<C>;
  using oracle_t = oracle_of<C>;

  // Apply the same random edits to a `flexi_string` and to a
  // `std::basic_string`, and compare after every one.
  //
  // The sizes stay near the inline capacity, so the string keeps crossing
  // between its inline and dynamic buffers.
  for (const auto seed : {1U, 2U, 3U}) {
    std::mt19937 engine{seed};
    const auto pick = [&](size_t limit) {
      return std::uniform_int_distribution<size_t>{0, limit}(engine);
    };
    FS s;
    oracle_t oracle;
    for (const auto step : iota(5000)) {
      const auto text = make_text<C>(pick(2 * FS::inline_buffer_capacity));
      const auto pos = pick(oracle.size());
      const auto count = pick(oracle.size() - pos);
      const auto ch = CHR('A' + pick(25));

      // Apply one edit to both strings.
      const auto both = [&](auto&& edit) {
        edit(s);
        edit(oracle);
      };
      switch (pick(15)) {
      case 0: both([&](auto& str) { str.push_back(ch); }); break;
      case 1: both([&](auto& str) { str.append(text); }); break;
      case 2: both([&](auto& str) { str.insert(pos, text); }); break;
      case 3: both([&](auto& str) { str.erase(pos, count); }); break;
      case 4: both([&](auto& str) { str.replace(pos, count, text); }); break;
      case 5: both([&](auto& str) { str.resize(text.size(), ch); }); break;
      case 6: both([&](auto& str) { str.assign(text); }); break;
      case 7: both([&](auto& str) { str.clear(); }); break;
      case 8: both([&](auto& str) { str.shrink_to_fit(); }); break;
      case 9: both([&](auto& str) { str += ch; }); break;
      case 10: both([&](auto& str) { str.insert(pos, count, ch); }); break;
      case 11: both([&](auto& str) { str = str.substr(pos, count); }); break;
      case 12:
        both([&](auto& str) { str = std::decay_t<decltype(str)>{text}; });
        break;
      case 13:
        both([&](auto& str) { str = std::decay_t<decltype(str)>{str}; });
        break;
      case 14: s = FS{RS{std::move(s)}}; break;
      default:
        if (!oracle.empty()) both([](auto& str) { str.pop_back(); });
        break;
      }
      const bool same_order =
          ((s.compare(text) <=> 0) == (oracle.compare(text) <=> 0));
      if (!holds(s, oracle) || (s.find(ch) != oracle.find(ch)) || !same_order)
      {
        CAPTURE(seed, step);
        FAIL("the strings differ");
      }
    }
    CHECK(holds(s, oracle));
  }
}

#pragma endregion

// NOLINTEND(bugprone-suspicious-stringview-data-usage)
// NOLINTEND(bugprone-use-after-move, clang-analyzer-cplusplus.Move)
// NOLINTEND(performance-unnecessary-copy-initialization)
// NOLINTEND(readability-function-size)
// NOLINTEND(readability-function-cognitive-complexity)
