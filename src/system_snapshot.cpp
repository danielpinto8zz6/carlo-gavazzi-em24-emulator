#include "system_snapshot.h"

SystemSnapshot captureSystemSnapshot(const ChintTelemetry &telemetry,
                                     const ModbusMasterStats &stats,
                                     const DailyEnergyState &daily,
                                     const Em24Status *em24) {
  SystemSnapshot snap;
  snap.telemetry = telemetry;
  snap.stats = stats;
  snap.dailySynced = daily.isSynced();
  if (snap.dailySynced) {
    snap.dailyImportKwh = daily.dailyImportKwh();
    snap.dailyExportKwh = daily.dailyExportKwh();
  }
  if (em24) {
    snap.em24 = *em24;
    snap.victronConnected = (em24->clients > 0) ||
                            (em24->lastQueryAgeSec >= 0.0f && em24->lastQueryAgeSec < 10.0f);
  }
  return snap;
}
