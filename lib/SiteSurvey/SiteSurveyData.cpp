#include "SiteSurveyData.h"

#include <algorithm>
#include <cstring>

namespace site_survey {
namespace {
uint16_t little16(const uint8_t* p) { return p[0] | (static_cast<uint16_t>(p[1]) << 8); }
void copyText(char* out, const uint8_t* data, size_t length) {
  const size_t count = std::min<size_t>(length, 32);
  for (size_t i = 0; i < count; ++i) out[i] = data[i] >= 32 && data[i] < 127 ? data[i] : '?';
  out[count] = 0;
}
void identity(Entry& entry, Kind kind, const uint8_t* data, size_t length) {
  entry.kind = kind;
  entry.identitySize = static_cast<uint8_t>(std::min(length, sizeof(entry.identity)));
  memcpy(entry.identity, data, entry.identitySize);
  entry.stableIdentity = true;
}
void serviceHint(Entry& entry, uint16_t uuid) {
  entry.service = uuid;
  if (entry.kind != Kind::Unknown) return;
  switch (uuid) {
    case 0xFEA6:
      entry.kind = Kind::GoPro;
      break;
    case 0xFEED:
      entry.kind = Kind::Tile;
      break;
    case 0xFD5A:
      entry.kind = Kind::Samsung;
      break;
    case 0xFD5F:
      entry.kind = Kind::Meta;
      break;
  }
}
void decode(Entry& entry, const uint8_t* payload, size_t size) {
  static constexpr uint8_t MIDI_UUID[] = {0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7,
                                          0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03};
  for (size_t offset = 0; offset < size;) {
    const size_t length = payload[offset++];
    if (!length || length > size - offset) break;
    const uint8_t type = payload[offset];
    const uint8_t* data = payload + offset + 1;
    const size_t count = length - 1;
    if ((type == 8 || type == 9) && count) copyText(entry.name, data, count);
    if ((type == 2 || type == 3) && count >= 2) {
      for (size_t i = 0; i + 1 < count; i += 2) serviceHint(entry, little16(data + i));
    }
    if ((type == 6 || type == 7) && count >= 16) {
      for (size_t i = 0; i + 15 < count; i += 16) {
        if (memcmp(data + i, MIDI_UUID, 16) == 0 && entry.kind == Kind::Unknown) entry.kind = Kind::Midi;
      }
    }
    if (type == 0xFF && count >= 2) {
      entry.company = little16(data);
      entry.hasCompany = true;
      if (count >= 25 && entry.company == 0x004C && data[2] == 2 && data[3] == 0x15) {
        identity(entry, Kind::IBeacon, data + 4, 20);
      } else if (count >= 26 && data[2] == 0xBE && data[3] == 0xAC) {
        identity(entry, Kind::AltBeacon, data + 4, 20);
      }
    }
    if (type == 0x16 && count >= 2) {
      const uint16_t uuid = little16(data);
      serviceHint(entry, uuid);
      if (uuid == 0xFEAA && count >= 4) {
        if (data[2] == 0x00 && count >= 22) identity(entry, Kind::EddystoneUid, data + 4, 16);
        if (data[2] == 0x10 && count >= 5) entry.kind = Kind::EddystoneUrl;
        if (data[2] == 0x20 && count >= 16) entry.kind = Kind::EddystoneTlm;
      }
      if (uuid == 0xFCD2 && count >= 3 && (data[2] >> 5) == 2) {
        entry.kind = Kind::BTHome;
        entry.encrypted = data[2] & 1;
      }
    }
    offset += length;
  }
}
void seen(Entry& entry, int8_t rssi) {
  if (entry.sightings == 0) {
    entry.rssiMin = entry.rssiMax = rssi;
  }
  entry.rssiMin = std::min(entry.rssiMin, rssi);
  entry.rssiMax = std::max(entry.rssiMax, rssi);
  if (entry.sightings < UINT16_MAX) {
    ++entry.sightings;
    entry.rssiTotal += rssi;
  }
}
}  // namespace
bool matches(const Entry& a, const Entry& b, bool ble) {
  if (!ble) return memcmp(a.address, b.address, 6) == 0;
  if (a.stableIdentity && b.stableIdentity && a.identitySize && b.identitySize) {
    return a.kind == b.kind && a.identitySize == b.identitySize && memcmp(a.identity, b.identity, a.identitySize) == 0;
  }
  return a.addressType == b.addressType && memcmp(a.address, b.address, 6) == 0;
}
void observeBle(Snapshot& snapshot, const uint8_t address[6], uint8_t addressType, int8_t rssi, const uint8_t* payload,
                size_t size) {
  if (rssi == 127) return;
  Entry incoming;
  memcpy(incoming.address, address, 6);
  incoming.addressType = addressType;
  // Public and static-random addresses can be compared as observed addresses.
  incoming.stableIdentity = addressType == 0 || (addressType == 1 && (address[5] & 0xC0) == 0xC0);
  decode(incoming, payload, size);
  for (size_t i = 0; i < snapshot.bleCount; ++i) {
    auto& entry = snapshot.ble[i];
    if (!matches(entry, incoming, true)) continue;
    // Keep richer earlier advertisements when alternating frames omit their data.
    if (incoming.name[0]) memcpy(entry.name, incoming.name, sizeof(entry.name));
    if (incoming.kind != Kind::Unknown && !entry.identitySize) {
      entry.kind = incoming.kind;
      if (incoming.identitySize) {
        entry.identitySize = incoming.identitySize;
        memcpy(entry.identity, incoming.identity, incoming.identitySize);
        entry.stableIdentity = true;
      }
    }
    if (incoming.hasCompany) {
      entry.company = incoming.company;
      entry.hasCompany = true;
    }
    if (incoming.service) entry.service = incoming.service;
    seen(entry, rssi);
    return;
  }
  size_t destination = snapshot.bleCount;
  if (snapshot.bleCount == BLE_CAPACITY) {
    ++snapshot.droppedBle;
    if (incoming.kind == Kind::Unknown) return;
    int weakest = -1;
    for (size_t i = 0; i < BLE_CAPACITY; ++i) {
      if (snapshot.ble[i].kind == Kind::Unknown &&
          (weakest < 0 || snapshot.ble[i].average() < snapshot.ble[weakest].average()))
        weakest = i;
    }
    if (weakest < 0) return;
    destination = static_cast<size_t>(weakest);
  } else {
    ++snapshot.bleCount;
  }
  auto& entry = snapshot.ble[destination];
  entry = incoming;
  seen(entry, rssi);
}
void observeWifi(Snapshot& snapshot, const uint8_t address[6], const char* ssid, uint8_t channel, int8_t rssi) {
  for (size_t i = 0; i < snapshot.wifiCount; ++i) {
    if (memcmp(snapshot.wifi[i].address, address, 6) == 0) {
      seen(snapshot.wifi[i], rssi);
      return;
    }
  }
  if (snapshot.wifiCount == WIFI_CAPACITY) {
    ++snapshot.droppedWifi;
    return;
  }
  auto& entry = snapshot.wifi[snapshot.wifiCount++];
  entry = {};
  memcpy(entry.address, address, 6);
  copyText(entry.name, reinterpret_cast<const uint8_t*>(ssid), strnlen(ssid, 32));
  entry.channel = channel;
  seen(entry, rssi);
}
}  // namespace site_survey
