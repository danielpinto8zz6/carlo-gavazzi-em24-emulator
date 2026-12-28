#pragma once

#include <Arduino.h>
#include <time.h>
#include "daily_energy_state.h"
#include "device_config_store.h"

/**
 * @brief ESP32 NTP + DeviceConfigStore adapter for DailyEnergyState.
 */
class DailyEnergyTracker {
public:
  explicit DailyEnergyTracker(DeviceConfigStore &config) : _config(config) {}

  void begin() {
    const DeviceConfig &cfg = _config.get();
    _state.load(cfg.dailyDayKey, cfg.dailyImpBase, cfg.dailyExpBase);
    configTzTime("WET0WEST,M3.5.0/1,M10.5.0", "pool.ntp.org", "time.google.com");
  }

  void update(float importKwh, float exportKwh) {
    struct tm timeinfo;
    if (!getLocalTime(&timeinfo, 0)) return;
    if (timeinfo.tm_year + 1900 < 2025) return;

    uint32_t today = (uint32_t)(timeinfo.tm_year + 1900) * 10000U +
                     (uint32_t)(timeinfo.tm_mon + 1) * 100U +
                     (uint32_t)timeinfo.tm_mday;

    if (_state.update(today, importKwh, exportKwh)) {
      _config.saveDailyBaseline(_state.dayKey(), _state.impBase(), _state.expBase());
      Serial.printf("[DailyEnergy] Day %u baseline saved: import=%.2f kWh, export=%.2f kWh\n",
                    _state.dayKey(), _state.impBase(), _state.expBase());
    }
  }

  const DailyEnergyState& state() const { return _state; }
  bool  isSynced() const { return _state.isSynced(); }
  float getDailyImportKwh() const { return _state.dailyImportKwh(); }
  float getDailyExportKwh() const { return _state.dailyExportKwh(); }

private:
  DeviceConfigStore &_config;
  DailyEnergyState   _state;
};
