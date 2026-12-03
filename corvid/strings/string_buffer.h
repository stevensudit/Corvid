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
#include <cstddef>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

#include "../meta/concepts.h"

// String buffer
//
// This header defines `string_buffer`, which carries a buffer between a
// string and other code without copying the characters.
//
// It also defines `string_buffer_unowned`, which describes a buffer in the
// same terms and frees nothing.

namespace corvid { inline namespace stringbuffer {

#pragma region string_buffer

// `no_op_delete` is a deleter that frees nothing, for a `std::unique_ptr` that
// does not own what it points at.
struct no_op_delete {
  constexpr void operator()(const void*) const noexcept {}
};

// Fwd.
template<CharType CharT, typename Deleter = std::default_delete<CharT[]>>
struct string_buffer;

// `string_buffer_unowned` is a `string_buffer` that frees nothing, for
// describing a buffer that something else is responsible for.
template<CharType CharT>
using string_buffer_unowned = string_buffer<CharT, no_op_delete>;

// `string_buffer` is a string's buffer outside the string, for handing one to
// a string that adopts it and taking one from a string that gives it up.
//
// `string_size` is the number of characters in use, terminator excluded, and
// `buffer_size` is the number of elements in the allocation. A buffer that
// is not null must have `string_size < buffer_size`, and `buffer_size` must be
// the true size of the allocation. A null `data` means a null string, whatever
// the sizes say.
template<CharType CharT, typename Deleter>
struct string_buffer {
  std::unique_ptr<CharT[], Deleter> data;
  size_t string_size{};
  size_t buffer_size{};

  // A mutable buffer converts to a const one that is freed the same way, and
  // not the other way.
  template<typename U, typename OtherDeleter>
  requires std::same_as<U, const CharT> && (!std::is_const_v<CharT>) &&
           std::convertible_to<Deleter, OtherDeleter>
  // NOLINTBEGIN(google-explicit-constructor)
  [[nodiscard]] constexpr
  operator string_buffer<U, OtherDeleter>() && noexcept {
    return {std::move(data), string_size, buffer_size};
  }
  // NOLINTEND(google-explicit-constructor)

  // Give up the allocation, returning the same buffer as one that frees
  // nothing.
  //
  // This buffer is left null.
  [[nodiscard]] constexpr string_buffer_unowned<CharT> release() noexcept {
    return {.data{data.release()},
        .string_size = string_size,
        .buffer_size = buffer_size};
  }

  auto text() { return std::span{data.get(), string_size}; }
  auto buffer() { return std::span{data.get(), buffer_size}; }
};

#pragma endregion

}} // namespace corvid::stringbuffer
