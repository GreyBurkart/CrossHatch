#include "SatelliteSession.h"

#include <cstdio>
#include <cstring>

namespace companion {
namespace {
constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
int digit(char c) {
  const char* p = c ? std::strchr(alphabet, c) : nullptr;
  return p ? static_cast<int>(p - alphabet) : -1;
}
std::string_view command(std::string_view s) { return s.substr(0, s.find(' ')); }
bool response(std::string_view s, std::string_view word) {
  const auto pos = s.find(' ');
  return pos != s.npos && command(s.substr(pos + 1)) == word;
}
}  // namespace
bool parseUnsigned(std::string_view s, int& result, int maximum) {
  if (s.empty()) return false;
  int n = 0;
  for (char c : s) {
    if (c < '0' || c > '9' || n > (maximum - (c - '0')) / 10) return false;
    n = n * 10 + c - '0';
    if (n > maximum) return false;
  }
  result = n;
  return true;
}
std::string_view field(std::string_view s, std::string_view name) {
  size_t i = s.find(' ');
  while (i < s.size()) {
    while (i < s.size() && s[i] == ' ') ++i;
    size_t start = i;
    while (i < s.size() && s[i] != '=' && s[i] != ' ') ++i;
    const auto key = s.substr(start, i - start);
    if (i == s.size()) break;
    if (s[i] != '=') continue;
    ++i;
    const bool quoted = i < s.size() && s[i] == '"';
    if (quoted) ++i;
    start = i;
    while (i < s.size() && s[i] != (quoted ? '"' : ' ')) ++i;
    if (quoted && i == s.size()) return {};
    const auto value = s.substr(start, i - start);
    if (quoted) ++i;
    if (key == name) return value;
  }
  return {};
}
size_t base64(std::string_view in, char* out, size_t capacity) {
  const size_t size = (in.size() + 2) / 3 * 4;
  if (size >= capacity) return 0;
  size_t at = 0;
  for (size_t i = 0; i < in.size(); i += 3) {
    uint32_t v = uint8_t(in[i]) << 16;
    if (i + 1 < in.size()) v |= uint8_t(in[i + 1]) << 8;
    if (i + 2 < in.size()) v |= uint8_t(in[i + 2]);
    out[at++] = alphabet[(v >> 18) & 63];
    out[at++] = alphabet[(v >> 12) & 63];
    out[at++] = i + 1 < in.size() ? alphabet[(v >> 6) & 63] : '=';
    out[at++] = i + 2 < in.size() ? alphabet[v & 63] : '=';
  }
  out[at] = 0;
  return at;
}
bool decodeLabel(std::string_view in, char* out, size_t capacity) {
  if (!capacity || in.size() % 4) return false;
  size_t at = 0;
  for (size_t i = 0; i < in.size(); i += 4) {
    int a = digit(in[i]), b = digit(in[i + 1]);
    const bool p2 = in[i + 2] == '=', p3 = in[i + 3] == '=';
    int c = p2 ? 0 : digit(in[i + 2]), d = p3 ? 0 : digit(in[i + 3]);
    if (a < 0 || b < 0 || c < 0 || d < 0 || (p2 && !p3) || ((p2 || p3) && i + 4 != in.size()) || (p2 && (b & 15)) ||
        (p3 && !p2 && (c & 3)))
      return false;
    uint32_t v = (a << 18) | (b << 12) | (c << 6) | d;
    const int bytes = p2 ? 1 : p3 ? 2 : 3;
    for (int j = 0; j < bytes; ++j) {
      unsigned char ch = (v >> (16 - 8 * j)) & 255;
      // A compact, single-line label; reject embedded NUL. Long labels are bounded.
      if (!ch) return false;
      if (at + 1 < capacity) out[at++] = ch < 32 || ch == 127 ? ' ' : ch;
    }
  }
  // Do not leave a partial UTF-8 character at the truncation boundary.
  size_t start = at;
  while (start && (static_cast<unsigned char>(out[start - 1]) & 0xc0) == 0x80) --start;
  if (start) {
    --start;
    unsigned char lead = out[start];
    size_t needed = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
    if (at - start < needed) at = start;
  }
  out[at] = 0;
  return true;
}
void Session::clear() {
  for (int i = 0; i < MaxKeys; ++i) {
    fresh[i] = false;
    labels[i][0] = 0;
  }
  ++version;
}
void Session::disconnect() {
  held = -1;  // Never retain or replay input across a transport generation.
  connected = registered = locked = error = began = false;
  observedPage = 0;
  clear();
}
void Session::connect(const char* identity, int columns, bool includeZero, int rows) {
  disconnect();
  std::snprintf(serial, sizeof(serial), "%s", identity);
  cols = columns == 4 ? 4 : 2;
  rowCount = cols == 4 && (rows == 4 || rows == 5) ? rows : 3;
  zero = includeZero;
  connected = true;
  std::snprintf(device, sizeof(device), "%s-%lu", serial, static_cast<unsigned long>(++epoch));
}
bool Session::send(const char* text) {
  if (!connected || !sender(context, text, std::strlen(text))) {
    disconnect();
    return false;
  }
  return true;
}
void Session::registerDevice() {
  size_t used =
      std::snprintf(manifest, sizeof(manifest), "{\"stylePresets\":{\"default\":{\"text\":true}},\"controls\":{");
  for (int i = 0; i < count(); ++i) {
    int n = std::snprintf(manifest + used, sizeof(manifest) - used, "%s\"%d/%d\":{\"row\":%d,\"column\":%d}",
                          i ? "," : "", i / cols, i % cols, i / cols, i % cols + !zero);
    if (n < 0 || static_cast<size_t>(n) >= sizeof(manifest) - used) {
      fail();
      return;
    }
    used += n;
  }
  std::snprintf(manifest + used, sizeof(manifest) - used, "}}");
  if (!base64(manifest, encoded, sizeof(encoded))) {
    fail();
    return;
  }
  std::snprintf(commandBuffer, sizeof(commandBuffer),
                "ADD-DEVICE DEVICEID=%s SERIAL=%s SERIAL_IS_UNIQUE=1 PRODUCT_NAME=\"CrossHatch\" "
                "BRIGHTNESS=0 PINCODE_LOCK=PARTIAL CAN_CHANGE_PAGE=\"Page buttons\" LAYOUT_MANIFEST=%s\n",
                device, serial, encoded);
  send(commandBuffer);
}
Session::State Session::state() const {
  if (error) return State::Error;
  if (!connected) return State::Offline;
  if (!registered) return State::Connecting;
  if (locked) return State::Locked;
  for (int i = 0; i < count(); ++i)
    if (fresh[i]) return State::Ready;
  return State::Synchronizing;
}
void Session::fail() {
  release();
  error = true;
  clear();
}
bool Session::sendKey(int key, bool down) {
  std::snprintf(commandBuffer, sizeof(commandBuffer), "KEY-PRESS DEVICEID=%s CONTROLID=%d/%d PRESSED=%d\n", device,
                key / cols, key % cols, down ? 1 : 0);
  return send(commandBuffer);
}
bool Session::press(int key) {
  if (held >= 0 || !keyReady(key)) return false;
  if (!sendKey(key, true)) return false;
  held = key;
  return true;
}
void Session::release() {
  const int key = held;
  held = -1;
  if (key >= 0 && connected) sendKey(key, false);
}
void Session::close() {
  release();
  if (registered && connected) {
    std::snprintf(commandBuffer, sizeof(commandBuffer), "REMOVE-DEVICE DEVICEID=%s\n", device);
    send(commandBuffer);
  }
  disconnect();
}
void Session::changePage(bool forward) {
  if (state() != State::Ready) return;
  release();
  clear();
  std::snprintf(commandBuffer, sizeof(commandBuffer), "CHANGE-PAGE DEVICEID=%s DIRECTION=%d\n", device,
                forward ? 1 : 0);
  send(commandBuffer);
}
void Session::line(std::string_view input) {
  const auto cmd = command(input);
  if (!connected) return;
  if (cmd == "PING") {
    if (input.size() + 2 >= sizeof(commandBuffer)) {
      fail();
      return;
    }
    std::snprintf(commandBuffer, sizeof(commandBuffer), "PONG%.*s\n", static_cast<int>(input.size() - 4),
                  input.data() + 4);
    send(commandBuffer);
    return;
  }
  if (cmd == "BEGIN") {
    const auto api = field(input, "ApiVersion");
    const size_t dot = api.find('.'), next = api.find('.', dot == api.npos ? 0 : dot + 1);
    int major = 0, minor = 0;
    if (began || dot == api.npos || !parseUnsigned(api.substr(0, dot), major) ||
        !parseUnsigned(api.substr(dot + 1, next - dot - 1), minor) || major != 1 || minor < 10) {
      fail();
      return;
    }
    began = true;
    registerDevice();
    return;
  }
  const auto id = field(input, "DEVICEID");
  if (!id.empty() && id != device) return;
  if (cmd == "ERROR" || response(input, "ERROR")) {
    fail();
    return;
  }
  if (id != device || error) return;
  if (cmd == "ADD-DEVICE" && response(input, "OK") && began) {
    registered = true;
    ++version;
    return;
  }
  if (!registered) return;
  if (cmd == "LOCKED-STATE") {
    const auto value = field(input, "LOCKED");
    if (value != "0" && value != "1" && value != "true" && value != "false") return;
    const bool nextLocked = value == "true" || value == "1";
    if (nextLocked != locked) {
      release();
      locked = nextLocked;
      clear();
    }
    return;
  }
  if (cmd == "KEYS-CLEAR") {
    release();
    clear();
    observedPage = 0;
    return;
  }
  if (cmd != "KEY-STATE" || locked) return;
  auto control = field(input, "CONTROLID");
  auto slash = control.find('/');
  int row, col;
  if (slash == control.npos || !parseUnsigned(control.substr(0, slash), row, rowCount - 1) ||
      !parseUnsigned(control.substr(slash + 1), col, cols - 1))
    return;
  const int key = row * cols + col;
  const auto location = field(input, "LOCATION");
  if (!location.empty()) {
    auto first = location.find('/'), second = location.find('/', first == location.npos ? 0 : first + 1);
    int page, sourceRow, sourceCol;
    if (first == location.npos || second == location.npos || !parseUnsigned(location.substr(0, first), page) || !page ||
        !parseUnsigned(location.substr(first + 1, second - first - 1), sourceRow) ||
        !parseUnsigned(location.substr(second + 1), sourceCol))
      return;
    // Honor Companion surface offsets/rotation: the server owns mapping; labels and presses use the same ID.
    if (page != observedPage) {
      release();
      clear();
      observedPage = page;
    }
  }
  char text[LabelBytes]{};
  if (!decodeLabel(field(input, "TEXT"), text, sizeof(text))) return;
  if (!fresh[key] || std::strcmp(labels[key], text)) {
    std::memcpy(labels[key], text, sizeof(text));
    fresh[key] = true;
    ++version;
  }
}
}  // namespace companion
