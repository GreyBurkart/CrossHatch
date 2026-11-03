#include <cstdlib>

#include "companion/SatelliteSession.h"
#define CHECK(x)                                \
  do {                                          \
    if (!(x)) {                                 \
      std::cerr << __LINE__ << ": " #x << "\n"; \
      std::exit(1);                             \
    }                                           \
  } while (0)
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
using companion::Session;
struct Fixture {
  std::vector<std::string> sent;
  bool writable = true;
  Session session{[](void* ctx, const char* data, size_t size) {
                    auto& f = *static_cast<Fixture*>(ctx);
                    if (!f.writable) return false;
                    f.sent.emplace_back(data, size);
                    return true;
                  },
                  this};
  void line(const std::string& s) { session.line(s + " DEVICEID=" + session.deviceId()); }
  void connect(int cols = 2, bool zero = false, int rows = 3) {
    session.connect("test", cols, zero, rows);
    session.line("BEGIN CompanionVersion=5.1.1 ApiVersion=1.14.0");
    line("ADD-DEVICE OK");
  }
  void label(int key = 0, int page = 1, const char* text = "R28=") {
    line("KEY-STATE CONTROLID=\"" + std::to_string(key / session.columns()) + "/" +
         std::to_string(key % session.columns()) + "\" LOCATION=" + std::to_string(page) + "/0/1 TEXT=" + text);
  }
};
void checkLayouts() {
  for (int rows : {3, 4, 5}) {
    for (int cols : {2, 4}) {
      if (cols == 2 && rows != 3) continue;
      for (bool zero : {false, true}) {
        Fixture f;
        f.connect(cols, zero, rows);
        CHECK(f.session.count() == cols * rows);
        CHECK(f.session.rows() == rows);
        const auto encoded = companion::field(f.sent.front(), "LAYOUT_MANIFEST");
        char manifest[1024]{};
        CHECK(companion::decodeLabel(encoded.substr(0, encoded.size() - 1), manifest, sizeof(manifest)));
        const std::string json(manifest);
        CHECK(json.substr(json.size() - 2) == "}}");  // Largest manifest and wire command are not truncated.
        for (int i = 0; i < cols * rows; ++i) {
          const auto control = std::to_string(i / cols) + "/" + std::to_string(i % cols);
          CHECK(json.find("\"" + control + "\":{\"row\":" + std::to_string(i / cols) +
                          ",\"column\":" + std::to_string(i % cols + !zero) + "}") != std::string::npos);
          f.label(i);
          CHECK(f.session.keyReady(i));
          CHECK(f.session.press(i));
          CHECK(f.sent.back().find("CONTROLID=" + control + " PRESSED=1") != std::string::npos);
          f.session.release();
          CHECK(f.sent.back().find("CONTROLID=" + control + " PRESSED=0") != std::string::npos);
        }
        const auto revision = f.session.revision();
        f.line("KEY-STATE CONTROLID=" + std::to_string(rows) + "/0 TEXT=R28=");
        f.line("KEY-STATE CONTROLID=0/" + std::to_string(cols) + " TEXT=R28=");
        CHECK(f.session.revision() == revision);
        CHECK(!f.session.press(cols * rows));
        CHECK(f.session.press(cols * rows - 1));
        f.session.changePage(true);
        CHECK(f.sent[f.sent.size() - 2].find("PRESSED=0") != std::string::npos);
        CHECK(!f.session.keyReady(cols * rows - 1));
        f.label(cols * rows - 1, 2);
        CHECK(f.session.press(cols * rows - 1));
        f.session.disconnect();
        const auto sent = f.sent.size();
        f.session.release();
        CHECK(f.sent.size() == sent);
        f.connect(2, false, 3);
        CHECK(!f.session.keyReady(cols * rows - 1));
      }
    }
  }
  Fixture f;
  for (int rows : {-1, 0, 2, 6, 999}) {
    f.connect(4, false, rows);
    CHECK(f.session.count() == 12);
  }
  f.connect(2, false, 5);
  CHECK(f.session.count() == 6);
}
int main() {
  checkLayouts();
  Fixture f;
  CHECK(!f.session.press(0));
  f.connect();
  CHECK(f.session.state() == Session::State::Synchronizing);
  CHECK(f.sent[0].find("BRIGHTNESS=0") != std::string::npos);
  char manifest[1024]{};
  CHECK(companion::decodeLabel(companion::field(f.sent[0], "LAYOUT_MANIFEST")
                                   .substr(0, companion::field(f.sent[0], "LAYOUT_MANIFEST").size() - 1),
                               manifest, sizeof(manifest)));
  CHECK(std::string(manifest).find("\"column\":1") != std::string::npos);
  CHECK(std::string(manifest).find("bitmap") == std::string::npos);
  f.label();
  CHECK(f.session.keyReady(0));
  CHECK(!f.session.keyReady(1));
  CHECK(std::string(f.session.label(0)) == "Go");
  auto beforeLock = f.session.revision();
  f.line("LOCKED-STATE LOCKED=false");
  CHECK(f.session.revision() == beforeLock && f.session.keyReady(0));
  auto revision = f.session.revision();
  f.label();
  CHECK(f.session.revision() == revision);
  CHECK(f.session.press(0));
  CHECK(!f.session.press(0));
  f.session.release();
  CHECK(f.sent.back().find("PRESSED=0") != std::string::npos);
  f.session.release();
  CHECK(!f.session.press(-1));
  CHECK(!f.session.press(12));
  f.session.press(0);
  f.session.changePage(true);
  CHECK(f.sent[f.sent.size() - 2].find("PRESSED=0") != std::string::npos);
  CHECK(f.sent.back().find("DIRECTION=1") != std::string::npos);
  CHECK(!f.session.press(0));
  f.label(0, 2);
  CHECK(f.session.page() == 2);
  CHECK(f.session.press(0));
  const auto oldId = std::string(f.session.deviceId());
  f.session.disconnect();
  const auto messages = f.sent.size();
  f.session.release();
  CHECK(!f.session.press(0));
  CHECK(f.sent.size() == messages);
  f.connect(4, true);
  CHECK(f.session.count() == 12);
  f.session.line("KEY-STATE DEVICEID=" + oldId + " CONTROLID=0/0 TEXT=R28=");
  CHECK(!f.session.keyReady(0));
  f.label(11);
  CHECK(f.session.keyReady(11));
  f.line("LOCKED-STATE LOCKED=true");
  CHECK(!f.session.press(11));
  CHECK(f.session.state() == Session::State::Locked);
  f.line("LOCKED-STATE LOCKED=false");
  CHECK(!f.session.press(11));
  f.label(11);
  f.session.press(11);
  f.line("KEYS-CLEAR");
  CHECK(!f.session.press(11));
  CHECK(f.sent.back().find("PRESSED=0") != std::string::npos);
  f.label();
  f.writable = false;
  CHECK(!f.session.press(0));
  CHECK(f.session.state() == Session::State::Offline);
  f.writable = true;
  f.connect();
  f.label();
  f.session.press(0);
  f.session.close();
  CHECK(f.sent[f.sent.size() - 2].find("PRESSED=0") != std::string::npos);
  CHECK(f.sent.back().find("REMOVE-DEVICE") != std::string::npos);
  f.session.connect("test", 2, false);
  f.session.line("BEGIN ApiVersion=1.9");
  CHECK(f.session.state() == Session::State::Error);
  f.connect();
  f.session.line("PING abc");
  CHECK(f.sent.back() == "PONG abc\n");
  f.line("ADD-DEVICE ERROR");
  CHECK(f.session.state() == Session::State::Error);
  char utf8[8]{};
  CHECK(companion::decodeLabel("w6nDqcOpw6k=", utf8, sizeof(utf8)));
  CHECK(std::string(utf8) == "ééé");  // Truncate at a complete character.
  CHECK(companion::decodeLabel("YQpi", utf8, sizeof(utf8)) && std::string(utf8) == "a b");
  char label[8]{};
  CHECK(companion::decodeLabel("", label, sizeof(label)) && label[0] == 0);
  CHECK(!companion::decodeLabel("R===", label, sizeof(label)));
  CHECK(!companion::decodeLabel("RA=A", label, sizeof(label)));
  CHECK(!companion::decodeLabel("AA==", label, sizeof(label)));
  CHECK(!companion::decodeLabel("RB==", label, sizeof(label)));
  CHECK(!companion::decodeLabel("R28", label, sizeof(label)));
  CHECK(!companion::decodeLabel("!!!!", label, sizeof(label)));
  int number = 0;
  CHECK(!companion::parseUnsigned("999999999999", number));
  CHECK(!companion::parseUnsigned("-1", number));
  CHECK(companion::field("KEY-STATE TEXT=\"a b\" KEY=0", "TEXT") == "a b");
  std::cout << "Companion protocol tests passed; Session size " << sizeof(Session) << " bytes\n";
}
