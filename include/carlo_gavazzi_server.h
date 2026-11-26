#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include "interfaces.h"
#include "chint_reader_config.h"

/**
 * @brief High-performance non-blocking Modbus TCP Server emulating a Carlo Gavazzi EM24
 * Ethernet Energy Meter (EM24DINAV23XE1X) for native discovery by Victron Energy Venus OS
 * (Cerbo GX, MultiPlus-II GX, Raspberry Pi).
 *
 * Implements Carlo Gavazzi protocol memory map:
 * - Model ID 1648 (0x0670) at register 0x000B (Probe)
 * - Single-phase / 3-phase configuration at register 0x1002 (Default: 3 = 1P)
 * - Hardware / Firmware version at 0x0302 / 0x0304
 * - Serial number text at 0x5000 (7 registers)
 * - Application Mode H (7) at 0xA000
 * - Live Voltage, Current, Power (L1 & Total), Frequency, Energy (Import & Export)
 *
 * Runs non-blocking on Core 0 alongside WebServer and WebSocket manager.
 */
class CarloGavazziServer {
public:
  explicit CarloGavazziServer(IChintMeterReader &reader, uint16_t port = MODBUS_TCP_PORT);
  ~CarloGavazziServer() = default;

  void begin();
  void loop();

  uint16_t getPort() const { return _port; }
  uint8_t  getClientCount() const { return _activeClients; }
  uint32_t getQueryCount() const { return _queryCount; }
  String   getLastClientIP() const { return _lastClientIP; }
  float    getLastQueryAgeSec() const { return (_lastQueryTime > 0) ? (float)(millis() - _lastQueryTime) / 1000.0f : -1.0f; }
  uint8_t  getLastFC() const { return _lastFC; }
  uint16_t getLastAddr() const { return _lastAddr; }
  uint16_t getLastQty() const { return _lastQty; }
  uint16_t getPhaseConfig() const { return _phaseConfig; }
  void     setPhaseConfig(uint16_t cfg) { _phaseConfig = cfg; }

private:
  IChintMeterReader &_reader;
  uint16_t _port;
  WiFiServer _server;
  WiFiClient _clients[MODBUS_TCP_MAX_CLIENTS];

  uint8_t  _activeClients;
  uint32_t _queryCount;
  String   _lastClientIP;
  uint32_t _lastQueryTime;
  uint8_t  _lastFC;
  uint16_t _lastAddr;
  uint16_t _lastQty;
  uint16_t _phaseConfig; // 0: 3P.n, 1: 3P.1, 2: 2P, 3: 1P, 4: 3P (Default: 3 = 1P)
  uint16_t _appMode;     // 7 (Application H)

  void handleClient(WiFiClient &client);
  uint16_t getRegister(uint16_t address, const ChintTelemetry &t, const ModbusMasterStats &stats);
  void setRegister(uint16_t address, uint16_t value);
};
