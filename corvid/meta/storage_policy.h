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
#include <cstdint>

// Storage policy, the choice between inline and dynamic storage that the
// policy structs of owning types share.

namespace corvid { inline namespace meta {

#pragma region storage_policy

// `storage_policy` is where a policy permits an owner to store what it owns.
//
// `inline_or_dynamic` stores the contents in a buffer inside the owner when
// they are eligible for it, and in dynamic storage otherwise.
//
// `inline_only` forbids dynamic storage, so the owner never allocates.
//
// `dynamic_only` forbids inline storage, so the contents have a stable address
// and the owner needs no inline buffer.
//
// The two exclusive choices are single bits, and `inline_or_dynamic` is both.
// What makes contents eligible for the buffer, and what becomes of contents
// that the permitted storage cannot hold, is up to the policy struct that
// carries the choice.
enum class storage_policy : uint8_t {
  inline_only = 1 << 0,
  dynamic_only = 1 << 1,
  inline_or_dynamic = inline_only | dynamic_only
};

#pragma endregion
}} // namespace corvid::meta
