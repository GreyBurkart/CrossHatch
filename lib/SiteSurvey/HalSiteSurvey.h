#pragma once

#include <atomic>
#include <cstdint>

#include "SiteSurveyData.h"

// Foreground, receive-only radio ownership. Results belong to the caller and
// must stay alive until stop() returns. No files or network credentials used.
class HalSiteSurvey {
 public:
  enum class State : uint8_t { Idle, Ble, Wifi, Complete, Failed, Busy };
  bool start(site_survey::Snapshot& output);
  void poll();
  void stop();
  State state() const { return state_; }
  bool running() const { return state_ == State::Ble || state_ == State::Wifi; }
  uint32_t elapsedMs() const;
  void advertisement(const uint8_t* address, uint8_t type, int8_t rssi, const uint8_t* data, size_t length);
  void bleFinished(bool success) {
    if (accepting_.load() && !success) bleFailed_.store(true);
  }
  void wifiFinished(bool success) {
    wifiSuccess_.store(success);
    wifiDone_.store(true);
  }

 private:
  site_survey::Snapshot* output_ = nullptr;
  State state_ = State::Idle;
  std::atomic<bool> accepting_{false};
  std::atomic<bool> bleFailed_{false};
  std::atomic<bool> wifiDone_{false};
  std::atomic<bool> wifiSuccess_{false};
  uint32_t started_ = 0;
  uint32_t wifiStarted_ = 0;
  bool bleOwned_ = false;
  bool wifiOwned_ = false;
  bool previousReconnect_ = false;
  void* wifiHandler_ = nullptr;
  void releaseBle();
  void releaseWifi();
  bool startWifi();
};
