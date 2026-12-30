#pragma once
#include "AppCapabilities.h"
#if CROSSINK_APP_CAP_SITE_SURVEY
#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>
#include <HalSiteSurvey.h>
#include <Memory.h>

#include "activities/Activity.h"

class SiteSurveyActivity final : public Activity {
 public:
  SiteSurveyActivity(GfxRenderer& renderer, MappedInputManager& input);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return scanner_.running(); }

 private:
  using UiApp = freeink::ui::FreeInkApp<16, 1>;
  freeink::ui::GfxRendererTarget target_;
  UiApp app_;
  // Three fixed tables preserve A/B while a replacement capture is pending.
  // Runtime-only storage is too large for task stacks and is released on exit.
  std::unique_ptr<site_survey::Snapshot[]> snapshots_;
  HalSiteSurvey scanner_;
  GfxRenderer::Orientation previousOrientation_ = GfxRenderer::Portrait;
  uint8_t capturing_ = 0;
  bool ble_ = true;
  bool firstLoop_ = true;
  int page_ = 0;
  int pageRows_ = 1;
  int detail_ = -1;
  int pendingAction_ = -1;
  uint32_t lastPaint_ = 0;
  const char* error_ = nullptr;
  int16_t aIndices_[site_survey::BLE_CAPACITY * 2]{};
  int16_t bIndices_[site_survey::BLE_CAPACITY * 2]{};
  int count_ = 0;
  void capture(uint8_t spot);
  void compare();
  void build(UiApp::ScreenType& screen);
  void formatEntry(const site_survey::Entry* entry, char* label, size_t labelSize, char* value, size_t valueSize) const;
  const site_survey::Entry* entry(uint8_t spot, int index) const;
  void activate(int action);
};
#endif
