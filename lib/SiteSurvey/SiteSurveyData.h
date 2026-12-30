#pragma once

#include <cstddef>
#include <cstdint>

namespace site_survey {
constexpr size_t BLE_CAPACITY = 48;
constexpr size_t WIFI_CAPACITY = 24;
enum class Kind : uint8_t {
  Unknown,
  IBeacon,
  AltBeacon,
  EddystoneUid,
  EddystoneUrl,
  EddystoneTlm,
  BTHome,
  GoPro,
  Tile,
  Samsung,
  Meta,
  Midi
};
struct Entry {
  uint8_t address[6]{};
  uint8_t addressType = 0;
  Kind kind = Kind::Unknown;
  uint8_t identity[24]{};
  uint8_t identitySize = 0;
  char name[33]{};
  uint16_t company = 0;
  uint16_t service = 0;
  uint16_t sightings = 0;
  int32_t rssiTotal = 0;
  int8_t rssiMin = 0;
  int8_t rssiMax = 0;
  uint8_t channel = 0;
  bool stableIdentity = false;
  bool encrypted = false;
  bool hasCompany = false;
  int average() const { return sightings ? rssiTotal / sightings : 0; }
};
struct Snapshot {
  Entry ble[BLE_CAPACITY]{};
  Entry wifi[WIFI_CAPACITY]{};
  uint16_t bleCount = 0;
  uint16_t wifiCount = 0;
  uint32_t droppedBle = 0;
  uint32_t droppedWifi = 0;
  bool complete = false;
};
void observeBle(Snapshot& snapshot, const uint8_t address[6], uint8_t addressType, int8_t rssi, const uint8_t* payload,
                size_t size);
void observeWifi(Snapshot& snapshot, const uint8_t address[6], const char* ssid, uint8_t channel, int8_t rssi);
bool matches(const Entry& a, const Entry& b, bool ble);
}  // namespace site_survey
