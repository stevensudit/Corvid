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
#include <format>
#include <functional>
#include <initializer_list>
#include <ios>
#include <istream>
#include <iterator>
#include <locale>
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

#include "../cstring_view.h"
#include "../opt_string_view.h"
#include "../string_buffer.h"
#include "../../meta/concepts.h"
#include "../../meta/formatting.h"
#include "../../meta/storage_policy.h"

#include "flexi_string_policy.h"
#include "flexi_string_concepts.h"
#include "flexi_string_requests.h"
#include "flexi_string_storage.h"
#include "flexi_string_helpers.h"

// Flexi string
//
// This header defines `basic_flexi_string`, a `std::string` alternative that
// differs from it mainly in how memory is handled. One class template gives
// two families of types:
//
// - `flexi_string` is a mutable string with the `std::string` interface.
// - `readonly_string` is a string whose characters cannot be edited through
//   it, but which can be reassigned. It can keep its characters in its own
//   storage, or borrow them.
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
// it is deep:
//
//   std::map<readonly_string, int> m;
//   m.emplace("no buffer is dynamically allocated for this long key"_rs, 1);
//   readonly_string key{borrow_unchecked(line)};
//   m.emplace(key, 2);  // the stored key is a copy, not a borrow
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
//   // Use full capacity without initializing, then resize it to the number of
//   // chars filled by `sv`, which is a `std::string_view`.
//   s.resize_uninitialized(s.capacity());
//   s.resize_uninitialized(sv.copy(s.data(), s.size()));

namespace corvid {
inline namespace flexistring {

#pragma region basic_flexi_string

// `basic_flexi_string` is a string that keeps its characters in its own
// storage, and in its read-only family can also borrow them.
//
// A const-qualified `CharT` selects the read-only family, in the way that
// `std::span<const T>` relates to `std::span<T>`. The two families are
// unrelated types with well-defined conversions. `basic_flexi_string<char>`
// and `basic_flexi_string<const char>` are aliased as `flexi_string` and
// `readonly_string`, respectively.
//
// Every string is in one of five states, and a `flexi_string` is only ever
// in the first three:
//
// - A Null string has no buffer at all. This is the default-constructed and
//   the moved-from state. It behaves as empty, except that `data()` is
//   `nullptr`, so `null` and `same` distinguishes them.
// - An Inline string keeps its characters inside the object.
// - An Owned string keeps them in a dynamic buffer that it frees.
// - A Static string borrows a buffer promised to outlive every copy and
//   never change. A copy shares it.
// - An Unchecked string borrows with no promise. A copy of it is deep, while a
//   move keeps the borrow.
//
// A string uses its inline buffer for a new value only when the string is null
// or already inline. A value held anywhere else keeps the string out of inline
// mode until it becomes null, is moved onto, or is asked to `shrink_to_fit`.
// The promise this buys is that such a value keeps its address when the string
// is moved.
//
// A `readonly_string` never writes to a buffer it already holds. Therefore,
// assigning it a value that it cannot borrow always allocates a fresh buffer,
// unless the value fits the inline buffer and the rule above allows it.
//
// The class offers the strong exception guarantee: if a member throws, the
// string is unchanged.
template<CharType CharT, flexi_string_policy Policy>
class basic_flexi_string {
  static_assert(Policy.storage == storage_policy::inline_or_dynamic,
      "only the inline-or-dynamic storage policy is implemented");
  static_assert(Policy.overflow == string_overflow::grow,
      "only the growing overflow policy is implemented");
  static_assert(Policy.inline_size % sizeof(CharT) == 0,
      "the inline buffer size must be a multiple of the character size");
  static_assert(Policy.inline_size >= sizeof(size_t),
      "the inline buffer cannot be smaller than the capacity it overlaps");

#pragma region Types
private:
  using help = implementation::flexi_string_helpers<CharT, Policy>;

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

  static constexpr bool is_readonly = help::is_readonly;

  // The two families under this policy.
  using mutable_t = basic_flexi_string<value_type, Policy>;
  using readonly_t = basic_flexi_string<const value_type, Policy>;

  // The types for dynamic and unowned buffers.
  using buffer_t = help::buffer_t;
  using unowned_buffer_t = help::unowned_buffer_t;

  using mutable_buffer_t = help::mutable_buffer_t;
  using const_buffer_t = help::const_buffer_t;

  // The number of characters the inline buffer holds, terminator excluded.
  static constexpr size_t inline_buffer_capacity =
      help::inline_buffer_capacity;

private:
  using storage_t = help::storage_t;
  using const_span_t = help::const_span_t;
  static_assert(storage_t::min_owned_capacity <= inline_buffer_capacity + 1,
      "a buffer too small to be owned must fit the inline buffer");

  // Private access between the two families and among policies.
  template<CharType OtherCharT, flexi_string_policy OtherPolicy>
  friend class basic_flexi_string;

#pragma endregion
#pragma region Construction
public:
  // Null.
  constexpr basic_flexi_string() noexcept = default;
  constexpr explicit basic_flexi_string(std::nullptr_t) noexcept {}
  constexpr explicit basic_flexi_string(std::nullopt_t) noexcept {}

  // Implicit conversion from `nullptr` is rejected, and so is any use of a
  // literal 0 as a null pointer. Without these, either would reach the
  // constructor from a pointer. Each is a template so that it matches its
  // argument exactly, and the first loses to the explicit constructor above
  // when both apply.
  basic_flexi_string(NullPtr auto) = delete;
  basic_flexi_string(std::integral auto) = delete;

  // Copy.
  //
  // A Static borrow is shared, and anything else is copied into the new
  // string's storage, whether inline or dynamic.
  constexpr basic_flexi_string(const basic_flexi_string& other) {
    do_copy(other);
  }

  // Move.
  //
  // The buffer is transferred, with its address and capacity, unless the value
  // was inline, in which case it is copied. `other` is left null.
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

  // The other constructors, mirroring those of `std::basic_string`.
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
    do_assign(help::null_as_empty(view_t{chars}));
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
  // A source for which `is_null_string` is true produces a null string.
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
  // NOLINTBEGIN(google-explicit-constructor)

  // Borrow, without copying.
  //
  // A null source gives a null string.
  constexpr basic_flexi_string(
      implementation::static_borrow<value_type> source) noexcept
  requires is_readonly
  {
    st_.become_borrowed(source.text,
        implementation::borrow_type::static_borrow);
  }
  constexpr basic_flexi_string(
      implementation::unchecked_borrow<value_type> source) noexcept
  requires is_readonly
  {
    st_.become_borrowed(source.text,
        implementation::borrow_type::unchecked_borrow);
  }

  // Empty, with room for the requested number of characters.
  constexpr basic_flexi_string(implementation::capacity_request request)
  requires(!is_readonly)
  {
    reserve(request.capacity);
  }
  // NOLINTEND(google-explicit-constructor)

  // Adopt a buffer, as `attach` does.
  constexpr explicit basic_flexi_string(mutable_buffer_t&& buffer) {
    attach(std::move(buffer));
  }
  constexpr explicit basic_flexi_string(const_buffer_t&& buffer)
  requires is_readonly
  {
    attach(std::move(buffer));
  }

  // A const buffer cannot be adopted by a `flexi_string`.
  basic_flexi_string(const_buffer_t&&)
  requires(!is_readonly)
  = delete;

  constexpr ~basic_flexi_string() { help::dealloc_owned(st_); }

#pragma endregion
#pragma region Assignment

  // Copy assignment.
  //
  // A null source makes the string null. When borrowing is allowed, a Static
  // source is shared. Any other value is copied.
  //
  // A `flexi_string` reuses a dynamic buffer that is large enough, while a
  // `readonly_string` stores it as a new value. Self-assignment does nothing.
  constexpr basic_flexi_string& operator=(const basic_flexi_string& other) {
    return assign(other);
  }

  // Move assignment.
  //
  // The string takes over the state of `other`, releasing what it held, and
  // `other` is left null. When possible, the dynamic buffer of `other` is
  // transferred. For `readonly_string`, this overload also allows move
  // assignment from the temporary produced by implicit conversion from
  // `borrow_static` or `borrow_unchecked`. Self-assignment does nothing.
  //
  // `other` must not borrow from a buffer that this string holds.
  constexpr basic_flexi_string& operator=(
      basic_flexi_string&& other) noexcept {
    return assign(std::move(other));
  }

  // Assignment of `nullptr` or `std::nullopt`, which makes the string null.
  constexpr basic_flexi_string& operator=(std::nullptr_t) noexcept {
    return assign(nullptr);
  }
  constexpr basic_flexi_string& operator=(std::nullopt_t) noexcept {
    return assign(std::nullopt);
  }

  // Assignments to a `flexi_string`, mirroring those of `std::basic_string`,
  // each as a copy.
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
    // False positive: the constraint admits only an rvalue.
    //
    // NOLINTNEXTLINE(bugprone-move-forwarding-reference)
    return assign(std::move(other));
  }

  // `assign` replaces the value, and is what the assignment operators call.
  //
  // Each form with the same parameter as an assignment operator behaves as
  // described for that operator above, whether copying or moving. The other
  // forms offer a proper superset of what the operators support, such as a
  // pointer with a count or a count with a character. Each of those copies its
  // source, so it never borrows.
  //
  // A `readonly_string` has no form that names `borrow_static` or
  // `borrow_unchecked`, and needs none. Both move assignment and the move form
  // of `assign` accept what those return through implicit conversion, and the
  // string then borrows:
  //
  //   key = borrow_static(name);
  //   key.assign(borrow_unchecked(line));
  //
  // A null source makes the string null. A `ch` of 0 is the NUL character, so
  // `assign(count, 0)` fills with it.
  constexpr basic_flexi_string& assign(const basic_flexi_string& other) {
    if (this == &other) return *this;
    return do_copy(other);
  }
  constexpr basic_flexi_string& assign(basic_flexi_string&& other) noexcept {
    if (this == &other) return *this;
    assert(!help::does_borrow_from(other.st_, st_));
    help::dealloc_owned(st_);
    st_.take(other.st_);
    return *this;
  }
  constexpr basic_flexi_string& assign(std::same_as<readonly_t> auto&& other)
  requires(!is_readonly)
  {
    do_assign(other.view());
    other.reset();
    return *this;
  }
  constexpr basic_flexi_string& assign(std::nullptr_t) noexcept {
    reset();
    return *this;
  }
  constexpr basic_flexi_string& assign(std::nullopt_t) noexcept {
    reset();
    return *this;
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
      return do_assign(help::null_as_empty(view_t(first, last)));
    } else {
      const std::basic_string<value_type> gathered(first, last);
      return do_assign(view_t{gathered});
    }
  }
  constexpr basic_flexi_string& assign(
      std::initializer_list<value_type> chars) {
    return do_assign(help::null_as_empty(view_t{chars}));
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
    const auto gathered = help::gather(std::forward<R>(chars));
    return do_assign(view_t{gathered});
  }

  // Exchange values, buffers included.
  constexpr void swap(basic_flexi_string& other) noexcept {
    // Check for the edge case where one string borrows from the inline buffer
    // of the other. See comment for `borrow_unchecked`.
    assert(!help::does_borrow_from_inline(other.st_, st_));
    assert(!help::does_borrow_from_inline(st_, other.st_));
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
    help::dealloc_owned(st_);
    st_.become_null();
  }

#pragma endregion
#pragma region Optional

  // Interface mirroring that of `std::optional<std::basic_string>`, with null
  // as the absent state. Like the `string_view_wrapper` classes, we also
  // provide an explicit Boolean conversion, which is true when the string has
  // a value, meaning it is not null.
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
    return null() ? help::empty_cstr() : st_.data();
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
    return help::max_size();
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
    help::check_against_max_length(count);
    help::null_to_inline_if_fits(st_, count);
    if (count > capacity()) help::reallocate(st_, count);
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
      help::borrow_empty(st_);
    } else {
      help::null_to_inline_if_fits(st_, 0);
      st_.set_size(0);
      st_.data()[0] = {};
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
    if (st_.is_unchecked()) help::make_owned(st_);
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
    if (st_.is_inline()) help::make_owned(st_);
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
    if (st_.is_inline() || st_.is_borrowed()) help::make_owned(st_);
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
  // Returns whether copying was avoided. Throws `std::invalid_argument`,
  // leaving the buffer with the caller, when it has no room for a terminator
  // or it is const and not terminated.
  constexpr bool attach(mutable_buffer_t&& buffer) {
    return do_attach(buffer);
  }
  constexpr bool attach(const_buffer_t&& buffer)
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
  [[nodiscard]] constexpr buffer_t detach() {
    if (null()) return {};
    if (!st_.is_owned()) help::make_owned(st_);
    return st_.detach();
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
  [[nodiscard]] int compare(std::integral auto) const = delete;
  [[nodiscard]] int
  compare(size_t pos, size_t count, std::integral auto) const = delete;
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

  // Comparison with `nullptr` or `std::nullopt` itself, which is whether the
  // string is null.
  //
  // This is a test of presence and not of content, so an empty string that is
  // not null is unequal to both, as an engaged `std::optional` is unequal to
  // `std::nullopt`. It differs from comparing with a pointer variable that
  // happens to be null, which is a string like any other and compares as
  // empty. Neither is ordered against a string.
  [[nodiscard]] friend constexpr bool
  operator==(const basic_flexi_string& l, std::nullptr_t) noexcept {
    return l.null();
  }
  [[nodiscard]] friend constexpr bool
  operator==(const basic_flexi_string& l, std::nullopt_t) noexcept {
    return l.null();
  }
  friend auto operator<=>(const basic_flexi_string&, std::nullptr_t) = delete;
  friend auto operator<=>(const basic_flexi_string&, std::nullopt_t) = delete;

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
    do_replace_fill(do_get_span(size(), 0), 1, ch);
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
    return do_replace_fill(do_get_span(size(), 0), count, ch);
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
    return do_append(help::null_as_empty(view_t{chars}));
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
    const auto gathered = help::gather(std::forward<R>(chars));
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
    help::check_pos(pos, size(), "insert");
    return do_replace_fill(do_get_span(pos, 0), count, ch);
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
    do_replace_fill(do_get_span(pos, 0), count, ch);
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
    do_replace(do_get_span(pos, 0), help::null_as_empty(view_t{chars}));
    return begin() + pos;
  }
  template<std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
               value_type> &&
           (!is_readonly)
  constexpr iterator insert_range(const_iterator at, R&& chars) {
    const auto pos = do_get_pos_from_iter(at);
    const auto gathered = help::gather(std::forward<R>(chars));
    do_replace(do_get_span(pos, 0), view_t{gathered});
    return begin() + pos;
  }

#pragma endregion
#pragma region Erasure

  constexpr basic_flexi_string& erase(size_t pos = 0, size_t count = npos)
  requires(!is_readonly)
  {
    help::check_pos(pos, size(), "erase");
    return do_replace_fill(do_get_span(pos, std::min(count, size() - pos)), 0,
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
    do_replace_fill(const_span_t(first, last), 0, value_type{});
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
    help::check_pos(pos, size(), "replace");
    return do_replace_fill(do_get_span(pos, std::min(count, size() - pos)),
        fill_count, ch);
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
        help::count_from_iters(first, last), oview_t{text});
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, const value_type* text,
      size_t text_count)
  requires(!is_readonly)
  {
    return do_replace_at(do_get_pos_from_iter(first),
        help::count_from_iters(first, last), oview_t(text, text_count));
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, size_t fill_count, value_type ch)
  requires(!is_readonly)
  {
    return do_replace_fill(const_span_t(first, last), fill_count, ch);
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last,
      const BasicStringViewLike<value_type> auto& text)
  requires(!is_readonly)
  {
    return do_replace_at(do_get_pos_from_iter(first),
        help::count_from_iters(first, last), oview_t{text});
  }
  template<std::input_iterator It>
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last, It from, It to)
  requires(!is_readonly)
  {
    const const_span_t replace(first, last);
    if constexpr (is_contiguous_source<It>) {
      return do_replace(replace, help::null_as_empty(view_t(from, to)));
    } else {
      const std::basic_string<value_type> gathered(from, to);
      return do_replace(replace, view_t{gathered});
    }
  }
  constexpr basic_flexi_string& replace(StringIterator<value_type> auto first,
      StringIterator<value_type> auto last,
      std::initializer_list<value_type> chars)
  requires(!is_readonly)
  {
    return do_replace(const_span_t(first, last),
        help::null_as_empty(view_t{chars}));
  }
  template<std::ranges::input_range R>
  requires std::convertible_to<std::ranges::range_reference_t<R>,
               value_type> &&
           (!is_readonly)
  constexpr basic_flexi_string&
  replace_with_range(const_iterator first, const_iterator last, R&& chars) {
    const auto gathered = help::gather(std::forward<R>(chars));
    return do_replace(const_span_t(first, last), view_t{gathered});
  }

#pragma endregion
#pragma region Resizing

  constexpr void resize(size_t count, value_type ch = value_type{})
  requires(!is_readonly)
  {
    const auto old_count = size();
    if (count > old_count)
      do_replace_fill(do_get_span(old_count, 0), count - old_count, ch);
    else
      do_replace_fill(do_get_span(count, old_count - count), 0, ch);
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
    help::check_against_max_length(count);
    help::null_to_inline_if_fits(st_, count);
    if (const auto old_capacity = capacity(); count > old_capacity)
      help::reallocate(st_, help::calc_growth(old_capacity, count));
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
    return help::join(l.view(), oview_t{r});
  }
  template<BasicStringLike<value_type> T>
  requires(!AnyFlexiString<T>)
  [[nodiscard]] friend constexpr mutable_t
  operator+(const T& l, const basic_flexi_string& r) {
    return help::join(oview_t{l}, r.view());
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(const basic_flexi_string& l, value_type r) {
    return help::join(l.view(), view_t(&r, 1));
  }
  [[nodiscard]] friend constexpr mutable_t
  operator+(value_type l, const basic_flexi_string& r) {
    return help::join(view_t(&l, 1), r.view());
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
    r.do_replace_fill(r.do_get_span(0, 0), 1, l);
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
      const auto end =
          help::extract(*is.rdbuf(), s, limit, [&](value_type ch) {
            return classifier.is(std::ctype_base::space, ch);
          });
      if (end == extraction_end::stream_end) state |= std::ios_base::eofbit;
      if (s.empty()) state |= std::ios_base::failbit;
    }
    catch (...) {
      help::record_input_exception(is);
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
      const auto end = help::extract(source, s, max_size(),
          [&](value_type ch) { return traits_type::eq(ch, delim); });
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
      help::record_input_exception(is);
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

  [[nodiscard]] constexpr size_t do_get_pos_from_iter(
      const_iterator at) const noexcept {
    return static_cast<size_t>(at - cbegin());
  }

  // The `count` characters at `pos`, as the part of the value that an edit
  // replaces.
  [[nodiscard]] constexpr const_span_t
  do_get_span(size_t pos, size_t count) const noexcept {
    assert((pos <= capacity()) && (count <= capacity() - pos));
    return const_span_t(data() + pos, count);
  }

  // Why an extraction stopped.
  using extraction_end = help::extraction_end;

  // Replace the value with a copy of `other`'s, as copy assignment does.
  constexpr basic_flexi_string& do_copy(const basic_flexi_string& other) {
    if constexpr (is_readonly) {
      if (other.st_.is_static()) {
        help::dealloc_owned(st_);
        st_.become_borrowed(other.c_view(),
            implementation::borrow_type::static_borrow);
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
      return do_store(text.size(), [&](std::span<value_type> room) {
        help::move_chars(room.first(text.size()), view_t{text});
        return text.size();
      });
    } else {
      return do_replace(do_get_span(0, size()), text);
    }
  }

  // Replace the value with `count` copies of `ch`.
  constexpr basic_flexi_string& do_assign_fill(size_t count, value_type ch) {
    if constexpr (is_readonly) {
      return do_store(count, [&](std::span<value_type> room) {
        help::fill_chars(room.first(count), ch);
        return count;
      });
    } else {
      return do_replace_fill(do_get_span(0, size()), count, ch);
    }
  }

  // Store a new value, which `write` produces in a buffer with room for at
  // least `min_capacity` characters.
  constexpr basic_flexi_string& do_store(size_t min_capacity,
      InvocableR<size_t, std::span<value_type>> auto&& write)
  requires is_readonly
  {
    help::store(st_, min_capacity, write);
    return *this;
  }

  // The worker for `attach`.
  template<typename Element>
  [[nodiscard]] constexpr bool do_attach(string_buffer<Element>& buffer) {
    if (!buffer.data) {
      reset();
      return true;
    }
    help::check_buffer(buffer);
    const auto count = buffer.string_size;

    // A buffer too small for the storage to own has its characters copied.
    if (buffer.buffer_size <= storage_t::min_owned_capacity) {
      help::dealloc_owned(st_);
      auto* const inline_buffer = st_.become_inline(count);
      help::copy_chars(std::span(inline_buffer, count), buffer.text());
      inline_buffer[count] = {};
      buffer.data.reset();
      return false;
    }

    if constexpr (!std::is_const_v<Element>) buffer.data[count] = value_type{};
    help::replace_buffer(st_, std::move(buffer));
    return true;
  }

  // Append `text`.
  //
  // A null source leaves a null string null.
  constexpr basic_flexi_string& do_append(oview_t text)
  requires(!is_readonly)
  {
    if (!text.null() || !null()) do_replace(do_get_span(size(), 0), text);
    return *this;
  }

  // Insert `text` at `pos`.
  //
  // A null source leaves a null string null.
  constexpr basic_flexi_string& do_insert(size_t pos, oview_t text)
  requires(!is_readonly)
  {
    help::check_pos(pos, size(), "insert");
    if (!text.null() || !null()) do_replace(do_get_span(pos, 0), text);
    return *this;
  }

  // Replace up to `count` characters at `pos` with `text`, after checking
  // `pos`.
  constexpr basic_flexi_string&
  do_replace_at(size_t pos, size_t count, view_t text)
  requires(!is_readonly)
  {
    help::check_pos(pos, size(), "replace");
    return do_replace(do_get_span(pos, std::min(count, size() - pos)), text);
  }

  // `do_replace` replaces the part of the value that `replace` covers with
  // `text`, which may be part of this string.
  //
  // `replace` must lie within the string. The buffer is reused when the
  // result fits it, and otherwise the result is built in a new one before the
  // old one is released.
  constexpr basic_flexi_string& do_replace(const_span_t replace, view_t text)
  requires(!is_readonly)
  {
    // The position is measured against the buffer that `replace` points into,
    // which a null string is about to trade for its inline buffer.
    const auto replace_pos = do_get_pos_from_iter(replace.data());

    // A null string holds nothing, so what is added is all that it will hold.
    help::null_to_inline_if_fits(st_, text.size());

    const auto old = st_.span();
    // Relocate so that it points into the current buffer.
    const auto replace_old = old.subspan(replace_pos, replace.size());
    const auto new_size =
        help::calc_new_size(old.size(), replace_old.size(), text.size());

    if (const auto old_capacity = capacity(); new_size > old_capacity) {
      help::reallocate_replacing(st_,
          help::calc_growth(old_capacity, new_size), replace_old,
          [&](std::span<value_type> room) {
            help::copy_chars(room.first(text.size()), text);
            return text.size();
          });
      return *this;
    }

    // The result is built in place, over the old value.
    auto* const buffer = old.data();
    const std::span<value_type> result(buffer, new_size);
    const auto hole = result.subspan(replace_pos, text.size());
    const auto new_tail = result.subspan(replace_pos + text.size());
    const auto old_tail = old.subspan(replace_pos + replace_old.size());
    // TODO: Revisit which text goes to `replace_from_self`, which requires it
    // to lie within the value. `does_overlap` also accepts text that only
    // touches the value or runs past its end into unused capacity, such as a
    // view kept from before a shrink. That text trips the helper's assert, and
    // without asserts it is read from the wrong place when the result is
    // longer. One fix is to send only text wholly within the value to the
    // helper, and to copy any other overlapping text first.
    if (!text.size() || !help::does_overlap(text, st_.view())) {
      help::move_chars(new_tail, old_tail);
      help::copy_chars(hole, text);
    } else if consteval {
      // The pointers cannot be compared, so work from a copy of the source.
      auto copy = help::allocate(text.size(), text);
      help::move_chars(new_tail, old_tail);
      help::copy_chars(hole, copy.text());
    } else {
      help::replace_from_self(old, replace_old, text);
    }
    st_.set_size(new_size);
    buffer[new_size] = value_type{};
    return *this;
  }

  // `do_replace_fill` replaces the part of the value that `replace` covers
  // with `added` copies of `ch`, under the rules of `do_replace`.
  constexpr basic_flexi_string&
  do_replace_fill(const_span_t replace, size_t added, value_type ch)
  requires(!is_readonly)
  {
    // The position is measured against the buffer that `replace` points into,
    // which a null string is about to trade for its inline buffer.
    const auto replace_pos = do_get_pos_from_iter(replace.data());

    // A null string holds nothing, so what is added is all that it will hold.
    help::null_to_inline_if_fits(st_, added);

    const auto old = st_.span();
    // Relocate so that it points into the current buffer.
    const auto replace_old = old.subspan(replace_pos, replace.size());
    const auto new_size =
        help::calc_new_size(old.size(), replace_old.size(), added);

    if (const auto old_capacity = capacity(); new_size > old_capacity) {
      help::reallocate_replacing(st_,
          help::calc_growth(old_capacity, new_size), replace_old,
          [&](std::span<value_type> room) {
            help::fill_chars(room.first(added), ch);
            return added;
          });
      return *this;
    }

    // The result is built in place, over the old value.
    auto* const buffer = old.data();
    const std::span<value_type> result(buffer, new_size);
    const auto hole = result.subspan(replace_pos, added);
    const auto new_tail = result.subspan(replace_pos + added);
    const auto old_tail = old.subspan(replace_pos + replace_old.size());
    help::move_chars(new_tail, old_tail);
    help::fill_chars(hole, ch);
    st_.set_size(new_size);
    buffer[new_size] = value_type{};
    return *this;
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
template<CharType CharT, flexi_string_policy Policy>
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
template<corvid::CharType CharT, corvid::flexi_string_policy Policy>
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
template<corvid::CharType CharT, corvid::flexi_string_policy Policy>
struct std::hash<corvid::basic_flexi_string<CharT, Policy>> {
  [[nodiscard]] size_t operator()(
      const corvid::basic_flexi_string<CharT, Policy>& s) const noexcept {
    return std::hash<std::basic_string_view<std::remove_const_t<CharT>>>{}(
        s.view());
  }
};
// NOLINTEND(bugprone-std-namespace-modification)
