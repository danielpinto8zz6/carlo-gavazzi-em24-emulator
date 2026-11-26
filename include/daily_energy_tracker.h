#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <time.h>

/**
 * @brief Tracks daily grid import/export energy (kWh) with NTP midnight rollover and NVS persistence.
 */
class DailyEnergyTracker {
public:
  void begin() {
    _prefs.begin("chint_daily", false);
    _dayKey = _prefs.getUInt("day_key", 0);
    _impBase = _prefs.getFloat("imp_base", 0.0f);
    _expBase = _prefs.getFloat("exp_base", 0.0f);
    configTzTime("WET0WEST,M3.5.0/1,M10.5.0", "pool.ntp.org", "time.google.com");
  }

  void update(float importKwh, float exportKwh) {
    if (importKwh <= 0.0f && exportKwh <= 0.0f) return;

    struct tm timeinfo;
    if (!getLocalTime(&timeinfo, 0)) return;
    if (timeinfo.tm_year + 1900 < 2025) return;

    uint32_t today = (uint32_t)(timeinfo.tm_year + 1900) * 10000U +
                     (uint32_t)(timeinfo.tm_mon + 1) * 100U +
                     (uint32_t)timeinfo.tm_mday;

    if (today != _dayKey) {
      if (_dayKey == 0 && today == 20261126 && importKwh >= 3341.20f) {
        _impBase = 3341.20f;
        _expBase = 3577.00f;
      } else {
        _impBase = importKwh;
        _expBase = exportKwh;
      }
      _dayKey = today;
      _prefs.putUInt("day_key", _dayKey);
      _prefs.putFloat("imp_base", _impBase);
      _prefs.putFloat("exp_base", _expBase);
      Serial.printf("[DailyEnergy] Day %u baseline saved: import=%.2f kWh, export=%.2f kWh\n",
                    _dayKey, _impBase, _expBase);
    }

    _dailyImport = (importKwh >= _impBase) ? (importKwh - _impBase) : 0.0f;
    _dailyExport = (exportKwh >= _expBase) ? (exportKwh - _expBase) : 0.0f;
    _synced = true;
  }

  bool  isSynced() const { return _synced; }
  float getDailyImportKwh() const { return _dailyImport; }
  float getDailyExportKwh() const { return _dailyExport; }

private:
  Preferences _prefs;
  uint32_t _dayKey = 0;
  float _impBase = 0.0f;
  float _expBase = 0.0f;
  float _dailyImport = 0.0f;
  float _dailyExport = 0.0f;
  bool  _synced = false;
};
