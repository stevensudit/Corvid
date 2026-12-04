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
#include <format>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <ostream>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "../meta/concepts.h"
#include "../meta/formatting.h"

namespace corvid { inline namespace stringviewwrapper {

#pragma region is_null_string

namespace details {

// Whether `T` has a `null` member to ask, returning `bool`.
template<typename T>
concept NullReporting = requires(const T& s) {
  { s.null() } -> std::same_as<bool>;
};

// Whether `T` holds a pointer to characters and returns it from `get`, as
// `std::unique_ptr<char[]>` does.
template<typename T>
concept CharTypePointerHolder = requires(const T& s) {
  { s.get() } -> CharTypePointer;
};

} // namespace details

// `is_null_string` determines whether `s` counts as a null string, which is
// distinct from an empty one.
//
// These are null: `nullptr` itself, `std::nullopt` itself, an object whose
// `null` member returns true, an empty `std::optional`, a
// `std::basic_string_view` whose `data` is null, and a null pointer to
// characters, whether raw or returned by the `get` of a smart pointer. Nothing
// else is. A `null` member, when there is one, outranks `get`.
[[nodiscard]] constexpr bool is_null_string(std::nullptr_t) noexcept {
  return true;
}
[[nodiscard]] constexpr bool is_null_string(std::nullopt_t) noexcept {
  return true;
}
template<details::NullReporting T>
[[nodiscard]] constexpr bool
is_null_string(const T& s) noexcept(noexcept(s.null())) {
  return s.null();
}
template<typename T>
[[nodiscard]] constexpr bool
is_null_string(const std::optional<T>& s) noexcept {
  return !s;
}
template<typename CharT, typename Traits>
[[nodiscard]] constexpr bool
is_null_string(std::basic_string_view<CharT, Traits> s) noexcept {
  return !s.data();
}
template<CharTypePointer T>
[[nodiscard]] constexpr bool is_null_string(const T& s) noexcept {
  return !s;
}
template<details::CharTypePointerHolder T>
requires(!details::NullReporting<T>)
[[nodiscard]] constexpr bool
is_null_string(const T& s) noexcept(noexcept(s.get())) {
  return !s.get();
}
template<typename T>
[[nodiscard]] constexpr bool is_null_string(const T&) noexcept {
  return false;
}

#pragma endregion
#pragma region string_view_wrapper

// Whether `T` declares `compares_by_identity`, opting out of the content
// comparison the wrapper family provides by default and selecting the identity
// hash.
template<typename T>
concept IdentityCompared = requires { requires T::compares_by_identity; };

// String view wrapper
//
// CRTP base for value types that hold a `std::basic_string_view` and add the
// things `std::string_view` lacks: a `null` vs `empty` distinction, and a
// `std::optional`-like interface.
//
// It owns the view by composition (no inheritance from `std::string_view`),
// forwards the read-only view API, and leaves construction to the child class
// so each can enforce its own invariants.
//
// `child_t` is the concrete class that inherits this base (the curiously
// recurring parameter), and `char_t` selects the character type. Children
// include `opt_string_view` (unconstrained) and `cstring_view` (guarantees
// zero termination).
//
// The split between base and child is deliberate:
//
// - Read and search operations take anything viewable as `std::string_view`
//   and live here. So does `same`, which imposes this null-vs-empty regime
//   on any view.
// - Operations that hand back a value keep the `child_t` type rather than
//   degrading to `std::string_view` (`value`, the child-returning `value_or`,
//   and `as_optional`), so the result still carries the child's invariants;
//   `swap` is likewise `child_t`-typed so a constrained child can't be
//   corrupted by a sibling.
// - Operations that reslice the view (`substr`, `subview`, `remove_prefix`,
//   `remove_suffix`) are not universally safe (they break `enum_name`, and
//   suffix removal breaks `cstring_view`), so they belong in the children.
template<typename Child, CharType CharT = char>
class string_view_wrapper {
#pragma region Types
public:
  using child_t = Child;
  using char_t = CharT;
  using view_t = std::basic_string_view<char_t>;

  using traits_type = view_t::traits_type;

  // A string over `char_t` with the view's traits and any allocator. Children
  // accept every allocator this way, and no other traits.
  template<typename Alloc = std::allocator<char_t>>
  using string_t = std::basic_string<char_t, traits_type, Alloc>;

  using value_type = view_t::value_type;
  using pointer = view_t::pointer;
  using const_pointer = view_t::const_pointer;
  using reference = view_t::reference;
  using const_reference = view_t::const_reference;
  using const_iterator = view_t::const_iterator;
  using iterator = view_t::iterator;
  using const_reverse_iterator = view_t::const_reverse_iterator;
  using reverse_iterator = view_t::reverse_iterator;
  using size_type = view_t::size_type;
  using difference_type = view_t::difference_type;
  static constexpr size_type npos = view_t::npos;

#pragma endregion
#pragma region Passthrough

  [[nodiscard]] constexpr auto begin() const noexcept { return sv_.begin(); }
  [[nodiscard]] constexpr auto end() const noexcept { return sv_.end(); }
  [[nodiscard]] constexpr auto cbegin() const noexcept { return sv_.cbegin(); }
  [[nodiscard]] constexpr auto cend() const noexcept { return sv_.cend(); }
  [[nodiscard]] constexpr auto rbegin() const noexcept { return sv_.rbegin(); }
  [[nodiscard]] constexpr auto rend() const noexcept { return sv_.rend(); }
  [[nodiscard]] constexpr auto crbegin() const noexcept {
    return sv_.crbegin();
  }
  [[nodiscard]] constexpr auto crend() const noexcept { return sv_.crend(); }

  [[nodiscard]] constexpr auto& operator[](size_type pos) const {
    return sv_[pos];
  }
  [[nodiscard]] constexpr auto& at(size_type pos) const { return sv_.at(pos); }
  [[nodiscard]] constexpr auto& front() const { return sv_.front(); }
  [[nodiscard]] constexpr auto& back() const { return sv_.back(); }
  [[nodiscard]] constexpr auto data() const noexcept { return sv_.data(); }

  [[nodiscard]] constexpr auto size() const noexcept { return sv_.size(); }
  [[nodiscard]] constexpr auto length() const noexcept { return sv_.length(); }
  [[nodiscard]] constexpr auto max_size() const noexcept {
    return sv_.max_size();
  }
  [[nodiscard]] constexpr bool empty() const noexcept { return sv_.empty(); }

  constexpr auto copy(char_t* dest, size_type count, size_type pos = 0) const {
    return sv_.copy(dest, count, pos);
  }

  // Each forwards to the `std::basic_string_view` overload its arguments
  // select, and is `noexcept` exactly when that overload is.
  template<typename... Args>
  [[nodiscard]] constexpr auto compare(Args&&... args) const
      noexcept(noexcept(sv_.compare(std::forward<Args>(args)...))) {
    return sv_.compare(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find(Args&&... args) const
      noexcept(noexcept(sv_.find(std::forward<Args>(args)...))) {
    return sv_.find(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto rfind(Args&&... args) const
      noexcept(noexcept(sv_.rfind(std::forward<Args>(args)...))) {
    return sv_.rfind(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find_first_of(Args&&... args) const
      noexcept(noexcept(sv_.find_first_of(std::forward<Args>(args)...))) {
    return sv_.find_first_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find_last_of(Args&&... args) const
      noexcept(noexcept(sv_.find_last_of(std::forward<Args>(args)...))) {
    return sv_.find_last_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find_first_not_of(Args&&... args) const
      noexcept(noexcept(sv_.find_first_not_of(std::forward<Args>(args)...))) {
    return sv_.find_first_not_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto find_last_not_of(Args&&... args) const
      noexcept(noexcept(sv_.find_last_not_of(std::forward<Args>(args)...))) {
    return sv_.find_last_not_of(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto starts_with(Args&&... args) const
      noexcept(noexcept(sv_.starts_with(std::forward<Args>(args)...))) {
    return sv_.starts_with(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto ends_with(Args&&... args) const
      noexcept(noexcept(sv_.ends_with(std::forward<Args>(args)...))) {
    return sv_.ends_with(std::forward<Args>(args)...);
  }
  template<typename... Args>
  [[nodiscard]] constexpr auto contains(Args&&... args) const
      noexcept(noexcept(sv_.contains(std::forward<Args>(args)...))) {
    return sv_.contains(std::forward<Args>(args)...);
  }

#pragma endregion
#pragma region Underlying

  [[nodiscard]] constexpr view_t view() const noexcept { return sv_; }
  [[nodiscard]] constexpr operator view_t() const noexcept { return sv_; }

#pragma endregion
#pragma region Null

  // Whether `data` is `nullptr`, in addition to being `empty`.
  [[nodiscard]] constexpr bool null() const noexcept { return !sv_.data(); }

  // Like `operator==` but distinguishes `null` from `empty`, imposing this
  // null regime on any view it is compared against.
  [[nodiscard]] constexpr bool same(view_t v) const noexcept {
    return view() == v && null() == !v.data();
  }

#pragma endregion
#pragma region Optional

  // Whether a value is present, meaning not null.
  [[nodiscard]] constexpr bool has_value() const noexcept { return !null(); }
  [[nodiscard]] constexpr explicit operator bool() const noexcept {
    return has_value();
  }
  // The value as the `Child` itself, not a bare `SV`, so the child's
  // invariants carry through `value`, `operator*`, and `operator->`. As with
  // `std::optional`, `value` throws `std::bad_optional_access` when `null`,
  // while `operator*` and `operator->` are undefined when `null`. On an rvalue
  // wrapper, `value` and `operator*` return the child by value so the result
  // cannot dangle.
  [[nodiscard]] constexpr const child_t& value() const& {
    if (null()) throw std::bad_optional_access{};
    return as_child();
  }
  [[nodiscard]] constexpr child_t value() && {
    if (null()) throw std::bad_optional_access{};
    return as_child();
  }
  [[nodiscard]] constexpr const child_t& operator*() const& noexcept {
    assert(!null());
    return as_child();
  }
  [[nodiscard]] constexpr child_t operator*() && noexcept {
    assert(!null());
    return as_child();
  }
  [[nodiscard]] constexpr const child_t* operator->() const noexcept {
    assert(!null());
    return &as_child();
  }

  // Value if present, else `v`. Overloaded on the argument. A
  // `std::string_view` fallback returns a `std::string_view`, while a
  // same-typed child fallback returns the child, so a fallback that meets the
  // child's invariants yields a result that does too.
  [[nodiscard]] constexpr view_t value_or(view_t v) const noexcept {
    return has_value() ? sv_ : v;
  }
  template<std::same_as<child_t> D>
  [[nodiscard]] constexpr D value_or(const D& v) const noexcept {
    return has_value() ? as_child() : v;
  }
  // Convert to `std::optional<child_t>`. Empty when absent, else the child.
  // This is a named method, not a conversion operator, because `std::optional`
  // would prefer its own constructor (wrapping the wrapper into a present
  // optional) over the operator, making the operator dead.
  [[nodiscard]] constexpr std::optional<child_t> as_optional() const noexcept {
    return has_value() ? std::optional<child_t>{as_child()} : std::nullopt;
  }

  // Reset to the child's default value. Routing through `Child{}` lets the
  // child pick that default rather than forcing a bare empty view, and a child
  // with no default (such as `enum_name`) makes this ill-formed when used.
  constexpr void reset() noexcept { sv_ = child_t{}.view(); }

#pragma endregion
#pragma region Swap

  // Swap with another instance of the same concrete type.
  template<std::same_as<child_t> D>
  constexpr void swap(D& other) noexcept {
    sv_.swap(other.sv_);
  }

#pragma endregion
#pragma region Comparison

  // Whether two views have the same address and length, without checking
  // content.
  [[nodiscard]] static constexpr bool identical(view_t l, view_t r) noexcept {
    return (l.data() == r.data()) && (l.size() == r.size());
  }
  [[nodiscard]] constexpr bool identical(view_t v) const noexcept {
    return identical(view(), v);
  }

  // Content comparison against anything viewable as `std::string_view`. `null`
  // and `empty` compare equal here; use `same` to tell them apart. A null
  // string on the right, such as a null `const char*`, compares as empty. A
  // child that compares by identity opts out and supplies its own operators.
  template<typename T>
  requires std::convertible_to<const T&, view_t> &&
           (!IdentityCompared<child_t>)
  [[nodiscard]] friend constexpr bool operator==(const child_t& l,
      const T& r) noexcept(noexcept(from_viewable(r))) {
    return (l.view() == from_viewable(r));
  }
  template<typename T>
  requires std::convertible_to<const T&, view_t> &&
           (!IdentityCompared<child_t>)
  [[nodiscard]] friend constexpr auto operator<=>(const child_t& l,
      const T& r) noexcept(noexcept(from_viewable(r))) {
    return l.view() <=> from_viewable(r);
  }

  // Comparison with `nullptr` or `std::nullopt` itself, which is whether the
  // view is null.
  //
  // This is a test of presence and not of content, so an empty view that is
  // not null is unequal to both, as an engaged `std::optional` is unequal to
  // `std::nullopt`. It differs from comparing with a pointer variable that
  // happens to be null, which is a string like any other and compares as
  // empty. Neither is ordered against a view.
  [[nodiscard]] friend constexpr bool
  operator==(const child_t& l, std::nullptr_t) noexcept {
    return l.null();
  }
  [[nodiscard]] friend constexpr bool
  operator==(const child_t& l, std::nullopt_t) noexcept {
    return l.null();
  }
  friend auto operator<=>(const child_t&, std::nullptr_t) = delete;
  friend auto operator<=>(const child_t&, std::nullopt_t) = delete;

  friend std::basic_ostream<char_t>&
  operator<<(std::basic_ostream<char_t>& os, const child_t& d) {
    return os << d.view();
  }

#pragma endregion
#pragma region Construction
protected:
  // NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
  constexpr explicit string_view_wrapper(view_t sv = view_t{}) noexcept
      : sv_{sv} {}

  // Null-safe pointer construction, so a child that accepts raw pointers
  // routes through here instead of `view_t`'s pointer constructors, which
  // crash (or are undefined) on a null pointer. A null `psz` becomes the null
  // instance; a null `ps` with a non-zero `l` is treated as zero-length.
  constexpr explicit string_view_wrapper(const char_t* psz)
      : sv_{from_ptr(psz)} {}
  constexpr string_view_wrapper(const char_t* ps, size_type l)
      : sv_{from_ptr(ps, l)} {}
  // NOLINTEND(bugprone-crtp-constructor-accessibility)

#pragma endregion
#pragma region Data members

  view_t sv_;

#pragma endregion
#pragma region Helpers
protected:
  // Downcast to the concrete child (CRTP).
  [[nodiscard]] constexpr const child_t& as_child() const noexcept {
    return static_cast<const child_t&>(*this);
  }

  // Null pointer maps to the null (default) instance.
  [[nodiscard]] static constexpr view_t from_ptr(const char_t* psz) {
    return psz ? view_t{psz} : view_t{};
  }
  // Null pointer is always zero-length.
  [[nodiscard]] static constexpr view_t
  from_ptr(const char_t* ps, size_type l) {
    if (!ps && l) l = 0;
    return view_t{ps, l};
  }

  // Null string maps to the null (default) instance, without being converted.
  template<typename T>
  [[nodiscard]] static constexpr view_t from_viewable(const T& r) noexcept(
      noexcept(is_null_string(r)) && noexcept(view_t{r})) {
    return is_null_string(r) ? view_t{} : view_t{r};
  }

#pragma endregion
};

#pragma endregion
#pragma region Formatter support

namespace details {
// Never defined. Deduces the wrapper base of any public descendant.
template<typename Child, CharType CharT>
void string_view_wrapper_base(const string_view_wrapper<Child, CharT>&);
} // namespace details

// Whether `T` publicly derives from a `string_view_wrapper`, directly as a
// child or through one. Gates the `std::formatter` and `std::hash` below.
template<typename T>
concept StringViewWrapperChild = requires(const T& t) {
  details::string_view_wrapper_base(t);
};

#pragma endregion

}} // namespace corvid::stringviewwrapper

// The wrappers forward `begin`/`end`, so without this they would be claimed by
// the std range formatter and print as a list of chars. Disabling their range
// format leaves the string formatter below as the only match.
//
// A wrapper is also an `input_range`, so the standard's own range-keyed
// `format_kind` partial specialization matches it too. Its constraint
// (`input_range` plus `same_as<W, remove_cvref_t<W>>`) and ours
// (`StringViewWrapperChild`) do not subsume each other, so the choice between
// them is ambiguous, which the standard makes ill-formed and which clang and
// MSVC then resolve differently. Repeat the standard's constraints here so
// ours strictly subsumes it and wins on every compiler.
//
// NOLINTBEGIN(bugprone-std-namespace-modification)
template<corvid::StringViewWrapperChild W>
requires std::ranges::input_range<W> && std::same_as<W, std::remove_cvref_t<W>>
constexpr std::range_format std::format_kind<W> = std::range_format::disabled;

template<corvid::StringViewWrapperChild W, corvid::CharType CharT>
requires std::same_as<CharT, typename W::char_t>
struct std::formatter<W, CharT>
    : corvid::nullable_formatter<std::basic_string_view<CharT>, CharT,
          corvid::null_formatting::empty> {
  using base = corvid::nullable_formatter<std::basic_string_view<CharT>, CharT,
      corvid::null_formatting::empty>;

  // Read through the view API, since a child may hide `operator*`.
  template<typename FormatContext>
  auto format(const W& w, FormatContext& ctx) const {
    std::optional<typename W::view_t> value;
    if (w.has_value()) value = w.view();
    return base::format(value, ctx);
  }
};

// Hash to match equality. A content-compared child hashes as the underlying
// view, so it works as an unordered key and hashes the same as the
// `std::string_view` it compares equal to, with `null` and `empty` alike. An
// identity-compared child hashes the address alone, never the characters. Two
// views over the same address with different lengths are unequal but may
// share a hash.
template<corvid::StringViewWrapperChild W>
struct std::hash<W> {
  [[nodiscard]] size_t operator()(const W& w) const noexcept {
    if constexpr (corvid::IdentityCompared<W>)
      return std::hash<const typename W::char_t*>{}(w.data());
    else
      return std::hash<typename W::view_t>{}(w.view());
  }
};
// NOLINTEND(bugprone-std-namespace-modification)
