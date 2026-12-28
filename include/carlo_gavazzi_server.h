#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include "ddsu666_master.h"
#include "em24_register_map.h"
#include "system_snapshot.h"
#include "chint_reader_config.h"

/**
 * @brief Non-blocking Modbus TCP socket-pool adapter for Em24RegisterMap.
 */
class CarloGavazziServer {
public:
  explicit CarloGavazziServer(DDSU666Master &reader, uint16_t port = MODBUS_TCP_PORT);
  ~CarloGavazziServer() = default;

  void begin();
  void loop();

  Em24Status getStatus() const;
  uint16_t   getPort() const { return _port; }
  uint8_t    getClientCount() const { return _activeClients; }
  uint32_t   getQueryCount() const { return _queryCount; }
  const char* getLastClientIP() const { return _lastClientIP; }
  float      getLastQueryAgeSec() const { return (_lastQueryTime > 0) ? (float)(millis() - _lastQueryTime) / 1000.0f : -1.0f; }
  uint8_t    getLastFC() const { return _lastFC; }
  uint16_t   getLastAddr() const { return _lastAddr; }
  uint16_t   getLastQty() const { return _lastQty; }
  uint16_t   getPhaseConfig() const { return _registerMap.getPhaseConfig(); }
  void       setPhaseConfig(uint16_t cfg) { _registerMap.setPhaseConfig(cfg); }

private:
  DDSU666Master   &_reader;
  Em24RegisterMap  _registerMap;
  uint16_t         _port;
  WiFiServer       _server;
  WiFiClient       _clients[MODBUS_TCP_MAX_CLIENTS];
  uint32_t         _clientLastActivity[MODBUS_TCP_MAX_CLIENTS];

  uint8_t  _activeClients;
  uint32_t _queryCount;
  char     _lastClientIP[16];
  uint32_t _lastQueryTime;
  uint8_t  _lastFC;
  uint16_t _lastAddr;
  uint16_t _lastQty;

  void handleClient(WiFiClient &client);
};
