#pragma once

#include <cstdint>
#include "chint_telemetry.h"
#include "daily_energy_state.h"

struct Em24Status {
  uint16_t port = 502;
  uint16_t phaseConfig = 3;
  uint8_t  clients = 0;
  uint32_t queries = 0;
  char     lastClientIP[16] = {0};
  float    lastQueryAgeSec = -1.0f;
  uint8_t  lastFC = 0;
  uint16_t lastAddr = 0;
  uint16_t lastQty = 0;
};

/**
 * @brief Unified snapshot of meter telemetry, daily energy, and EM24 link state
 *        consumed by HTTP, WebSocket, and MQTT output adapters.
 */
struct SystemSnapshot {
  ChintTelemetry    telemetry;
  ModbusMasterStats stats;
  bool              dailySynced = false;
  float             dailyImportKwh = 0.0f;
  float             dailyExportKwh = 0.0f;
  Em24Status        em24;
  bool              victronConnected = false;
};

SystemSnapshot captureSystemSnapshot(const ChintTelemetry &telemetry,
                                     const ModbusMasterStats &stats,
                                     const DailyEnergyState &daily,
                                     const Em24Status *em24 = nullptr);
