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

// String buffer
//
// This header defines `string_buffer`, which carries a buffer between a
// string and other code without copying the characters.

namespace corvid { inline namespace stringbuffer {

#pragma region string_buffer

// `string_buffer` is a string's buffer outside the string, for handing one to
// a string that adopts it and taking one from a string that gives it up.
//
// `string_size` is the number of characters in use, terminator excluded, and
// `buffer_size` is the number of elements in the allocation. A buffer that
// is not null must have `string_size < buffer_size`, and `buffer_size` must be
// the true size of the allocation. A null `data` means a null string, whatever
// the sizes say.
template<typename T, typename Deleter = std::default_delete<T[]>>
struct string_buffer {
  std::unique_ptr<T[], Deleter> data;
  size_t string_size{};
  size_t buffer_size{};

  // A mutable buffer converts to a const one, and not the other way.
  template<typename U>
  requires std::same_as<U, const T> && (!std::is_const_v<T>)
  // NOLINTNEXTLINE(google-explicit-constructor)
  [[nodiscard]] constexpr operator string_buffer<U>() && noexcept {
    return {std::unique_ptr<U[]>{data.release()}, string_size, buffer_size};
  }

  auto text() { return std::span{data.get(), string_size}; }
  auto buffer() { return std::span{data.get(), buffer_size}; }
};

#pragma endregion

}} // namespace corvid::stringbuffer
