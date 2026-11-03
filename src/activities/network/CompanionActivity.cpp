#include "CompanionActivity.h"
#if CROSSINK_APP_CAP_COMPANION
#include <I18n.h>
#include <Memory.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;
CompanionActivity::CompanionActivity(GfxRenderer& renderer, MappedInputManager& input)
    : Activity("Companion", renderer, input), target(makeUiTarget(renderer)), session(send, this) {}
void CompanionActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}
bool CompanionActivity::send(void* context, const char* data, size_t size) {
  auto* self = static_cast<CompanionActivity*>(context);
  if (!self->socket.connected()) return false;
  if (self->socket.write(reinterpret_cast<const uint8_t*>(data), size) == size) return true;
  // Partial writes poison this stream. Never queue the remainder of an input event.
  self->socket.stop();
  return false;
}
void CompanionActivity::stop() {
  session.close();
  socket.stop();
  received = 0;
  active = false;
  if (wifiOwned) {
    WiFi.disconnect(false);
    WiFi.mode(WIFI_OFF);
    wifiOwned = false;
  }
}
void CompanionActivity::onExit() {
  stop();
  Activity::onExit();
}
void CompanionActivity::onInputLockChanged(bool locked) {
  RenderLock lock(*this);
  if (locked) {
    session.release();
    mappedInput.suppressCurrentTouchContact();
  }
}
void CompanionActivity::start() {
  invalid = SETTINGS.companionHost[0] == 0;
  if (invalid) {
    requestUpdate();
    return;
  }
#ifdef SIMULATOR
  // Preview the actual geometry without pretending the simulator can receive TCP feedback.
  active = true;
  setup = false;
  uiReady = false;
  session.connect("crosshatch-preview", SETTINGS.companionColumns, SETTINGS.companionIncludeZero,
                  SETTINGS.companionRows);
  requestUpdate();
  return;
#endif
  if (WiFi.status() == WL_CONNECTED) {
    active = true;
    setup = false;
    uiReady = false;
    lastAttempt = millis() - 3000;
    requestUpdate();
    return;
  }
  auto picker = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!picker) {
    LOG_ERR("COMP", "Wi-Fi activity allocation failed");
    return;
  }
  wifiOwned = true;
  startActivityForResult(std::move(picker), [this](const ActivityResult& result) {
    RenderLock lock(*this);
    const auto* wifi = std::get_if<WifiResult>(&result.data);
    if (!result.isCancelled && wifi && wifi->connected) {
      active = true;
      setup = false;
      uiReady = false;
      lastAttempt = millis() - 3000;
    } else {
      stop();
    }
  });
}
void CompanionActivity::edit(bool port) {
  char value[8]{};
  std::snprintf(value, sizeof(value), "%u", SETTINGS.companionPort);
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(
      renderer, mappedInput, (port ? tr(STR_COMPANION_PORT) : tr(STR_COMPANION_HOST)),
      port ? value : SETTINGS.companionHost, port ? 5 : sizeof(SETTINGS.companionHost) - 1, InputType::Text, 1);
  if (!keyboard) {
    LOG_ERR("COMP", "Keyboard allocation failed");
    return;
  }
  startActivityForResult(std::move(keyboard), [this, port](const ActivityResult& result) {
    RenderLock lock(*this);
    const auto* entry = std::get_if<KeyboardResult>(&result.data);
    if (result.isCancelled || !entry) return;
    invalid = false;
    if (port) {
      int parsed = 0;
      if (!companion::parseUnsigned(entry->text, parsed) || !parsed)
        invalid = true;
      else
        SETTINGS.companionPort = parsed;
    } else {
      // Hostname or IPv4, not a URL or a protocol token. No command injection.
      for (char c : entry->text) {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.'))
          invalid = true;
      }
      if (!invalid) std::snprintf(SETTINGS.companionHost, sizeof(SETTINGS.companionHost), "%s", entry->text.c_str());
    }
    if (!invalid) SETTINGS.saveToFile();
  });
}
void CompanionActivity::action(int index) {
  if (index == 0 || index == 1) {
    edit(index == 1);
    return;
  }
  if (index == 2) {
    // Cycle through 2x3, 4x3, 4x4, 4x5; keep older three-row settings compatible.
    if (SETTINGS.companionColumns == 2) {
      SETTINGS.companionColumns = 4;
      SETTINGS.companionRows = 3;
    } else if (SETTINGS.companionRows < 5) {
      ++SETTINGS.companionRows;
    } else {
      SETTINGS.companionColumns = 2;
      SETTINGS.companionRows = 3;
    }
  }
  if (index == 3) SETTINGS.companionIncludeZero = !SETTINGS.companionIncludeZero;
  if (index == 4) {
    start();
    return;
  }
  if (index == 5) {
    finish();
    return;
  }
  SETTINGS.saveToFile();
  requestUpdate();
}
void CompanionActivity::service() {
#ifdef SIMULATOR
  // The bundled simulator NetworkClient has no receive implementation. Keep UI usable;
  // the real protocol is tested separately with a loopback Companion server.
  return;
#else
  const uint32_t now = millis();
  if (WiFi.status() != WL_CONNECTED) {
    if (session.state() != companion::Session::State::Offline) {
      socket.stop();
      session.disconnect();
      received = 0;
    }
    if (now - lastAttempt >= 15000) {
      lastAttempt = now;
      WiFi.reconnect();
    }
    return;
  }
  if (!socket.connected()) {
    if (session.state() != companion::Session::State::Offline) session.disconnect();
    if (now - lastAttempt < 3000) return;
    lastAttempt = now;
    if (!socket.connect(SETTINGS.companionHost, SETTINGS.companionPort, 250)) return;
    socket.setNoDelay(true);
    socket.setTimeout(50);
    uint8_t mac[6]{};
    WiFi.macAddress(mac);
    char serial[40]{};
    std::snprintf(serial, sizeof(serial), "crosshatch-%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4],
                  mac[5]);
    session.connect(serial, SETTINGS.companionColumns, SETTINGS.companionIncludeZero, SETTINGS.companionRows);
    received = 0;
    lastPing = lastPong = syncSince = now;
  }
  int budget = 2048;  // Bound work per input loop even if the server floods feedback.
  while (budget-- > 0 && socket.available()) {
    int c = socket.read();
    if (c < 0) break;
    if (c == '\n') {
      if (received && receive[received - 1] == '\r') --received;
      const std::string_view line(receive, received);
      if (line == "PONG" || line.substr(0, 5) == "PONG ") lastPong = now;
      session.line(line);
      received = 0;
    } else if (received < sizeof(receive))
      receive[received++] = static_cast<char>(c);
    else {
      LOG_ERR("COMP", "Satellite line exceeded %u bytes", static_cast<unsigned>(sizeof(receive)));
      socket.stop();
      session.disconnect();
      received = 0;
      break;
    }
  }
  if (session.state() == companion::Session::State::Error) {
    LOG_ERR("COMP", "Satellite protocol error or unsupported API; stopped until reconnect");
    socket.stop();
    active = false;
    return;
  }
  if (now - lastPing >= 2000) {
    send(this, "PING\n", 5);
    lastPing = now;
  }
  if (session.state() == companion::Session::State::Ready || session.state() == companion::Session::State::Locked)
    syncSince = now;
  // Re-registration recovers missing initial feedback and ignored/empty-page navigation.
  if (now - lastPong > 7000 || now - syncSince > 10000) {
    session.close();
    socket.stop();
    received = 0;
    lastAttempt = now;
  }
#endif
}
const char* CompanionActivity::status() const {
  if (invalid) return tr(STR_COMPANION_INVALID);
  if (setup) return tr(STR_COMPANION_SETUP_HINT);
#ifdef SIMULATOR
  return tr(STR_COMPANION_SIMULATOR);
#else
  using State = companion::Session::State;
  switch (session.state()) {
    case State::Offline:
      return tr(STR_COMPANION_OFFLINE);
    case State::Connecting:
      return tr(STR_COMPANION_CONNECTING);
    case State::Synchronizing:
      return tr(STR_COMPANION_SYNC);
    case State::Ready:
      return tr(STR_COMPANION_READY);
    case State::Locked:
      return tr(STR_COMPANION_LOCKED);
    case State::Error:
      return tr(STR_COMPANION_ERROR);
  }
  return tr(STR_COMPANION_OFFLINE);
#endif
}
void CompanionActivity::loop() {
  // Network state, rendered labels, and hit rectangles share this lock with render().
  RenderLock lock(*this);
  if (active) service();
  if (mappedInput.wasScreenTouchReleased()) session.release();
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
      TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    session.release();
    finish();
    return;
  }
  if (!setup && (mappedInput.wasReleased(MappedInputManager::Button::PageForward) ||
                 mappedInput.wasReleased(MappedInputManager::Button::Right)))
    session.changePage(true);
  if (!setup && (mappedInput.wasReleased(MappedInputManager::Button::PageBack) ||
                 mappedInput.wasReleased(MappedInputManager::Button::Left)))
    session.changePage(false);
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (setup) {
      start();
      return;
    }
    stop();
    setup = true;
    uiReady = false;
    requestUpdate();
    return;
  }
  int x = 0, y = 0;
  if (uiReady && mappedInput.wasScreenTouchDown(x, y) && !setup && paintedRevision == session.revision()) {
    for (int i = 0; i < session.count(); ++i)
      if (cells[i].contains(x, y)) {
        session.press(i);
        break;
      }
  }
  if (uiReady && mappedInput.wasScreenTapped(x, y)) {
    if (setup) {
      for (int i = 0; i < 6; ++i)
        if (cells[i].contains(x, y)) {
          action(i);
          return;
        }
    } else {
      for (int i = 0; i < 3; ++i)
        if (navigation[i].contains(x, y)) {
          session.release();
          if (i == 1) {
            stop();
            setup = true;
            uiReady = false;
            requestUpdate();
          } else
            session.changePage(i == 2);
          break;
        }
    }
  }
  // Coalesce bursts; neither press/release nor identical feedback requests a repaint.
  if (paintedRevision != session.revision() && millis() - lastDraw >= 500) requestUpdate();
}
void CompanionActivity::render(RenderLock&&) {
  renderer.clearScreen();
  TouchHeaderBackButton::draw(renderer, target, TouchHeaderBackButton::headerRect(renderer, mappedInput),
                              tr(STR_COMPANION), false);
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int width = renderer.getScreenWidth() - left - right - 16;
  int y = top + metrics.topPadding + TouchHeaderBackButton::height(metrics, mappedInput) + 8;
  fui::TextStyle text;
  text.font = fui::GfxRendererTarget::FONT_BODY;
  const int lineHeight = target.lineHeight(text.font);
  text.maxLines = 2;
  target.text({static_cast<int16_t>(left + 8), static_cast<int16_t>(y), static_cast<int16_t>(width),
               static_cast<int16_t>(lineHeight * 2)},
              status(), text);
  y += lineHeight * 2 + 8;
  char page[80]{};
  std::snprintf(page, sizeof(page), "%s %d | %d x %d", tr(STR_COMPANION_PAGE), session.page(),
                SETTINGS.companionColumns, SETTINGS.companionRows);
  if (!setup) {
    target.text({static_cast<int16_t>(left + 8), static_cast<int16_t>(y), static_cast<int16_t>(width),
                 static_cast<int16_t>(lineHeight)},
                page, text);
    y += lineHeight + 8;
    for (int i = 0; i < 3; ++i) {
      navigation[i] = {static_cast<int16_t>(left + 8 + i * width / 3), static_cast<int16_t>(y),
                       static_cast<int16_t>(width / 3 - 6), 48};
      auto r = navigation[i];
      renderer.drawRect(r.x, r.y, r.width, r.height);
      text.align = fui::TextAlign::Center;
      target.text(r,
                  (i == 0   ? tr(STR_COMPANION_PREVIOUS)
                   : i == 1 ? tr(STR_SETTINGS_TITLE)
                            : tr(STR_COMPANION_NEXT)),
                  text);
    }
    y += 60;
  }
  const int cols = setup ? 2 : session.columns();
  const int rows = setup ? 3 : session.rows();
  const int height = renderer.getScreenHeight() - bottom - metrics.buttonHintsHeight - y - 8;
  const int cellW = (width - (cols - 1) * 8) / cols, cellH = (height - (rows - 1) * 8) / rows;
  for (int i = 0; i < cols * rows; ++i) {
    cells[i] = {static_cast<int16_t>(left + 8 + (i % cols) * (cellW + 8)),
                static_cast<int16_t>(y + (i / cols) * (cellH + 8)), static_cast<int16_t>(cellW),
                static_cast<int16_t>(cellH)};
    auto r = cells[i];
    renderer.drawRect(r.x, r.y, r.width, r.height);
    char label[160]{};
    if (setup) {
      switch (i) {
        case 0:
          std::snprintf(label, sizeof(label), "%s: %s", tr(STR_COMPANION_HOST), SETTINGS.companionHost);
          break;
        case 1:
          std::snprintf(label, sizeof(label), "%s: %u", tr(STR_COMPANION_PORT), SETTINGS.companionPort);
          break;
        case 2:
          std::snprintf(label, sizeof(label), "%s: %d x %d", tr(STR_COMPANION_LAYOUT), SETTINGS.companionColumns,
                        SETTINGS.companionRows);
          break;
        case 3:
          std::snprintf(label, sizeof(label), "%s: %d", tr(STR_COMPANION_ORIGIN),
                        SETTINGS.companionIncludeZero ? 0 : 1);
          break;
        case 4:
          std::snprintf(label, sizeof(label), "%s", tr(STR_COMPANION_CONNECT));
          break;
        case 5:
          std::snprintf(label, sizeof(label), "%s", tr(STR_BACK));
          break;
      }
    }
    text.align = fui::TextAlign::Center;
    // Keep wrapped labels inside the smaller cells of the dense layouts.
    text.maxLines = std::max(1, std::min(3, (r.height - 16) / lineHeight));
    r.x += 6;
    r.width -= 12;
    r.y += 8;
    r.height -= 16;
    target.text(r, setup ? label : session.label(i), text);
  }
  GUI.drawButtonHints(renderer, tr(STR_BACK), tr(STR_SETTINGS_TITLE), tr(STR_COMPANION_PREVIOUS),
                      tr(STR_COMPANION_NEXT));
  renderer.displayBuffer();
  paintedRevision = session.revision();
  lastDraw = millis();
  uiReady = true;
}
#endif
