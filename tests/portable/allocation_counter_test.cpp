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

#include <cstddef>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "allocation_counter.h"
#include "catch2_main.h"

using namespace corvid::tests;

// Where `make_block` publishes each block, so that its allocation is
// observable.
static void* volatile published_block;

// Allocate an array that the optimizer cannot remove.
template<typename T>
[[nodiscard]] static std::unique_ptr<T[]> make_block(size_t count) {
  auto block = std::make_unique<T[]>(count);
  published_block = block.get();
  return block;
}

// NOLINTBEGIN(readability-function-cognitive-complexity)
// NOLINTBEGIN(readability-function-size)

#pragma region Counting

TEST_CASE("Counting", "[AllocationCounterTest]") {
  // An array allocation and its release are each counted once.
  if (true) {
    const allocation_counter counter;
    auto block = make_block<char>(100);
    CHECK(counter.counts() == allocation_counts{1, 0});
    block.reset();
    CHECK(counter.counts() == allocation_counts{1, 1});
  }
  // Every character type goes through the same functions.
  if (true) {
    CHECK(allocations_in([] { (void)make_block<char>(3); }) == 1);
    CHECK(allocations_in([] { (void)make_block<char16_t>(3); }) == 1);
    CHECK(allocations_in([] { (void)make_block<char32_t>(3); }) == 1);
    CHECK(counts_in([] {
      (void)make_block<char>(3);
    }) == allocation_counts{1, 1});
  }
  // Deleting a null pointer is not a deallocation.
  if (true) {
    CHECK(counts_in([] {
      const char* const nothing{};
      delete[] nothing;
    }) == allocation_counts{0, 0});
  }
  // The non-array forms are not counted, so the standard containers are
  // invisible.
  if (true) {
    size_t elements{};
    CHECK(counts_in([&] {
      const std::string text(1000, 'x');
      const std::vector<int> numbers(1000);
      const std::map<int, int> pairs{{1, 2}, {3, 4}};
      const auto single = std::make_unique<int>(5);
      elements = text.size() + numbers.size() + pairs.size() +
                 static_cast<size_t>(*single);
    }) == allocation_counts{0, 0});
    CHECK(elements == 2007);
  }
  // A counter sees only what happens during its lifetime.
  if (true) {
    const auto before = make_block<char>(3);
    const allocation_counter outer;
    const auto first = make_block<char>(3);
    const allocation_counter inner;
    const auto second = make_block<char>(3);
    CHECK(outer.allocations() == 2);
    CHECK(inner.allocations() == 1);
    CHECK(outer.deallocations() == 0);
  }
}

#pragma endregion
#pragma region Failure

TEST_CASE("Failure", "[AllocationCounterTest]") {
  // The next allocation throws, and only that one.
  if (true) {
    const allocation_counter counter;
    const allocation_failure failure;
    CHECK_FALSE(failure.fired());
    CHECK_THROWS_AS(make_block<char>(3), std::bad_alloc);
    CHECK(failure.fired());
    CHECK(counter.allocations() == 0);
    CHECK_NOTHROW(make_block<char>(3));
    CHECK(counter.counts() == allocation_counts{1, 1});
  }
  // A later allocation can be chosen.
  if (true) {
    const allocation_failure failure(3);
    CHECK_NOTHROW(make_block<char>(3));
    CHECK_NOTHROW(make_block<char>(3));
    CHECK_FALSE(failure.fired());
    CHECK_THROWS_AS(make_block<char>(3), std::bad_alloc);
    CHECK(failure.fired());
  }
  // A failure that has not happened is canceled at the end of its scope.
  if (true) {
    if (true) { const allocation_failure failure; }
    CHECK_NOTHROW(make_block<char>(3));
  }
  // The non-throwing form reports the failure as a null pointer.
  if (true) {
    const allocation_failure failure;
    const std::unique_ptr<char[]> block{new (std::nothrow) char[3]};
    published_block = block.get();
    const auto allocated = static_cast<bool>(block);
    CHECK_FALSE(allocated);
    CHECK(failure.fired());
  }
}

#pragma endregion

// NOLINTEND(readability-function-size)
// NOLINTEND(readability-function-cognitive-complexity)
