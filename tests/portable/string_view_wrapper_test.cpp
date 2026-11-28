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

#include <concepts>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "corvid/strings/cstring_view.h"
#include "corvid/strings/opt_string_view.h"
#include "catch2_main.h"

using namespace corvid;
using namespace corvid::literals;
using namespace std::string_literals;
using namespace std::string_view_literals;

// NOLINTBEGIN(readability-function-cognitive-complexity)

#pragma region Basic formatting

TEST_CASE("Wrapper hashes like its string view", "[StringViewWrapperTest]") {
  const std::hash<std::string_view> hash_view;
  CHECK(std::hash<cstring_view>{}("abc"_csv) == hash_view("abc"));
  CHECK(std::hash<opt_string_view>{}("abc"_optsv) == hash_view("abc"));
  CHECK(std::hash<cstring_view>{}(0_csv) == hash_view(""));

  struct key_tag {};
  using key = tagged_string_view<key_tag>;
  std::unordered_map<key, int> counts;
  ++counts[key{"a"}];
  ++counts[key{"a"}];
  ++counts[key{"b"}];
  CHECK(counts.size() == 2U);
  CHECK(counts.at(key{"a"}) == 2);
}

TEST_CASE("Wrapper formats like its string view", "[StringViewWrapperTest]") {
  if (true) {
    CHECK(std::format("{}", "hi"_csv) == "hi");
    CHECK(std::format("{}", "hi"_optsv) == "hi");
    CHECK(std::format("{}", ""_optsv).empty());
  }
}

TEST_CASE("Wrapper honors the debug spec", "[StringViewWrapperTest]") {
  if (true) {
    CHECK(std::format("{:?}", "hi"_csv) == R"("hi")");
    CHECK(std::format("{:?}", "a\tb"_optsv) == R"("a\tb")");
    CHECK(std::format("{:?}", ""_optsv) == R"("")");
  }
}

TEST_CASE("Wrapper honors fill, align, and width", "[StringViewWrapperTest]") {
  if (true) {
    CHECK(std::format("{:>5}", "hi"_csv) == "   hi");
    CHECK(std::format("{:*^6}", "hi"_csv) == "**hi**");
    // Width composes with the debug spec for non-null content.
    CHECK(std::format("{:<8?}", "hi"_csv) == R"("hi"    )");
  }
}

#pragma endregion
#pragma region Null handling

TEST_CASE("Null is transparent under {} and marked under {:?}",
    "[StringViewWrapperTest]") {
  if (true) {
    CHECK(std::format("{}", 0_optsv).empty());
    CHECK(std::format("{:?}", 0_optsv) == "(null)");
    // Width applies to a transparent null, padding the empty rendering.
    CHECK(std::format("{:>3}", 0_optsv) == "   ");
  }
}

TEST_CASE("Null marker honors fill, align, and width",
    "[StringViewWrapperTest]") {
  if (true) {
    CHECK(std::format("{:>10?}", 0_optsv) == "    (null)");
    CHECK(std::format("{:10?}", 0_optsv) == "(null)    ");
    CHECK(std::format("{:*^10?}", 0_optsv) == "**(null)**");
  }
}

#pragma endregion
#pragma region Dynamic width and composition

TEST_CASE("Dynamic width works with and without the debug spec",
    "[StringViewWrapperTest]") {
  if (true) {
    // Without debug, the base handles dynamic width for both content and the
    // transparent-null padding.
    CHECK(std::format("{:{}}", "hi"_optsv, 5) == "hi   ");
    CHECK(std::format("{:>{}}", 0_optsv, 5) == "     ");

    // With debug, the null marker resolves its own dynamic width and the
    // present value goes through the base. Reached via a runtime format string
    // (vformat) to exercise the runtime parse path on its own.
    auto nul = 0_optsv;
    auto present = "hi"_optsv;
    int w = 8;
    CHECK(std::vformat("{:{}?}", std::make_format_args(nul, w)) == "(null)  ");
    CHECK(std::vformat("{:{}?}", std::make_format_args(present, w)) ==
          R"("hi"    )");
  }
}

TEST_CASE("Wrapper composes inside std range and map",
    "[StringViewWrapperTest]") {
  if (true) {
    // format_kind is disabled for the children, so they format as strings
    // rather than lists of chars, and the range formatter quotes them.
    std::vector<cstring_view> v{"a"_csv, "b"_csv};
    CHECK(std::format("{}", v) == R"(["a", "b"])");

    // A null element inside a range still shows the marker, driven by the
    // range formatter's set_debug_format rather than a spec `?`.
    std::vector<opt_string_view> nv{opt_string_view{"a"}, 0_optsv};
    CHECK(std::format("{}", nv) == R"(["a", (null)])");

    // An empty element spec suppresses auto-debug, so the elements are not
    // quoted and a null element is transparent (empty) rather than the marker.
    CHECK(std::format("{::}", nv) == "[a, ]");

    std::map<int, cstring_view> m{{1, "x"_csv}};
    CHECK(std::format("{}", m) == R"({1: "x"})");
  }
}

TEST_CASE("Wide formatting widens the content", "[StringViewWrapperTest]") {
  if (true) {
    CHECK(std::format(L"{}", L"hi"_csv) == L"hi");
    CHECK(std::format(L"{:?}", L"hi"_csv) == LR"("hi")");
    opt_wstring_view wnull{};
    CHECK(std::format(L"{:?}", wnull) == L"(null)");
    CHECK(std::format(L"{:>10?}", wnull) == L"    (null)");
  }
}

#pragma endregion

// The blocks below frame the subject between other fields that consume their
// own (sometimes dynamic) width/precision args, so a miscounted arg id on the
// subject would shift the trailing field and show up in the output. Each
// present-value check is run for both `opt_string_view` and
// `std::string_view`, which must agree; only the null cases are wrapper-only.
// Surrounding fields use strings and ints, not floats, to keep expected output
// exact.

#pragma region Framed comparisons

TEST_CASE("Static width and precision, framed, match std::string_view",
    "[StringViewWrapperTest]") {
  if (true) {
    const auto opt = "hello"_optsv;
    const auto sv = "hello"sv;

    // No spec; width as a minimum (a too-small width is a no-op); alignment.
    CHECK(std::format("{:2}[{}]{:<2}", "X", opt, "Y") == "X [hello]Y ");
    CHECK(std::format("{:2}[{}]{:<2}", "X", sv, "Y") == "X [hello]Y ");
    CHECK(std::format("{:2}[{:2}]{:<2}", "X", opt, "Y") == "X [hello]Y ");
    CHECK(std::format("{:2}[{:2}]{:<2}", "X", sv, "Y") == "X [hello]Y ");
    CHECK(std::format("{:2}[{:8}]{:<2}", "X", opt, "Y") == "X [hello   ]Y ");
    CHECK(std::format("{:2}[{:8}]{:<2}", "X", sv, "Y") == "X [hello   ]Y ");
    CHECK(std::format("{:2}[{:>8}]{:<2}", "X", opt, "Y") == "X [   hello]Y ");
    CHECK(std::format("{:2}[{:>8}]{:<2}", "X", sv, "Y") == "X [   hello]Y ");

    // Precision truncates; precision 0; precision past the end; with width.
    CHECK(std::format("{:2}[{:.3}]{:<2}", "X", opt, "Y") == "X [hel]Y ");
    CHECK(std::format("{:2}[{:.3}]{:<2}", "X", sv, "Y") == "X [hel]Y ");
    CHECK(std::format("{:2}[{:.0}]{:<2}", "X", opt, "Y") == "X []Y ");
    CHECK(std::format("{:2}[{:.0}]{:<2}", "X", sv, "Y") == "X []Y ");
    CHECK(std::format("{:2}[{:.9}]{:<2}", "X", opt, "Y") == "X [hello]Y ");
    CHECK(std::format("{:2}[{:.9}]{:<2}", "X", sv, "Y") == "X [hello]Y ");
    CHECK(std::format("{:2}[{:8.3}]{:<2}", "X", opt, "Y") == "X [hel     ]Y ");
    CHECK(std::format("{:2}[{:8.3}]{:<2}", "X", sv, "Y") == "X [hel     ]Y ");
    CHECK(
        std::format("{:2}[{:>8.3}]{:<2}", "X", opt, "Y") == "X [     hel]Y ");
    CHECK(std::format("{:2}[{:>8.3}]{:<2}", "X", sv, "Y") == "X [     hel]Y ");
  }
}

TEST_CASE("Dynamic width and precision, framed, match std::string_view",
    "[StringViewWrapperTest]") {
  if (true) {
    const auto opt = "hello"_optsv;
    const auto sv = "hello"sv;

    // Dynamic width on the subject, framed by a dynamic width before and a
    // dynamic precision after.
    CHECK(std::format("{:{}}[{:{}}]{:.{}}", "X", 2, opt, 8, "Yo", 1) ==
          "X [hello   ]Y");
    CHECK(std::format("{:{}}[{:{}}]{:.{}}", "X", 2, sv, 8, "Yo", 1) ==
          "X [hello   ]Y");

    // Dynamic precision on the subject.
    CHECK(std::format("{:{}}[{:.{}}]{:.{}}", "X", 2, opt, 3, "Yo", 1) ==
          "X [hel]Y");
    CHECK(std::format("{:{}}[{:.{}}]{:.{}}", "X", 2, sv, 3, "Yo", 1) ==
          "X [hel]Y");

    // Dynamic width and precision on the subject.
    CHECK(std::format("{:{}}[{:{}.{}}]{:.{}}", "X", 2, opt, 8, 3, "Yo", 1) ==
          "X [hel     ]Y");
    CHECK(std::format("{:{}}[{:{}.{}}]{:.{}}", "X", 2, sv, 8, 3, "Yo", 1) ==
          "X [hel     ]Y");

    // Mixed: static width with dynamic precision, then the reverse.
    CHECK(std::format("{:{}}[{:8.{}}]{:.{}}", "X", 2, opt, 3, "Yo", 1) ==
          "X [hel     ]Y");
    CHECK(std::format("{:{}}[{:8.{}}]{:.{}}", "X", 2, sv, 3, "Yo", 1) ==
          "X [hel     ]Y");
    CHECK(std::format("{:{}}[{:{}.3}]{:.{}}", "X", 2, opt, 8, "Yo", 1) ==
          "X [hel     ]Y");
    CHECK(std::format("{:{}}[{:{}.3}]{:.{}}", "X", 2, sv, 8, "Yo", 1) ==
          "X [hel     ]Y");

    // Manual indexing, subject in the middle.
    CHECK(std::format("{0:{1}}[{2:{3}.{4}}]{5:.{6}}", "X", 2, opt, 8, 3, "Yo",
              1) == "X [hel     ]Y");
    CHECK(std::format("{0:{1}}[{2:{3}.{4}}]{5:.{6}}", "X", 2, sv, 8, 3, "Yo",
              1) == "X [hel     ]Y");
  }
}

TEST_CASE("Null under a plain spec renders empty like an empty view, framed",
    "[StringViewWrapperTest]") {
  if (true) {
    const auto nul = 0_optsv;
    const std::string_view empty{};

    CHECK(std::format("[{}]", nul) == std::format("[{}]", empty));
    CHECK(std::format("[{}]", nul) == "[]");
    CHECK(std::format("[{:5}]", nul) == std::format("[{:5}]", empty));
    CHECK(std::format("[{:5}]", nul) == "[     ]");
    CHECK(std::format("[{:>5}]", nul) == "[     ]");
    CHECK(std::format("[{:.3}]", nul) == "[]");
    CHECK(std::format("[{:5.3}]", nul) == "[     ]");

    // A transparent null routes through the base, so even a dynamic width
    // works today; framed to confirm the trailing field is unshifted.
    CHECK(std::format("{:{}}[{:{}}]{:.{}}", "X", 2, nul, 5, "Yo", 1) ==
          "X [     ]Y");
    CHECK(std::format("{:{}}[{:{}}]{:.{}}", "X", 2, empty, 5, "Yo", 1) ==
          "X [     ]Y");
  }
}

TEST_CASE("Null marker honors fill, align, and static width, framed",
    "[StringViewWrapperTest]") {
  if (true) {
    const auto nul = 0_optsv;

    CHECK(std::format("{:2}[{:?}]{:<2}", "X", nul, "Y") == "X [(null)]Y ");
    CHECK(
        std::format("{:2}[{:10?}]{:<2}", "X", nul, "Y") == "X [(null)    ]Y ");
    CHECK(std::format("{:2}[{:>10?}]{:<2}", "X", nul, "Y") ==
          "X [    (null)]Y ");
    CHECK(std::format("{:2}[{:*^10?}]{:<2}", "X", nul, "Y") ==
          "X [**(null)**]Y ");
  }
}

#pragma endregion
#pragma region Null vs empty

TEST_CASE("Empty-present differs from null under the debug spec",
    "[StringViewWrapperTest]") {
  if (true) {
    const auto empty = ""_optsv; // present, zero-length
    const auto nul = 0_optsv;    // absent

    // Plain: both render empty.
    CHECK(std::format("[{}]", empty) == "[]");
    CHECK(std::format("[{}]", nul) == "[]");

    // Debug: a present empty quotes to "", a null shows the marker.
    CHECK(std::format("[{:?}]", empty) == R"([""])");
    CHECK(std::format("[{:?}]", nul) == "[(null)]");

    // Static width reaches both, padding different content.
    CHECK(std::format("[{:6?}]", empty) == R"([""    ])");
    CHECK(std::format("[{:6?}]", nul) == "[(null)]");
  }
}

// Dynamic width on the null marker, resolved via the synthetic parse-context
// trick (plan_dynamic_format_spec). Auto `{}` claims the arg id from the parse
// context; manual `{n}` reads it from the spec. The framed cases prove the
// claim does not shift a trailing field's arg.
TEST_CASE("Null marker honors DYNAMIC width under the debug spec",
    "[StringViewWrapperTest]") {
  if (true) {
    const auto nul = 0_optsv;

    // Auto-indexed dynamic width, alone, with fill and alignment.
    CHECK(std::format("{:{}?}", nul, 10) == "(null)    ");
    CHECK(std::format("{:>{}?}", nul, 10) == "    (null)");
    CHECK(std::format("{:*^{}?}", nul, 10) == "**(null)**");

    // Manual-indexed dynamic width.
    CHECK(std::format("{0:{1}?}", nul, 10) == "(null)    ");

    // Framed: the trailing field must still read its own arg, proving the
    // marker's arg-id claim did not shift the count. Auto, then manual.
    CHECK(std::format("{:{}}[{:{}?}]{:.{}}", "X", 2, nul, 10, "Yo", 1) ==
          "X [(null)    ]Y");
    CHECK(std::format("{0:{1}}[{2:{3}?}]{4:.{5}}", "X", 2, nul, 10, "Yo", 1) ==
          "X [(null)    ]Y");

    // Code-unit generic.
    const opt_wstring_view wnul{};
    CHECK(std::format(L"{:{}?}", wnul, 10) == L"(null)    ");
  }
}

TEST_CASE("Rvalue value and dereference return the child by value",
    "[StringViewWrapperTest]") {
  // The `&&` overloads hand back a child, not a reference into the temporary.
  static_assert(std::same_as<decltype(std::declval<opt_string_view>().value()),
      opt_string_view>);
  static_assert(std::same_as<decltype(*std::declval<opt_string_view>()),
      opt_string_view>);
  static_assert(
      std::same_as<decltype(std::declval<const opt_string_view&>().value()),
          const opt_string_view&>);

  CHECK(opt_string_view{"abc"}.value() == "abc");
  CHECK(*opt_string_view{"abc"} == "abc");
  CHECK_THROWS_AS(opt_string_view{}.value(), std::bad_optional_access);
}

#pragma endregion
#pragma region Identity

TEST_CASE("Identical means the same address and length",
    "[StringViewWrapperTest]") {
  const std::string text{"abcdef"};
  const std::string twin{"abcdef"};
  const opt_string_view whole{text};

  // The same storage is identical, whether asked of a wrapper or a raw view.
  CHECK(whole.identical(text));
  CHECK(whole.identical(opt_string_view{text}));

  // Equal contents at another address are not.
  CHECK(whole == twin);
  CHECK_FALSE(whole.identical(twin));

  // A prefix shares the address but not the length.
  const auto prefix = std::string_view{text}.substr(0, 3);
  CHECK(prefix.data() == whole.data());
  CHECK_FALSE(whole.identical(prefix));

  // Two nulls are identical. A null and an empty are not.
  CHECK(opt_string_view{}.identical(std::string_view{}));
  CHECK_FALSE(opt_string_view{}.identical(""sv));

  // The static form asks the same of two raw views.
  CHECK(opt_string_view::identical(text, text));
  CHECK_FALSE(opt_string_view::identical(text, twin));
  static_assert(opt_string_view::identical({}, {}));
}

#pragma endregion
#pragma region Comparison

TEST_CASE("Text comparison is noexcept exactly when the conversion is",
    "[StringViewWrapperTest]") {
  // A text source whose conversion to a view is not `noexcept`.
  struct lazy_text {
    operator std::string_view() const { return {}; }
  };

  const opt_string_view whole{"abc"};
  const std::string text{"abc"};
  const lazy_text lazy;
  CHECK(whole == text);

  static_assert(noexcept(whole == "abc"sv));
  static_assert(noexcept(whole <=> "abc"sv));
  static_assert(noexcept(whole == text));
  static_assert(noexcept(whole <=> text));
  static_assert(!noexcept(whole == lazy));
  static_assert(!noexcept(whole <=> lazy));

  // A literal is left unpinned. The pointer constructor of
  // `std::basic_string_view` is `noexcept` in some standard libraries and not
  // in others.
}

#pragma endregion
#pragma region Null strings

// A text source that reports null through its `null` member while converting
// to a view that is empty and not null.
struct null_reporting_text {
  bool is_null{};
  [[nodiscard]] constexpr bool null() const noexcept { return is_null; }
  constexpr operator std::string_view() const noexcept { return ""sv; }
};

TEST_CASE("is_null_string recognizes every kind of null",
    "[StringViewWrapperTest]") {
  // `nullptr` itself.
  static_assert(is_null_string(nullptr));

  // A pointer to characters, const or not, of any character type.
  const char* const null_ptr{};
  char* const null_mutable_ptr{};
  const char16_t* const null_wide_ptr{};
  char buffer[]{"abc"};
  CHECK(is_null_string(null_ptr));
  CHECK(is_null_string(null_mutable_ptr));
  CHECK(is_null_string(null_wide_ptr));
  CHECK_FALSE(is_null_string(static_cast<const char*>(buffer)));
  CHECK_FALSE(is_null_string(static_cast<char*>(buffer)));
  CHECK_FALSE(is_null_string(""));
  CHECK_FALSE(is_null_string(buffer));

  // An object with a `null` member.
  static_assert(is_null_string(opt_string_view{}));
  static_assert(is_null_string(0_csv));
  static_assert(!is_null_string(""_optsv));
  static_assert(!is_null_string("abc"_csv));
  static_assert(is_null_string(null_reporting_text{.is_null = true}));
  static_assert(!is_null_string(null_reporting_text{}));

  // Only a `null` that returns `bool` is asked, and the answer is `noexcept`
  // exactly when that member is.
  struct counting_null {
    int null_count = 1;
    [[nodiscard]] constexpr int null() const noexcept { return null_count; }
  };
  struct throwing_null {
    bool is_null = true;
    [[nodiscard]] constexpr bool null() const { return is_null; }
  };
  static_assert(!is_null_string(counting_null{}));
  static_assert(is_null_string(throwing_null{}));
  static_assert(noexcept(is_null_string(opt_string_view{})));
  static_assert(!noexcept(is_null_string(throwing_null{})));

  // A `std::optional`, whatever it holds.
  static_assert(is_null_string(std::optional<std::string_view>{}));
  static_assert(is_null_string(std::optional<std::string>{}));
  static_assert(!is_null_string(std::optional{"abc"sv}));
  CHECK_FALSE(is_null_string(std::optional{"abc"s}));

  // A `std::basic_string_view`, by its `data`.
  static_assert(is_null_string(std::string_view{}));
  static_assert(is_null_string(std::u32string_view{}));
  static_assert(!is_null_string(""sv));
  static_assert(!is_null_string("abc"sv));

  // A smart pointer to characters.
  CHECK(is_null_string(std::unique_ptr<char[]>{}));
  CHECK(is_null_string(std::shared_ptr<char[]>{}));
  CHECK(is_null_string(std::unique_ptr<const char[]>{}));
  CHECK_FALSE(is_null_string(std::make_unique<char[]>(4)));
  CHECK_FALSE(is_null_string(std::make_shared<char[]>(4)));

  // Nothing else is null, a string that cannot be least of all.
  CHECK_FALSE(is_null_string(std::string{}));
  CHECK_FALSE(is_null_string("abc"s));
  static_assert(!is_null_string(42));
  CHECK_FALSE(is_null_string(std::unique_ptr<int>{}));
}

TEST_CASE("A null string on the right compares as empty",
    "[StringViewWrapperTest]") {
  const char* const null_ptr{};
  const opt_string_view null_view{};
  const opt_string_view empty_view{""};
  const opt_string_view whole{"abc"};

  // A null pointer is never handed to `std::string_view`.
  CHECK(null_view == null_ptr);
  CHECK(empty_view == null_ptr);
  CHECK(whole != null_ptr);
  CHECK(null_ptr == null_view);
  CHECK((whole <=> null_ptr) > 0);
  CHECK((null_view <=> null_ptr) == 0);
  CHECK(0_csv == null_ptr);
  CHECK("abc"_csv != null_ptr);

  // A `null` member is believed over the conversion.
  CHECK(null_view == null_reporting_text{.is_null = true});
  CHECK(empty_view == null_reporting_text{.is_null = true});
  CHECK(whole != null_reporting_text{.is_null = true});
  static_assert(""_optsv == null_reporting_text{.is_null = true});
}

TEST_CASE("Assignment from a null string yields null",
    "[StringViewWrapperTest]") {
  // The source's view is empty but not null, so only its `null` member can say
  // that it is null.
  opt_string_view target{"abc"};
  target = null_reporting_text{.is_null = true};
  CHECK(target.null());

  target = null_reporting_text{};
  CHECK(target.empty());
  CHECK_FALSE(target.null());

  target = 0_csv;
  CHECK(target.null());
}

#pragma endregion

// NOLINTEND(readability-function-cognitive-complexity)
