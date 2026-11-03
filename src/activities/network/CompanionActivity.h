#pragma once
#include "AppCapabilities.h"
#if CROSSINK_APP_CAP_COMPANION
#include <FreeInkUIGfxRenderer.h>
#include <NetworkClient.h>

#include "activities/Activity.h"
#include "companion/SatelliteSession.h"

class CompanionActivity final : public Activity {
 public:
  CompanionActivity(GfxRenderer& renderer, MappedInputManager& input);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return active; }
  bool allowGlobalHomeSwipeGesture() const override { return false; }
  bool allowFrontlightPanelGesture() const override { return false; }
  void onInputLockChanged(bool locked) override;

 private:
  static bool send(void* context, const char* data, size_t size);
  void stop();
  void start();
  void service();
  void edit(bool port);
  void action(int index);
  const char* status() const;
  freeink::ui::GfxRendererTarget target;
  NetworkClient socket;
  companion::Session session;
  // Activity lifetime storage (~10 KiB including protocol scratch), not stack/global RAM.
  char receive[4096]{};
  size_t received = 0;
  uint32_t lastAttempt = 0, lastPing = 0, lastPong = 0, lastDraw = 0, syncSince = 0;
  uint32_t paintedRevision = UINT32_MAX;
  bool active = false, setup = true, wifiOwned = false, uiReady = false, invalid = false;
  freeink::ui::Rect cells[companion::Session::MaxKeys]{}, navigation[3]{};
};
#endif
