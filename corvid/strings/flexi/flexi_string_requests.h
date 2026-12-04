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
#include <cstddef>
#include <string>
#include <string_view>
#include <type_traits>

#include "../cstring_view.h"
#include "../../meta/concepts.h"

#include "flexi_string_policy.h"
#include "flexi_string_concepts.h"

// Flexi string requests
//
// This header defines the functions whose results ask a string for something
// other than a copy of a source. `borrow_static` and `borrow_unchecked`
// ask a `readonly_string` to borrow, and `reserve_capacity` asks a
// `flexi_string` constructor for an empty string with room to grow:
//
//   readonly_string key{borrow_unchecked(line)};
//   flexi_string s{reserve_capacity(256)};

namespace corvid { inline namespace flexistring {

#pragma region Borrowing

namespace implementation {

// The text that `borrow_static` returns, which a `readonly_string` may share
// forever.
template<CharType CharT>
struct static_borrow {
  basic_cstring_view<std::basic_string_view<CharT>> text;
};

// The text that `borrow_unchecked` returns, which a `readonly_string` may
// point at for as long as the caller keeps it alive and terminated.
template<CharType CharT>
struct unchecked_borrow {
  basic_cstring_view<std::basic_string_view<CharT>> text;
};

} // namespace implementation

// `borrow_static` asks a `readonly_string` to share `source` without copying
// it, on the caller's promise that the characters never change and outlive
// every copy of the string.
//
// The source must be terminated, so a `std::basic_string_view` is not
// accepted. A null source gives a null string. An rvalue string is rejected,
// because the borrow would dangle at once.
//
//   m.emplace(borrow_static(interned_name), value);
template<CharType CharT>
[[nodiscard]] constexpr implementation::static_borrow<CharT>
borrow_static(const CharT* source) {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT>
[[nodiscard]] constexpr implementation::static_borrow<CharT> borrow_static(
    basic_cstring_view<std::basic_string_view<CharT>> source) noexcept {
  return {source};
}
template<CharType CharT, typename Alloc>
[[nodiscard]] constexpr implementation::static_borrow<CharT>
borrow_static(const std::basic_string<CharT, std::char_traits<CharT>, Alloc>&
        source) noexcept {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT, typename Alloc>
void borrow_static(
    std::basic_string<CharT, std::char_traits<CharT>, Alloc>&&) = delete;
template<CharType CharT, flexi_string_policy Policy>
[[nodiscard]] constexpr implementation::static_borrow<
    std::remove_const_t<CharT>>
borrow_static(const basic_flexi_string<CharT, Policy>& source) noexcept {
  return {source.c_view()};
}
template<CharType CharT, flexi_string_policy Policy>
void borrow_static(basic_flexi_string<CharT, Policy>&&) = delete;

// `borrow_unchecked` asks a `readonly_string` to point at `source` without
// copying it, with no durable commitment about how long it lives.
//
// The caller must keep the characters alive, in place, and terminated for as
// long as that one string holds the borrow. A copy of the string makes a copy
// of the characters, so the Unchecked borrow does not spread. Despite the
// difference in semantics, the sources accepted are the same as those of
// `borrow_static`.
//
//   readonly_string key{borrow_unchecked(line)};
//
// Do not borrow from a `flexi_string` or `readonly_string` that holds its
// value in its inline buffer. Moving or swapping that string moves the
// characters with it, which leaves the borrow dangling. Call
// `stabilize_address` on the source first, so that the value is in a dynamic
// buffer, which keeps its address through a move or a swap:
//
//   readonly_string key{borrow_unchecked(name.stabilize_address())};
template<CharType CharT>
[[nodiscard]] constexpr implementation::unchecked_borrow<CharT>
borrow_unchecked(const CharT* source) {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT>
[[nodiscard]] constexpr implementation::unchecked_borrow<CharT>
borrow_unchecked(
    basic_cstring_view<std::basic_string_view<CharT>> source) noexcept {
  return {source};
}
template<CharType CharT, typename Alloc>
[[nodiscard]] constexpr implementation::unchecked_borrow<CharT>
borrow_unchecked(const std::basic_string<CharT, std::char_traits<CharT>,
    Alloc>& source) noexcept {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT, typename Alloc>
void borrow_unchecked(
    std::basic_string<CharT, std::char_traits<CharT>, Alloc>&&) = delete;
template<CharType CharT, flexi_string_policy Policy>
[[nodiscard]] constexpr implementation::unchecked_borrow<
    std::remove_const_t<CharT>>
borrow_unchecked(const basic_flexi_string<CharT, Policy>& source) noexcept {
  return {source.c_view()};
}
template<CharType CharT, flexi_string_policy Policy>
void borrow_unchecked(basic_flexi_string<CharT, Policy>&&) = delete;

#pragma endregion
#pragma region reserve_capacity

namespace implementation {

// What `reserve_capacity` returns.
struct capacity_request {
  size_t capacity{};
};

} // namespace implementation

// `reserve_capacity` asks a `flexi_string` constructor for an empty string
// with room for `capacity` characters, as default construction followed by
// `reserve` would give.
//
//   flexi_string s{reserve_capacity(256)};
[[nodiscard]] constexpr implementation::capacity_request reserve_capacity(
    size_t capacity) noexcept {
  return {capacity};
}

#pragma endregion

}} // namespace corvid::flexistring
