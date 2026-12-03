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
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "flexi_string_concepts.h"
#include "../string_buffer.h"
#include "../../meta/concepts.h"

// Flexi string storage
//
// This header defines `flexi_string_storage`, the layout of a
// `basic_flexi_string` under the default storage policy.

namespace corvid { inline namespace flexistring { namespace implementation {

#pragma region Storage

// `flexi_string_storage` is the representation of a string under the default
// storage policy.
//
// It holds a pointer, a size, and a union of the capacity with the inline
// buffer.
//
// It answers questions about the state and moves between states. It never
// allocates, frees or checks, and it is the only code that names the fields.
//
// It is a representation and not an owner, which is a deliberate departure
// from resource acquisition is initialization (RAII). Its destructor frees
// nothing, and a state that it leaves is forgotten, not released. The
// `basic_flexi_string` that holds it owns the buffer and frees it, whatever
// the representation.
//
// The pointer is null for a null string and points at `buf_` in inline mode.
// Otherwise `cap_` is 0 for a Static borrow, 1 for an Unchecked one, and the
// capacity of an owned buffer, which is therefore at least 2.
template<CharType CharT, size_t InlineCapacity>
class flexi_string_storage {
  static constexpr size_t static_borrow_flag = 0;
  static constexpr size_t unchecked_borrow_flag = 1;

public:
  using value_type = std::remove_const_t<CharT>;
  using traits_type = std::char_traits<value_type>;
  using view_t = std::basic_string_view<value_type>;
  using buffer_t = string_buffer<CharT>;
  using unowned_buffer_t = string_buffer_unowned<CharT>;

  constexpr flexi_string_storage() noexcept : cap_{} {}

  flexi_string_storage(const flexi_string_storage&) = delete;
  flexi_string_storage& operator=(const flexi_string_storage&) = delete;

  // The smallest capacity an owned buffer can have.
  static constexpr size_t min_owned_capacity = 2;

#pragma region Queries

  [[nodiscard]] constexpr bool is_null() const noexcept { return !ptr_; }
  [[nodiscard]] constexpr bool is_inline() const noexcept {
    return (ptr_ == buf_);
  }
  [[nodiscard]] constexpr bool is_owned() const noexcept {
    return ptr_ && !is_inline() && (cap_ >= min_owned_capacity);
  }
  [[nodiscard]] constexpr bool is_static() const noexcept {
    return ptr_ && !is_inline() && (cap_ == static_borrow_flag);
  }
  [[nodiscard]] constexpr bool is_unchecked() const noexcept {
    return ptr_ && !is_inline() && (cap_ == unchecked_borrow_flag);
  }
  [[nodiscard]] constexpr bool is_borrowed() const noexcept {
    return ptr_ && !is_inline() && (cap_ < min_owned_capacity);
  }

  [[nodiscard]] constexpr string_ownership ownership() const noexcept {
    if (!ptr_) return string_ownership::null_ptr;
    if (is_inline()) return string_ownership::inline_buffer;
    if (cap_ == static_borrow_flag) return string_ownership::static_borrow;
    if (cap_ == unchecked_borrow_flag)
      return string_ownership::unchecked_borrow;
    return string_ownership::dynamic_buffer;
  }

  [[nodiscard]] constexpr CharT* data() const noexcept { return ptr_; }
  [[nodiscard]] constexpr size_t size() const noexcept { return size_; }

  // The characters, as a span and as a view, each of which has a null
  // `data()` for a null string.
  [[nodiscard]] constexpr std::span<CharT> span() const noexcept {
    return std::span<CharT>(ptr_, size_);
  }
  [[nodiscard]] constexpr view_t view() const noexcept {
    return view_t(ptr_, size_);
  }
  [[nodiscard]] constexpr size_t capacity() const noexcept {
    if (is_null()) return 0;
    if (is_inline()) return InlineCapacity;
    return is_owned() ? cap_ : size_;
  }

  // The dynamic buffer of a string that owns one.
  [[nodiscard]] constexpr unowned_buffer_t owned_buffer() const noexcept {
    assert(is_owned());
    return {.data{ptr_}, .string_size = size_, .buffer_size = cap_ + 1};
  }

#pragma endregion
#pragma region Transitions

  constexpr void become_null() noexcept {
    ptr_ = nullptr;
    size_ = 0;
    cap_ = 0;
  }

  // Enter inline mode with `size` characters, returning the buffer for the
  // caller to fill and terminate.
  //
  // The characters of a string that was already inline are left as they were.
  constexpr value_type* become_inline(size_t size) noexcept {
    assert(size <= InlineCapacity);
    if (!is_inline()) {
      // A constant must have every element initialized, and assigning by
      // index is what makes `buf_` the active member.
      if consteval {
        for (size_t ndx = 0; ndx <= InlineCapacity; ++ndx)
          buf_[ndx] = value_type{};
      }
      ptr_ = buf_;
    }
    size_ = size;
    return buf_;
  }

  // Own `buffer`, which must have room for `min_owned_capacity` characters
  // and a terminator.
  constexpr void become_owned(unowned_buffer_t&& buffer) noexcept {
    assert(buffer.data && (buffer.string_size < buffer.buffer_size) &&
           (buffer.buffer_size > min_owned_capacity));
    ptr_ = buffer.data.get();
    size_ = buffer.string_size;
    cap_ = buffer.buffer_size - 1;
  }

  // Borrow `text`, under the promise that `borrow` names.
  //
  // A null `text` gives a null string, and its `size` must be 0.
  constexpr void become_borrowed(const value_type* text, size_t size,
      borrow_type borrow) noexcept
  requires std::is_const_v<CharT>
  {
    assert(text || !size);
    if (!text) {
      become_null();
      return;
    }
    ptr_ = text;
    size_ = size;
    cap_ = (borrow == borrow_type::static_borrow)
               ? static_borrow_flag
               : unchecked_borrow_flag;
  }

  // Change the size of a string that is inline or owned.
  //
  // The caller writes the terminator.
  constexpr void set_size(size_t size) noexcept
  requires(!std::is_const_v<CharT>)
  {
    assert(size <= capacity());
    size_ = size;
  }

  // Take the state of `other`, which is left null.
  //
  // A value in the inline buffer of `other` is copied to this one, and
  // anything else keeps its address. Whatever this storage held is forgotten,
  // not freed.
  template<CharType OtherCharT>
  constexpr void
  take(flexi_string_storage<OtherCharT, InlineCapacity>& other) noexcept {
    if (other.is_null()) {
      become_null();
    } else if (other.is_inline()) {
      const auto size = other.size();
      traits_type::copy(become_inline(size), other.data(), size + 1);
    } else if (other.is_owned()) {
      become_owned(other.owned_buffer());
    } else {
      if constexpr (std::is_const_v<CharT>)
        become_borrowed(other.data(), other.size(),
            other.is_static()
                ? borrow_type::static_borrow
                : borrow_type::unchecked_borrow);
    }
    other.become_null();
  }

#pragma endregion
private:
  CharT* ptr_{};
  size_t size_{};
  union {
    size_t cap_;
    value_type buf_[InlineCapacity + 1];
  };
};

#pragma endregion

}}} // namespace corvid::flexistring::implementation
