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
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "../../meta/concepts.h"

namespace corvid { inline namespace containers {

// Transparent comparators allow comparing any stringlike values without
// constructing temporary `std::string` instances from them. This works for
// `find` but not `operator[]`.
//
// For ordered collections, we need to define a `less`. For unordered, we need
// `hash` and `equal`.
//
// http://www.open-std.org/jtc1/sc22/wg21/docs/papers/2018/p0919r3.html

#pragma region transparent less

template<CharType CharT>
struct basic_transparent_less {
  using is_transparent = void;
  using view_t = std::basic_string_view<CharT>;

  template<typename T, typename V>
  constexpr bool operator()(const T& l, const V& r) const {
    return view_t{l} < view_t{r};
  }
};

using transparent_less_stringlike = basic_transparent_less<char>;

#pragma endregion
#pragma region transparent hash

template<CharType CharT>
struct basic_transparent_hash_equal {
  using is_transparent = void;
  using view_t = std::basic_string_view<CharT>;

  template<typename T>
  constexpr size_t operator()(const T& t) const {
    return std::hash<view_t>{}(view_t{t});
  }

  template<typename T, typename V>
  constexpr bool operator()(const T& l, const V& r) const {
    return static_cast<view_t>(l) == static_cast<view_t>(r);
  }
};

using transparent_hash_equal_stringlike = basic_transparent_hash_equal<char>;

#pragma endregion
#pragma region Aliases

// Map keyed by `std::string`, with transparent search.
template<typename V = std::string,
    typename A = std::allocator<std::pair<const std::string, V>>>
using string_map = std::map<std::string, V, transparent_less_stringlike, A>;

// Set of `std::string`, with transparent search.
template<typename A = std::allocator<std::string>>
using string_set_alloc = std::set<std::string, transparent_less_stringlike, A>;

using string_set = string_set_alloc<>;

// Unordered map keyed by `std::string`, with transparent search.
template<typename V = std::string,
    typename A = std::allocator<std::pair<const std::string, V>>>
using string_unordered_map = std::unordered_map<std::string, V,
    transparent_hash_equal_stringlike, transparent_hash_equal_stringlike, A>;

// Unordered set of `std::string`, with transparent search.
template<typename A = std::allocator<std::string>>
using string_unordered_set_alloc = std::unordered_set<std::string,
    transparent_hash_equal_stringlike, transparent_hash_equal_stringlike, A>;

using string_unordered_set = string_unordered_set_alloc<>;

#pragma endregion
}} // namespace corvid::containers
