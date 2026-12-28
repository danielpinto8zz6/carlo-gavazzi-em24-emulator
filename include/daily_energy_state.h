#pragma once

#include <cstdint>

/**
 * @brief Pure daily import/export energy rollover and baseline-clamping module.
 */
class DailyEnergyState {
public:
  void load(uint32_t dayKey, float impBase, float expBase);

  /**
   * @brief Update daily accumulators for the given YYYYMMDD date.
   * @return true if a midnight rollover occurred and the new baseline should be persisted.
   */
  bool update(uint32_t yyyymmdd, float importKwh, float exportKwh);

  bool     isSynced() const { return _synced; }
  uint32_t dayKey() const { return _dayKey; }
  float    impBase() const { return _impBase; }
  float    expBase() const { return _expBase; }
  float    dailyImportKwh() const { return _dailyImport; }
  float    dailyExportKwh() const { return _dailyExport; }

private:
  uint32_t _dayKey = 0;
  float    _impBase = 0.0f;
  float    _expBase = 0.0f;
  float    _dailyImport = 0.0f;
  float    _dailyExport = 0.0f;
  bool     _synced = false;
};
