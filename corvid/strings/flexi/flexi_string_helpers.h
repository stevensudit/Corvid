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
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ios>
#include <istream>
#include <limits>
#include <memory>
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
#include "../../meta/containers.h"
#include "../../meta/crossplatform.h"

#include "flexi_string_policy.h"
#include "flexi_string_concepts.h"
#include "flexi_string_storage.h"

// Flexi string helpers
//
// This header defines `flexi_string_helpers`, the functions that
// `basic_flexi_string` is built from and that are not members of it.

namespace corvid { inline namespace flexistring { namespace implementation {

#pragma region flexi_string_helpers

// `flexi_string_helpers` is the set of functions that a `basic_flexi_string`
// is built from, none of which is a member of the string.
//
// Each works on what it is passed, which is characters, sizes, a storage, or
// a string through its public members.
//
// Its parameters are those of the string it serves, so that the two agree on
// the character type, the family and the inline capacity.
template<CharType CharT, flexi_string_policy Policy>
struct flexi_string_helpers {
#pragma region Types

  using value_type = std::remove_const_t<CharT>;
  using traits_type = std::char_traits<value_type>;
  using view_t = std::basic_string_view<value_type>;
  using cview_t = basic_cstring_view<view_t>;
  using oview_t = basic_opt_string_view<void, value_type>;
  using span_t = std::span<value_type>;
  using const_span_t = std::span<const value_type>;
  using const_iterator = const value_type*;

  // Whether this is the read-only family.
  static constexpr bool is_readonly = std::is_const_v<CharT>;

  // The mutable string under this policy.
  using mutable_t = basic_flexi_string<value_type, Policy>;

  // The type of a dynamic buffer for this string.
  using buffer_t = string_buffer<CharT>;
  using unowned_buffer_t = string_buffer_unowned<CharT>;

  using mutable_buffer_t = string_buffer<value_type>;
  using const_buffer_t = string_buffer<const CharT>;

  // The number of characters the inline buffer holds, terminator excluded.
  static constexpr size_t inline_buffer_capacity =
      (Policy.inline_size / sizeof(value_type)) - 1;

  using storage_t = flexi_string_storage<CharT, inline_buffer_capacity>;

#pragma endregion
#pragma region Sources

  // The shared empty string that `c_str` returns for a null string and that
  // an emptied `readonly_string` borrows.
  [[nodiscard]] static constexpr const value_type* empty_cstr() noexcept {
    return cview_t{}.c_str();
  }

  // Turn a null view into an empty one.
  //
  // A list or a pair of iterators with no characters is an empty source and
  // never a null one, even though the pointer behind it may be null.
  [[nodiscard]] static constexpr view_t null_as_empty(view_t text) noexcept {
    return text.data() ? text : view_t{empty_cstr()};
  }

  // Collect a range that cannot be viewed in place.
  template<typename R>
  [[nodiscard]] static constexpr std::basic_string<value_type>
  gather(R&& chars) {
    std::basic_string<value_type> gathered;
    for (auto&& ch : chars) gathered.push_back(static_cast<value_type>(ch));
    return gathered;
  }

  // Count the number of characters between two iterators.
  [[nodiscard]] static constexpr size_t
  count_from_iters(const_iterator first, const_iterator last) noexcept {
    return static_cast<size_t>(last - first);
  }

#pragma endregion
#pragma region Sizes

  // The most characters a string can hold.
  [[nodiscard]] static constexpr size_t max_size() noexcept {
    return (std::numeric_limits<ptrdiff_t>::max() / sizeof(value_type)) - 1;
  }

  static constexpr void check_against_max_length(size_t count) {
    if (count > max_size()) throw std::length_error{"flexi_string length"};
  }
  static constexpr void check_pos(size_t pos, size_t size, const char* what) {
    if (pos > size) throw std::out_of_range{what};
  }

  // Calculate the size of a string after a replacement.
  //
  // The string has `old_size` characters, of which `removed` are taken out,
  // and then `added` new ones are put in. `removed` must not exceed
  // `old_size`. Throws `std::length_error` when the result would exceed
  // `max_size()`.
  [[nodiscard]] static constexpr size_t
  calc_new_size(size_t old_size, size_t removed, size_t added) {
    assert(removed <= old_size);
    const auto kept = old_size - removed;
    if (added > max_size() - kept)
      throw std::length_error{"flexi_string length"};
    return kept + added;
  }

  // Calculate the capacity of the dynamic buffer that replaces one that is too
  // small.
  //
  // `current` is the capacity being outgrown, and `needed` is the number of
  // characters that the new buffer must hold. The result is guaranteed to be
  // big enough to hold `needed` without being smaller than the minimum or
  // larger than the maximum. For now, it doubles the current capacity until it
  // is big enough.
  [[nodiscard]] static constexpr size_t
  calc_growth(size_t current, size_t needed) noexcept {
    const auto doubled =
        (current > max_size() / 2) ? max_size() : (2 * current);
    return std::max({needed, doubled, calc_min_allocated_capacity()});
  }

  // The smallest capacity this family allocates.
  //
  // A `flexi_string` reuses its buffers, so it never takes one smaller than
  // the inline buffer. A `readonly_string` takes exactly what the value needs.
  [[nodiscard]] static constexpr size_t
  calc_min_allocated_capacity() noexcept {
    return is_readonly
               ? storage_t::min_owned_capacity
               : std::max(inline_buffer_capacity,
                     storage_t::min_owned_capacity);
  }

#pragma endregion
#pragma region Characters

  // Copy, shift, or fill characters.
  //
  // `from` must be the same size as `to`, and only `move_chars` allows them to
  // overlap. Nothing is read or written when there are no characters, so the
  // spans may then point anywhere, null included.
  static constexpr void copy_chars(span_t to, const_span_t from) {
    assert(to.size() == from.size());
    // Constant evaluation cannot order unrelated pointers.
    if !consteval { assert(is_disjoint(to, from)); }
    // gcc -Wrestrict: false positive on a path it invents through the
    // self-overlap branch of the string's `do_replace`.
    PRAGMA_GCC_DIAG(push)
    PRAGMA_GCC_IGNORED("-Wrestrict")
    if (!from.empty()) traits_type::copy(to.data(), from.data(), from.size());
    PRAGMA_GCC_DIAG(pop)
  }
  static constexpr void move_chars(span_t to, const_span_t from) {
    assert(to.size() == from.size());
    if (!from.empty()) traits_type::move(to.data(), from.data(), from.size());
  }
  static constexpr void fill_chars(span_t to, value_type ch) {
    if (!to.empty()) traits_type::assign(to.data(), to.size(), ch);
  }

  // Whether `text` overlaps `buffer` or touches either end of it.
  //
  // Constant evaluation cannot order unrelated pointers, so there it reports
  // an overlap, which is always safe to assume.
  [[nodiscard]] static constexpr bool
  does_overlap(view_t text, view_t buffer) noexcept {
    if consteval {
      return true;
    } else {
      const std::less_equal<const value_type*> precedes;
      return precedes(buffer.data(), text.data() + text.size()) &&
             precedes(text.data(), buffer.data() + buffer.size());
    }
  }

  // Replace part of a string, in place, with text taken from that same string.
  //
  // `whole` is the string as it stands, `removed` is the part of it that goes
  // away, and `inserted` is what takes its place. The characters of `whole`
  // that follow `removed` are its tail, which moves to follow `inserted`:
  //
  //   before:  [ head | removed | tail ]
  //   after:   [ head | inserted | tail ]
  //
  // Both `removed` and `inserted` must lie within `whole`. `inserted` may
  // overlap any of the three parts. The buffer must have room for the result,
  // which may be longer than `whole`. No terminator is written.
  //
  // Text from anywhere else must not be passed. The characters of `inserted`
  // are found by where they are once the tail has moved, which is only right
  // for text that is part of `whole`.
  static constexpr void replace_from_self(span_t whole, const_span_t removed,
      view_t inserted) noexcept {
    assert((removed.data() >= whole.data()) &&
           (removed.data() + removed.size() <= whole.data() + whole.size()));
    assert((inserted.data() >= whole.data()) &&
           (inserted.data() + inserted.size() <= whole.data() + whole.size()));
    const auto pos = static_cast<size_t>(removed.data() - whole.data());
    const auto old_tail = whole.subspan(pos + removed.size());
    const span_t target(whole.data() + pos, inserted.size());
    const span_t new_tail(target.data() + target.size(), old_tail.size());

    // Text that is no longer than what it replaces is copied first, because
    // the tail then moves down and may cover where the text was.
    if (inserted.size() <= removed.size()) {
      move_chars(target, inserted);
      if (inserted.size() < removed.size()) move_chars(new_tail, old_tail);
      return;
    }

    // Longer text needs the tail moved up first, to make room.
    //
    // Any of the text that was in the tail moved up with it, by `shift`. So
    // the text is taken in two pieces, either of which may be empty. The
    // piece before the old start of the tail is still where it was, and the
    // rest is `shift` characters higher.
    move_chars(new_tail, old_tail);
    const auto shift = inserted.size() - removed.size();
    const auto before =
        (inserted.data() >= old_tail.data())
            ? 0UZ
            : std::min(static_cast<size_t>(old_tail.data() - inserted.data()),
                  inserted.size());
    const const_span_t moved(inserted.data() + before + shift,
        inserted.size() - before);
    move_chars(target.first(before), const_span_t(inserted).first(before));
    copy_chars(target.subspan(before), moved);
  }

#pragma endregion
#pragma region Allocation

  // Allocate a `string_buffer` of `capacity`, filling it with `text` if
  // provided. A thin wrapper that adds a size check.
  [[nodiscard]] static constexpr auto allocate(size_t capacity) {
    check_against_max_length(capacity);
    return string_buffer<value_type>::make(capacity);
  }
  [[nodiscard]] static constexpr auto allocate(size_t capacity, view_t text) {
    check_against_max_length(capacity);
    return string_buffer<value_type>::make(capacity, text);
  }

  // Check that `buffer` can be adopted as the value of a string.
  //
  // Throws `std::invalid_argument` when a buffer that is not null has no room
  // for a terminator, or is const and not terminated.
  template<CharType Element>
  static constexpr void check_buffer(const string_buffer<Element>& buffer) {
    if (buffer.null()) return;
    if (buffer.string_size >= buffer.buffer_size)
      throw std::invalid_argument{
          "string_buffer has no room for a terminator"};
    if constexpr (std::is_const_v<Element>) {
      if (buffer.data[buffer.string_size] != value_type{})
        throw std::invalid_argument{"string_buffer is not terminated"};
    }
  }

#pragma endregion
#pragma region Storage

  // Free the dynamic buffer, if `st` owns one, which leaves it null.
  static constexpr void dealloc_owned(storage_t& st) noexcept {
    // gcc -Wfree-nonheap-object: false positive, since a borrowed string is
    // never owned.
    PRAGMA_GCC_DIAG(push)
    PRAGMA_GCC_IGNORED("-Wfree-nonheap-object")
    // Ignore returned buffer so that it is immediately destroyed.
    if (st.is_owned()) std::ignore = st.detach();
    PRAGMA_GCC_DIAG(pop)
  }

  // Make `st` own `fresh`, freeing a buffer that it owned before.
  //
  // `fresh` must be terminated and large enough for `st` to own.
  static constexpr void
  replace_buffer(storage_t& st, buffer_t&& fresh) noexcept {
    // A buffer with no terminator has a null `c_view`.
    assert(!fresh.c_view().null());
    dealloc_owned(st);
    st.attach(std::move(fresh));
  }

  // Whether one string borrows its characters from another string's buffer,
  // for use in assertions.
  //
  // It is true when `borrower` has borrowed text that points into the inline
  // or dynamic buffer of `owner`, anywhere within its capacity. Changing or
  // freeing that buffer would then leave `borrower` dangling.
  //
  // It is false when `owner` has no buffer of its own, which is when it is
  // null or is itself a borrower. It is also false during constant evaluation,
  // which cannot compare the addresses.
  [[nodiscard]] static constexpr bool does_borrow_from(
      const storage_t& borrower, const storage_t& owner) noexcept {
    if (!borrower.is_borrowed()) return false;
    if (!owner.is_inline() && !owner.is_owned()) return false;
    if consteval {
      return false;
    } else {
      return does_overlap(borrower.view(),
          view_t(owner.data(), owner.capacity()));
    }
  }

  // Whether one string borrows its characters from another string's inline
  // buffer, for use in assertions.
  [[nodiscard]] static constexpr bool does_borrow_from_inline(
      const storage_t& borrower, const storage_t& owner) noexcept {
    return owner.is_inline() && does_borrow_from(borrower, owner);
  }

  // Make null strings that are about to hold `count` characters inline and
  // empty.
  static constexpr void
  null_to_inline_if_fits(storage_t& st, size_t count) noexcept {
    if (st.is_null() && (count <= inline_buffer_capacity))
      st.become_inline(0)[0] = value_type{};
  }

  // Move the value of `st` to a fresh dynamic buffer with room for `capacity`
  // characters, which `st` then owns.
  //
  // `capacity` must be at least the size of the value. A buffer that `st`
  // owned is freed.
  static constexpr void reallocate(storage_t& st, size_t capacity) {
    assert(capacity >= st.size());
    replace_buffer(st, allocate(capacity, st.view()));
  }

  // `reallocate_replacing` moves the value of `st` to a fresh dynamic buffer
  // with room for `capacity` characters, replacing the part of it that
  // `replace` covers with the characters that `write` produces.
  //
  // `write` is handed the room it may fill, which is all of the buffer that
  // the kept characters do not need, and returns how many characters it
  // produced. It may read from the current value, which is freed only
  // afterwards. `replace` must lie within the value, and `capacity` must be
  // enough to fit the characters kept.
  static constexpr void reallocate_replacing(storage_t& st, size_t capacity,
      const_span_t replace, InvocableR<size_t, span_t> auto&& write) {
    const const_span_t kept(st.span());
    const const_span_t head(kept.data(), replace.data());
    const const_span_t tail(replace.data() + replace.size(),
        kept.data() + kept.size());
    assert((replace.data() >= kept.data()) &&
           (replace.data() + replace.size() <= kept.data() + kept.size()));
    assert(capacity >= head.size() + tail.size());
    auto fresh = allocate(capacity);
    fresh.overwrite([&](span_t to) {
      copy_chars(to.first(head.size()), head);
      const auto room =
          to.subspan(head.size(), to.size() - head.size() - tail.size());
      const auto added = static_cast<size_t>(write(room));
      assert(added <= room.size());
      copy_chars(to.subspan(head.size() + added, tail.size()), tail);
      return head.size() + added + tail.size();
    });
    replace_buffer(st, std::move(fresh));
  }

  // Copy a value that is inline or borrowed into a dynamic buffer that `st`
  // owns.
  static constexpr void make_owned(storage_t& st) {
    reallocate(st, std::max(st.size(), calc_min_allocated_capacity()));
  }

  // Free the dynamic buffer, if `st` owns one, and borrow the shared empty
  // string.
  static constexpr void borrow_empty(storage_t& st) noexcept
  requires is_readonly
  {
    dealloc_owned(st);
    st.become_borrowed(cview_t{empty_cstr()}, borrow_type::static_borrow);
  }

  // Store a new value in `st`, which belongs to a `readonly_string`, calling
  // `write` to produce it in a buffer with room for at least `min_capacity`
  // characters.
  //
  // The buffer is the inline one when `min_capacity` fits there and the
  // string is null or already inline, and a fresh dynamic one otherwise.
  // `write` is handed all the room of that buffer and returns how many
  // characters it produced. It may read from the string's current value,
  // which is freed only afterwards.
  //
  // A value of no characters becomes a borrow of the shared empty string.
  // With a `min_capacity` of 0, that is the result and `write` is not called.
  static constexpr void store(storage_t& st, size_t min_capacity,
      InvocableR<size_t, span_t> auto&& write)
  requires is_readonly
  {
    if (min_capacity) {
      if ((st.is_null() || st.is_inline()) &&
          (min_capacity <= inline_buffer_capacity))
      {
        const span_t room(st.become_inline(0), inline_buffer_capacity);
        const auto count = static_cast<size_t>(write(room));
        assert(count <= room.size());
        if (count) {
          st.become_inline(count)[count] = value_type{};
          return;
        }
      } else {
        auto fresh =
            allocate(std::max(min_capacity, calc_min_allocated_capacity()));
        fresh.overwrite(write);
        if (fresh.string_size) {
          replace_buffer(st, std::move(fresh));
          return;
        }
      }
    }

    // Nothing was produced, so the value is the shared empty string.
    borrow_empty(st);
  }

#pragma endregion
#pragma region Concatenation

  // Concatenate two views into a new `flexi_string`, which is null only when
  // both views are.
  [[nodiscard]] static constexpr mutable_t join(oview_t l, oview_t r) {
    mutable_t joined;
    if (l.null() && r.null()) return joined;
    joined.resize_uninitialized(l.size() + r.size());
    const span_t to(joined);
    copy_chars(to.first(l.size()), view_t{l});
    copy_chars(to.last(r.size()), view_t{r});
    return joined;
  }

#pragma endregion
#pragma region Streams

  // Why `extract` stopped.
  enum class extraction_end : uint8_t { stream_end, stop_character, limit };

  // Move characters from `source` to the end of `s`, which must be empty and
  // not null, until `is_stop` accepts the next one, `limit` of them are
  // stored, or the source runs out.
  //
  // The character that stops the extraction is left in the source. If the
  // source throws, the characters taken so far are kept.
  static extraction_end extract(std::basic_streambuf<value_type>& source,
      mutable_t& s, size_t limit, std::predicate<value_type> auto is_stop)
  requires(!is_readonly)
  {
    assert(!s.null() && s.empty());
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
  static void record_input_exception(std::basic_istream<value_type>& is) {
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

#pragma endregion
};

#pragma endregion

}}} // namespace corvid::flexistring::implementation
