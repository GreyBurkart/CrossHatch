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
  void render(RenderLock&&) override;

 private:
  using UiApp = freeink::ui::FreeInkApp<8, 1>;
  enum Row { Refresh, Server, Token, Show };
  enum class View { Image, Controls, Downloading, Publish };

  freeink::ui::GfxRendererTarget target;
  UiApp app;
  freeink::ui::ListItem rows[4]{};
  ButtonNavigator navigation;
  std::string deviceId;
  GfxRenderer::Orientation previousOrientation = GfxRenderer::Portrait;
  View view = View::Image;
  int selected = Refresh;
  bool cached = false;
  bool wifiOwned = false;
  const char* message = nullptr;
  unsigned long failureTime = 0;

  int rowCount() const { return cached ? 4 : 3; }
  void buildControls(UiApp::ScreenType& screen);
  void activate(int row);
  void edit(bool token);
  void connect();
  void releaseWifi();
  void refresh();
};
#endif
