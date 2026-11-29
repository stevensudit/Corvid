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

#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>

#include "corvid/containers/utils/interval.h"

// Helpers for the typed string tests, which run each test once per character
// type.

namespace corvid::tests {

// Pick the literal whose character type is `CharT`.
template<typename CharT, size_t N>
[[nodiscard]] constexpr auto& pick_literal(const char (&narrow)[N],
    const char16_t (&utf16)[N], const char32_t (&utf32)[N]) {
  return std::get<const CharT(&)[N]>(std::tie(narrow, utf16, utf32));
}

// A string literal in the character type `CharT`.
#define TXT_AS(CharT, text)                                                   \
  corvid::tests::pick_literal<CharT>(text, u##text, U##text)

// View every character of a literal, embedded zeros included.
template<typename CharT, size_t N>
[[nodiscard]] constexpr std::basic_string_view<CharT>
whole(const CharT (&text)[N]) {
  return std::basic_string_view<CharT>(text, N - 1);
}

// Make text of `count` characters, cycling through the lowercase alphabet.
template<typename CharT>
[[nodiscard]] constexpr std::basic_string<CharT> make_text(size_t count) {
  std::basic_string<CharT> text;
  for (const auto ndx : iota(count))
    text.push_back(static_cast<CharT>('a' + (ndx % 26)));
  return text;
}

// Sizes on both sides of every inline capacity in use: 3, 7, 15, 22, 23 and
// 31 characters.
constexpr auto boundary_counts = std::to_array<size_t>({0, 1, 2, 3, 4, 5, 6, 7,
    8, 9, 14, 15, 16, 17, 21, 22, 23, 24, 25, 30, 31, 32, 33, 100, 1000});

// A source that is not a string but converts to a view.
template<typename CharT>
struct viewable {
  std::basic_string_view<CharT> text;

  // NOLINTNEXTLINE(google-explicit-constructor)
  constexpr operator std::basic_string_view<CharT>() const { return text; }
};

} // namespace corvid::tests
