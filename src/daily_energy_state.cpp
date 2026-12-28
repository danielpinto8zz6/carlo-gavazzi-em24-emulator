#include "daily_energy_state.h"

void DailyEnergyState::load(uint32_t dayKey, float impBase, float expBase) {
  _dayKey = dayKey;
  _impBase = impBase;
  _expBase = expBase;
}

bool DailyEnergyState::update(uint32_t yyyymmdd, float importKwh, float exportKwh) {
  if (importKwh <= 0.0f && exportKwh <= 0.0f) return false;
  if (yyyymmdd < 20250101U) return false;

  bool rolledOver = false;
  if (yyyymmdd != _dayKey) {
    _impBase = importKwh;
    _expBase = exportKwh;
    _dayKey = yyyymmdd;
    rolledOver = true;
  }

  _dailyImport = (importKwh >= _impBase) ? (importKwh - _impBase) : 0.0f;
  _dailyExport = (exportKwh >= _expBase) ? (exportKwh - _expBase) : 0.0f;
  _synced = true;
  return rolledOver;
}
