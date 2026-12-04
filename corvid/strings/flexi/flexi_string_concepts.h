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
#include <cstdint>
#include <type_traits>

#include "../../meta/concepts.h"

#include "flexi_string_policy.h"

// Flexi string concepts
//
// This header declares `basic_flexi_string` without defining it, and defines
// what can be said about a string without its definition: the `flexi_string`
// and `readonly_string` aliases, the states that a string can be in, and the
// concepts that name the two families.

namespace corvid { inline namespace flexistring {

#pragma region string_ownership

// The state of a string, which says where its characters are and whether the
// string borrows them.
//
// These are the five states that the `basic_flexi_string` comment describes,
// and `ownership` returns the current one. A `flexi_string` is never in
// either of the borrowing states.
enum class string_ownership : uint8_t {
  null_ptr,
  static_borrow,
  unchecked_borrow,
  inline_buffer,
  dynamic_buffer
};

namespace implementation {

// Which promise a borrow comes with.
enum class borrow_type : uint8_t { unchecked_borrow, static_borrow };

} // namespace implementation

#pragma endregion
#pragma region Forward declarations

template<CharType CharT,
    flexi_string_policy Policy = flexi_string_policy::basic>
class basic_flexi_string;

using flexi_string = basic_flexi_string<char>;
using readonly_string = basic_flexi_string<const char>;

#pragma endregion
#pragma region Traits

namespace details {

// The character type of a `basic_flexi_string`, const included.
//
// Any other type has none.
template<typename T>
struct flexi_string_char {};
template<CharType CharT, flexi_string_policy Policy>
struct flexi_string_char<basic_flexi_string<CharT, Policy>> {
  using type = CharT;
};

} // namespace details

// Whether `T` is a mutable string over `CharT` or a read-only one, under any
// policy.
//
// Both look through cv-qualifiers and references, and both take the
// unqualified character type.
template<typename T, typename CharT>
concept FlexiStringOf = CharType<CharT> && requires {
  requires std::same_as<
      typename details::flexi_string_char<std::remove_cvref_t<T>>::type,
      CharT>;
};
template<typename T, typename CharT>
concept ReadOnlyStringOf = CharType<CharT> && requires {
  requires std::same_as<
      typename details::flexi_string_char<std::remove_cvref_t<T>>::type,
      const CharT>;
};

// Whether `T` is a mutable string over `char` or a read-only one, under any
// policy.
//
// Allows templated code to take `const FlexiString auto&` where it would have
// taken `const flexi_string&`.
template<typename T>
concept FlexiString = FlexiStringOf<T, char>;
template<typename T>
concept ReadOnlyString = ReadOnlyStringOf<T, char>;

// Whether `T` is a string of either family, over any character type.
template<typename T>
concept AnyFlexiString = requires {
  typename details::flexi_string_char<std::remove_cvref_t<T>>::type;
};

#pragma endregion

}} // namespace corvid::flexistring
