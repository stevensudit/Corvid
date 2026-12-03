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

// Deleters
//
// This header defines deleters for `std::unique_ptr` beyond the default one.
//
// `no_op_delete` frees nothing, so a `std::unique_ptr` with it points at
// something without owning it. It serves where a type is written in terms of
// `std::unique_ptr` and one instance of it must not free:
//
//   int value = 5;
//   std::unique_ptr<int, no_op_delete> unowned{&value};

namespace corvid { inline namespace meta { inline namespace deleters {

#pragma region no_op_delete

// `no_op_delete` is a deleter that frees nothing, for a `std::unique_ptr` that
// does not own what it points at.
struct no_op_delete {
  constexpr void operator()(const void*) const noexcept {}
};

#pragma endregion

}}} // namespace corvid::meta::deleters
