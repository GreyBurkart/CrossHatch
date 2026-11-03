#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace companion {
// No allocation or hardware dependencies: also exercised by the native protocol tests.
class Session {
 public:
  static constexpr int MaxKeys = 20, LabelBytes = 97;
  enum class State { Offline, Connecting, Synchronizing, Ready, Locked, Error };
  using Sender = bool (*)(void*, const char*, size_t);
  Session(Sender sender, void* context) : sender(sender), context(context) {}
  void connect(const char* serial, int columns, bool includeZero, int rows = 3);
  void disconnect();
  void line(std::string_view input);
  bool press(int key);
  void release();
  void changePage(bool forward);
  void close();
  State state() const;
  int columns() const { return cols; }
  int rows() const { return rowCount; }
  int count() const { return cols * rowCount; }
  int page() const { return observedPage; }
  bool keyReady(int key) const { return state() == State::Ready && key >= 0 && key < count() && fresh[key]; }
  const char* label(int key) const { return labels[key]; }
  uint32_t revision() const { return version; }
  const char* deviceId() const { return device; }
  void fail();

 private:
  bool send(const char* text);
  void clear();
  void registerDevice();
  bool sendKey(int key, bool down);
  Sender sender;
  void* context;
  int cols = 2, rowCount = 3, held = -1, observedPage = 0;
  bool zero = false, connected = false, registered = false, locked = false, error = false, began = false;
  bool fresh[MaxKeys]{};
  char labels[MaxKeys][LabelBytes]{};
  char serial[40]{}, device[64]{};
  uint32_t epoch = 0, version = 0;
  // Reused scratch buffers, held in the activity-owned Session, never on the task stack.
  char commandBuffer[1536]{}, manifest[768]{}, encoded[1024]{};
};
bool parseUnsigned(std::string_view value, int& result, int maximum = 65535);
std::string_view field(std::string_view line, std::string_view name);
bool decodeLabel(std::string_view input, char* output, size_t capacity);
size_t base64(std::string_view input, char* output, size_t capacity);
}  // namespace companion
