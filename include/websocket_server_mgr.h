#pragma once

#include <Arduino.h>
#include <WebSocketsServer.h>
#include <ArduinoJson.h>
#include "ddsu666_master.h"
#include "daily_energy_tracker.h"
#include "system_snapshot.h"

/**
 * @brief High-frequency WebSocket Telemetry Streaming Manager.
 */
class WebSocketServerManager {
public:
  WebSocketServerManager(DDSU666Master &reader, DailyEnergyTracker &dailyTracker, uint16_t port = 81);
  ~WebSocketServerManager() = default;

  void begin();
  void loop();

  void broadcastIfReady(const SystemSnapshot &snap, uint32_t seq, uint32_t nowMs);
  void broadcastTelemetry(const SystemSnapshot &snap, uint32_t nowMs);

  bool     hasClients() const;
  uint8_t  getClientCount() const;
  uint32_t getPacketsBroadcast() const { return _packetsBroadcast; }
  void     getClientIPs(char out[][16], size_t maxCount, size_t &outCount) const;

private:
  DDSU666Master      &_reader;
  DailyEnergyTracker &_dailyTracker;
  WebSocketsServer    _ws;
  uint16_t            _port;
  uint32_t            _packetsBroadcast;
  uint32_t            _lastBroadcastTime;
  float               _lastBroadcastWatts;
  uint32_t            _lastSeq;

  char _jsonBuffer[1536];

  void onEvent(uint8_t num, WStype_t type, uint8_t *payload, size_t length);
  void handleClientMessage(uint8_t num, const uint8_t *payload, size_t length);
  void sendWelcomePacket(uint8_t num);
};
