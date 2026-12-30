#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "SiteSurveyData.h"
using namespace site_survey;
#define CHECK(condition)                                           \
  do {                                                             \
    if (!(condition)) {                                            \
      std::fprintf(stderr, "Check failed at line %d\n", __LINE__); \
      std::exit(1);                                                \
    }                                                              \
  } while (false)
int main() {
  Snapshot snapshot{};
  const uint8_t address[6] = {1, 2, 3, 4, 5, 0x40};
  uint8_t beacon[] = {0x1A, 0xFF, 0x4C, 0,  2,  0x15, 1,  2,  3, 4, 5, 6, 7,   8,
                      9,    10,   11,   12, 13, 14,   15, 16, 0, 1, 0, 2, 0xC5};
  const uint8_t generic[] = {4, 9, 'a', 'b', 'c'};
  observeBle(snapshot, address, 1, -70, generic, sizeof(generic));
  CHECK(snapshot.bleCount == 1 && !snapshot.ble[0].stableIdentity);
  observeBle(snapshot, address, 1, -50, beacon, sizeof(beacon));
  CHECK(snapshot.bleCount == 1 && snapshot.ble[0].kind == Kind::IBeacon);
  CHECK(snapshot.ble[0].stableIdentity && snapshot.ble[0].identitySize == 20);
  CHECK(snapshot.ble[0].average() == -60 && snapshot.ble[0].sightings == 2);
  uint8_t newAddress[6] = {7, 8, 9, 10, 11, 0x40};
  observeBle(snapshot, newAddress, 1, -55, beacon, sizeof(beacon));
  CHECK(snapshot.bleCount == 1 && snapshot.ble[0].sightings == 3);
  const uint8_t url[] = {7, 0x16, 0xAA, 0xFE, 0x10, 0, 'a', 'b'};
  observeBle(snapshot, newAddress, 1, -50, url, sizeof(url));
  CHECK(snapshot.bleCount == 2 && snapshot.ble[1].kind == Kind::EddystoneUrl);
  CHECK(!snapshot.ble[1].stableIdentity && !snapshot.ble[1].identitySize);
  const uint8_t malformed[] = {255, 3, 1};
  for (size_t i = 0; i <= sizeof(beacon); ++i) {
    Snapshot truncated{};
    observeBle(truncated, address, 1, -70, beacon, i);
    observeBle(truncated, address, 1, -60, malformed, sizeof(malformed));
  }
  Snapshot full{};
  for (uint8_t i = 0; i < BLE_CAPACITY; ++i) {
    uint8_t a[6] = {i, 0, 0, 0, 0, 0};
    observeBle(full, a, 0, -90, generic, sizeof(generic));
  }
  observeBle(full, newAddress, 1, -50, beacon, sizeof(beacon));
  CHECK(full.bleCount == BLE_CAPACITY && full.droppedBle == 1);
  bool found = false;
  for (const auto& e : full.ble) found |= e.kind == Kind::IBeacon;
  CHECK(found);
  observeWifi(snapshot, address, "foo", 6, -50);
  observeWifi(snapshot, address, "foo", 6, -70);
  CHECK(snapshot.wifiCount == 1 && snapshot.wifi[0].average() == -60);
  const uint8_t uid[] = {23, 0x16, 0xAA, 0xFE, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 0, 0};
  const uint8_t bthome[] = {4, 0x16, 0xD2, 0xFC, 0x41};
  const uint8_t gopro[] = {3, 3, 0xA6, 0xFE};
  Snapshot families{};
  observeBle(families, address, 1, -50, uid, sizeof(uid));
  CHECK(families.ble[0].kind == Kind::EddystoneUid && families.ble[0].identitySize == 16);
  observeBle(families, newAddress, 1, -50, bthome, sizeof(bthome));
  CHECK(families.ble[1].kind == Kind::BTHome && families.ble[1].encrypted);
  const uint8_t third[6] = {1, 1, 1, 1, 1, 1};
  observeBle(families, third, 0, -50, gopro, sizeof(gopro));
  CHECK(families.ble[2].kind == Kind::GoPro);
  std::printf("Survey parser/aggregation checks passed; snapshot=%zu bytes, three=%zu\n", sizeof(Snapshot),
              sizeof(Snapshot) * 3);
}
