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
#include <optional>
#include <ostream>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "crossplatform.h"
#include "traits.h"

namespace corvid { inline namespace meta { inline namespace concepts {

// Note: Some of these definitions are universal concepts that apply anywhere,
// while others enforce distinctions that are specific to this library.

#pragma region Same type

// `T` must be the same as `U`, ignoring cvref.
template<typename T, typename U>
concept SameAs = std::same_as<T, std::remove_cvref_t<U>>;

#pragma endregion
#pragma region Output streams

// `T` must be a type derived from `std::basic_ostream<C>`.
template<typename T, typename C>
concept BasicOStreamDerived = std::derived_from<T, std::basic_ostream<C>>;

// `T` must be a type derived from `std::ostream`.
template<typename T>
concept OStreamDerived = BasicOStreamDerived<T, char>;

// `T` must derive from `std::basic_ostream<C>` for some code unit `C`.
template<typename T>
concept AnyOStreamDerived = requires {
  typename T::char_type;
} && BasicOStreamDerived<T, typename T::char_type>;

// `T` must be a type that can be inserted into a `std::ostream`.
template<typename T>
concept OStreamable = requires(T t, std::ostream& os) { os << t; };

#pragma endregion
#pragma region Strings

// `T` must be a `std::basic_string<C>`.
template<typename T, typename C>
concept BasicStdString = SameAs<std::basic_string<C>, T>;

// `T` must be a `std::string`.
template<typename T>
concept StdString = BasicStdString<T, char>;

// `T` must be a `std::basic_string<C>` for some code unit `C`.
template<typename T>
concept AnyStdString = requires {
  typename T::value_type;
} && BasicStdString<T, typename T::value_type>;

#pragma endregion
#pragma region Append targets

// `T` must be an append target backed by an output iterator. Recognized
// structurally by its `append_char_type` member, which names the code unit it
// accepts; see `output_iterator_appendable` in strings/targeting.h. This
// low-level concept needs no dependency on that header.
template<typename T>
concept OutputIteratorAppendable = requires { typename T::append_char_type; };

// `T` must be a target to append to with code unit `C`.
template<typename T, typename C>
concept BasicAppendTarget =
    BasicOStreamDerived<T, C> || BasicStdString<T, C> ||
    (OutputIteratorAppendable<T> && SameAs<C, typename T::append_char_type>);

// `T` must be a target to append to.
template<typename T>
concept AppendTarget = BasicAppendTarget<T, char>;

// `T` must be a target to append to with some code unit.
template<typename T>
concept AnyAppendTarget =
    AnyOStreamDerived<T> || AnyStdString<T> || OutputIteratorAppendable<T>;

#pragma endregion
#pragma region Enums and integers

// `T` must be an enum, which could be scoped or not.
template<typename T>
concept StdEnum = std::is_enum_v<std::remove_cvref_t<T>>;

// `T` must be a scoped enum.
template<typename T>
concept ScopedEnum = std::is_scoped_enum_v<std::remove_cvref_t<T>>;

// `T` must be bool.
template<typename T>
concept Bool = is_bool_v<T>;

// `T` must be integral, excluding bool.
template<typename T>
concept Integer = std::integral<T> && (!Bool<T>);

// `T` must be an enum or integral type.
template<typename T>
concept IntegerOrEnum = Integer<T> || StdEnum<T>;

// `T` must be an unsigned integer, including `__uint128_t` where the compiler
// has one.
//
// The 128-bit case is named explicitly rather than left to
// `std::unsigned_integral`, which cannot answer the question portably; see
// `CORVID_HAS_INT128` for why.
template<typename T>
concept UnsignedWord =
#if CORVID_HAS_INT128
    std::same_as<T, __uint128_t> ||
#endif
    std::unsigned_integral<T>;

// `T` must be an arithmetic type, integral or floating point.
template<typename T>
concept Arithmetic = std::is_arithmetic_v<T>;

// `T` must be a floating-point type.
template<typename T>
concept Floating = std::floating_point<T>;

#pragma endregion
#pragma region Null and characters

// `T` must be nullptr_t.
template<typename T>
concept NullPtr = SameAs<std::nullptr_t, T>;

// `T` must be a char.
template<typename T>
concept Char = SameAs<char, T>;

// `T` must be a character (code-unit) type: `char`, `char8_t`, `char16_t`,
// `char32_t`, or `wchar_t`. Note that we exclude `unsigned char` and `signed
// char` as they are not supported by `std::char_traits`.
template<typename T>
concept CharType =
    SameAs<char, T> || SameAs<char8_t, T> || SameAs<char16_t, T> ||
    SameAs<char32_t, T> || SameAs<wchar_t, T>;

// `T` must be one of the byte types through which an object representation
// may be examined: `std::byte`, `char`, `unsigned char`, `signed char`, or
// `char8_t`.
template<typename T>
concept ByteLike =
    SameAs<std::byte, T> || SameAs<char, T> || SameAs<unsigned char, T> ||
    SameAs<signed char, T> || SameAs<char8_t, T>;

// `T` must be a char*.
template<typename T>
concept CharPtr = SameAs<char*, std::remove_cvref_t<T>>;

// `T` must be a char[].
template<typename T>
concept CharArray =
    std::is_array_v<std::remove_cvref_t<T>> &&
    SameAs<char, std::remove_extent_t<std::remove_cvref_t<T>>>;

#pragma endregion
#pragma region String-like

// `T` must be implicitly convertible to a `std::basic_string_view<C>`.
template<typename T, typename C>
concept BasicStringLike =
    CharType<C> && std::is_convertible_v<T, std::basic_string_view<C>>;

// `T` must be implicitly convertible to a `std::string_view`.
template<typename T>
concept StringLike = BasicStringLike<T, char>;

// `T` must be implicitly convertible to a string view of any supported
// code-unit type.
template<typename T>
concept AnyStringLike =
    BasicStringLike<T, char> || BasicStringLike<T, char8_t> ||
    BasicStringLike<T, char16_t> || BasicStringLike<T, char32_t> ||
    BasicStringLike<T, wchar_t>;

#pragma endregion
#pragma region String views

// `T` must be implicitly convertible to `std::basic_string_view<C>` without
// just being a pointer to `C`. This is what `std::basic_string` asks of the
// sources its templates accept.
template<typename T, typename C>
concept BasicStringViewLike =
    BasicStringLike<T, C> && (!std::convertible_to<const T&, const C*>);

// `T` must be implicitly convertible to `std::basic_string_view<char>` without
// being a pointer to `char`.
template<typename T>
concept StringViewLike = BasicStringViewLike<T, char>;

// `T` must be one of the iterator types of a string over `CharT`.
//
// The iterators are pointers, and a parameter declared as one would also
// accept a literal 0, which would make `erase(0, 0)` ambiguous. A parameter
// constrained by this concept does not.
template<typename T, typename CharT>
concept StringIterator =
    std::is_pointer_v<T> && std::convertible_to<T, const CharT*>;

#pragma endregion
#pragma region Pointers

// `T` must be a void pointer.
template<typename T>
concept VoidPointer = std::is_void_v<std::remove_pointer_t<T>>;

// `T` must be dereferenceable, like a pointer or iterator.
template<typename T>
concept Dereferenceable =
    (requires(T t) { *t; } || requires(T t) { t.operator*(); });

// `T` must be a bool-like type, which means it can be used in a predicate.
template<typename T>
concept BoolLike = requires(T t) { t ? 1 : 2; };

// `T` must be a pointer-like type, which means it can be dereferenced and
// used in a predicate.
template<typename T>
concept PointerLike = Dereferenceable<T> && BoolLike<T>;

// `T` must be a raw pointer.
template<typename T>
concept RawPointer = std::is_pointer_v<std::remove_cvref_t<T>>;

// `T` must be a raw pointer to a `CharType`, which may be const.
template<typename T>
concept CharTypePointer =
    RawPointer<T> && CharType<std::remove_pointer_t<std::remove_cvref_t<T>>>;

// `T` must be like a pointer but not be a raw one.
template<typename T>
concept SmartPointer = PointerLike<T> && (!RawPointer<T>);

#pragma endregion
#pragma region Ranges and optionals

// `T` must be a range.
template<typename T>
concept Range = std::ranges::range<T>;

// `T` must be a contiguous range of known size, so that the memory behind it
// can be addressed as a whole.
template<typename T>
concept ContiguousSizedRange =
    std::ranges::contiguous_range<T> && std::ranges::sized_range<T>;

// `T` must be a `ContiguousSizedRange` of `ByteLike` elements, which may be
// const.
template<typename T>
concept ByteRange =
    ContiguousSizedRange<T> && ByteLike<std::ranges::range_value_t<T>>;

// `T` must be a `ContiguousSizedRange` of trivially copyable elements, so that
// the memory behind it is an object representation.
template<typename T>
concept TriviallyCopyableRange =
    ContiguousSizedRange<T> &&
    std::is_trivially_copyable_v<std::ranges::range_value_t<T>>;

// `T` must be a range whose elements can be written.
template<typename T>
concept MutableRange = !std::is_const_v<
    std::remove_reference_t<std::ranges::range_reference_t<T>>>;

// `T` must be a `ByteRange` whose elements can be written.
template<typename T>
concept MutableByteRange = ByteRange<T> && MutableRange<T>;

// `T` must be a `ContiguousSizedRange` of `Arithmetic` elements, which may be
// const.
template<typename T>
concept ArithmeticRange =
    ContiguousSizedRange<T> && Arithmetic<element_of_t<T>>;

// `T` must be a `ContiguousSizedRange` of `Floating` elements, which may be
// const.
template<typename T>
concept FloatingRange = ContiguousSizedRange<T> && Floating<element_of_t<T>>;

// `A` and `B` must be ranges of the same element type, const aside.
template<typename A, typename B>
concept SameElement = std::same_as<element_of_t<A>, element_of_t<B>>;

// `T` must be `std::optional` or act like it.
//
// `std::optional` itself qualifies outright; the look-alike test excludes
// ranges, which `std::optional` became in C++26.
template<typename T>
concept OptionalLike =
    is_specialization_of_v<std::remove_cvref_t<T>, std::optional> ||
    (Dereferenceable<T> && (!ScopedEnum<T>) && (!AnyStringLike<T>) &&
        (!Range<T>));

#pragma endregion
#pragma region Pairs and tuples

// `T` must be a `std::pair`.
template<typename T>
concept StdPair = is_specialization_of_v<std::remove_cvref_t<T>, std::pair>;

// `T` must be `std::pair` or convertible to it.
template<typename T>
concept PairConvertible = is_pair_convertible_v<T>;

// `T` must be a `std::tuple` or convertible to it.
template<typename T>
concept StdTuple = is_tuple_v<T>;

// `T` must be a `std::tuple` or convertible to a pair.
template<typename T>
concept TupleLike = StdTuple<T> || PairConvertible<T>;

#pragma endregion
#pragma region Arrays and spans

// `T` must be a `std::array`.
template<typename T>
concept StdArray = is_std_array_v<std::remove_cvref_t<T>>;

// `T` must be a `std::span` compatible with `V` in a const-safe way. When `V`
// is const, the span's element type can be either const or non-const. When `V`
// is non-const, the span's element type must also be non-const.
template<typename T, typename V>
concept Span = is_span_compatible_v<T, V>;

// `T` must be a `std::span` of `char` or `const char`.
template<typename T>
concept ConstCharSpan = Span<T, const char>;

// `T` must be convertible to a `std::span` of some sort.
template<typename T>
concept SpanConvertible = requires(T t) { std::span{t}; };

// `T` must be a `std::span` of `std::string_view` or `const std::string_view`.
template<typename T>
concept ConstStringViewSpan = Span<T, const std::string_view>;

// `T` must be a `std::initializer_list`.
template<typename T>
concept InitializerList = is_initializer_list_v<T>;

// `T` must be a `std::span` of something `AnyStringLike`.
template<typename T>
concept AnyStringSpanLike =
    is_span_v<T> && AnyStringLike<typename T::element_type>;

#pragma endregion
#pragma region Containers

// `T` must be a container, which excludes strings and pairs. Strings of any
// code unit are excluded via `AnyStringLike`, not just `char` strings.
template<typename T>
concept Container = Range<T> && (!AnyStringLike<T>) && (!PairConvertible<T>);

#pragma endregion
#pragma region Variants

// `T` must be a `std::variant`.
template<typename T>
concept Variant = is_variant_v<T>;

// `T` must be a `std::monostate`.
template<typename T>
concept MonoState = SameAs<std::monostate, T>;

#pragma endregion
#pragma region Keyed lookup

// `T` must have a `find` method that takes a `T::key_type`.
template<typename T>
concept KeyFindable = has_key_find_v<T>;

// `T` must be a container that lacks a `find` method.
template<typename T>
concept RangeWithoutFind = Range<T> && (!KeyFindable<T>);

#pragma endregion
#pragma region Construction and comparison

// `U` must be usable for constructing a `T`.
template<typename T, typename U>
concept Makeable = std::constructible_from<T, U>;

// `U` must be comparable with a `T`.
template<typename T, typename U>
concept Comparable = std::totally_ordered_with<T, U>;

// `U` must act as a view for `T`.
//
// The comparison is checked on the decayed `U`, so a string literal compares
// as a pointer (C++26 removed array-to-array comparison).
template<typename T, typename U>
concept Viewable =
    Makeable<std::remove_cvref_t<T>, std::remove_cvref_t<U>> &&
    Comparable<std::remove_cvref_t<T>, std::decay_t<U>>;

#pragma endregion
#pragma region Callables

// `F` must be callable with `Args` and return void.
template<typename F, typename... Args>
concept CallableReturningVoid = requires(F f, Args&&... args) {
  { f(std::forward<Args>(args)...) } -> std::same_as<void>;
};

// `F` must be callable with `Args` and return something other than void.
template<typename F, typename... Args>
concept CallableReturningNonVoid = requires(F f, Args&&... args) {
  {
    f(std::forward<Args>(args)...)
  } -> std::same_as<std::invoke_result_t<F, Args...>>;
} && (!std::is_void_v<std::invoke_result_t<F, Args...>>);

// `F` must be callable with `Args` and return something convertible to `R`.
template<typename F, typename R, typename... Args>
concept InvocableR =
    std::invocable<F, Args...> &&
    std::convertible_to<std::invoke_result_t<F, Args...>, R>;

// Concept for a parameter that can be consumed by moving it (such as into a
// `std::function`). We use this to constrain universal references to rvalues
// we can move from, so that a universal reference acts like an rvalue
// reference and doesn't accidentally bind to lvalues.
template<class FN>
concept MoveConsumable =
    !std::is_lvalue_reference_v<FN> &&
    !std::is_const_v<std::remove_reference_t<FN>>;

// Concept for a parameter that can be consumed by moving it, or by copying
// it when its decayed type is trivially copyable (a function pointer, a
// member pointer, a lambda whose captures are all trivially copyable). Such a
// copy costs what the move would, and cannot be the accidental deep copy
// that `MoveConsumable` refuses to bind to.
template<class FN>
concept Consumable =
    MoveConsumable<FN> || std::is_trivially_copyable_v<std::decay_t<FN>>;

#pragma endregion

}}} // namespace corvid::meta::concepts
