#include "LaraPaperActivity.h"

#if CROSSINK_APP_CAP_LARAPAPER
#include <Memory.h>
#include <WiFi.h>

#include <cstring>

#include "WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "larapaper/Dashboard.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;
constexpr unsigned long ERROR_DURATION_MS = 2200;
}  // namespace

LaraPaperActivity::LaraPaperActivity(GfxRenderer& renderer, MappedInputManager& input)
    : Activity("LaraPaper", renderer, input), target(makeUiTarget(renderer)), app(target, target.deviceContext()) {}

void LaraPaperActivity::onEnter() {
  Activity::onEnter();
  previousOrientation = renderer.getOrientation();
  deviceId = larapaper::stationId();
  applySharedUiTheme(app, target);
  app.on(
      ACTION_ROW,
      [](const fui::ActionEvent& event, void* user) { static_cast<LaraPaperActivity*>(user)->activate(event.value); },
      this);
  app.setScreen(
      [](UiApp::ScreenType& screen, void* user) { static_cast<LaraPaperActivity*>(user)->buildControls(screen); },
      this);
  requestUpdate();
}

void LaraPaperActivity::releaseWifi() {
  if (!wifiOwned) return;
  WiFi.disconnect(false);
  WiFi.mode(WIFI_OFF);
  wifiOwned = false;
}

void LaraPaperActivity::onExit() {
  releaseWifi();
  renderer.setOrientation(previousOrientation);
  Activity::onExit();
}

void LaraPaperActivity::edit(bool token) {
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(
      renderer, mappedInput, token ? tr(STR_LARAPAPER_TOKEN) : tr(STR_LARAPAPER_URL),
      token ? SETTINGS.laraPaperToken : SETTINGS.laraPaperUrl,
      token ? sizeof(SETTINGS.laraPaperToken) - 1 : sizeof(SETTINGS.laraPaperUrl) - 1,
      token ? InputType::Password : InputType::Url);
  if (!keyboard) {
    LOG_ERR("LARA", "Keyboard allocation failed");
    message = tr(STR_MEMORY_ERROR);
    requestUpdate();
    return;
  }
  startActivityForResult(std::move(keyboard), [this, token](const ActivityResult& result) {
    RenderLock lock(*this);
    const auto* entry = std::get_if<KeyboardResult>(&result.data);
    if (result.isCancelled || !entry) return;
    const auto& text = entry->text;
    const size_t limit = token ? sizeof(SETTINGS.laraPaperToken) : sizeof(SETTINGS.laraPaperUrl);
    if (text.size() >= limit ||
        (!text.empty() && !(token ? larapaper::validToken(text) : larapaper::validServer(text)))) {
      message = tr(STR_LARAPAPER_INVALID);
      return;
    }

    char* field = token ? SETTINGS.laraPaperToken : SETTINGS.laraPaperUrl;
    const std::string previous = field;
    if (text == previous) return;
    memcpy(field, text.c_str(), text.size() + 1);
    if (!SETTINGS.saveToFile()) {
      memcpy(field, previous.c_str(), previous.size() + 1);
      LOG_ERR("LARA", "Could not persist dashboard settings");
      message = tr(STR_LARAPAPER_SAVE_FAILED);
    }
  });
}

void LaraPaperActivity::connect() {
  if (!larapaper::validServer(SETTINGS.laraPaperUrl) || !larapaper::validToken(SETTINGS.laraPaperToken)) {
    message = tr(STR_LARAPAPER_SETUP);
    requestUpdate();
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    view = View::Downloading;
    return;
  }
  auto picker = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!picker) {
    LOG_ERR("LARA", "Wi-Fi activity allocation failed");
    message = tr(STR_MEMORY_ERROR);
    requestUpdate();
    return;
  }
  wifiOwned = true;
  startActivityForResult(std::move(picker), [this](const ActivityResult& result) {
    RenderLock lock(*this);
    const auto* wifi = std::get_if<WifiResult>(&result.data);
    if (!result.isCancelled && wifi && wifi->connected) {
      view = View::Downloading;
    } else {
      releaseWifi();
      if (!result.isCancelled) message = tr(STR_LARAPAPER_FAILED);
    }
  });
}

void LaraPaperActivity::refresh() {
  // Finish painting the progress message before the synchronous, user-initiated transfer.
  const bool ok = requestUpdateAndWait() == RequestUpdateResult::Rendered &&
                  larapaper::download(SETTINGS.laraPaperUrl, SETTINGS.laraPaperToken, deviceId);
  releaseWifi();
  RenderLock lock(*this);
  view = ok ? View::Publish : View::Image;
  if (!ok) message = tr(STR_LARAPAPER_FAILED);
  requestUpdate();
}

void LaraPaperActivity::activate(int row) {
  if (row < 0 || row >= rowCount()) return;
  selected = row;
  message = nullptr;
  app.clearTapFlash();
  switch (row) {
    case Refresh:
      connect();
      break;
    case Server:
    case Token:
      edit(row == Token);
      break;
    case Show:
      view = View::Image;
      requestUpdate();
      break;
  }
}

void LaraPaperActivity::loop() {
  RenderLock lock(*this);
  if (view == View::Downloading) {
    lock.unlock();
    refresh();
    return;
  }
  if (view == View::Publish) return;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
      (view == View::Controls && TouchHeaderBackButton::wasTapped(mappedInput, renderer))) {
    finish();
    return;
  }
  if (view == View::Image) {
    int x, y;
    if (mappedInput.wasScreenTapped(x, y) || mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      view = View::Controls;
      message = nullptr;
      selected = Refresh;
      requestUpdate();
    } else if (message && millis() - failureTime >= ERROR_DURATION_MS) {
      message = nullptr;
      requestUpdate();
    }
    return;
  }
  const auto snapshot = touchSnapshotFrom(mappedInput);
  if (snapshot.touchPressed || snapshot.touchReleased) {
    const auto event = app.route(snapshot);
    if (app.invalidated()) requestUpdate();
    if (event) return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    activate(selected);
    return;
  }
  navigation.onNextRelease([this] {
    selected = ButtonNavigator::nextIndex(selected, rowCount());
    requestUpdate();
  });
  navigation.onPreviousRelease([this] {
    selected = ButtonNavigator::previousIndex(selected, rowCount());
    requestUpdate();
  });
}

void LaraPaperActivity::buildControls(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  screen.setContentMargin({static_cast<int16_t>(header.y + header.height + metrics.verticalSpacing), 0,
                           static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  rows[Refresh].label = tr(STR_DISPLAY_REFRESH);
  rows[Server].label = tr(STR_LARAPAPER_URL);
  rows[Server].value = *SETTINGS.laraPaperUrl ? SETTINGS.laraPaperUrl : tr(STR_NOT_SET);
  rows[Token].label = tr(STR_LARAPAPER_TOKEN);
  rows[Token].value = *SETTINGS.laraPaperToken ? "********" : tr(STR_NOT_SET);
  rows[Show].label = tr(STR_LARAPAPER_VIEW);
  for (int i = 0; i < rowCount(); ++i) rows[i].actionValue = i;
  fui::ListProps props;
  props.items = rows;
  props.count = rowCount();
  props.selectedIndex = selected;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.labelText = screen.theme().bodyText;
  configureUiList(props, screen.theme(), screen.body());
  screen.list(props);
}

void LaraPaperActivity::render(RenderLock&&) {
  if (view == View::Downloading) {
    renderer.clearScreen();
    renderer.drawCenteredText(UI_10_FONT_ID, renderer.getScreenHeight() / 2, tr(STR_DOWNLOADING));
    renderer.displayBuffer();
    return;
  }
  if (view == View::Publish || view == View::Image) {
    const bool published = view == View::Publish && larapaper::publishAndDraw(renderer);
    if (view == View::Publish && !published) message = tr(STR_LARAPAPER_FAILED);
    cached = published || larapaper::drawCached(renderer);
    if (cached) {
      view = View::Image;
      if (message) {
        GUI.drawPopup(renderer, message);
        failureTime = millis();
      } else {
        renderer.displayBuffer(HalDisplay::HALF_REFRESH);
      }
      return;
    }
    view = View::Controls;
    selected = *SETTINGS.laraPaperUrl ? Refresh : Server;
  }
  renderer.setOrientation(previousOrientation);
  renderer.clearScreen();
  const auto mac = std::string(tr(STR_MAC_ADDRESS)) + " " + deviceId;
  TouchHeaderBackButton::draw(renderer, target, TouchHeaderBackButton::headerRect(renderer, mappedInput),
                              tr(STR_LARAPAPER), false, 0, mac.c_str());
  app.render();
  if (message) renderer.drawCenteredText(UI_10_FONT_ID, renderer.getScreenHeight() * 2 / 3, message);
  const auto labels =
      mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
#endif
