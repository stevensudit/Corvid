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
#include <cassert>
#include <concepts>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#include "cstring_view.h"
#include "../meta/concepts.h"
#include "../meta/deleters.h"

// String buffer
//
// This header defines `string_buffer`, which carries a buffer between a
// string and other code without copying the characters.
//
// It also defines `string_buffer_unowned`, which describes a buffer in the
// same terms and frees nothing.

namespace corvid { inline namespace stringbuffer {

#pragma region string_buffer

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

  using view_t = std::basic_string_view<std::remove_const_t<CharT>>;
  using cview_t = basic_cstring_view<view_t>;
  using span_t = std::span<CharT>;
  using unowned_t = string_buffer_unowned<CharT>;
  static constexpr bool is_mutable = !std::is_const_v<CharT>;
  static constexpr bool is_default_deleter =
      std::same_as<Deleter, std::default_delete<CharT[]>>;

  // A mutable buffer converts to a const one that is freed the same way, and
  // not the other way.
  template<typename U, typename OtherDeleter>
  requires std::same_as<U, const CharT> && (is_mutable) &&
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
  [[nodiscard]] constexpr unowned_t release() noexcept {
    return {.data{data.release()},
        .string_size = string_size,
        .buffer_size = buffer_size};
  }

  // Make a buffer with room for `capacity` characters and a terminator.
  //
  // Nothing in it is initialized, and its `string_size` is 0. With `text`, it
  // holds a terminated copy of `text`, whose size must not exceed `capacity`.
  [[nodiscard]] static constexpr string_buffer make(size_t capacity)
  requires(is_mutable && is_default_deleter)
  {
    return {.data{std::make_unique_for_overwrite<CharT[]>(capacity + 1)},
        .string_size = 0,
        .buffer_size = capacity + 1};
  }
  [[nodiscard]] static constexpr string_buffer
  make(size_t capacity, view_t text)
  requires(is_mutable && is_default_deleter)
  {
    return make(capacity).overwrite(text);
  }

  // Take responsibility for the allocation that `unowned` describes,
  // returning the same buffer as one that frees it.
  //
  // The allocation must be one that `Deleter` can free, and nothing else may
  // free it.
  [[nodiscard]] static constexpr string_buffer adopt(
      unowned_t&& unowned) noexcept {
    return {.data{unowned.data.release()},
        .string_size = unowned.string_size,
        .buffer_size = unowned.buffer_size};
  }

  // `overwrite` replaces the text with the characters that `write` produces,
  // and terminates it.
  //
  // `write` is handed all the room the buffer has for characters, none of
  // which is initialized, and returns how many it produced. The call returns
  // the buffer, as an rvalue when called on one.
  constexpr string_buffer& overwrite(InvocableR<size_t, span_t> auto&& write) &
  requires(is_mutable)
  {
    assert(buffer_size);
    set_size(write(std::span(data.get(), buffer_size - 1)));
    return *this;
  }
  constexpr string_buffer&&
  overwrite(InvocableR<size_t, span_t> auto&& write) &&
  requires(is_mutable)
  {
    return std::move(overwrite(write));
  }

  // Replace the text with a copy of `text`, and terminate it.
  //
  // The size of `text` must be less than `buffer_size`.
  constexpr string_buffer& overwrite(view_t text) &
  requires(is_mutable)
  {
    return overwrite([&](span_t room) {
      const auto to = room.first(text.size());
      return text.copy(to.data(), to.size());
    });
  }
  constexpr string_buffer&& overwrite(view_t text) &&
  requires(is_mutable)
  {
    return std::move(overwrite(text));
  }

  constexpr void set_size(size_t new_size)
  requires(is_mutable)
  {
    assert(new_size < buffer_size);
    string_size = new_size;
    data[string_size] = {};
  }

  // Whether the buffer is null, which is how it holds a null string.
  [[nodiscard]] constexpr bool null() const noexcept { return !data; }

  // The text, as a view, which is null when the buffer is.
  // NOLINTBEGIN(google-explicit-constructor)
  [[nodiscard]] constexpr operator view_t() const noexcept {
    if (!data) return {};
    return {data.get(), string_size};
  }
  // NOLINTEND(google-explicit-constructor)

  // The text, as a view that promises a terminator.
  //
  // The view is null when the text is not terminated, which a mutable buffer
  // need not be, and when the buffer is null.
  [[nodiscard]] constexpr cview_t c_view() const noexcept {
    if (!data) return {};
    assert(string_size < buffer_size);
    return cview_t{view_t(data.get(), string_size + 1), {}};
  }

  [[nodiscard]] constexpr auto text() noexcept {
    return std::span(data.get(), string_size);
  }
  [[nodiscard]] constexpr auto buffer() noexcept {
    return std::span(data.get(), buffer_size);
  }
};

#pragma endregion

}} // namespace corvid::stringbuffer
