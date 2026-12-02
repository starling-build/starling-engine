// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gtest/gtest.h"

#include <atomic>
#include <chrono>
#include <thread>

#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkFontMgr.h"
#include "third_party/skia/include/core/SkFontStyle.h"
#include "third_party/skia/include/core/SkTypeface.h"

namespace txt {
sk_sp<SkFontMgr> MakeLazyFontMgrForTesting(sk_sp<SkFontMgr> (*make)());
namespace testing {

namespace {
std::atomic<bool> g_scan_finished{false};
sk_sp<SkFontMgr> SlowScan() {
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  g_scan_finished = true;
  return SkFontMgr::RefEmpty();
}
}  // namespace

// A family lookup made while the system scan is still running must wait for
// it: it never answers early from a partial list (which would draw a fallback
// face and reflow when the scan lands).
TEST(LazyFontMgr, FamilyLookupDuringTheScanWaitsForIt) {
  g_scan_finished = false;
  auto mgr = MakeLazyFontMgrForTesting(&SlowScan);
  ASSERT_FALSE(g_scan_finished.load());
  mgr->countFamilies();
  EXPECT_TRUE(g_scan_finished.load());
}

TEST(LazyFontMgr, FallbackLookupDuringTheScanWaitsForIt) {
  g_scan_finished = false;
  auto mgr = MakeLazyFontMgrForTesting(&SlowScan);
  mgr->matchFamilyStyleCharacter("Ubuntu", SkFontStyle(), nullptr, 0, 0x4E2D);
  EXPECT_TRUE(g_scan_finished.load());
}

// Turning bundled font bytes into a typeface does not need the scan.
TEST(LazyFontMgr, BytesToTypefaceDoesNotWait) {
  g_scan_finished = false;
  auto mgr = MakeLazyFontMgrForTesting(&SlowScan);
  EXPECT_EQ(mgr->makeFromData(nullptr), nullptr);
  EXPECT_FALSE(g_scan_finished.load());
}

}  // namespace testing
}  // namespace txt
