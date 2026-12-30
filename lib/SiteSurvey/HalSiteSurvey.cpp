#include "HalSiteSurvey.h"

#if (defined(FREEINK_DEVICE_X4PRO) && FREEINK_DEVICE_X4PRO) || defined(SIMULATOR_DEVICE_X4_PRO)
#include <Arduino.h>
#include <Logging.h>

#include <cstring>

#ifndef SIMULATOR
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <esp_event.h>
#include <esp_wifi.h>
#include <host/ble_gap.h>
#endif

namespace {
#ifdef SIMULATOR
constexpr uint32_t BLE_MS = 1000;
#else
constexpr uint32_t BLE_MS = 20000;
#endif
#ifndef SIMULATOR
int bleEvent(ble_gap_event* event, void* context) {
  if (event->type == BLE_GAP_EVENT_DISC) {
    const auto& report = event->disc;
    if (report.event_type != BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP) {
      static_cast<HalSiteSurvey*>(context)->advertisement(report.addr.val, report.addr.type, report.rssi, report.data,
                                                          report.length_data);
    }
  }
  if (event->type == BLE_GAP_EVENT_DISC_COMPLETE) {
    static_cast<HalSiteSurvey*>(context)->bleFinished(event->disc_complete.reason == 0);
  }
  return 0;
}
void wifiEvent(void* context, esp_event_base_t, int32_t, void* data) {
  const auto* event = static_cast<const wifi_event_sta_scan_done_t*>(data);
  static_cast<HalSiteSurvey*>(context)->wifiFinished(event && event->status == 0);
}
#endif
}  // namespace

uint32_t HalSiteSurvey::elapsedMs() const { return millis() - started_; }

bool HalSiteSurvey::start(site_survey::Snapshot& output) {
  stop();
#ifndef SIMULATOR
  // Other foreground tools own their radios. Do not tear down a session or
  // inherit an automatic reconnect while entering a passive survey.
  if (WiFi.getMode() != WIFI_OFF || NimBLEDevice::isInitialized()) {
    LOG_ERR("SURVEY", "Radio already in use");
    state_ = State::Busy;
    return false;
  }
#endif
  // Reset table metadata in place, avoiding a multi-kilobyte stack temporary.
  std::memset(static_cast<void*>(&output), 0, sizeof(output));
  output_ = &output;
  started_ = millis();
#ifndef SIMULATOR
  if (!NimBLEDevice::init("")) {
    LOG_ERR("SURVEY", "BLE initialization failed");
    state_ = State::Failed;
    return false;
  }
  bleOwned_ = true;
  ble_gap_disc_params params{};
  params.passive = 1;
  params.filter_duplicates = 0;
  params.itvl = 160;  // 100 ms scan window; foreground capture only.
  params.window = 160;
  bleFailed_.store(false);
  accepting_.store(true);
  const int result = ble_gap_disc(BLE_OWN_ADDR_PUBLIC, BLE_MS, &params, bleEvent, this);
  if (result != 0) {
    LOG_ERR("SURVEY", "Passive BLE scan failed: %d", result);
    releaseBle();
    state_ = State::Failed;
    return false;
  }
#endif
  state_ = State::Ble;
  return true;
}

void HalSiteSurvey::advertisement(const uint8_t* address, uint8_t type, int8_t rssi, const uint8_t* data,
                                  size_t length) {
  if (accepting_.load() && output_) {
    site_survey::observeBle(*output_, address, type, rssi, data, length);
  }
}

void HalSiteSurvey::releaseBle() {
  accepting_.store(false);
#ifndef SIMULATOR
  if (bleOwned_) {
    ble_gap_disc_cancel();
    if (!NimBLEDevice::deinit(true)) LOG_ERR("SURVEY", "BLE shutdown failed");
  }
#endif
  bleOwned_ = false;
}

void HalSiteSurvey::releaseWifi() {
#ifndef SIMULATOR
  if (!wifiOwned_) return;
  esp_wifi_scan_stop();
  esp_wifi_clear_ap_list();
  if (wifiHandler_) {
    esp_event_handler_instance_unregister(WIFI_EVENT, WIFI_EVENT_SCAN_DONE,
                                          static_cast<esp_event_handler_instance_t>(wifiHandler_));
    wifiHandler_ = nullptr;
  }
  if (!WiFi.mode(WIFI_OFF)) LOG_ERR("SURVEY", "Wi-Fi shutdown failed");
  WiFi.setAutoReconnect(previousReconnect_);
#endif
  wifiOwned_ = false;
}

bool HalSiteSurvey::startWifi() {
#ifndef SIMULATOR
  previousReconnect_ = WiFi.getAutoReconnect();
  WiFi.setAutoReconnect(false);
  wifiOwned_ = true;
  if (!WiFi.mode(WIFI_STA)) return false;
  esp_event_handler_instance_t handler = nullptr;
  if (esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, wifiEvent, this, &handler) != ESP_OK)
    return false;
  wifiHandler_ = handler;
  wifi_scan_config_t config{};
  config.show_hidden = true;
  config.scan_type = WIFI_SCAN_TYPE_PASSIVE;
  config.scan_time.passive = 300;
  wifiSuccess_.store(false);
  wifiDone_.store(false);
  if (esp_wifi_scan_start(&config, false) != ESP_OK) return false;
#endif
  wifiStarted_ = millis();
  state_ = State::Wifi;
  return true;
}

void HalSiteSurvey::poll() {
  if (state_ == State::Ble && bleFailed_.load()) {
    LOG_ERR("SURVEY", "BLE scan aborted");
    releaseBle();
    state_ = State::Failed;
    return;
  }
  if (state_ == State::Ble && elapsedMs() >= BLE_MS) {
    releaseBle();
    if (!startWifi()) {
      LOG_ERR("SURVEY", "Passive Wi-Fi scan failed");
      releaseWifi();
      state_ = State::Failed;
    }
    return;
  }
  if (state_ != State::Wifi) return;
#ifdef SIMULATOR
  if (millis() - wifiStarted_ < 1000) return;
  // Deliberately labelled preview data. Simulator has no radio receiver.
  static constexpr uint8_t beacon[] = {0x1A, 0xFF, 0x4C, 0,  2,  0x15, 1,  2,  3, 4, 5, 6, 7,   8,
                                       9,    10,   11,   12, 13, 14,   15, 16, 0, 1, 0, 2, 0xC5};
  static constexpr uint8_t tile[] = {3, 3, 0xED, 0xFE};
  static constexpr uint8_t midi[] = {17,   7,    0,    0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51,
                                     0xA7, 0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 3};
  static constexpr uint8_t addresses[][6] = {{1, 2, 3, 4, 5, 6}, {2, 3, 4, 5, 6, 7}, {3, 4, 5, 6, 7, 8}};
  static unsigned previewCapture = 0;
  ++previewCapture;
  site_survey::observeBle(*output_, addresses[0], 0, previewCapture % 2 ? -55 : -72, beacon, sizeof(beacon));
  if (previewCapture % 2) site_survey::observeBle(*output_, addresses[1], 0, -73, tile, sizeof(tile));
  site_survey::observeBle(*output_, addresses[2], 0, -66, midi, sizeof(midi));
  site_survey::observeWifi(*output_, addresses[0], "Soundcraft Ui24", 6, -62);
#else
  if (!wifiDone_.load()) {
    if (millis() - wifiStarted_ > 15000) {
      LOG_ERR("SURVEY", "Wi-Fi scan timed out");
      releaseWifi();
      state_ = State::Failed;
    }
    return;
  }
  if (!wifiSuccess_.load()) {
    LOG_ERR("SURVEY", "Wi-Fi scan aborted");
    releaseWifi();
    state_ = State::Failed;
    return;
  }
  // One SDK record at a time (~100 bytes), with a bounded caller-owned table.
  wifi_ap_record_t record{};
  uint16_t count = 0;
  if (esp_wifi_scan_get_ap_num(&count) != ESP_OK) {
    LOG_ERR("SURVEY", "Wi-Fi result count failed");
    releaseWifi();
    state_ = State::Failed;
    return;
  }
  for (uint16_t i = 0; i < count; ++i) {
    if (esp_wifi_scan_get_ap_record(&record) != ESP_OK) {
      LOG_ERR("SURVEY", "Wi-Fi result read failed");
      releaseWifi();
      state_ = State::Failed;
      return;
    }
    site_survey::observeWifi(*output_, record.bssid, reinterpret_cast<const char*>(record.ssid), record.primary,
                             record.rssi);
  }
#endif
  releaseWifi();
  output_->complete = true;
  state_ = State::Complete;
}

void HalSiteSurvey::stop() {
  releaseBle();
  releaseWifi();
  output_ = nullptr;
  state_ = State::Idle;
}
#endif
