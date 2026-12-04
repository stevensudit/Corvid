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
#pragma once
#include <concepts>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <optional>
#include <stdexcept>

#include "string_view_wrapper.h"
#include "../meta/crossplatform.h"

namespace corvid {
inline namespace cstringview {

// C-string view
//
// This header defines `basic_cstring_view`, a `std::string_view` that also
// guarantees zero termination, along with its per-character-type aliases
// (`cstring_view`, `wcstring_view`, and so on) and the `_csv` UDL in the
// `literals` namespace. See the class comment below for the rationale
// and invariants.

#pragma region Termination trait

// Whether a view of a `T` is always followed by a terminator, so that it can
// become a `basic_cstring_view` without being checked.
//
// It is true for `std::basic_string`. Another string type opts in by
// specializing it as true, which promises that the character after the last
// one of its view is a terminator whenever the view's `data()` is not null.
template<typename T>
constexpr bool is_terminated_string_v = false;
template<typename CharT, typename Traits, typename Alloc>
constexpr bool
    is_terminated_string_v<std::basic_string<CharT, Traits, Alloc>> = true;

#pragma endregion
#pragma region basic_cstring_view

// String view of a C-style, zero-terminated string.
//
// The purpose of this class is to provide a drop-in replacement for
// `std::string_view` that works seamlessly with functions that have a C string
// interface based on `const char*`. (It also provides a shallow interface into
// `const char*` or a `std::optional` of a `std::string`.)
//
// Unlike using `std::string` for everything, it avoids the overhead of
// copying, and preserves the distinction between `empty` and `null`. This
// makes it suitable for holding the return value from a function like `getenv`
// or passing in a value to a function like `setenv`.
//
// Like a `std::string`, the terminator is not included in the `size` but is
// guaranteed to be there after the last character returned from `c_str` (which
// never returns `nullptr`).
//
// Also like a `std::string`, embedded zeros are permitted. The only guarantee
// is that the character at `size` is a terminator, so a view holding an
// embedded zero reads shorter through `c_str` than `size` reports, just like
// a `std::string` value with embedded zeros cycled through `c_str` and back
// loses length.
//
// Like a `std::string_view`, `data` sometimes returns `nullptr` when `size` is
// 0. When it's not `nullptr`, then (as in `std::string`) the terminator is
// guaranteed because it contains an empty string.
//
// Constructing from a `std::string` or a `const char*` is safe and fast, as
// the termination is guaranteed, but constructing from inputs that include the
// length but don't guarantee termination, like `const char*, size_t` or
// `std::string_view`, is trickier.
//
// The constructor has to be able to confirm that it's terminated, but it can't
// look past the end of the buffer because that's outside the valid range.
// There are no guarantees possible about what's in that byte or even that it
// can be dereferenced. It also amounts to an implicit requirement, which would
// be a questionable design choice here.
//
// The solution in these cases is to require the explicit inclusion of the
// terminator in the length passed in. The constructor can then inspect the
// last character to ensure that it's the terminator, adjusting the length to
// exclude it. If the terminator is not found, the constructor will throw.
//
// Where throwing is unwanted, the constructor from a `std::string_view` takes
// a fallback `basic_cstring_view` as a second argument. That form never
// throws. If the terminator is not found, the fallback becomes the value.
//
// Notes:
//
// Can be explicitly cast from `std::string_view` (with the above proviso about
// including the terminator) and implicitly cast to `std::string_view` (or
// explicitly cast by calling `view`).
//
// The most convenient way to declare a `constexpr cstring_view` is with a
// literal using the `_csv` UDL.
//
// The `substr` and `remove_suffix` functions cannot be supported because they
// would violate the termination invariant. The workaround is to copy to
// `std::string_view` and modify that, instead.
//
// For comparison purposes, `empty` and `null` values are always equivalent. If
// you want to check for an exact match that distinguishes between these two
// states, use `same`.
//
// Both `c_str` and `data` return a pointer such that the range `[foo; foo +
// size()]` is valid. The difference is that, when `null`, a call to `c_str`
// returns an empty, terminated string but `data` returns `nullptr`.
//
// This revanchist implementation is based closely on Andrew Tomazos' wrongly
// rejected ISO WG21 committee proposal.
// http://open-std.org/JTC1/SC22/WG21/docs/papers/2019/p1402r0.pdf
// https://github.com/cplusplus/papers/issues/189
//
// P3655 brought the issue back to life, first as `zstring_view` and then
// renamed to `cstring_view`.
// https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/p3655r6.html
template<typename T = std::string_view>
class basic_cstring_view final
    : public string_view_wrapper<basic_cstring_view<T>,
          typename T::value_type> {
  using base =
      string_view_wrapper<basic_cstring_view<T>, typename T::value_type>;
  static_assert(std::same_as<typename T::traits_type,
                    std::char_traits<typename T::value_type>>,
      "cstring_view honors only the default char_traits");

#pragma region Member types
public:
  using view_t = base::view_t;
  using char_t = view_t::value_type;
  template<typename Alloc>
  using string_t = base::template string_t<Alloc>;
  using size_type = base::size_type;
  using const_pointer = base::const_pointer;
  using base::npos;

#pragma endregion
#pragma region Construction

  // Safe construction.
  //
  // Always works.
  constexpr basic_cstring_view() noexcept = default;
  // Use `= nullptr`, not `= 0`, to avoid ambiguity.
  constexpr basic_cstring_view(std::nullptr_t) noexcept {}
  constexpr basic_cstring_view(std::nullopt_t) noexcept {}

  // From a string type that `is_terminated_string_v` vouches for.
  template<typename S>
  requires is_terminated_string_v<S> && std::convertible_to<const S&, view_t>
  constexpr basic_cstring_view(const S& s) noexcept(noexcept(view_t{s}))
      : base{view_t{s}} {}

  // Allows `nullptr`.
  constexpr basic_cstring_view(const char_t* psz) : base{psz} {}

  // Risky construction.
  //
  // To demonstrate that it's actually terminated, the input must extend so
  // that the last character is a terminator. Otherwise, this is a logic error
  // and we throw.
  constexpr explicit basic_cstring_view(view_t sv) : base{from_sv(sv)} {}
  constexpr explicit basic_cstring_view(const char_t* ps, size_type len)
      : base{from_sv(base::from_ptr(ps, len))} {}
  template<std::contiguous_iterator It, std::sized_sentinel_for<It> End>
  requires std::same_as<std::iter_value_t<It>, char_t> &&
           (!std::convertible_to<End, size_type>)
  constexpr explicit basic_cstring_view(It first, End last)
      : basic_cstring_view{std::to_address(first),
            static_cast<size_type>(last - first)} {}

  // Risky construction with a fallback.
  //
  // The input must extend to include its terminator, as above. When it does
  // not, the view is `fallback` instead, and nothing is thrown.
  constexpr explicit basic_cstring_view(view_t sv,
      basic_cstring_view fallback) noexcept
      : base{from_sv(sv, fallback)} {}

  // Optional as null. Explicit exactly when construction from `U` itself
  // would be, since a risky payload stays risky inside an `optional`.
  template<typename U>
  requires std::is_constructible_v<basic_cstring_view, const U&>
  constexpr explicit(!std::is_convertible_v<const U&, basic_cstring_view>)
      basic_cstring_view(const std::optional<U>& opt)
      : basic_cstring_view{opt.has_value() ? basic_cstring_view{*opt}
                                           : basic_cstring_view{}} {}

#pragma endregion
#pragma region Reslicing

  // Safe because trimming the front keeps the terminator at the end.
  constexpr void remove_prefix(size_type n) { this->sv_.remove_prefix(n); }

  // `remove_suffix` and `substr` are omitted. They would break the termination
  // invariant unless the cut happened to land on the terminator.

#pragma endregion
#pragma region c_str

  // Pointer to a terminated string; never `nullptr`. When `null`, returns an
  // empty, terminated string. (In contrast, `data` returns `nullptr` when
  // `null`.)
  [[nodiscard]] constexpr const_pointer c_str() const noexcept {
    if (const auto p = this->data()) return p;
    static constexpr char_t empty[1]{};
    return empty;
  }

#pragma endregion
#pragma region Helpers
private:
  [[nodiscard]] static constexpr view_t from_sv(view_t sv) {
    // Empty is allowed, but only when null. A non-null empty must include the
    // terminator in its length.
    if (sv.empty()) {
      if (sv.data()) throw std::length_error{"cstring_view len"};
      return sv;
    }

    // Ensure terminator is there, and then exclude it from length.
    if (sv.back()) throw std::invalid_argument{"cstring_view arg"};
    sv.remove_suffix(1);
    return sv;
  }

  // Likewise, but with `fallback` as the result wherever that one throws.
  [[nodiscard]] static constexpr view_t
  from_sv(view_t sv, basic_cstring_view fallback) noexcept {
    if (sv.empty()) return sv.data() ? fallback.view() : sv;
    if (sv.back()) return fallback.view();
    sv.remove_suffix(1);
    return sv;
  }

#pragma endregion
};

// Specialized aliases.
using cstring_view = basic_cstring_view<std::string_view>;
using wcstring_view = basic_cstring_view<std::wstring_view>;
using u8cstring_view = basic_cstring_view<std::u8string_view>;
using u16cstring_view = basic_cstring_view<std::u16string_view>;
using u32cstring_view = basic_cstring_view<std::u32string_view>;

#pragma endregion

} // namespace cstringview
namespace literals {

#pragma region UDL

// basic_cstring_view literals.
//
// A literal carries its terminator at `ps[n]`, so the checked constructor
// never throws here.
// NOLINTBEGIN(bugprone-exception-escape)
consteval cstring_view operator""_csv(const char* ps, size_t n) noexcept {
  return cstring_view{std::string_view{ps, n + 1}};
}
consteval wcstring_view operator""_csv(const wchar_t* ps, size_t n) noexcept {
  return wcstring_view{std::wstring_view{ps, n + 1}};
}
consteval u8cstring_view operator""_csv(const char8_t* ps, size_t n) noexcept {
  return u8cstring_view{std::u8string_view{ps, n + 1}};
}
consteval u16cstring_view
operator""_csv(const char16_t* ps, size_t n) noexcept {
  return u16cstring_view{std::u16string_view{ps, n + 1}};
}
consteval u32cstring_view
operator""_csv(const char32_t* ps, size_t n) noexcept {
  return u32cstring_view{std::u32string_view{ps, n + 1}};
}
// NOLINTEND(bugprone-exception-escape)

// Null literal for `cstring_view` only; must pass 0.
consteval cstring_view operator""_csv(unsigned long long zero_only) {
  if (zero_only) throw std::out_of_range{"cstring_view not zero"};
  return cstring_view{};
}

// Environment variable, viewed in place. A later `setenv` or `putenv`
// invalidates it.
inline cstring_view operator""_env(const char* ps, size_t) noexcept {
  PRAGMA_DIAG(push)
  PRAGMA_IGNORED("-Wdeprecated-declarations")
  PRAGMA_MSVC_IGNORED(4996)
  return std::getenv(ps);
  PRAGMA_DIAG(pop)
}

#pragma endregion

} // namespace literals
} // namespace corvid
