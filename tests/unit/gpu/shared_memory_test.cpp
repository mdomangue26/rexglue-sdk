/**
 * @file        tests/unit/gpu/shared_memory_test.cpp
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "rex_test.h"

#include <cstring>
#include <utility>
#include <vector>

#include "fake_title_context.h"
#include "gpu/xenos/shared_memory.h"
#include "test_memory.h"

namespace {

constexpr u32 kPage = 0x1000;
constexpr u32 kHostPage = 0x4000;
constexpr u32 kBase = 0x100000;  // The start of a host page and of a 64 page block.

class TestSharedMemory final : public rex::gpu::SharedMemory {
 public:
  TestSharedMemory(rex::test::FakeTitleContext& title, u32 host_page_size_log2)
      : SharedMemory(title, title, host_page_size_log2) {
    InitializeCommon();
  }
  ~TestSharedMemory() override { ShutdownCommon(); }

  bool IsValid(u32 address) const { return IsRangeValid(AcquireLock(), address, kPage); }
  void Upload(u32 address, u32 length) { MarkRangeValid(address, length, false); }

  std::vector<std::pair<u32, u32>> uploads;

 protected:
  bool UploadRanges(const std::vector<std::pair<u32, u32>>& ranges) override {
    for (const auto& [page, count] : ranges) {
      uploads.emplace_back(page * kPage, count * kPage);
      MarkRangeValid(page * kPage, count * kPage, false);
    }
    return true;
  }
};

struct Fixture {
  explicit Fixture(u32 host_page_size_log2)
      : title(rex::test::GetTestMemory()), shared(title, host_page_size_log2) {
    std::memset(Guest(kBase), 0, kHostPage * 2);
  }
  static u8* Guest(u32 address) {
    return rex::test::GetTestMemory().TranslatePhysical<u8*>(address);
  }

  rex::test::FakeTitleContext title;
  TestSharedMemory shared;
};

TEST_CASE("A CPU write keeps a GPU written neighbor in the same host page", "[gpu]") {
  Fixture f(14);
  f.shared.Upload(kBase, kHostPage);
  f.shared.RangeWrittenByGPU(kBase + 3 * kPage, 4);

  const auto unwatched = f.shared.OnPhysicalWrite({kBase, kPage}, false);
  CHECK(unwatched.address <= kBase);
  CHECK(unwatched.address + unwatched.length >= kBase + kHostPage);
  CHECK_FALSE(f.shared.IsValid(kBase));
  CHECK_FALSE(f.shared.IsValid(kBase + kPage));
  CHECK_FALSE(f.shared.IsValid(kBase + 2 * kPage));
  CHECK(f.shared.IsValid(kBase + 3 * kPage));

  // Only the CPU's page changed.
  Fixture::Guest(kBase)[0] = 1;
  f.shared.RewatchSuspendedPages();
  CHECK(f.shared.IsValid(kBase + 3 * kPage));
}

TEST_CASE("An unnoticed CPU write to a GPU written page is found", "[gpu]") {
  Fixture f(14);
  f.shared.RangeWrittenByGPU(kBase + kPage, kPage);
  f.shared.OnPhysicalWrite({kBase, kPage}, false);
  Fixture::Guest(kBase + kPage)[100] = 1;

  SECTION("at the end of the frame") {
    f.shared.RewatchSuspendedPages();
    CHECK_FALSE(f.shared.IsValid(kBase + kPage));
  }
  SECTION("when the range is requested") {
    CHECK(f.shared.RequestRange(kBase + kPage, 4));
    CHECK(f.shared.uploads == std::vector<std::pair<u32, u32>>{{kBase + kPage, kPage}});
  }
  SECTION("after another write to the host page") {
    f.shared.OnPhysicalWrite({kBase, kPage}, false);
    f.shared.RewatchSuspendedPages();
    CHECK_FALSE(f.shared.IsValid(kBase + kPage));
  }
}

TEST_CASE("A CPU write to a GPU written page invalidates it", "[gpu]") {
  for (const u32 host_page_size_log2 : {12u, 14u}) {
    Fixture f(host_page_size_log2);
    f.shared.RangeWrittenByGPU(kBase, 2 * kPage);
    f.shared.OnPhysicalWrite({kBase, kPage}, false);
    CHECK_FALSE(f.shared.IsValid(kBase));
    CHECK(f.shared.IsValid(kBase + kPage));
  }
}

TEST_CASE("A widened write stops at the host page of GPU written data", "[gpu]") {
  Fixture f(14);
  f.shared.Upload(kBase, 8 * kHostPage);
  f.shared.RangeWrittenByGPU(kBase + kHostPage + kPage, kPage);
  f.shared.RangeWrittenByGPU(kBase + 6 * kHostPage + 2 * kPage, kPage);
  const auto unwatched = f.shared.OnPhysicalWrite({kBase + 3 * kHostPage, kPage}, false);
  CHECK(unwatched.address == kBase + 2 * kHostPage);
  CHECK(unwatched.address + unwatched.length == kBase + 6 * kHostPage);
  CHECK(f.shared.IsValid(kBase + kHostPage));
  CHECK_FALSE(f.shared.IsValid(kBase + 2 * kHostPage));
  CHECK_FALSE(f.shared.IsValid(kBase + 5 * kHostPage));
  CHECK(f.shared.IsValid(kBase + 6 * kHostPage));
}

TEST_CASE("An exact write covers its whole range", "[gpu]") {
  Fixture f(14);
  f.shared.RangeWrittenByGPU(kBase, 2 * kHostPage);
  f.shared.OnPhysicalWrite({kBase + kPage, kHostPage}, true);
  CHECK(f.shared.IsValid(kBase));
  for (u32 page = 1; page < 5; ++page) {
    CHECK_FALSE(f.shared.IsValid(kBase + page * kPage));
  }
  CHECK(f.shared.IsValid(kBase + 5 * kPage));
  f.shared.RewatchSuspendedPages();
  CHECK(f.shared.IsValid(kBase));
  CHECK(f.shared.IsValid(kBase + 7 * kPage));
}

}  // namespace
