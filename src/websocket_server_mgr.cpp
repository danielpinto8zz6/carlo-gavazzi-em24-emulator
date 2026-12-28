#include "websocket_server_mgr.h"
#include <WiFi.h>
#include <cmath>

WebSocketServerManager::WebSocketServerManager(DDSU666Master &reader, DailyEnergyTracker &dailyTracker, uint16_t port)
  : _reader(reader),
    _dailyTracker(dailyTracker),
    _ws(port),
    _port(port),
    _packetsBroadcast(0),
    _lastBroadcastTime(0),
    _lastBroadcastWatts(0.0f),
    _lastSeq(0) {}

void WebSocketServerManager::begin() {
  _ws.begin();
  // Automatic WebSocket ping/pong heartbeat to clean up abandoned / dead connections:
  // Ping interval: 10s, Pong timeout: 3s, Disconnect if 2 consecutive pings fail
  _ws.enableHeartbeat(10000, 3000, 2);
  _ws.onEvent([this](uint8_t num, WStype_t type, uint8_t *payload, size_t length) {
    this->onEvent(num, type, payload, length);
  });
  Serial.printf("[WebSocket Server] Listening on ws://0.0.0.0:%d/\n", _port);
}

void WebSocketServerManager::loop() {
  _ws.loop();
}

bool WebSocketServerManager::hasClients() const {
  return const_cast<WebSocketsServer&>(_ws).connectedClients(false) > 0;
}

uint8_t WebSocketServerManager::getClientCount() const {
  return (uint8_t)const_cast<WebSocketsServer&>(_ws).connectedClients(false);
}

void WebSocketServerManager::getClientIPs(char out[][16], size_t maxCount, size_t &outCount) const {
  outCount = 0;
  for (uint8_t i = 0; i < WEBSOCKETS_SERVER_CLIENT_MAX && outCount < maxCount; ++i) {
    if (const_cast<WebSocketsServer&>(_ws).clientIsConnected(i)) {
      IPAddress ip = const_cast<WebSocketsServer&>(_ws).remoteIP(i);
      snprintf(out[outCount], 16, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
      outCount++;
    }
  }
}

void WebSocketServerManager::sendWelcomePacket(uint8_t num) {
  SystemSnapshot snap = captureSystemSnapshot(_reader.getTelemetry(), _reader.getStats(), _dailyTracker.state());

  char dailyFields[96] = "";
  if (snap.dailySynced) {
    snprintf(dailyFields, sizeof(dailyFields),
      "\"daily_import_kwh\":%.2f,\"daily_export_kwh\":%.2f,",
      snap.dailyImportKwh,
      snap.dailyExportKwh
    );
  }

  snprintf(_jsonBuffer, sizeof(_jsonBuffer),
    "{"
      "\"type\":\"welcome\","
      "\"device\":\"Chint DDSU666 Modbus Master\","
      "\"watts\":%.1f,"
      "\"volts\":%.1f,"
      "\"amps\":%.2f,"
      "\"pf\":%.2f,"
      "\"freq\":%.1f,"
      "\"import_kwh\":%.2f,"
      "\"export_kwh\":%.2f,"
      "%s"
      "\"poll_hz\":%.1f,"
      "\"latency_ms\":%.1f,"
      "\"meter_online\":%s,"
      "\"slave_id\":%u"
    "}",
    snap.telemetry.active_power,
    snap.telemetry.voltage,
    snap.telemetry.current,
    snap.telemetry.power_factor,
    snap.telemetry.frequency,
    snap.telemetry.import_kwh,
    snap.telemetry.export_kwh,
    dailyFields,
    snap.stats.query_rate_hz,
    snap.stats.response_latency_ms,
    snap.stats.meter_online ? "true" : "false",
    snap.stats.slave_id
  );
  _ws.sendTXT(num, _jsonBuffer);
}

void WebSocketServerManager::onEvent(uint8_t num, WStype_t type, uint8_t *payload, size_t length) {
  switch (type) {
    case WStype_DISCONNECTED: {
      uint8_t count = getClientCount();
      Serial.printf("[WebSocket Server] Client #%u disconnected. Active clients: %u\n", num, count);
      break;
    }

    case WStype_CONNECTED: {
      IPAddress ip = _ws.remoteIP(num);
      uint8_t count = getClientCount();
      Serial.printf("[WebSocket Server] Client #%u connected from %s. Active clients: %u\n",
                    num, ip.toString().c_str(), count);
      sendWelcomePacket(num);
      break;
    }

    case WStype_TEXT:
      handleClientMessage(num, payload, length);
      break;

    case WStype_BIN:
    case WStype_ERROR:
    default:
      break;
  }
}

void WebSocketServerManager::handleClientMessage(uint8_t num, const uint8_t *payload, size_t length) {
  StaticJsonDocument<384> doc;
  DeserializationError err = deserializeJson(doc, payload, length);
  if (err) return;

  const char *action = doc["action"] | "";
  if (strlen(action) > 0) {
    if (strcmp(action, "set_slave") == 0) {
      uint8_t id = doc["slave"] | 1;
      if (id >= 1 && id <= 247) {
        _reader.setSlaveId(id);
        _ws.sendTXT(num, "{\"status\":\"OK\",\"action\":\"set_slave\"}");
      }
    } else if (strcmp(action, "reboot") == 0) {
      _ws.sendTXT(num, "{\"status\":\"OK\",\"action\":\"reboot\",\"msg\":\"Rebooting...\"}");
      delay(200);
      ESP.restart();
    }
  }
}

void WebSocketServerManager::broadcastIfReady(const SystemSnapshot &snap, uint32_t seq, uint32_t nowMs) {
  if (seq == _lastSeq || !hasClients()) return;

  bool timeOk = (nowMs - _lastBroadcastTime >= 200);
  bool deltaOk = (nowMs - _lastBroadcastTime >= 50) &&
                 (fabsf(snap.telemetry.active_power - _lastBroadcastWatts) > 5.0f);
  if (!timeOk && !deltaOk) return;

  _lastSeq = seq;
  _lastBroadcastWatts = snap.telemetry.active_power;
  broadcastTelemetry(snap, nowMs);
}

void WebSocketServerManager::broadcastTelemetry(const SystemSnapshot &snap, uint32_t nowMs) {
  if (!hasClients()) return;

  _lastBroadcastTime = nowMs;

  char dailyFields[96] = "";
  if (snap.dailySynced) {
    snprintf(dailyFields, sizeof(dailyFields),
      "\"daily_import_kwh\":%.2f,\"daily_export_kwh\":%.2f,",
      snap.dailyImportKwh,
      snap.dailyExportKwh
    );
  }

  snprintf(_jsonBuffer, sizeof(_jsonBuffer),
    "{"
      "\"type\":\"telemetry\","
      "\"ts\":%lu,"
      "\"watts\":%.1f,"
      "\"volts\":%.1f,"
      "\"amps\":%.2f,"
      "\"pf\":%.2f,"
      "\"freq\":%.1f,"
      "\"va\":%.1f,"
      "\"var\":%.1f,"
      "\"import_kwh\":%.2f,"
      "\"export_kwh\":%.2f,"
      "%s"
      "\"poll_hz\":%.1f,"
      "\"latency_ms\":%.1f,"
      "\"meter_online\":%s,"
      "\"slave_id\":%u"
    "}",
    (unsigned long)nowMs,
    snap.telemetry.active_power,
    snap.telemetry.voltage,
    snap.telemetry.current,
    snap.telemetry.power_factor,
    snap.telemetry.frequency,
    snap.telemetry.apparent_power,
    snap.telemetry.reactive_power,
    snap.telemetry.import_kwh,
    snap.telemetry.export_kwh,
    dailyFields,
    snap.stats.query_rate_hz,
    snap.stats.response_latency_ms,
    snap.stats.meter_online ? "true" : "false",
    snap.stats.slave_id
  );
  _ws.broadcastTXT(_jsonBuffer);

  _packetsBroadcast++;
}
