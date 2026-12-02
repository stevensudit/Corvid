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
#include <algorithm>
#include <cassert>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <initializer_list>
#include <ios>
#include <istream>
#include <iterator>
#include <limits>
#include <locale>
#include <memory>
#include <new>
#include <optional>
#include <ostream>
#include <ranges>
#include <span>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "cstring_view.h"
#include "opt_string_view.h"
#include "string_view_wrapper.h"
#include "../meta/concepts.h"
#include "../meta/crossplatform.h"
#include "../meta/formatting.h"
#include "../meta/storage_policy.h"

// Flexi string
//
// This header defines `basic_flexi_string`, a `std::string` alternative that
// differs from it mainly in how memory is handled. One class template gives
// two families of types:
//
// - `flexi_string` is a mutable string with the `std::string` interface.
// - `readonly_string` is a string whose characters cannot be edited through
//   it, but which can be reassigned. It can own its buffer, or borrow one.
//
// The design, with the reasons for every rule, is in "flexi_string_design.md".
// The headline features follow.
//
// A move transfers the buffer. The target has the same `data()` and capacity
// that the source had, unless the value was in the source's inline buffer, and
// the source is left null:
//
//   flexi_string a{"a value too long for the inline buffer"};
//   const auto* p = a.data();
//   flexi_string b{std::move(a)};  // b.data() == p, and a.null()
//
// A `readonly_string` borrows only when the call site says so. A literal, or
// anything passed to `borrow_static`, is shared by every copy. Something
// passed to `borrow_unchecked` is borrowed by that one string, and a copy of
// it owns its characters:
//
//   std::map<readonly_string, int> m;
//   m.emplace("no buffer is allocated for this key"_rs, 1);
//   readonly_string key{borrow_unchecked(line)};
//   m.emplace(key, 2);  // the stored key is an owned copy
//
// Null is a state of its own, distinct from empty, as in `cstring_view`:
//
//   flexi_string s;       // s.null(), and s.data() is nullptr
//   s.clear();            // empty, and no longer null
//
// The buffer can be handed out and in as a `string_buffer`:
//
//   auto buffer = s.detach();        // s becomes null, and nothing was copied
//   readonly_string ro{std::move(buffer)};
//
// A `flexi_string` can be resized without initializing what is exposed, for
// use as a buffer that something else fills:
//
//   s.resize_uninitialized(s.capacity());
//   s.resize_uninitialized(fill(s.data(), s.size()));

namespace corvid {
inline namespace flexistring {

#pragma region flexi_string_policy

// What a string does when a value does not fit the storage its policy permits.
enum class string_overflow : uint8_t { grow, raise, terminate };

// `flexi_string_policy` is the set of choices that make one specialization of
// `basic_flexi_string` differ from another.
//
// `storage` is where the string may keep its value. `inline_size` is the size
// of the inline buffer in bytes, terminator included, so that one default
// serves every character type. `overflow` is what happens to a value that the
// permitted storage cannot hold.
struct flexi_string_policy {
  storage_policy storage = storage_policy::inline_or_dynamic;
  size_t inline_size = 16;
  string_overflow overflow = string_overflow::grow;

  friend constexpr bool
  operator==(const flexi_string_policy&, const flexi_string_policy&) = default;

  // The default policy, defined after the class.
  static const flexi_string_policy basic;
};

inline constexpr flexi_string_policy flexi_string_policy::basic{};

#pragma endregion
#pragma region string_ownership

// The state of a string, which says where its characters are and whether the
// string owns them.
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

#pragma endregion
#pragma region Forward declarations

template<typename CharT,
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
template<typename CharT, flexi_string_policy Policy>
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

// The same for `char`, so that templated code can take `const FlexiString
// auto&` where it would have taken `const flexi_string&`.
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
#pragma region string_buffer

// `string_buffer` is a string's buffer outside the string, for handing one in
// through `attach` and taking one out through `detach`.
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
#pragma region Borrowing

namespace details {

// Which promise a borrow comes with.
enum class borrow_type : uint8_t { unchecked_borrow, static_borrow };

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

} // namespace details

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
[[nodiscard]] constexpr details::static_borrow<CharT>
borrow_static(const CharT* source) {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT>
[[nodiscard]] constexpr details::static_borrow<CharT> borrow_static(
    basic_cstring_view<std::basic_string_view<CharT>> source) noexcept {
  return {source};
}
template<CharType CharT, typename Alloc>
[[nodiscard]] constexpr details::static_borrow<CharT>
borrow_static(const std::basic_string<CharT, std::char_traits<CharT>, Alloc>&
        source) noexcept {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT, typename Alloc>
void borrow_static(
    std::basic_string<CharT, std::char_traits<CharT>, Alloc>&&) = delete;
template<typename CharT, flexi_string_policy Policy>
[[nodiscard]] constexpr details::static_borrow<std::remove_const_t<CharT>>
borrow_static(const basic_flexi_string<CharT, Policy>& source) noexcept {
  return {source.c_view()};
}
template<typename CharT, flexi_string_policy Policy>
void borrow_static(basic_flexi_string<CharT, Policy>&&) = delete;

// `borrow_unchecked` asks a `readonly_string` to point at `source` without
// copying it, with no durable commitment about how long it lives.
//
// The caller must keep the characters alive, in place, and terminated for as
// long as that one string holds the borrow. A copy of the string owns its
// characters, so the borrow does not spread. The sources accepted are those
// of `borrow_static`.
//
//   readonly_string key{borrow_unchecked(line)};
template<CharType CharT>
[[nodiscard]] constexpr details::unchecked_borrow<CharT>
borrow_unchecked(const CharT* source) {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT>
[[nodiscard]] constexpr details::unchecked_borrow<CharT> borrow_unchecked(
    basic_cstring_view<std::basic_string_view<CharT>> source) noexcept {
  return {source};
}
template<CharType CharT, typename Alloc>
[[nodiscard]] constexpr details::unchecked_borrow<CharT> borrow_unchecked(
    const std::basic_string<CharT, std::char_traits<CharT>, Alloc>&
        source) noexcept {
  return {basic_cstring_view<std::basic_string_view<CharT>>{source}};
}
template<CharType CharT, typename Alloc>
void borrow_unchecked(
    std::basic_string<CharT, std::char_traits<CharT>, Alloc>&&) = delete;
template<typename CharT, flexi_string_policy Policy>
[[nodiscard]] constexpr details::unchecked_borrow<std::remove_const_t<CharT>>
borrow_unchecked(const basic_flexi_string<CharT, Policy>& source) noexcept {
  return {source.c_view()};
}
template<typename CharT, flexi_string_policy Policy>
void borrow_unchecked(basic_flexi_string<CharT, Policy>&&) = delete;

#pragma endregion
#pragma region reserve_capacity

namespace details {

// What `reserve_capacity` returns.
struct capacity_request {
  size_t capacity{};
};

} // namespace details

// `reserve_capacity` asks a `flexi_string` constructor for an empty string
// with room for `capacity` characters, as default construction followed by
// `reserve` would give.
//
//   flexi_string s{reserve_capacity(256)};
[[nodiscard]] constexpr details::capacity_request reserve_capacity(
    size_t capacity) noexcept {
  return {capacity};
}

#pragma endregion
#pragma region Storage

namespace details {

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
template<typename CharT, size_t InlineCapacity>
class flexi_string_storage {
  static constexpr size_t static_borrow_flag = 0;
  static constexpr size_t unchecked_borrow_flag = 1;

public:
  using value_type = std::remove_const_t<CharT>;
  using traits_type = std::char_traits<value_type>;
  using view_t = std::basic_string_view<value_type>;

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

  // Own `buffer`, which holds `size` characters and has room for `capacity`
  // of them, plus the terminator.
  constexpr void
  become_owned(CharT* buffer, size_t size, size_t capacity) noexcept {
    assert(buffer && (size <= capacity) && (capacity >= min_owned_capacity));
    ptr_ = buffer;
    size_ = size;
    cap_ = capacity;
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
  template<typename OtherCharT>
  constexpr void
  take(flexi_string_storage<OtherCharT, InlineCapacity>& other) noexcept {
    if (other.is_null()) {
      become_null();
    } else if (other.is_inline()) {
      const auto size = other.size();
      traits_type::copy(become_inline(size), other.data(), size + 1);
    } else if (other.is_owned()) {
      become_owned(other.data(), other.size(), other.capacity());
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

} // namespace details

#pragma endregion
#pragma region basic_flexi_string

// `basic_flexi_string` is a string that owns its characters, and in its
// read-only family can also borrow them.
//
// A const-qualified `CharT` selects the read-only family, in the way that
// `std::span<const T>` relates to `std::span<T>`. The two families are
// unrelated types. `flexi_string` is `basic_flexi_string<char>` and
// `readonly_string` is `basic_flexi_string<const char>`.
//
// Every string is in one of five states, and a `flexi_string` is only ever in
// the first three:
//
// - A Null string has no buffer at all. This is the default-constructed and
//   the moved-from state. It behaves as empty, except that `data()` is
//   `nullptr`.
// - An Inline string keeps its characters inside the object.
// - An Owned string keeps them in a dynamic buffer that it frees.
// - A Static string borrows a buffer promised to outlive every copy and
//   never change. A copy shares it.
// - An Unchecked string borrows with no promise. A copy owns its characters,
//   and a move keeps the borrow.
//
// A string uses its inline buffer for a new value only when the string is null
// or already inline. A value held anywhere else keeps the string out of inline
// mode until it becomes null, is moved onto, or is asked to `shrink_to_fit`.
// The promise this buys is that such a value keeps its address when the
// string is moved.
//
// A `readonly_string` never writes to a buffer it already holds. Assigning it
// a value that it must own always allocates a fresh buffer, unless the value
// fits the inline buffer and the rule above allows it.
//
// If a member throws, the string is unchanged.
template<typename CharT, flexi_string_policy Policy>
class basic_flexi_string {
  static_assert(CharType<std::remove_const_t<CharT>>,
      "the character type must be a CharType, const-qualified or not");
  static_assert(Policy.storage == storage_policy::inline_or_dynamic,
      "only the inline-or-dynamic storage policy is implemented");
  static_assert(Policy.overflow == string_overflow::grow,
      "only the growing overflow policy is implemented");
  static_assert(Policy.inline_size % sizeof(CharT) == 0,
      "the inline buffer size must be a multiple of the character size");
  static_assert(Policy.inline_size >= sizeof(size_t),
      "the inline buffer cannot be smaller than the capacity it overlaps");

#pragma region Types
public:
  using value_type = std::remove_const_t<CharT>;
  using traits_type = std::char_traits<value_type>;
  using view_t = std::basic_string_view<value_type>;
  using cview_t = basic_cstring_view<view_t>;
  using oview_t = basic_opt_string_view<void, value_type>;

  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using reference = CharT&;
  using const_reference = const value_type&;
  using pointer = CharT*;
  using const_pointer = const value_type*;
  using iterator = CharT*;
  using const_iterator = const value_type*;
  using reverse_iterator = std::reverse_iterator<iterator>;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;
  static constexpr size_t npos = view_t::npos;

  // Whether this is the read-only family.
  static constexpr bool is_readonly = std::is_const_v<CharT>;

  // The two families under this policy.
  using mutable_t = basic_flexi_string<value_type, Policy>;
  using readonly_t = basic_flexi_string<const value_type, Policy>;

  // The number of characters the inline buffer holds, terminator excluded.
  static constexpr size_t inline_buffer_capacity =
      (Policy.inline_size / sizeof(value_type)) - 1;

private:
  using storage_t =
      details::flexi_string_storage<CharT, inline_buffer_capacity>;
  static_assert(storage_t::min_owned_capacity <= inline_buffer_capacity + 1,
      "a buffer too small to be owned must fit the inline buffer");

  // Private access between the two families and between policies.
  template<typename OtherCharT, flexi_string_policy OtherPolicy>
  friend class basic_flexi_string;

#pragma endregion
#pragma region Construction
public:
  // Null.
  constexpr basic_flexi_string() noexcept = default;
  constexpr explicit basic_flexi_string(std::nullptr_t) noexcept {}

  // Implicit conversion from `nullptr` is rejected, and so is any use of a
  // literal 0 as a null pointer. Without these, either would reach the
  // constructor from a pointer. Each is a template so that it matches its
  // argument exactly, and the first loses to the explicit constructor above
  // when both apply.
  basic_flexi_string(NullPtr auto) = delete;
  basic_flexi_string(std::integral auto) = delete;

  // Copy.
  //
  // A Static borrow is shared, and anything else is copied into storage that
  // the new string owns, whether inline or dynamic.
  constexpr basic_flexi_string(const basic_flexi_string& other) {
    do_copy(other);
  }

  // Move.
  //
  // The buffer is transferred, with its address and capacity, unless the value
  // was inline. `other` is left null.
  constexpr basic_flexi_string(basic_flexi_string&& other) noexcept {
    st_.take(other.st_);
  }

  // Move from the other family.
  //
  // A `readonly_string` takes over the buffer of a `flexi_string`. A
  // `flexi_string` always copies, because the buffer of a `readonly_string`
  // is const. Either way, `other` is left null.
  //
  // By matching directly on `std::same_as`, we avoid unwanted conversions,
  // such as from the borrow wrappers.
  //
  // NOLINTNEXTLINE(google-explicit-constructor)
  constexpr basic_flexi_string(std::same_as<mutable_t> auto&& other) noexcept
  requires is_readonly
  {
    st_.take(other.st_);
  }
  constexpr explicit basic_flexi_string(std::same_as<readonly_t> auto&& other)
  requires(!is_readonly)
  {
    do_assign(other.view());
    other.reset();
  }

  // From a terminated string.
  //
  // A null pointer gives a null string. It is explicit for a
  // `readonly_string`, which could have borrowed the text, so that the call
  // site shows the copy.
  constexpr explicit(is_readonly) basic_flexi_string(const value_type* text) {
    do_assign(oview_t{text});
  }

  // The other `std::basic_string` constructors.
  constexpr basic_flexi_string(const value_type* text, size_t count) {
    do_assign(oview_t(text, count));
  }
  constexpr basic_flexi_string(size_t count, value_type ch) {
    do_assign_fill(count, ch);
  }
  template<std::input_iterator It>
  constexpr basic_flexi_string(It first, It last) {
    assign(first, last);
  }
  constexpr basic_flexi_string(std::initializer_list<value_type> chars) {
    do_assign(do_get_null_as_empty(view_t{chars}));
  }
  constexpr basic_flexi_string(const basic_flexi_string& other, size_t pos,
      size_t count = npos) {
    do_assign(other.view().substr(pos, count));
  }
  constexpr basic_flexi_string(
      const BasicStringViewLike<value_type> auto& text, size_t pos,
      size_t count) {
    do_assign(oview_t{text}.substr(pos, count));
  }
  template<std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>, value_type>
  constexpr basic_flexi_string(std::from_range_t, R&& chars) {
    assign_range(std::forward<R>(chars));
  }

  // From anything else that converts to a view, as a copy.
  //
  // A source for which `is_null_string` is true gives a null string.
  template<typename T>
  requires BasicStringViewLike<T, value_type> &&
           (!std::same_as<T, basic_flexi_string>)
  constexpr explicit basic_flexi_string(const T& text) {
    do_assign(oview_t{text});
  }

  // From an optional, with an empty one giving a null string.
  template<typename T>
  requires std::constructible_from<basic_flexi_string, const T&>
  constexpr explicit basic_flexi_string(const std::optional<T>& text) {
    if (text) *this = basic_flexi_string{*text};
  }

  // Borrow, without copying.
  //
  // A null source gives a null string.
  // NOLINTBEGIN(google-explicit-constructor)
  constexpr basic_flexi_string(
      details::static_borrow<value_type> source) noexcept
  requires is_readonly
  {
    st_.become_borrowed(source.text.data(), source.text.size(),
        details::borrow_type::static_borrow);
  }
  constexpr basic_flexi_string(
      details::unchecked_borrow<value_type> source) noexcept
  requires is_readonly
  {
    st_.become_borrowed(source.text.data(), source.text.size(),
        details::borrow_type::unchecked_borrow);
  }

  // Empty, with room for the requested number of characters.
  constexpr basic_flexi_string(details::capacity_request request)
  requires(!is_readonly)
  {
    reserve(request.capacity);
  }
  // NOLINTEND(google-explicit-constructor)

  // Adopt a buffer, as `attach` does.
  constexpr explicit basic_flexi_string(string_buffer<value_type>&& buffer) {
    (void)attach(std::move(buffer));
  }
  constexpr explicit basic_flexi_string(
      string_buffer<const value_type>&& buffer)
  requires is_readonly
  {
    (void)attach(std::move(buffer));
  }

  constexpr ~basic_flexi_string() { do_release(); }

#pragma endregion
#pragma region Assignment

  // Copy assignment.
  //
  // A null source makes the string null. A Static source is shared. Any other
  // value is copied. A `flexi_string` reuses a dynamic buffer that is large
  // enough, and a `readonly_string` stores it as a new value. Assignment of a
  // string to itself does nothing.
  constexpr basic_flexi_string& operator=(const basic_flexi_string& other) {
    if (this == &other) return *this;
    return do_copy(other);
  }

  // Move assignment.
  //
  // The string takes over the state of `other`, releasing what it held, and
  // `other` is left null. Assignment of a string to itself does nothing.
  //
  // `other` must not borrow from a buffer that this string holds.
  constexpr basic_flexi_string& operator=(
      basic_flexi_string&& other) noexcept {
    if (this == &other) return *this;
    assert(!other.does_borrow_from(*this));
    do_release();
    st_.take(other.st_);
    return *this;
  }

  // Assignment of `nullptr`, which makes the string null.
  constexpr basic_flexi_string& operator=(std::nullptr_t) noexcept {
    reset();
    return *this;
  }

  // Assignment to a `flexi_string` from the sources that `std::basic_string`
  // accepts, each as a copy.
  //
  // A null source makes the string null.
  constexpr basic_flexi_string& operator=(const value_type* text)
  requires(!is_readonly)
  {
    return assign(text);
  }
  constexpr basic_flexi_string& operator=(value_type ch)
  requires(!is_readonly)
  {
    return assign(1, ch);
  }
  constexpr basic_flexi_string&
  operator=(std::initializer_list<value_type> chars)
  requires(!is_readonly)
  {
    return assign(chars);
  }
  template<typename T>
  requires BasicStringViewLike<T, value_type> && (!is_readonly) &&
           (!std::same_as<T, basic_flexi_string>)
  constexpr basic_flexi_string& operator=(const T& text) {
    return assign(text);
  }

  // Assignment of a moved `readonly_string` to a `flexi_string`, which copies
  // the value and leaves `other` null.
  constexpr basic_flexi_string&
  operator=(std::same_as<readonly_t> auto&& other)
  requires(!is_readonly)
  {
    do_assign(other.view());
    other.reset();
    return *this;
  }

  // `assign` replaces the value with a copy of what its arguments describe,
  // which are those of the `std::basic_string` overload set.
  //
  // A `readonly_string` always ends up owning the copy, even when the source
  // is a Static string; you need to explicitly use `borrow_static` or
  // `borrow_unchecked` to avoid this. A null source makes the string null.
  //
  // A `ch` of 0 is the NUL character, so `assign(count, 0)` fills with it.
  constexpr basic_flexi_string& assign(basic_flexi_string&& other) noexcept {
    return *this = std::move(other);
  }
  constexpr basic_flexi_string& assign(const value_type* text) {
    return do_assign(oview_t{text});
  }
  // Reject a literal 0, which would otherwise be accepted as a null `text`.
  basic_flexi_string& assign(std::integral auto) = delete;
  constexpr basic_flexi_string& assign(const value_type* text, size_t count) {
    return do_assign(oview_t(text, count));
  }
  constexpr basic_flexi_string& assign(size_t count, value_type ch) {
    return do_assign_fill(count, ch);
  }
  template<std::input_iterator It>
  constexpr basic_flexi_string& assign(It first, It last) {
    if constexpr (is_contiguous_source<It>) {
      return do_assign(do_get_null_as_empty(view_t(first, last)));
    } else {
      const std::basic_string<value_type> gathered(first, last);
      return do_assign(view_t{gathered});
    }
  }
  constexpr basic_flexi_string& assign(
      std::initializer_list<value_type> chars) {
    return do_assign(do_get_null_as_empty(view_t{chars}));
  }
  constexpr basic_flexi_string& assign(
      const BasicStringViewLike<value_type> auto& text) {
    return do_assign(oview_t{text});
  }
  constexpr basic_flexi_string&
  assign(const BasicStringViewLike<value_type> auto& text, size_t pos,
      size_t count = npos) {
    return do_assign(oview_t{text}.substr(pos, count));
  }
  template<std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>, value_type>
  constexpr basic_flexi_string& assign_range(R&& chars) {
    const auto gathered = do_gather(std::forward<R>(chars));
    return do_assign(view_t{gathered});
  }

  // Exchange values, buffers included.
  //
  // Neither string may borrow from the inline buffer of the other.
  constexpr void swap(basic_flexi_string& other) noexcept {
    // Check for edge case where one string borrows from the inline buffer of
    // the other.
    assert(!other.does_borrow_from_inline(*this));
    assert(!does_borrow_from_inline(other));
    basic_flexi_string held{std::move(*this)};
    *this = std::move(other);
    other = std::move(held);
  }
  friend constexpr void
  swap(basic_flexi_string& l, basic_flexi_string& r) noexcept {
    l.swap(r);
  }

#pragma endregion
#pragma region Null

  // Whether the string is null, which is distinct from being empty.
  [[nodiscard]] constexpr bool null() const noexcept { return st_.is_null(); }

  // Like `operator==`, but a null string and an empty one differ.
  [[nodiscard]] constexpr bool same(view_t v) const noexcept {
    return c_view().same(v);
  }

  // Free the buffer and become null.
  constexpr void reset() noexcept {
    do_release();
    st_.become_null();
  }

#pragma endregion
#pragma region Optional

  // The interface of `std::optional`, with null as the absent state.
  [[nodiscard]] constexpr bool has_value() const noexcept { return !null(); }
  [[nodiscard]] constexpr explicit operator bool() const noexcept {
    return has_value();
  }
  [[nodiscard]] constexpr const basic_flexi_string& value() const& {
    if (null()) throw std::bad_optional_access{};
    return *this;
  }
  [[nodiscard]] constexpr basic_flexi_string&& value() && {
    if (null()) throw std::bad_optional_access{};
    return std::move(*this);
  }
  [[nodiscard]] constexpr view_t value_or(view_t v) const noexcept {
    return has_value() ? view() : v;
  }

  // The same, for a fallback whose type promises a terminator, so that the
  // result keeps one. By matching directly on a `cview_t` convertible, we
  // avoid ambiguity with `view_t`, beating it out.
  [[nodiscard]] constexpr cview_t
  value_or(const std::convertible_to<cview_t> auto& v) const
      noexcept(noexcept(cview_t{v})) {
    return has_value() ? c_view() : cview_t{v};
  }
  [[nodiscard]] constexpr const basic_flexi_string&
  operator*() const noexcept {
    assert(!null());
    return *this;
  }
  [[nodiscard]] constexpr const basic_flexi_string*
  operator->() const noexcept {
    assert(!null());
    return this;
  }

#pragma endregion
#pragma region Storage queries

  // Which of the ownership states the string is in.
  [[nodiscard]] constexpr string_ownership ownership() const noexcept {
    return st_.ownership();
  }

  // Whether the value is in the inline buffer, or in a dynamic buffer that the
  // string owns.
  //
  // Both are false for a string that is null or borrowing.
  [[nodiscard]] constexpr bool is_inline_buffer() const noexcept {
    return st_.is_inline();
  }
  [[nodiscard]] constexpr bool is_dynamic_buffer() const noexcept {
    return st_.is_owned();
  }

#pragma endregion
#pragma region Element access

  // A null string has no characters, not even a terminator, so `data` returns
  // `nullptr` for it.
  [[nodiscard]] constexpr CharT* data() noexcept { return st_.data(); }
  [[nodiscard]] constexpr const value_type* data() const noexcept {
    return st_.data();
  }

  // A terminated string, which for a null string is a shared empty one.
  [[nodiscard]] constexpr const value_type* c_str() const noexcept {
    return null() ? do_get_empty() : st_.data();
  }

  [[nodiscard]] constexpr CharT& operator[](size_t pos) noexcept {
    assert(!null() && (pos <= size()));
    return st_.data()[pos];
  }
  [[nodiscard]] constexpr const value_type& operator[](
      size_t pos) const noexcept {
    assert(!null() && (pos <= size()));
    return st_.data()[pos];
  }
  [[nodiscard]] constexpr CharT& at(size_t pos) {
    if (pos >= size()) throw std::out_of_range{"flexi_string at"};
    return st_.data()[pos];
  }
  [[nodiscard]] constexpr const value_type& at(size_t pos) const {
    if (pos >= size()) throw std::out_of_range{"flexi_string at"};
    return st_.data()[pos];
  }
  [[nodiscard]] constexpr CharT& front() noexcept {
    assert(!empty());
    return (*this)[0];
  }
  [[nodiscard]] constexpr const value_type& front() const noexcept {
    assert(!empty());
    return (*this)[0];
  }
  [[nodiscard]] constexpr CharT& back() noexcept {
    assert(!empty());
    return (*this)[size() - 1];
  }
  [[nodiscard]] constexpr const value_type& back() const noexcept {
    assert(!empty());
    return (*this)[size() - 1];
  }

#pragma endregion
#pragma region Views

  // The view of a null string has a null `data()`.
  [[nodiscard]] constexpr view_t view() const noexcept { return st_.view(); }
  // NOLINTNEXTLINE(google-explicit-constructor)
  [[nodiscard]] constexpr operator view_t() const noexcept { return view(); }

  // The value as a `cstring_view`, which keeps both the terminator and the
  // null state.
  [[nodiscard]] constexpr cview_t c_view() const noexcept {
    return cview_t{*this};
  }

#pragma endregion
#pragma region Iterators

  [[nodiscard]] constexpr iterator begin() noexcept { return st_.data(); }
  [[nodiscard]] constexpr iterator end() noexcept {
    return st_.data() + st_.size();
  }
  [[nodiscard]] constexpr const_iterator begin() const noexcept {
    return st_.data();
  }
  [[nodiscard]] constexpr const_iterator end() const noexcept {
    return st_.data() + st_.size();
  }
  [[nodiscard]] constexpr const_iterator cbegin() const noexcept {
    return begin();
  }
  [[nodiscard]] constexpr const_iterator cend() const noexcept {
    return end();
  }
  [[nodiscard]] constexpr reverse_iterator rbegin() noexcept {
    return reverse_iterator{end()};
  }
  [[nodiscard]] constexpr reverse_iterator rend() noexcept {
    return reverse_iterator{begin()};
  }
  [[nodiscard]] constexpr const_reverse_iterator rbegin() const noexcept {
    return const_reverse_iterator{end()};
  }
  [[nodiscard]] constexpr const_reverse_iterator rend() const noexcept {
    return const_reverse_iterator{begin()};
  }
  [[nodiscard]] constexpr const_reverse_iterator crbegin() const noexcept {
    return rbegin();
  }
  [[nodiscard]] constexpr const_reverse_iterator crend() const noexcept {
    return rend();
  }

#pragma endregion
#pragma region Capacity

  [[nodiscard]] constexpr bool empty() const noexcept { return !st_.size(); }
  [[nodiscard]] constexpr size_t size() const noexcept { return st_.size(); }
  [[nodiscard]] constexpr size_t length() const noexcept { return st_.size(); }
  [[nodiscard]] static constexpr size_t max_size() noexcept {
    return (std::numeric_limits<ptrdiff_t>::max() / sizeof(value_type)) - 1;
  }

  // The number of characters the current storage holds.
  //
  // It is the exact size for a borrowed string, and 0 for a null one.
  [[nodiscard]] constexpr size_t capacity() const noexcept {
    return st_.capacity();
  }

  // Make room for `count` characters at once, so that edits within that
  // capacity keep the address of the buffer.
  //
  // A count of 0 does nothing, and any other count leaves a null string empty.
  constexpr void reserve(size_t count)
  requires(!is_readonly)
  {
    if (!count) return;
    do_check_length(count);
    if (null() && (count <= inline_buffer_capacity)) {
      st_.become_inline(0)[0] = value_type{};
    } else if (count > capacity()) {
      const auto kept = st_.view();
      auto fresh = do_allocate(count);
      do_copy_chars(fresh.get(), kept);
      fresh[kept.size()] = value_type{};
      do_release();
      st_.become_owned(fresh.release(), kept.size(), count);
    }
  }

  // Move a value that fits the inline buffer out of its dynamic buffer, or
  // move one that does not into a smaller dynamic buffer when the current one
  // is much larger than the value needs.
  //
  // The value ends up where a new string would keep it, which for an empty
  // `readonly_string` is the shared empty string and not the inline buffer. A
  // string that owns no dynamic buffer is left alone.
  constexpr void shrink_to_fit() {
    if (!st_.is_owned()) return;
    const auto count = size();
    if ((count > inline_buffer_capacity) && ((capacity() / 2) < count)) return;
    basic_flexi_string fitted{view()};
    *this = std::move(fitted);
  }

  // Empty the string, leaving it not null.
  //
  // A `flexi_string` keeps its buffer. A `readonly_string` releases what it
  // held and borrows the shared empty string as Static, so it allocates
  // nothing, and a value assigned afterwards does not go to the inline buffer.
  constexpr void clear() noexcept {
    if constexpr (is_readonly) {
      do_release();
      st_.become_borrowed(do_get_empty(), 0,
          details::borrow_type::static_borrow);
    } else {
      auto* const buffer = null() ? st_.become_inline(0) : st_.data();
      st_.set_size(0);
      buffer[0] = value_type{};
    }
  }

#pragma endregion
#pragma region Promotion

  // `promote_unchecked` makes the value safe from dangling, by copying an
  // Unchecked borrow into a buffer the string owns.
  //
  // Any other string is left alone. The call returns the string, as an rvalue
  // when called on one, so a promoted key can go straight to what stores it:
  //
  //   m.emplace(std::move(key).promote_unchecked(), value);
  constexpr basic_flexi_string& promote_unchecked() &
  requires is_readonly
  {
    if (st_.is_unchecked()) do_make_owned();
    return *this;
  }
  constexpr basic_flexi_string&& promote_unchecked() &&
  requires is_readonly
  {
    return std::move(promote_unchecked());
  }

  // `stabilize_address` makes the value keep its address when the string is
  // moved, by copying an inline value into a dynamic buffer.
  //
  // Any other string is left alone. The call returns the string, as an rvalue
  // when called on one:
  //
  //   m.emplace(std::move(key).stabilize_address(), value);
  constexpr basic_flexi_string& stabilize_address() & {
    if (st_.is_inline()) do_make_owned();
    return *this;
  }
  constexpr basic_flexi_string&& stabilize_address() && {
    return std::move(stabilize_address());
  }

  // `make_dynamic` makes the string own its value in a dynamic buffer,
  // copying one that is inline or borrowed, a Static borrow included.
  //
  // A null string is left alone. The call returns the string, as an rvalue
  // when called on one:
  //
  //   m.emplace(std::move(key).make_dynamic(), value);
  constexpr basic_flexi_string& make_dynamic() & {
    if (st_.is_inline() || st_.is_borrowed()) do_make_owned();
    return *this;
  }
  constexpr basic_flexi_string&& make_dynamic() && {
    return std::move(make_dynamic());
  }

#pragma endregion
#pragma region Buffer exchange

  // `attach` adopts `buffer` as the string's value, releasing what the string
  // held.
  //
  // A buffer is adopted in place, so that `data()` is its address, unless it
  // is too small for the storage to own (see `storage_t`), in which case its
  // contents are copied to the inline buffer. A null buffer makes the string
  // null. A mutable buffer need not be terminated. A const one must be.
  //
  // Returns whether nothing had to be copied. Throws `std::invalid_argument`,
  // leaving the buffer with the caller, when it has no room for a terminator
  // or is const and not terminated.
  [[nodiscard]] constexpr bool attach(string_buffer<value_type>&& buffer) {
    return do_attach(buffer);
  }
  [[nodiscard]] constexpr bool attach(string_buffer<const value_type>&& buffer)
  requires is_readonly
  {
    return do_attach(buffer);
  }

  // `detach` hands the value over as a terminated buffer, leaving the string
  // null.
  //
  // An owned buffer is handed over as it is. A value that is inline or
  // borrowed is copied to a new buffer first, which can throw. A null string
  // gives a null buffer.
  [[nodiscard]] constexpr string_buffer<CharT> detach() {
    if (null()) return {};
    if (!st_.is_owned()) do_make_owned();
    string_buffer<CharT> buffer{std::unique_ptr<CharT[]>{st_.data()}, size(),
        capacity() + 1};
    st_.become_null();
    return buffer;
  }

#pragma endregion
#pragma region Searching and comparison

  // The `compare` overloads of `std::basic_string`.
  //
  // A null `text` compares as empty, as it does with `operator==`.
  [[nodiscard]] constexpr int compare(view_t text) const noexcept {
    return view().compare(text);
  }
  [[nodiscard]] constexpr int
  compare(size_t pos, size_t count, view_t text) const {
    return view().compare(pos, count, text);
  }
  [[nodiscard]] constexpr int compare(size_t pos, size_t count,
      const BasicStringViewLike<value_type> auto& text, size_t text_pos,
      size_t text_count = npos) const {
    return view().compare(pos, count, view_t{text}, text_pos, text_count);
  }
  [[nodiscard]] constexpr int compare(const value_type* text) const {
    return view().compare(oview_t{text}.view());
  }
  [[nodiscard]] constexpr int
  compare(size_t pos, size_t count, const value_type* text) const {
    return view().compare(pos, count, oview_t{text}.view());
  }
  // Reject a literal 0, which would otherwise be accepted as a null `text`.
  int compare(std::integral auto) const = delete;
  int compare(size_t pos, size_t count, std::integral auto) const = delete;
  [[nodiscard]] constexpr int compare(size_t pos, size_t count,
      const value_type* text, size_t text_count) const {
    return view().compare(pos, count, oview_t(text, text_count).view());
  }

  // Each forwards to the `std::basic_string_view` overload its arguments
  // select.
  //
  // An integer argument is a character, as it is for `std::basic_string`, so
  // `find(0)` looks for the NUL character, just as `find('\0')` does.
  template<typename... Args>
  [[nodiscard]] constexpr auto find(Args&&... args) const
      noexcept(noexcept(view_t{}.find(std::forward<Args>(args)...))) {
    return view().find(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto rfind(Args&&... args) const
      noexcept(noexcept(view_t{}.rfind(std::forward<Args>(args)...))) {
    return view().rfind(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find_first_of(Args&&... args) const
      noexcept(noexcept(view_t{}.find_first_of(std::forward<Args>(args)...))) {
    return view().find_first_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find_last_of(Args&&... args) const
      noexcept(noexcept(view_t{}.find_last_of(std::forward<Args>(args)...))) {
    return view().find_last_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto
  find_first_not_of(Args&&... args) const noexcept(
      noexcept(view_t{}.find_first_not_of(std::forward<Args>(args)...))) {
    return view().find_first_not_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find_last_not_of(Args&&... args) const noexcept(
      noexcept(view_t{}.find_last_not_of(std::forward<Args>(args)...))) {
    return view().find_last_not_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto starts_with(Args&&... args) const
      noexcept(noexcept(view_t{}.starts_with(std::forward<Args>(args)...))) {
    return view().starts_with(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto ends_with(Args&&... args) const
      noexcept(noexcept(view_t{}.ends_with(std::forward<Args>(args)...))) {
    return view().ends_with(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto contains(Args&&... args) const
      noexcept(noexcept(view_t{}.contains(std::forward<Args>(args)...))) {
    return view().contains(std::forward<Args>(args)...);
  }

  // Reject `nullptr` as the text to look for.
  template<typename... Args>
  void find(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void rfind(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void find_first_of(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void find_last_of(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void find_first_not_of(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void find_last_not_of(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void starts_with(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void ends_with(std::nullptr_t, Args&&...) const = delete;
  template<typename... Args>
  void contains(std::nullptr_t, Args&&...) const = delete;

  // Content comparison with anything that converts to a view.
  //
  // Null and empty compare equal.
  [[nodiscard]] friend constexpr bool operator==(const basic_flexi_string& l,
      const BasicStringLike<value_type> auto& r) {
    const auto lv = l.view();
    const auto rv = oview_t{r}.view();

    // Two views of the same characters are equal without reading them.
    // Constant evaluation cannot compare the addresses of two literals.
    if !consteval {
      if (cview_t::identical(lv, rv)) return true;
    }
    return (lv == rv);
  }
  [[nodiscard]] friend constexpr auto operator<=>(const basic_flexi_string& l,
      const BasicStringLike<value_type> auto& r) {
    return l.view() <=> oview_t{r}.view();
  }

  // Comparison with `nullptr` itself is rejected.
  //
  // `operator==` treats null and empty alike, so `s == nullptr` would be true
  // for an empty string that is not null, which is not what it appears to
  // ask. `null` asks that question.
  friend bool operator==(const basic_flexi_string&, std::nullptr_t) = delete;
  friend auto operator<=>(const basic_flexi_string&, std::nullptr_t) = delete;

#pragma endregion
#pragma region Substrings

  // A new string holding part of this one, in storage of its own.
  //
  // A substring of a null string is null.
  [[nodiscard]] constexpr basic_flexi_string
  substr(size_t pos = 0, size_t count = npos) const {
    return basic_flexi_string(*this, pos, count);
  }

  // A view of part of this string.
  [[nodiscard]] constexpr view_t
  subview(size_t pos = 0, size_t count = npos) const {
    return view().substr(pos, count);
  }

  constexpr size_t copy(value_type* to, size_t count, size_t pos = 0) const {
    return view().copy(to, count, pos);
  }

#pragma endregion
#pragma region Appending

  // The members from here to the end of "Resizing" edit the value in place, so
  // only a `flexi_string` has them.
  //
  // Each takes the arguments of the `std::basic_string` member it is named
  // for.
  //
  // An edit leaves a null string empty, even an edit that changes nothing.
  // The exception is that adding a null source to a null string, through
  // `append`, `operator+=` or `insert`, leaves it null.
  constexpr void push_back(value_type ch)
  requires(!is_readonly)
  {
    do_replace_fill(size(), 0, 1, ch);
  }

  constexpr basic_flexi_string& append(const value_type* text)
  requires(!is_readonly)
  {
    return do_append(oview_t{text});
  }
  // Reject a literal 0, which would otherwise be accepted as a null `text`.
  basic_flexi_string& append(std::integral auto) = delete;
  constexpr basic_flexi_string& append(const value_type* text, size_t count)
  requires(!is_readonly)
  {
    return do_append(oview_t(text, count));
  }
  constexpr basic_flexi_string& append(size_t count, value_type ch)
  requires(!is_readonly)
  {
    return do_replace_fill(size(), 0, count, ch);
  }
  template<std::input_iterator It>
  constexpr basic_flexi_string& append(It first, It last)
  requires(!is_readonly)
  {
    return replace(cend(), cend(), first, last);
  }
  constexpr basic_flexi_string& append(std::initializer_list<value_type> chars)
  requires(!is_readonly)
  {
    return do_append(do_get_null_as_empty(view_t{chars}));
  }
  constexpr basic_flexi_string&
  append(const BasicStringViewLike<value_type> auto& text)
  requires(!is_readonly)
  {
    return do_append(oview_t{text});
  }
  constexpr basic_flexi_string&
  append(const BasicStringViewLike<value_type> auto& text, size_t pos,
      size_t count = npos)
  requires(!is_readonly)
  {
    return do_append(oview_t{text}.substr(pos, count));
  }
  template<std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
               value_type> &&
           (!is_readonly)
  constexpr basic_flexi_string& append_range(R&& chars) {
    const auto gathered = do_gather(std::forward<R>(chars));
    return do_append(view_t{gathered});
  }

  constexpr basic_flexi_string& operator+=(const value_type* text)
  requires(!is_readonly)
  {
    return append(text);
  }
  constexpr basic_flexi_string& operator+=(value_type ch)
  requires(!is_readonly)
  {
    push_back(ch);
    return *this;
  }
  constexpr basic_flexi_string&
  operator+=(std::initializer_list<value_type> chars)
  requires(!is_readonly)
  {
    return append(chars);
  }
  constexpr basic_flexi_string&
  operator+=(const BasicStringViewLike<value_type> auto& text)
  requires(!is_readonly)
  {
    return append(text);
  }

#pragma endregion
#pragma region Insertion

  constexpr basic_flexi_string& insert(size_t pos, const value_type* text)
  requires(!is_readonly)
  {
    return do_insert(pos, oview_t{text});
  }
  // Reject a literal 0, which would otherwise be accepted as a null `text`.
  basic_flexi_string& insert(size_t pos, std::integral auto) = delete;
  constexpr basic_flexi_string&
  insert(size_t pos, const value_type* text, size_t count)
  requires(!is_readonly)
  {
    return do_insert(pos, oview_t(text, count));
  }
  constexpr basic_flexi_string& insert(size_t pos, size_t count, value_type ch)
  requires(!is_readonly)
  {
    do_check_pos(pos, "insert");
    return do_replace_fill(pos, 0, count, ch);
  }
  constexpr basic_flexi_string&
  insert(size_t pos, const BasicStringViewLike<value_type> auto& text)
  requires(!is_readonly)
  {
    return do_insert(pos, oview_t{text});
  }
  constexpr basic_flexi_string&
  insert(size_t pos, const BasicStringViewLike<value_type> auto& text,
      size_t text_pos, size_t count = npos)
  requires(!is_readonly)
  {
    return do_insert(pos, oview_t{text}.substr(text_pos, count));
  }
  constexpr iterator insert(StringIterator<value_type> auto at, value_type ch)
  requires(!is_readonly)
  {
    return insert(at, 1, ch);
  }
  constexpr iterator
  insert(StringIterator<value_type> auto at, size_t count, value_type ch)
  requires(!is_readonly)
  {
    const auto pos = do_get_pos_from_iter(at);
    do_replace_fill(pos, 0, count, ch);
    return begin() + pos;
  }
  template<std::input_iterator It>
  constexpr iterator
  insert(StringIterator<value_type> auto at, It first, It last)
  requires(!is_readonly)
  {
    const auto pos = do_get_pos_from_iter(at);
    replace(at, at, first, last);
    return begin() + pos;
  }
  constexpr iterator insert(StringIterator<value_type> auto at,
      std::initializer_list<value_type> chars)
  requires(!is_readonly)
  {
    const auto pos = do_get_pos_from_iter(at);
    do_replace(pos, 0, do_get_null_as_empty(view_t{chars}));
    return begin() + pos;
  }
  template<std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
               value_type> &&
           (!is_readonly)
  constexpr iterator insert_range(const_iterator at, R&& chars) {
    const auto pos = do_get_pos_from_iter(at);
    const auto gathered = do_gather(std::forward<R>(chars));
    do_replace(pos, 0, view_t{gathered});
    return begin() + pos;
  }

#pragma endregion
#pragma region Erasure

  constexpr basic_flexi_string& erase(size_t pos = 0, size_t count = npos)
  requires(!is_readonly)
  {
    do_check_pos(pos, "erase");
    return do_replace_fill(pos, std::min(count, size() - pos), 0,
        value_type{});
  }
  constexpr iterator erase(StringIterator<value_type> auto at)
  requires(!is_readonly)
  {
    return erase(at, at + 1);
  }
  constexpr iterator erase(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last)
  requires(!is_readonly)
  {
    const auto pos = do_get_pos_from_iter(first);
    do_replace_fill(pos, static_cast<size_t>(last - first), 0, value_type{});
    return begin() + pos;
  }
  constexpr void pop_back() noexcept
  requires(!is_readonly)
  {
    assert(!empty());
    const auto count = size() - 1;
    st_.set_size(count);
    st_.data()[count] = value_type{};
  }

#pragma endregion
#pragma region Replacement

  constexpr basic_flexi_string&
  replace(size_t pos, size_t count, const value_type* text)
  requires(!is_readonly)
  {
    return do_replace_at(pos, count, oview_t{text});
  }
  // Reject a literal 0, which would otherwise be accepted as a null `text`.
  basic_flexi_string&
  replace(size_t pos, size_t count, std::integral auto) = delete;
  basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, std::integral auto) = delete;
  constexpr basic_flexi_string&
  replace(size_t pos, size_t count, const value_type* text, size_t text_count)
  requires(!is_readonly)
  {
    return do_replace_at(pos, count, oview_t(text, text_count));
  }
  constexpr basic_flexi_string&
  replace(size_t pos, size_t count, size_t fill_count, value_type ch)
  requires(!is_readonly)
  {
    do_check_pos(pos, "replace");
    return do_replace_fill(pos, std::min(count, size() - pos), fill_count, ch);
  }
  constexpr basic_flexi_string& replace(size_t pos, size_t count,
      const BasicStringViewLike<value_type> auto& text)
  requires(!is_readonly)
  {
    return do_replace_at(pos, count, oview_t{text});
  }
  constexpr basic_flexi_string& replace(size_t pos, size_t count,
      const BasicStringViewLike<value_type> auto& text, size_t text_pos,
      size_t text_count = npos)
  requires(!is_readonly)
  {
    return do_replace_at(pos, count,
        oview_t{text}.substr(text_pos, text_count));
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, const value_type* text)
  requires(!is_readonly)
  {
    return do_replace_at(do_get_pos_from_iter(first),
        do_get_count_from_iters(first, last), oview_t{text});
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, const value_type* text,
      size_t text_count)
  requires(!is_readonly)
  {
    return do_replace_at(do_get_pos_from_iter(first),
        do_get_count_from_iters(first, last), oview_t(text, text_count));
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, size_t fill_count, value_type ch)
  requires(!is_readonly)
  {
    return do_replace_fill(do_get_pos_from_iter(first),
        do_get_count_from_iters(first, last), fill_count, ch);
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last,
      const BasicStringViewLike<value_type> auto& text)
  requires(!is_readonly)
  {
    return do_replace_at(do_get_pos_from_iter(first),
        do_get_count_from_iters(first, last), oview_t{text});
  }
  template<std::input_iterator It>
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, It from, It to)
  requires(!is_readonly)
  {
    const auto pos = do_get_pos_from_iter(first);
    const auto count = do_get_count_from_iters(first, last);
    if constexpr (is_contiguous_source<It>) {
      return do_replace(pos, count, do_get_null_as_empty(view_t(from, to)));
    } else {
      const std::basic_string<value_type> gathered(from, to);
      return do_replace(pos, count, view_t{gathered});
    }
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last,
      std::initializer_list<value_type> chars)
  requires(!is_readonly)
  {
    return do_replace(do_get_pos_from_iter(first),
        do_get_count_from_iters(first, last),
        do_get_null_as_empty(view_t{chars}));
  }
  template<std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
               value_type> &&
           (!is_readonly)
  constexpr basic_flexi_string&
  replace_with_range(const_iterator first, const_iterator last, R&& chars) {
    const auto pos = do_get_pos_from_iter(first);
    const auto count = do_get_count_from_iters(first, last);
    const auto gathered = do_gather(std::forward<R>(chars));
    return do_replace(pos, count, view_t{gathered});
  }

#pragma endregion
#pragma region Resizing

  constexpr void resize(size_t count, value_type ch = value_type{})
  requires(!is_readonly)
  {
    const auto old_count = size();
    if (count > old_count)
      do_replace_fill(old_count, 0, count - old_count, ch);
    else
      do_replace_fill(count, old_count - count, 0, ch);
  }

  // `resize_uninitialized` sets the size to `count` without writing the
  // characters that this exposes.
  //
  // The characters below the smaller of the old and new sizes are kept, and
  // the terminator is written. It grows and invalidates as `resize` does. The
  // exposed characters are indeterminate, as those of `new char[count]` are,
  // and reading one before writing it is likewise undefined behavior.
  constexpr void resize_uninitialized(size_t count)
  requires(!is_readonly)
  {
    do_check_length(count);
    if (null() && (count <= inline_buffer_capacity)) st_.become_inline(0);
    if (const auto old_capacity = capacity(); count > old_capacity) {
      const auto fresh_capacity = do_calc_growth(old_capacity, count);
      auto fresh = do_allocate(fresh_capacity);
      do_copy_chars(fresh.get(), st_.view());
      do_release();
      st_.become_owned(fresh.release(), count, fresh_capacity);
    }
    auto* const buffer = st_.data();
    st_.set_size(count);
    buffer[count] = value_type{};
  }

  // The standard's `resize_and_overwrite`.
  //
  // `op` is called with a buffer of `count` characters, of which the first
  // `min(count, size())` are the current ones, and returns the size to keep.
  // It must not throw.
  constexpr void resize_and_overwrite(size_t count,
      std::invocable<value_type*, size_t> auto op)
  requires(!is_readonly)
  {
    resize_uninitialized(count);
    auto* const buffer = st_.data();
    const auto kept = static_cast<size_t>(std::move(op)(buffer, count));
    assert(kept <= count);
    st_.set_size(kept);
    buffer[kept] = value_type{};
  }

#pragma endregion
#pragma region Concatenation

  // Concatenation gives a `flexi_string`, whichever families the operands are
  // from.
  //
  // An rvalue `flexi_string` donates its buffer, and a `readonly_string` never
  // does. The result is null only when both operands are.
  [[nodiscard]] friend constexpr mutable_t operator+(
      const basic_flexi_string& l, const BasicStringLike<value_type> auto& r) {
    return do_join(l.view(), oview_t{r});
  }
  template<BasicStringLike<value_type> T>
  requires(!AnyFlexiString<T>)
  [[nodiscard]] friend constexpr mutable_t
  operator+(const T& l, const basic_flexi_string& r) {
    return do_join(oview_t{l}, r.view());
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(const basic_flexi_string& l, value_type r) {
    return do_join(l.view(), view_t(&r, 1));
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(value_type l, const basic_flexi_string& r) {
    return do_join(view_t(&l, 1), r.view());
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(basic_flexi_string&& l, const BasicStringLike<value_type> auto& r)
  requires(!is_readonly)
  {
    l.do_append(oview_t{r});
    return std::move(l);
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(const BasicStringLike<value_type> auto& l, basic_flexi_string&& r)
  requires(!is_readonly)
  {
    r.do_insert(0, oview_t{l});
    return std::move(r);
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(basic_flexi_string&& l, basic_flexi_string&& r)
  requires(!is_readonly)
  {
    l.do_append(r.view());
    return std::move(l);
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(basic_flexi_string&& l, value_type r)
  requires(!is_readonly)
  {
    l.push_back(r);
    return std::move(l);
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(value_type l, basic_flexi_string&& r)
  requires(!is_readonly)
  {
    r.do_replace_fill(0, 0, 1, l);
    return std::move(r);
  }

#pragma endregion
#pragma region Streams

  friend std::basic_ostream<value_type>&
  operator<<(std::basic_ostream<value_type>& os, const basic_flexi_string& s) {
    return os << s.view();
  }

  // Extract one word, as for `std::basic_string`.
  //
  // Leading white space is skipped, and the word ends at white space, at the
  // stream's width or at the end of the stream. When nothing can be
  // extracted, the string is left alone.
  friend std::basic_istream<value_type>&
  operator>>(std::basic_istream<value_type>& is, basic_flexi_string& s)
  requires(!is_readonly)
  {
    const typename std::basic_istream<value_type>::sentry sentry(is);
    if (!sentry) return is;
    auto state = std::ios_base::goodbit;
    try {
      s.clear();
      const auto width = is.width();
      const auto limit = (width > 0) ? static_cast<size_t>(width) : max_size();
      const auto& classifier =
          std::use_facet<std::ctype<value_type>>(is.getloc());
      const auto end = do_extract(*is.rdbuf(), s, limit, [&](value_type ch) {
        return classifier.is(std::ctype_base::space, ch);
      });
      if (end == extraction_end::stream_end) state |= std::ios_base::eofbit;
      if (s.empty()) state |= std::ios_base::failbit;
    }
    catch (...) {
      do_record_input_exception(is);
    }
    is.width(0);
    is.setstate(state);
    return is;
  }

  // Extract one line, as `std::getline` does for `std::basic_string`.
  //
  // The line ends at `delim`, which is taken from the stream and not stored,
  // or at the end of the stream. Without a `delim`, it ends at a newline. A
  // `flexi_string` in dynamic mode reads into the buffer it has. A stream
  // that is not `good()` on entry leaves the string alone.
  friend std::basic_istream<value_type>&
  getline(std::basic_istream<value_type>& is, basic_flexi_string& s,
      value_type delim)
  requires(!is_readonly)
  {
    const typename std::basic_istream<value_type>::sentry sentry(is, true);
    if (!sentry) return is;
    auto state = std::ios_base::goodbit;
    try {
      s.clear();
      auto& source = *is.rdbuf();
      const auto end = do_extract(source, s, max_size(), [&](value_type ch) {
        return traits_type::eq(ch, delim);
      });
      if (end == extraction_end::stop_character) {
        source.sbumpc();
      } else {
        // A line that could not be taken whole is a failure, and so is one
        // that ends the stream without a single character.
        if (end == extraction_end::stream_end) state |= std::ios_base::eofbit;
        if ((end == extraction_end::limit) || s.empty())
          state |= std::ios_base::failbit;
      }
    }
    catch (...) {
      do_record_input_exception(is);
    }
    is.setstate(state);
    return is;
  }
  friend std::basic_istream<value_type>&
  getline(std::basic_istream<value_type>& is, basic_flexi_string& s)
  requires(!is_readonly)
  {
    return getline(is, s, is.widen('\n'));
  }
  friend std::basic_istream<value_type>&
  getline(std::basic_istream<value_type>&& is, basic_flexi_string& s,
      value_type delim)
  requires(!is_readonly)
  {
    return getline(is, s, delim);
  }
  friend std::basic_istream<value_type>&
  getline(std::basic_istream<value_type>&& is, basic_flexi_string& s)
  requires(!is_readonly)
  {
    return getline(is, s);
  }

#pragma endregion
#pragma region Helpers
private:
  // Whether an iterator ranges over characters that can be viewed in place.
  template<typename It>
  static constexpr bool is_contiguous_source =
      std::contiguous_iterator<It> &&
      std::same_as<std::iter_value_t<It>, value_type>;

  // The shared empty string that `c_str` returns for a null string and that
  // an emptied `readonly_string` borrows.
  [[nodiscard]] static constexpr const value_type* do_get_empty() noexcept {
    return cview_t{}.c_str();
  }

  // Turn a null view into an empty one.
  //
  // A list or a pair of iterators with no characters is an empty source and
  // never a null one, even though the pointer behind it may be null.
  [[nodiscard]] static constexpr view_t do_get_null_as_empty(
      view_t text) noexcept {
    return text.data() ? text : view_t{do_get_empty()};
  }

  // Collect a range that cannot be viewed in place.
  template<typename R>
  [[nodiscard]] static constexpr std::basic_string<value_type>
  do_gather(R&& chars) {
    std::basic_string<value_type> gathered;
    for (auto&& ch : chars) gathered.push_back(static_cast<value_type>(ch));
    return gathered;
  }

  [[nodiscard]] constexpr size_t do_get_pos_from_iter(
      const_iterator at) const noexcept {
    return static_cast<size_t>(at - cbegin());
  }
  [[nodiscard]] static constexpr size_t
  do_get_count_from_iters(const_iterator first, const_iterator last) noexcept {
    return static_cast<size_t>(last - first);
  }

  static constexpr void do_check_length(size_t count) {
    if (count > max_size()) throw std::length_error{"flexi_string length"};
  }
  constexpr void do_check_pos(size_t pos, const char* what) const {
    if (pos > size()) throw std::out_of_range{what};
  }

  // Why `do_extract` stopped.
  enum class extraction_end : uint8_t { stream_end, stop_character, limit };

  // Move characters from `source` to the end of `s`, which must be empty and
  // not null, until `is_stop` accepts the next one, `limit` of them are
  // stored, or the source runs out.
  //
  // The character that stops the extraction is left in the source. If the
  // source throws, the characters taken so far are kept.
  static extraction_end
  do_extract(std::basic_streambuf<value_type>& source, basic_flexi_string& s,
      size_t limit, std::predicate<value_type> auto is_stop)
  requires(!is_readonly)
  {
    // The whole capacity is exposed, so that storing a character is one
    // write, and the size is set once at the end.
    s.resize_uninitialized(s.capacity());
    auto* buffer = s.data();
    auto room = s.size();
    size_t count = 0;
    auto end = extraction_end::limit;
    try {
      while (count < limit) {
        const auto next = source.sgetc();
        if (traits_type::eq_int_type(next, traits_type::eof())) {
          end = extraction_end::stream_end;
          break;
        }
        const auto ch = traits_type::to_char_type(next);
        if (is_stop(ch)) {
          end = extraction_end::stop_character;
          break;
        }
        if (count == room) {
          // Asking for one more character grows the buffer by the usual
          // factor, and all of the new capacity is then exposed.
          s.resize_uninitialized(count + 1);
          s.resize_uninitialized(s.capacity());
          buffer = s.data();
          room = s.size();
        }
        buffer[count++] = ch;
        source.sbumpc();
      }
    }
    catch (...) {
      s.resize_uninitialized(count);
      throw;
    }
    s.resize_uninitialized(count);
    return end;
  }

  // Record an exception that an input function caught, as the standard asks
  // of one, by setting `badbit` and rethrowing only when the stream's
  // exception mask includes it.
  //
  // It must be called from the handler that caught the exception.
  static void do_record_input_exception(std::basic_istream<value_type>& is) {
    // `setstate` throws when the mask includes `badbit`, and the exception to
    // rethrow is the one already caught, not that one.
    try {
      is.setstate(std::ios_base::badbit);
    }
    // NOLINTNEXTLINE(bugprone-empty-catch)
    catch (...) {
    }
    if (is.exceptions() & std::ios_base::badbit) throw;
  }

  // Copy, shift or fill characters.
  //
  // Nothing is read or written when there are no characters, so the pointers
  // may then be anything, null included.
  static constexpr void do_copy_chars(value_type* to, view_t from) {
    // gcc -Wrestrict: false positive on a path it invents through the
    // self-overlap branch of `do_replace`.
    PRAGMA_GCC_DIAG(push)
    PRAGMA_GCC_IGNORED("-Wrestrict")
    if (!from.empty()) traits_type::copy(to, from.data(), from.size());
    PRAGMA_GCC_DIAG(pop)
  }
  static constexpr void
  do_move_chars(value_type* to, const value_type* from, size_t count) {
    if (count) traits_type::move(to, from, count);
  }
  static constexpr void
  do_fill_chars(value_type* to, size_t count, value_type ch) {
    if (count) traits_type::assign(to, count, ch);
  }

  // Allocate a buffer with room for `capacity` characters and a terminator,
  // none of them initialized.
  [[nodiscard]] static constexpr std::unique_ptr<value_type[]> do_allocate(
      size_t capacity) {
    do_check_length(capacity);
    return std::make_unique_for_overwrite<value_type[]>(capacity + 1);
  }

  // Free a buffer that `do_allocate` returned and the caller has released.
  static constexpr void do_deallocate(const value_type* buffer) noexcept {
    // gcc -Wfree-nonheap-object: false positive, since a borrowed string is
    // never owned.
    PRAGMA_GCC_DIAG(push)
    PRAGMA_GCC_IGNORED("-Wfree-nonheap-object")
    delete[] buffer;
    PRAGMA_GCC_DIAG(pop)
  }

  // Free the dynamic buffer, if the string owns one, without changing the
  // state.
  //
  // The caller moves to a new state next.
  constexpr void do_release() noexcept {
    if (st_.is_owned()) do_deallocate(st_.data());
  }

  // The capacity for a new dynamic buffer that must hold `needed` characters
  // in place of one of capacity `current`, which is at least twice `current`.
  [[nodiscard]] static constexpr size_t
  do_calc_growth(size_t current, size_t needed) noexcept {
    const auto doubled =
        (current > max_size() / 2) ? max_size() : (2 * current);
    return std::max({needed, doubled, do_calc_min_owned_capacity()});
  }

  // The smallest capacity this family allocates.
  //
  // A `flexi_string` reuses its buffers, so it never takes one smaller than
  // the inline buffer. A `readonly_string` takes exactly what the value needs.
  [[nodiscard]] static constexpr size_t do_calc_min_owned_capacity() noexcept {
    return is_readonly
               ? storage_t::min_owned_capacity
               : std::max(inline_buffer_capacity,
                     storage_t::min_owned_capacity);
  }

  // Whether `[text, text + count]` overlaps the buffer `[buffer, buffer +
  // buffer_count]`.
  //
  // Constant evaluation cannot order unrelated pointers, so there it reports
  // an overlap, which is always safe to assume.
  [[nodiscard]] static constexpr bool does_overlap(const value_type* text,
      size_t count, const value_type* buffer, size_t buffer_count) noexcept {
    if consteval {
      return true;
    } else {
      const std::less_equal<const value_type*> precedes;
      return precedes(buffer, text + count) &&
             precedes(text, buffer + buffer_count);
    }
  }

  // Whether this string borrows characters that `owner` holds in its inline
  // or dynamic buffer, or in its inline buffer alone.
  [[nodiscard]] constexpr bool does_borrow_from(
      const basic_flexi_string& owner) const noexcept {
    if (!st_.is_borrowed()) return false;
    if (!owner.st_.is_inline() && !owner.st_.is_owned()) return false;
    if consteval {
      return false;
    } else {
      return does_overlap(data(), size(), owner.data(), owner.capacity());
    }
  }
  [[nodiscard]] constexpr bool does_borrow_from_inline(
      const basic_flexi_string& owner) const noexcept {
    return owner.st_.is_inline() && does_borrow_from(owner);
  }

  // Replace the value with a copy of `other`'s, as copy assignment does.
  constexpr basic_flexi_string& do_copy(const basic_flexi_string& other) {
    if constexpr (is_readonly) {
      if (other.st_.is_static()) {
        do_release();
        st_.become_borrowed(other.data(), other.size(),
            details::borrow_type::static_borrow);
        return *this;
      }
    }
    return do_assign(other.view());
  }

  // Replace the value with a copy of `text`, or with null when `text` is null.
  constexpr basic_flexi_string& do_assign(oview_t text) {
    if (text.null()) {
      reset();
      return *this;
    }
    if constexpr (is_readonly) {
      return do_store(text.size(), [&](value_type* to) {
        do_move_chars(to, text.data(), text.size());
      });
    } else {
      return do_replace(0, size(), text);
    }
  }

  // Replace the value with `count` copies of `ch`.
  constexpr basic_flexi_string& do_assign_fill(size_t count, value_type ch) {
    if constexpr (is_readonly) {
      return do_store(count, [&](value_type* to) {
        do_fill_chars(to, count, ch);
      });
    } else {
      return do_replace_fill(0, size(), count, ch);
    }
  }

  // Store a new value of `count` characters in a `readonly_string`, calling
  // `write` to produce them.
  //
  // An empty value becomes a borrow of the shared empty string. Any other
  // value goes to the inline buffer when it fits and the string is null or
  // already inline, and to a fresh dynamic buffer otherwise. `write` may read
  // from the string's current value, which is released only afterwards.
  constexpr basic_flexi_string&
  do_store(size_t count, std::invocable<value_type*> auto&& write)
  requires is_readonly
  {
    if (!count) {
      do_release();
      st_.become_borrowed(do_get_empty(), 0,
          details::borrow_type::static_borrow);
    } else if ((st_.is_null() || st_.is_inline()) &&
               (count <= inline_buffer_capacity))
    {
      auto* const buffer = st_.become_inline(count);
      write(buffer);
      buffer[count] = value_type{};
    } else {
      const auto fresh_capacity =
          std::max(count, do_calc_min_owned_capacity());
      auto fresh = do_allocate(fresh_capacity);
      write(fresh.get());
      fresh[count] = value_type{};
      do_release();
      st_.become_owned(fresh.release(), count, fresh_capacity);
    }
    return *this;
  }

  // Copy a value that is inline or borrowed into a dynamic buffer that the
  // string owns.
  constexpr void do_make_owned() {
    const auto kept = st_.view();
    const auto count = kept.size();
    const auto fresh_capacity = std::max(count, do_calc_min_owned_capacity());
    auto fresh = do_allocate(fresh_capacity);
    do_copy_chars(fresh.get(), kept);
    fresh[count] = value_type{};
    st_.become_owned(fresh.release(), count, fresh_capacity);
  }

  // The worker for `attach`.
  template<typename Element>
  [[nodiscard]] constexpr bool do_attach(string_buffer<Element>& buffer) {
    if (!buffer.data) {
      reset();
      return true;
    }
    if (buffer.string_size >= buffer.buffer_size)
      throw std::invalid_argument{
          "string_buffer has no room for a terminator"};
    const auto count = buffer.string_size;
    if constexpr (std::is_const_v<Element>) {
      if (buffer.data[count] != value_type{})
        throw std::invalid_argument{"string_buffer is not terminated"};
    }

    // A buffer too small for the storage to own has its characters copied.
    if (buffer.buffer_size <= storage_t::min_owned_capacity) {
      do_release();
      auto* const inline_buffer = st_.become_inline(count);
      do_copy_chars(inline_buffer, view_t(buffer.data.get(), count));
      inline_buffer[count] = value_type{};
      buffer.data.reset();
      return false;
    }

    if constexpr (!std::is_const_v<Element>) buffer.data[count] = value_type{};
    do_release();
    st_.become_owned(buffer.data.release(), count, buffer.buffer_size - 1);
    return true;
  }

  // Append `text`.
  //
  // A null source leaves a null string null.
  constexpr basic_flexi_string& do_append(oview_t text)
  requires(!is_readonly)
  {
    if (!text.null() || !null()) do_replace(size(), 0, text);
    return *this;
  }

  // Insert `text` at `pos`.
  //
  // A null source leaves a null string null.
  constexpr basic_flexi_string& do_insert(size_t pos, oview_t text)
  requires(!is_readonly)
  {
    do_check_pos(pos, "insert");
    if (!text.null() || !null()) do_replace(pos, 0, text);
    return *this;
  }

  // Replace up to `count` characters at `pos` with `text`, after checking
  // `pos`.
  constexpr basic_flexi_string&
  do_replace_at(size_t pos, size_t count, view_t text)
  requires(!is_readonly)
  {
    do_check_pos(pos, "replace");
    return do_replace(pos, std::min(count, size() - pos), text);
  }

  // Null strings that are about to hold `count` characters are put in inline
  // mode and left empty, when they fit there.
  constexpr void do_null_to_inline_if_fits(size_t count) noexcept {
    if (null() && (count <= inline_buffer_capacity))
      st_.become_inline(0)[0] = value_type{};
  }

  // The size after `removed` of `old_size` characters give way to `added`,
  // which must be one the string can have.
  [[nodiscard]] static constexpr size_t
  do_calc_new_size(size_t old_size, size_t removed, size_t added) {
    const auto kept = old_size - removed;
    if (added > max_size() - kept)
      throw std::length_error{"flexi_string length"};
    return kept + added;
  }

  // `do_replace` replaces the `removed` characters at `pos` with `text`,
  // which may be part of this string.
  //
  // `pos` and `removed` must be within the string. The buffer is reused when
  // the result fits it, and otherwise the result is built in a new one before
  // the old one is released.
  //
  // NOLINTBEGIN(bugprone-suspicious-stringview-data-usage)
  constexpr basic_flexi_string&
  do_replace(size_t pos, size_t removed, view_t text)
  requires(!is_readonly)
  {
    // A null string holds nothing, so what is added is all that it will hold.
    const auto added = text.size();
    do_null_to_inline_if_fits(added);

    const auto old = st_.span();
    const auto new_size = do_calc_new_size(old.size(), removed, added);
    const auto tail = old.size() - pos - removed;

    if (const auto old_capacity = capacity(); new_size > old_capacity) {
      const view_t kept(old.data(), old.size());
      const auto fresh_capacity = do_calc_growth(old_capacity, new_size);
      auto fresh = do_allocate(fresh_capacity);
      do_copy_chars(fresh.get(), kept.substr(0, pos));
      do_copy_chars(fresh.get() + pos, text);
      do_copy_chars(fresh.get() + pos + added, kept.substr(pos + removed));
      fresh[new_size] = value_type{};
      do_release();
      st_.become_owned(fresh.release(), new_size, fresh_capacity);
      return *this;
    }

    auto* const buffer = old.data();
    auto* const hole = buffer + pos;
    if (!added || !does_overlap(text.data(), added, buffer, old.size())) {
      do_move_chars(hole + added, hole + removed, tail);
      do_copy_chars(hole, text);
    } else if consteval {
      // The pointers cannot be compared, so work from a copy of the source.
      const auto copy = do_allocate(added);
      do_copy_chars(copy.get(), text);
      do_move_chars(hole + added, hole + removed, tail);
      do_copy_chars(hole, view_t(copy.get(), added));
    } else {
      do_replace_from_self(hole, removed, text.data(), added, tail);
    }
    st_.set_size(new_size);
    buffer[new_size] = value_type{};
    return *this;
  }
  // NOLINTEND(bugprone-suspicious-stringview-data-usage)

  // Replace the `removed` characters at `hole` with the `added` characters at
  // `text`, which lie in the same buffer, moving the `tail` characters that
  // follow the hole.
  static constexpr void do_replace_from_self(value_type* hole, size_t removed,
      const value_type* text, size_t added, size_t tail) noexcept {
    // A source that is no longer than the hole is copied before the tail
    // moves down over it.
    if (added <= removed) do_move_chars(hole, text, added);
    if (added != removed) do_move_chars(hole + added, hole + removed, tail);
    if (added <= removed) return;

    // The tail has moved up by `shift`, and any of the source that was in
    // it has moved too.
    const auto shift = added - removed;
    const auto* const old_tail = hole + removed;
    if (text + added <= old_tail) {
      do_move_chars(hole, text, added);
    } else if (text >= old_tail) {
      do_copy_chars(hole, view_t(text + shift, added));
    } else {
      const auto before = static_cast<size_t>(old_tail - text);
      do_move_chars(hole, text, before);
      do_copy_chars(hole + before, view_t(hole + added, added - before));
    }
  }

  // `do_replace_fill` replaces the `removed` characters at `pos` with `added`
  // copies of `ch`, under the rules of `do_replace`.
  constexpr basic_flexi_string&
  do_replace_fill(size_t pos, size_t removed, size_t added, value_type ch)
  requires(!is_readonly)
  {
    do_null_to_inline_if_fits(added);

    const auto old = st_.span();
    const auto new_size = do_calc_new_size(old.size(), removed, added);
    const auto tail = old.size() - pos - removed;

    if (const auto old_capacity = capacity(); new_size > old_capacity) {
      const view_t kept(old.data(), old.size());
      const auto fresh_capacity = do_calc_growth(old_capacity, new_size);
      auto fresh = do_allocate(fresh_capacity);
      do_copy_chars(fresh.get(), kept.substr(0, pos));
      do_fill_chars(fresh.get() + pos, added, ch);
      do_copy_chars(fresh.get() + pos + added, kept.substr(pos + removed));
      fresh[new_size] = value_type{};
      do_release();
      st_.become_owned(fresh.release(), new_size, fresh_capacity);
      return *this;
    }

    auto* const buffer = old.data();
    auto* const hole = buffer + pos;
    do_move_chars(hole + added, hole + removed, tail);
    do_fill_chars(hole, added, ch);
    st_.set_size(new_size);
    buffer[new_size] = value_type{};
    return *this;
  }

  // Concatenate two views into a new `flexi_string`, which is null only when
  // both views are.
  [[nodiscard]] static constexpr mutable_t do_join(oview_t l, oview_t r) {
    mutable_t joined;
    if (l.null() && r.null()) return joined;
    joined.resize_uninitialized(l.size() + r.size());
    do_copy_chars(joined.data(), l);
    do_copy_chars(joined.data() + l.size(), r);
    return joined;
  }

#pragma endregion
#pragma region Data members

  storage_t st_;

#pragma endregion
};

#pragma endregion
#pragma region Erasure by value

// Remove every character equal to `ch`, or for which `pred` is true, and
// return how many were removed.
template<CharType CharT, flexi_string_policy Policy, typename U>
constexpr size_t erase(basic_flexi_string<CharT, Policy>& s, const U& ch) {
  const auto removed = std::ranges::remove(s, ch);
  const auto count = removed.size();
  s.erase(removed.begin(), removed.end());
  return count;
}
template<CharType CharT, flexi_string_policy Policy, typename Pred>
constexpr size_t erase_if(basic_flexi_string<CharT, Policy>& s, Pred pred) {
  const auto removed = std::ranges::remove_if(s, std::move(pred));
  const auto count = removed.size();
  s.erase(removed.begin(), removed.end());
  return count;
}

#pragma endregion

} // namespace flexistring

// Both families keep a terminator after their characters, so a
// `basic_cstring_view` accepts either without a check.
template<typename CharT, flexi_string_policy Policy>
constexpr bool is_terminated_string_v<basic_flexi_string<CharT, Policy>> =
    true;

namespace literals {

#pragma region UDL

// A `readonly_string` that borrows the literal as Static, so it allocates
// nothing and every copy shares the literal.
consteval basic_flexi_string<const char>
operator""_rs(const char* ps, size_t n) noexcept {
  return borrow_static(operator""_csv(ps, n));
}
consteval basic_flexi_string<const wchar_t>
operator""_rs(const wchar_t* ps, size_t n) noexcept {
  return borrow_static(operator""_csv(ps, n));
}
consteval basic_flexi_string<const char8_t>
operator""_rs(const char8_t* ps, size_t n) noexcept {
  return borrow_static(operator""_csv(ps, n));
}
consteval basic_flexi_string<const char16_t>
operator""_rs(const char16_t* ps, size_t n) noexcept {
  return borrow_static(operator""_csv(ps, n));
}
consteval basic_flexi_string<const char32_t>
operator""_rs(const char32_t* ps, size_t n) noexcept {
  return borrow_static(operator""_csv(ps, n));
}

// A `flexi_string` holding a copy of the literal, in the manner of `"abc"s`.
[[nodiscard]] constexpr basic_flexi_string<char>
operator""_fs(const char* ps, size_t n) {
  return {ps, n};
}
[[nodiscard]] constexpr basic_flexi_string<wchar_t>
operator""_fs(const wchar_t* ps, size_t n) {
  return {ps, n};
}
[[nodiscard]] constexpr basic_flexi_string<char8_t>
operator""_fs(const char8_t* ps, size_t n) {
  return {ps, n};
}
[[nodiscard]] constexpr basic_flexi_string<char16_t>
operator""_fs(const char16_t* ps, size_t n) {
  return {ps, n};
}
[[nodiscard]] constexpr basic_flexi_string<char32_t>
operator""_fs(const char32_t* ps, size_t n) {
  return {ps, n};
}

#pragma endregion

} // namespace literals
} // namespace corvid

// The strings have `begin` and `end`, so without this they would be claimed by
// the std range formatter and print as a list of characters.
//
// The constraints repeat the standard's own so that this specialization
// subsumes it.
//
// NOLINTBEGIN(bugprone-std-namespace-modification)
template<corvid::AnyFlexiString S>
requires std::ranges::input_range<S> && std::same_as<S, std::remove_cvref_t<S>>
constexpr std::range_format std::format_kind<S> = std::range_format::disabled;

// Format as the view, with a null string as an empty field.
template<typename CharT, corvid::flexi_string_policy Policy>
struct std::formatter<corvid::basic_flexi_string<CharT, Policy>,
    std::remove_const_t<CharT>>
    : corvid::nullable_formatter<
          std::basic_string_view<std::remove_const_t<CharT>>,
          std::remove_const_t<CharT>, corvid::null_formatting::empty> {
  using base = corvid::nullable_formatter<
      std::basic_string_view<std::remove_const_t<CharT>>,
      std::remove_const_t<CharT>, corvid::null_formatting::empty>;

  template<typename FormatContext>
  auto format(const corvid::basic_flexi_string<CharT, Policy>& s,
      FormatContext& ctx) const {
    std::optional<std::basic_string_view<std::remove_const_t<CharT>>> value;
    if (s.has_value()) value = s.view();
    return base::format(value, ctx);
  }
};

// Hash as the view, so that a string hashes the same as the
// `std::basic_string_view` it compares equal to, with null and empty alike.
template<typename CharT, corvid::flexi_string_policy Policy>
struct std::hash<corvid::basic_flexi_string<CharT, Policy>> {
  [[nodiscard]] size_t operator()(
      const corvid::basic_flexi_string<CharT, Policy>& s) const noexcept {
    return std::hash<std::basic_string_view<std::remove_const_t<CharT>>>{}(
        s.view());
  }
};
// NOLINTEND(bugprone-std-namespace-modification)
