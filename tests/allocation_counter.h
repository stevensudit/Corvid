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
#include <cstdlib>
#include <functional>
#include <new>
#include <utility>

#include "corvid/meta/crossplatform.h"

// Array allocation counting, for tests that must prove an operation did or
// did not allocate.
//
// Including this header replaces the global `operator new[]` and
// `operator delete[]` for the whole test program, so exactly one source file
// of a program may include it. Only the array forms are replaced, which
// leaves the test framework and the standard containers uncounted, since they
// allocate through the plain forms.
//
// A count is taken around a callable, so nothing else can add to it:
//
//   CHECK(allocations_in([&] { copy = original; }) == 0);
//
// An `allocation_failure` makes a chosen allocation throw:
//
//   allocation_failure failure;
//   CHECK_THROWS_AS(s.reserve(1000), std::bad_alloc);
//
// The language lets a compiler remove an allocation whose block is never
// used, and clang does. Count around code whose result is used afterwards, or
// an expected allocation may not happen.
//
// The counts are plain integers, so a test that allocates arrays on more than
// one thread cannot use them.

namespace corvid::tests {

namespace details {

// The running totals for the program, and the failure countdown.
//
// The fields are `volatile` because a compiler assumes that an allocation
// function changes no global, and so reuses a value it read before the
// allocation. Each read here has to be a real one.
struct array_allocation_state {
  volatile size_t allocations{};
  volatile size_t deallocations{};

  // The number of allocations until one throws, or 0 for never.
  volatile size_t failure_countdown{};
};

inline constinit array_allocation_state array_allocations;

} // namespace details

// The array allocations and deallocations made since a starting point.
struct allocation_counts {
  size_t allocations{};
  size_t deallocations{};

  friend bool
  operator==(const allocation_counts&, const allocation_counts&) = default;
};

// Counts the array allocations and deallocations made during its lifetime.
class allocation_counter {
public:
  allocation_counter() noexcept
      : start_{details::array_allocations.allocations,
            details::array_allocations.deallocations} {}

  [[nodiscard]] allocation_counts counts() const noexcept {
    return {details::array_allocations.allocations - start_.allocations,
        details::array_allocations.deallocations - start_.deallocations};
  }

  [[nodiscard]] size_t allocations() const noexcept {
    return counts().allocations;
  }

  [[nodiscard]] size_t deallocations() const noexcept {
    return counts().deallocations;
  }

private:
  allocation_counts start_;
};

// Count the array allocations and deallocations that `fn` makes.
template<std::invocable Fn>
[[nodiscard]] allocation_counts counts_in(Fn&& fn) {
  const allocation_counter counter;
  std::invoke(std::forward<Fn>(fn));
  return counter.counts();
}

// Count the array allocations that `fn` makes.
template<std::invocable Fn>
[[nodiscard]] size_t allocations_in(Fn&& fn) {
  return counts_in(std::forward<Fn>(fn)).allocations;
}

// Makes one array allocation throw `std::bad_alloc`.
//
// The allocation that fails is the one `countdown` allocations after
// construction, so the default of 1 fails the next one. The failure happens
// once. Destruction cancels a failure that has not happened yet.
class allocation_failure {
public:
  explicit allocation_failure(size_t countdown = 1) noexcept {
    details::array_allocations.failure_countdown = countdown;
  }

  allocation_failure(const allocation_failure&) = delete;
  allocation_failure& operator=(const allocation_failure&) = delete;

  ~allocation_failure() { details::array_allocations.failure_countdown = 0; }

  // Whether the failure has happened.
  // NOLINTNEXTLINE(readability-convert-member-functions-to-static)
  [[nodiscard]] bool fired() const noexcept {
    return (details::array_allocations.failure_countdown == 0);
  }
};

} // namespace corvid::tests

// The replacements. A replacement function is not permitted to be `inline`,
// which is why only one source file of a program may include this header.
//
// Every non-aligned array form is replaced, including the ones whose default
// forwards to another, because a sanitizer's runtime supplies defaults that
// do not forward.

// NOLINTBEGIN(cppcoreguidelines-no-malloc, cppcoreguidelines-owning-memory)

[[nodiscard]] void* operator new[](size_t size) {
  auto& state = corvid::tests::details::array_allocations;
  if (const size_t countdown = state.failure_countdown; countdown) {
    state.failure_countdown = countdown - 1;
    if (countdown == 1) throw std::bad_alloc{};
  }
  auto* const block = std::malloc(size ? size : 1);
  if (!block) throw std::bad_alloc{};
  state.allocations = state.allocations + 1;
  return block;
}

[[nodiscard]] void*
operator new[](size_t size, const std::nothrow_t&) noexcept {
  try {
    return operator new[](size);
  }
  catch (const std::bad_alloc&) {
    return nullptr;
  }
}

void operator delete[](void* block) noexcept {
  if (!block) return;
  auto& state = corvid::tests::details::array_allocations;
  state.deallocations = state.deallocations + 1;

  // gcc -Wmismatched-new-delete: false positive, since the block came from
  // the `malloc` in the replaced `operator new[]`.
  PRAGMA_GCC_DIAG(push)
  PRAGMA_GCC_IGNORED("-Wmismatched-new-delete")
  std::free(block);
  PRAGMA_GCC_DIAG(pop)
}

void operator delete[](void* block, size_t) noexcept {
  operator delete[](block);
}

// NOLINTEND(cppcoreguidelines-no-malloc, cppcoreguidelines-owning-memory)
