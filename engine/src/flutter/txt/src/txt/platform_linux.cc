// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "txt/platform.h"

#if defined(SK_FONTMGR_FONTCONFIG_AVAILABLE)
#include "third_party/skia/include/ports/SkFontMgr_fontconfig.h"
#endif
#include "third_party/skia/include/ports/SkFontScanner_FreeType.h"

#if defined(SK_FONTMGR_FREETYPE_DIRECTORY_AVAILABLE)
#include "include/ports/SkFontMgr_directory.h"
#endif

#if defined(SK_FONTMGR_FREETYPE_EMPTY_AVAILABLE)
#include "third_party/skia/include/ports/SkFontMgr_empty.h"
#endif

#include <condition_variable>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

#include "third_party/skia/include/core/SkFontArguments.h"
#include "third_party/skia/include/core/SkFontStyle.h"
#include "third_party/skia/include/core/SkStream.h"
#include "third_party/skia/include/core/SkTypeface.h"

namespace txt {

#if defined(SK_FONTMGR_FONTCONFIG_AVAILABLE) || \
    defined(SK_FONTMGR_FREETYPE_DIRECTORY_AVAILABLE)
namespace {

/// Starling: the default font manager that makes the system manager only when
/// a lookup needs it.
///
/// SkFontMgr_New_FontConfig loads fontconfig's whole font list when it is
/// made (about 790 files and 76 ms cold on a development box), and the first
/// call into this file made it, even when all the caller wanted was to turn a
/// bundled font's bytes into a typeface (every app font goes through
/// makeFromData). Decoding bytes needs only the FreeType scanner, so those
/// calls (makeFromData / Stream / File) are answered by it. Everything that
/// asks about FAMILIES (match, count, fallback by character, legacy) waits for
/// the real manager, which is made on a thread started with this object, so the
/// scan overlaps the app's own startup instead of holding it. (A first lookup
/// that really needs a system face still waits for what is left of the scan.)
class LazyFontMgr final : public SkFontMgr {
 public:
  explicit LazyFontMgr(sk_sp<SkFontMgr> (*make)())
      : make_(make), scanner_(SkFontScanner_Make_FreeType()), state_(new State) {
    Start();
  }

 protected:
  int onCountFamilies() const override { return Real()->countFamilies(); }
  void onGetFamilyName(int index, SkString* name) const override {
    Real()->getFamilyName(index, name);
  }
  sk_sp<SkFontStyleSet> onCreateStyleSet(int index) const override {
    return Real()->createStyleSet(index);
  }
  sk_sp<SkFontStyleSet> onMatchFamily(const char family[]) const override {
    return Real()->matchFamily(family);
  }
  sk_sp<SkTypeface> onMatchFamilyStyle(const char family[],
                                       const SkFontStyle& style) const override {
    return Real()->matchFamilyStyle(family, style);
  }
  sk_sp<SkTypeface> onMatchFamilyStyleCharacter(
      const char family[],
      const SkFontStyle& style,
      const char* bcp47[],
      int bcp47_count,
      SkUnichar character) const override {
    return Real()->matchFamilyStyleCharacter(family, style, bcp47, bcp47_count,
                                             character);
  }
  sk_sp<SkTypeface> onLegacyMakeTypeface(const char family[],
                                         SkFontStyle style) const override {
    return Real()->legacyMakeTypeface(family, style);
  }

  sk_sp<SkTypeface> onMakeFromData(sk_sp<SkData> data,
                                   int ttc_index) const override {
    return FromStream(std::make_unique<SkMemoryStream>(std::move(data)),
                      SkFontArguments().setCollectionIndex(ttc_index));
  }
  sk_sp<SkTypeface> onMakeFromStreamIndex(std::unique_ptr<SkStreamAsset> stream,
                                          int ttc_index) const override {
    return FromStream(std::move(stream),
                      SkFontArguments().setCollectionIndex(ttc_index));
  }
  sk_sp<SkTypeface> onMakeFromStreamArgs(
      std::unique_ptr<SkStreamAsset> stream,
      const SkFontArguments& args) const override {
    return FromStream(std::move(stream), args);
  }
  sk_sp<SkTypeface> onMakeFromFile(const char path[],
                                   int ttc_index) const override {
    return FromStream(SkStream::MakeFromFile(path),
                      SkFontArguments().setCollectionIndex(ttc_index));
  }

 private:
  sk_sp<SkTypeface> FromStream(std::unique_ptr<SkStreamAsset> stream,
                               const SkFontArguments& args) const {
    if (!stream) return nullptr;
    return scanner_->MakeFromStream(std::move(stream), args);
  }
  const sk_sp<SkFontMgr>& Real() const {
    std::unique_lock<std::mutex> lock(state_->mutex);
    state_->ready_cv.wait(lock, [this] { return state_->ready; });
    return state_->real;
  }

  /// The system manager is made on its own thread, started with this object
  /// (the first font load), so the scan overlaps the app's own startup and the
  /// first lookup waits only for what is left of it. The thread is joined at
  /// exit: a process that quits at once does not tear down FreeType under it.
  struct State {
    std::mutex mutex;
    std::condition_variable ready_cv;
    bool ready = false;
    sk_sp<SkFontMgr> real;
    std::thread worker;
  };
  void Start() {
    auto* st = state_;
    auto make = make_;
    st->worker = std::thread([st, make] {
      sk_sp<SkFontMgr> mgr = make();
      if (!mgr) mgr = SkFontMgr::RefEmpty();
      std::lock_guard<std::mutex> lock(st->mutex);
      st->real = std::move(mgr);
      st->ready = true;
      st->ready_cv.notify_all();
    });
    g_state = st;
    std::atexit([] {
      if (g_state && g_state->worker.joinable()) g_state->worker.join();
    });
  }

  sk_sp<SkFontMgr> (*make_)();
  std::unique_ptr<SkFontScanner> scanner_;
  State* state_;
  static inline State* g_state = nullptr;
};

}  // namespace

// Test hook: a lazy manager around any factory, to prove that a family lookup
// made while the scan is still running waits for it.
sk_sp<SkFontMgr> MakeLazyFontMgrForTesting(sk_sp<SkFontMgr> (*make)()) {
  return sk_make_sp<LazyFontMgr>(make);
}
#endif

std::vector<std::string> GetDefaultFontFamilies() {
  return {"Ubuntu", "Cantarell", "DejaVu Sans", "Liberation Sans", "Arial"};
}

sk_sp<SkFontMgr> GetDefaultFontManager(uint32_t font_initialization_data) {
#if defined(SK_FONTMGR_FONTCONFIG_AVAILABLE)
  static sk_sp<SkFontMgr> mgr = sk_make_sp<LazyFontMgr>(+[]() {
    return SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType());
  });
#elif defined(SK_FONTMGR_FREETYPE_DIRECTORY_AVAILABLE)
  static sk_sp<SkFontMgr> mgr = sk_make_sp<LazyFontMgr>(+[]() {
    return SkFontMgr_New_Custom_Directory("/usr/share/fonts/");
  });
#elif defined(SK_FONTMGR_FREETYPE_EMPTY_AVAILABLE)
  static sk_sp<SkFontMgr> mgr = SkFontMgr_New_Custom_Empty();
#else
  static sk_sp<SkFontMgr> mgr = SkFontMgr::RefEmpty();
#endif
  return mgr;
}

}  // namespace txt
