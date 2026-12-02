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
#include <cstdint>

#include "../../meta/storage_policy.h"

// Flexi string policy
//
// This header defines `flexi_string_policy`, which `basic_flexi_string` takes
// as a template parameter, and `string_overflow`, the type of one of its
// members.

namespace corvid { inline namespace flexistring {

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

}} // namespace corvid::flexistring
