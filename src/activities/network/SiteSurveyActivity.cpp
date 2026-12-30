#include "SiteSurveyActivity.h"
#if CROSSINK_APP_CAP_SITE_SURVEY
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;
namespace ss = site_survey;
namespace {
constexpr fui::ActionId ACTION = 1;
const char* kindLabel(ss::Kind kind) {
  switch (kind) {
    case ss::Kind::IBeacon:
      return tr(STR_SURVEY_IBEACON);
    case ss::Kind::AltBeacon:
      return tr(STR_SURVEY_ALTBEACON);
    case ss::Kind::EddystoneUid:
      return tr(STR_SURVEY_EDDY_UID);
    case ss::Kind::EddystoneUrl:
      return tr(STR_SURVEY_EDDY_URL);
    case ss::Kind::EddystoneTlm:
      return tr(STR_SURVEY_EDDY_TLM);
    case ss::Kind::BTHome:
      return tr(STR_SURVEY_BTHOME);
    case ss::Kind::GoPro:
      return tr(STR_SURVEY_GOPRO);
    case ss::Kind::Tile:
      return tr(STR_SURVEY_TILE);
    case ss::Kind::Samsung:
      return tr(STR_SURVEY_SAMSUNG);
    case ss::Kind::Meta:
      return tr(STR_SURVEY_META);
    case ss::Kind::Midi:
      return tr(STR_SURVEY_MIDI);
    default:
      return tr(STR_SURVEY_UNNAMED);
  }
}
void addressText(const ss::Entry& entry, char* out, size_t size, bool ble) {
  snprintf(out, size, "%02X:%02X:%02X:%02X:%02X:%02X", entry.address[ble ? 5 : 0], entry.address[ble ? 4 : 1],
           entry.address[ble ? 3 : 2], entry.address[ble ? 2 : 3], entry.address[ble ? 1 : 4],
           entry.address[ble ? 0 : 5]);
}
}  // namespace
SiteSurveyActivity::SiteSurveyActivity(GfxRenderer& renderer, MappedInputManager& input)
    : Activity("SiteSurvey", renderer, input),
      target_(makeUiTarget(renderer)),
      app_(target_, target_.deviceContext()) {}

void SiteSurveyActivity::onEnter() {
  Activity::onEnter();
  previousOrientation_ = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::LandscapeCounterClockwise);
  snapshots_ = makeUniqueNoThrow<ss::Snapshot[]>(3);
  if (!snapshots_) {
    LOG_ERR("SURVEY", "Snapshot allocation failed: %u", unsigned(sizeof(ss::Snapshot) * 3));
    error_ = tr(STR_MEMORY_ERROR);
  }
  applySharedUiTheme(app_, target_);
  app_.on(
      ACTION,
      [](const fui::ActionEvent& event, void* context) {
        static_cast<SiteSurveyActivity*>(context)->pendingAction_ = event.value;
      },
      this);
  app_.setScreen(
      [](UiApp::ScreenType& screen, void* context) { static_cast<SiteSurveyActivity*>(context)->build(screen); }, this);
  requestUpdate();
}
void SiteSurveyActivity::onExit() {
  scanner_.stop();
  snapshots_.reset();
  renderer.setOrientation(previousOrientation_);
  Activity::onExit();
}
void SiteSurveyActivity::capture(uint8_t spot) {
  if (!snapshots_ || scanner_.running()) return;
  error_ = nullptr;
  detail_ = -1;
  capturing_ = spot;
  if (!scanner_.start(snapshots_[2]))
    error_ = scanner_.state() == HalSiteSurvey::State::Busy ? tr(STR_SURVEY_BUSY) : tr(STR_SURVEY_FAILED);
  lastPaint_ = millis();
  requestUpdate();
}
const ss::Entry* SiteSurveyActivity::entry(uint8_t spot, int index) const {
  if (!snapshots_ || index < 0) return nullptr;
  return ble_ ? &snapshots_[spot].ble[index] : &snapshots_[spot].wifi[index];
}
void SiteSurveyActivity::compare() {
  count_ = 0;
  if (!snapshots_) return;
  const int aCount = ble_ ? snapshots_[0].bleCount : snapshots_[0].wifiCount;
  const int bCount = ble_ ? snapshots_[1].bleCount : snapshots_[1].wifiCount;
  bool used[ss::BLE_CAPACITY]{};
  for (int a = 0; a < aCount; ++a) {
    const auto& left = *entry(0, a);
    int match = -1;
    for (int b = 0; b < bCount; ++b) {
      const auto& right = *entry(1, b);
      if (!used[b] && (!ble_ || (left.stableIdentity && right.stableIdentity)) && ss::matches(left, right, ble_)) {
        match = b;
        used[b] = true;
        break;
      }
    }
    aIndices_[count_] = a;
    bIndices_[count_++] = match;
  }
  for (int b = 0; b < bCount; ++b) {
    if (!used[b]) {
      aIndices_[count_] = -1;
      bIndices_[count_++] = b;
    }
  }
  // Put decoded beacon/service families first, then strongest signal.
  for (int i = 1; i < count_; ++i) {
    int j = i;
    while (j > 0) {
      const auto* current = entry(aIndices_[j] >= 0 ? 0 : 1, aIndices_[j] >= 0 ? aIndices_[j] : bIndices_[j]);
      const auto* previous =
          entry(aIndices_[j - 1] >= 0 ? 0 : 1, aIndices_[j - 1] >= 0 ? aIndices_[j - 1] : bIndices_[j - 1]);
      const int currentScore = (current->kind != ss::Kind::Unknown ? 200 : 0) + current->average();
      const int previousScore = (previous->kind != ss::Kind::Unknown ? 200 : 0) + previous->average();
      if (currentScore <= previousScore) break;
      std::swap(aIndices_[j], aIndices_[j - 1]);
      std::swap(bIndices_[j], bIndices_[j - 1]);
      --j;
    }
  }
  page_ = std::min(page_, std::max(0, (count_ - 1) / pageRows_));
}
void SiteSurveyActivity::activate(int action) {
  if (action >= 10) {
    detail_ = action - 10;
    requestUpdate();
    return;
  }
  if (action == 4) {
    scanner_.stop();
    error_ = tr(STR_SURVEY_CANCELLED);
    requestUpdate();
    return;
  }
  if (action < 2)
    capture(action);
  else {
    ble_ = action == 2;
    page_ = 0;
    detail_ = -1;
    compare();
    requestUpdate();
  }
}
void SiteSurveyActivity::loop() {
  RenderLock lock(*this);
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
      TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    if (detail_ >= 0) {
      detail_ = -1;
      requestUpdate();
    } else
      finish();
    return;
  }
  if (firstLoop_) {
    firstLoop_ = false;
    capture(0);
    return;
  }
  if (scanner_.running()) {
    scanner_.poll();
    if (scanner_.state() == HalSiteSurvey::State::Complete) {
      snapshots_[capturing_] = snapshots_[2];
      compare();
      requestUpdate();
    } else if (scanner_.state() == HalSiteSurvey::State::Failed) {
      error_ = tr(STR_SURVEY_FAILED);
      requestUpdate();
    } else if (millis() - lastPaint_ >= 2000) {
      lastPaint_ = millis();
      requestUpdate();
    }
  }
  if (pendingAction_ >= 0) {
    const int action = pendingAction_;
    pendingAction_ = -1;
    activate(action);
    return;
  }
  const auto touch = touchSnapshotFrom(mappedInput);
  if (touch.touchPressed || touch.touchReleased) {
    app_.route(touch);
    if (app_.invalidated()) requestUpdate();
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Up)) {
    page_ = std::max(0, page_ - 1);
    requestUpdate();
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    page_ = std::min(std::max(0, (count_ - 1) / pageRows_), page_ + 1);
    requestUpdate();
  }
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up) {
    page_ = std::min(std::max(0, (count_ - 1) / pageRows_), page_ + 1);
    requestUpdate();
  }
  if (swipe == MappedInputManager::SwipeDir::Down) {
    page_ = std::max(0, page_ - 1);
    requestUpdate();
  }
}
void SiteSurveyActivity::formatEntry(const ss::Entry* record, char* label, size_t labelSize, char* value,
                                     size_t valueSize) const {
  if (!record) {
    snprintf(label, labelSize, "%s", tr(STR_SURVEY_NOT_SEEN));
    value[0] = 0;
    return;
  }
  const auto& e = *record;
  if (ble_) {
    snprintf(label, labelSize, "%s", e.kind == ss::Kind::Unknown && e.name[0] ? e.name : kindLabel(e.kind));
    snprintf(value, valueSize, tr(STR_SURVEY_BLE_VALUE), e.average(), unsigned(e.sightings), e.rssiMin, e.rssiMax);
  } else {
    snprintf(label, labelSize, "%s", e.name[0] ? e.name : tr(STR_SURVEY_HIDDEN));
    snprintf(value, valueSize, tr(STR_SURVEY_WIFI_VALUE), e.average(), unsigned(e.channel));
  }
}
void SiteSurveyActivity::build(UiApp::ScreenType& screen) {
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const auto header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(std::max(top, header.y + header.height) + 4),
                                                static_cast<int16_t>(right + 8), static_cast<int16_t>(bottom + 8),
                                                static_cast<int16_t>(left + 8)});
  const auto textStyle = screen.theme().smallText;
  const int lineHeight = screen.target().lineHeight(textStyle.font);
  const auto controls = screen.takeTop(screen.theme().rowHeight, 6);
  const char* labels[] = {tr(STR_SURVEY_CAPTURE_A), tr(STR_SURVEY_CAPTURE_B), tr(STR_SURVEY_BLE), tr(STR_SURVEY_WIFI)};
  for (int i = 0; i < 4; ++i) {
    fui::ButtonProps button{};
    button.label = scanner_.running() && i == capturing_ ? tr(STR_CANCEL) : labels[i];
    button.action = ACTION;
    button.value = scanner_.running() && i == capturing_ ? 4 : i;
    button.enabled = !scanner_.running() || i == capturing_ || i >= 2;
    if ((i == 2 && ble_) || (i == 3 && !ble_)) button.state = fui::StateSelected;
    screen.button(button, fui::Rect{static_cast<int16_t>(controls.x + i * controls.width / 4), controls.y,
                                    static_cast<int16_t>(controls.width / 4 - 4), controls.height});
  }
  char status[140];
  if (scanner_.running())
    snprintf(
        status, sizeof(status),
        (scanner_.state() == HalSiteSurvey::State::Ble ? tr(STR_SURVEY_CAPTURING_BLE) : tr(STR_SURVEY_CAPTURING_WIFI)),
        capturing_ ? 'B' : 'A', unsigned(scanner_.elapsedMs() / 1000));
  else if (error_)
    snprintf(status, sizeof(status), "%s", error_);
  else
    snprintf(status, sizeof(status), "%s", tr(STR_SURVEY_PASSIVE));
  screen.target().text(screen.takeTop(lineHeight + 4), status, textStyle);
#ifdef SIMULATOR
  screen.target().text(screen.takeTop(lineHeight), tr(STR_SURVEY_PREVIEW), textStyle);
#endif
  if (!snapshots_) return;
  const auto headings = screen.takeTop(lineHeight + 5);
  for (int spot = 0; spot < 2; ++spot) {
    const auto& snapshot = snapshots_[spot];
    const unsigned count = ble_ ? snapshot.bleCount : snapshot.wifiCount;
    const bool limited = ble_ ? snapshot.droppedBle : snapshot.droppedWifi;
    snprintf(status, sizeof(status), tr(STR_SURVEY_SPOT), spot ? 'B' : 'A', count, limited ? tr(STR_SURVEY_LIMIT) : "");
    if (!snapshot.complete) snprintf(status, sizeof(status), tr(STR_SURVEY_UNCAPTURED), spot ? 'B' : 'A');
    screen.target().text(fui::Rect{static_cast<int16_t>(headings.x + spot * headings.width / 2), headings.y,
                                   static_cast<int16_t>(headings.width / 2 - 6), headings.height},
                         status, textStyle);
  }
  if (!count_) {
    screen.target().text(screen.takeTop(lineHeight * 2), tr(STR_SURVEY_EMPTY), textStyle);
    return;
  }
  if (detail_ >= 0 && detail_ < count_) {
    for (int spot = 0; spot < 2; ++spot) {
      const auto* e = entry(spot, spot ? bIndices_[detail_] : aIndices_[detail_]);
      if (!e) continue;
      char address[24];
      addressText(*e, address, sizeof(address), ble_);
      snprintf(status, sizeof(status), "%c  %s  %s", spot ? 'B' : 'A', ble_ ? kindLabel(e->kind) : e->name, address);
      screen.target().text(screen.takeTop(lineHeight + 4), status, textStyle);
      if (ble_)
        snprintf(status, sizeof(status), tr(STR_SURVEY_METADATA), unsigned(e->service), unsigned(e->company), e->name);
      else
        snprintf(status, sizeof(status), tr(STR_SURVEY_WIFI_VALUE), e->average(), unsigned(e->channel));
      screen.target().text(screen.takeTop(lineHeight + 4), status, textStyle);
      char id[49]{};
      for (unsigned j = 0; j < e->identitySize; ++j) snprintf(id + j * 2, sizeof(id) - j * 2, "%02X", e->identity[j]);
      if (id[0]) screen.target().text(screen.takeTop(lineHeight + 4), id, textStyle);
      if (ble_) {
        snprintf(status, sizeof(status), tr(STR_SURVEY_BLE_VALUE), e->average(), unsigned(e->sightings), e->rssiMin,
                 e->rssiMax);
        screen.target().text(screen.takeTop(lineHeight + 4), status, textStyle);
        if (e->encrypted) screen.target().text(screen.takeTop(lineHeight + 4), tr(STR_SURVEY_ENCRYPTED), textStyle);
      }
    }
    return;
  }
  const int rowHeight = lineHeight * 3 + 8;
  pageRows_ = std::clamp(screen.body().height / rowHeight, 1, 6);
  for (int row = page_ * pageRows_; row < std::min(count_, (page_ + 1) * pageRows_); ++row) {
    const auto bounds = screen.takeTop(rowHeight);
    for (int spot = 0; spot < 2; ++spot) {
      if (!snapshots_[spot].complete) continue;
      const auto* e = entry(spot, spot ? bIndices_[row] : aIndices_[row]);
      char label[72], value[80];
      formatEntry(e, label, sizeof(label), value, sizeof(value));
      const fui::Rect cell{static_cast<int16_t>(bounds.x + spot * bounds.width / 2), bounds.y,
                           static_cast<int16_t>(bounds.width / 2 - 6), bounds.height};
      fui::ButtonProps button{};
      button.label = "";
      button.action = ACTION;
      button.value = 10 + row;
      screen.button(button, cell);
      screen.target().text(fui::Rect{static_cast<int16_t>(cell.x + 5), static_cast<int16_t>(cell.y + 3),
                                     static_cast<int16_t>(cell.width - 10), static_cast<int16_t>(lineHeight)},
                           label, textStyle);
      screen.target().text(fui::Rect{static_cast<int16_t>(cell.x + 5), static_cast<int16_t>(cell.y + lineHeight + 3),
                                     static_cast<int16_t>(cell.width - 10), static_cast<int16_t>(lineHeight)},
                           value, textStyle);
      if (e) {
        if (ble_ && e->identitySize)
          snprintf(label, sizeof(label), "%02X%02X…%02X%02X", e->identity[0], e->identity[1],
                   e->identity[e->identitySize - 2], e->identity[e->identitySize - 1]);
        else if (!ble_ && (strcmp(e->name, "Soundcraft Ui12") == 0 || strcmp(e->name, "Soundcraft Ui16") == 0 ||
                           strcmp(e->name, "Soundcraft Ui24") == 0))
          snprintf(label, sizeof(label), "%s", tr(STR_SURVEY_MIXER));
        else if (e->hasCompany)
          snprintf(label, sizeof(label), tr(STR_SURVEY_COMPANY), unsigned(e->company));
        else if (e->service)
          snprintf(label, sizeof(label), tr(STR_SURVEY_SERVICE), unsigned(e->service));
        else
          addressText(*e, label, sizeof(label), ble_);
        screen.target().text(
            fui::Rect{static_cast<int16_t>(cell.x + 5), static_cast<int16_t>(cell.y + 2 * lineHeight + 3),
                      static_cast<int16_t>(cell.width - 10), static_cast<int16_t>(lineHeight)},
            label, textStyle);
      }
    }
  }
}
void SiteSurveyActivity::render(RenderLock&&) {
  renderer.clearScreen();
  TouchHeaderBackButton::draw(renderer, target_, TouchHeaderBackButton::headerRect(renderer, mappedInput),
                              tr(STR_SITE_SURVEY), false);
  app_.setDevice(target_.deviceContext());
  app_.render();
  renderer.displayBuffer();
}
#endif
