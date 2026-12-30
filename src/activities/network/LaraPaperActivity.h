#pragma once

#include "AppCapabilities.h"
#if CROSSINK_APP_CAP_LARAPAPER

#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>
#include <I18n.h>

#include "activities/Activity.h"
#include "util/ButtonNavigator.h"

class LaraPaperActivity final : public Activity {
 public:
  LaraPaperActivity(GfxRenderer& renderer, MappedInputManager& input);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool preventAutoSleep() override { return timerActive; }
  void render(RenderLock&&) override;

 private:
  using UiApp = freeink::ui::FreeInkApp<8, 1>;
  enum Row { Refresh, UsbInterval, Server, Token, Show, Count };
  enum class Trigger { Manual, Open, Periodic };
  enum class View { Image, Controls, Downloading, Publish };

  freeink::ui::GfxRendererTarget target;
  UiApp app;
  freeink::ui::ListItem rows[Count]{};
  ButtonNavigator navigation;
  std::string deviceId;
  GfxRenderer::Orientation previousOrientation = GfxRenderer::Portrait;
  View view = View::Image;
  int selected = Refresh;
  bool refreshOnOpen = false;
  bool timerActive = false;
  unsigned long timerStart = 0;
  char intervalLabel[24]{};
  bool cached = false;
  bool wifiOwned = false;
  const char* message = nullptr;
  unsigned long failureTime = 0;

  int rowCount() const { return cached ? Count : Show; }
  void buildControls(UiApp::ScreenType& screen);
  void activate(int row);
  void edit(bool token);
  void connect(Trigger trigger);
  void cycleUsbInterval();
  void releaseWifi();
  void refresh();
};
#endif
