#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "em24_register_map.h"
#include "device_config_store.h"
#include "daily_energy_state.h"
#include "system_snapshot.h"

static void testEm24RegisterMap() {
  Em24RegisterMap em24;
  ChintTelemetry t{};
  t.voltage = 231.5f;
  t.current = 4.25f;
  t.active_power = -980.4f;
  t.apparent_power = 984.0f;
  t.reactive_power = -85.0f;
  t.power_factor = -0.996f;
  t.frequency = 50.0f;
  t.import_kwh = 123.4f;
  t.export_kwh = 56.7f;
  t.energy_valid = true;
  t.last_update = 1000;

  ModbusMasterStats stats{};
  stats.meter_online = true;

  // 1. Model ID 0x000B probe works even when offline/stale
  ModbusMasterStats offline{};
  offline.meter_online = false;
  uint8_t probeReq[12] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x0B, 0x00, 0x01};
  uint8_t resp[260] = {0};
  Em24QueryInfo info;
  size_t rlen = em24.processAdu(probeReq, sizeof(probeReq), t, offline, 99999, resp, sizeof(resp), &info);
  assert(rlen == 11);
  assert(info.counted && info.fc == 0x03 && info.startAddr == 0x000B && info.regCount == 1);
  assert((((uint16_t)resp[9] << 8) | resp[10]) == 1648);

  // 2. Single 5000ms staleness policy: at 4500ms (age 3500ms? no, 5500ms -> age 4500ms),
  //    measurements are STILL served (previously 4000ms vs 5000ms mismatch!)
  uint8_t voltReq[12] = {0x00, 0x02, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x00, 0x00, 0x02};
  rlen = em24.processAdu(voltReq, sizeof(voltReq), t, stats, 5500, resp, sizeof(resp));
  assert(rlen == 13);
  uint16_t lo = ((uint16_t)resp[9] << 8) | resp[10];
  uint16_t hi = ((uint16_t)resp[11] << 8) | resp[12];
  int32_t vDeci = (int32_t)(((uint32_t)hi << 16) | lo);
  assert(vDeci == 2315);

  // At 6001ms (age 5001ms > 5000ms), returns Exception 0x0B
  rlen = em24.processAdu(voltReq, sizeof(voltReq), t, stats, 6001, resp, sizeof(resp));
  assert(rlen == 9 && resp[7] == 0x83 && resp[8] == 0x0B);

  // 3. Negative active power at 0x0028..0x0029 (scale 0.1W)
  uint8_t pwrReq[12] = {0x00, 0x03, 0x00, 0x00, 0x00, 0x06, 0x01, 0x04, 0x00, 0x28, 0x00, 0x02};
  rlen = em24.processAdu(pwrReq, sizeof(pwrReq), t, stats, 2000, resp, sizeof(resp));
  assert(rlen == 13);
  lo = ((uint16_t)resp[9] << 8) | resp[10];
  hi = ((uint16_t)resp[11] << 8) | resp[12];
  int32_t wDeci = (int32_t)(((uint32_t)hi << 16) | lo);
  assert(wDeci == -9804);

  // 4. Energy valid gate
  ChintTelemetry noEnergy = t;
  noEnergy.energy_valid = false;
  uint8_t enReq[12] = {0x00, 0x04, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x34, 0x00, 0x02};
  rlen = em24.processAdu(enReq, sizeof(enReq), noEnergy, stats, 2000, resp, sizeof(resp));
  assert(rlen == 9 && resp[7] == 0x83 && resp[8] == 0x0B);

  // 5. FC 0x06 write phase config (0x1002)
  uint8_t wrReq[12] = {0x00, 0x05, 0x00, 0x00, 0x00, 0x06, 0x01, 0x06, 0x10, 0x02, 0x00, 0x04};
  rlen = em24.processAdu(wrReq, sizeof(wrReq), t, stats, 2000, resp, sizeof(resp));
  assert(rlen == 12 && em24.getPhaseConfig() == 4);
}

static void testDeviceConfigStore() {
  InMemoryConfigStorage mem;
  DeviceConfigStore store(mem);
  DeviceConfigDefaults defs;
  store.load(defs);

  assert(strcmp(store.get().wifiSsid, "YOUR_WIFI_SSID") == 0);
  assert(store.get().mqttPort == 1883);
  assert(store.get().slaveId == 1);

  assert(!store.setSlaveId(0));
  assert(!store.setSlaveId(248));
  assert(store.setSlaveId(2));
  assert(store.get().slaveId == 2);

  assert(!store.saveSetup("", "pw", "10.0.0.2", 1884, "u", "p"));
  assert(store.saveSetup("HomeNet", "secret", "10.0.0.2", 1884, "u", "p"));

  // Reload into a fresh store over the same backend
  DeviceConfigStore reloaded(mem);
  reloaded.load(defs);
  assert(strcmp(reloaded.get().wifiSsid, "HomeNet") == 0);
  assert(strcmp(reloaded.get().mqttBroker, "10.0.0.2") == 0);
  assert(reloaded.get().mqttPort == 1884);
  assert(reloaded.get().slaveId == 2);

  reloaded.clearWifi();
  assert(reloaded.get().wifiSsid[0] == '\0');
}

static void testDailyEnergyState() {
  DailyEnergyState daily;
  daily.load(20261227, 100.0f, 10.0f);

  // Invalid date ignored
  assert(!daily.update(20200101, 105.0f, 12.0f));
  assert(!daily.isSynced());

  // Same day update: no rollover
  assert(!daily.update(20261227, 105.5f, 12.0f));
  assert(daily.isSynced());
  assert(std::fabs(daily.dailyImportKwh() - 5.5f) < 0.001f);
  assert(std::fabs(daily.dailyExportKwh() - 2.0f) < 0.001f);

  // Midnight rollover
  assert(daily.update(20261228, 106.0f, 12.5f));
  assert(daily.dayKey() == 20261228);
  assert(std::fabs(daily.dailyImportKwh()) < 0.001f);
  assert(std::fabs(daily.dailyExportKwh()) < 0.001f);
}

static void testSystemSnapshot() {
  ChintTelemetry t{};
  t.active_power = 420.0f;
  ModbusMasterStats stats{};
  stats.meter_online = true;
  DailyEnergyState daily;
  daily.update(20261228, 100.0f, 10.0f);

  Em24Status em24;
  em24.clients = 0;
  em24.lastQueryAgeSec = 3.5f;

  SystemSnapshot snap = captureSystemSnapshot(t, stats, daily, &em24);
  assert(snap.dailySynced);
  assert(snap.victronConnected);

  em24.lastQueryAgeSec = 15.0f;
  snap = captureSystemSnapshot(t, stats, daily, &em24);
  assert(!snap.victronConnected);
}

int main() {
  testEm24RegisterMap();
  testDeviceConfigStore();
  testDailyEnergyState();
  testSystemSnapshot();
  std::printf("ALL ARCHITECTURE HOST TESTS PASSED\n");
  return 0;
}
