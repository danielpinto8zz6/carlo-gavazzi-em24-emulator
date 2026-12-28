#include "carlo_gavazzi_server.h"
#include <cstring>

CarloGavazziServer::CarloGavazziServer(DDSU666Master &reader, uint16_t port)
  : _reader(reader),
    _port(port),
    _server(port),
    _clientLastActivity{0},
    _activeClients(0),
    _queryCount(0),
    _lastClientIP{0},
    _lastQueryTime(0),
    _lastFC(0),
    _lastAddr(0),
    _lastQty(0) {}

void CarloGavazziServer::begin() {
  _server.begin(_port);
  Serial.printf("[Victron EM24 Modbus TCP] Server active on port %u\n", _port);
}

Em24Status CarloGavazziServer::getStatus() const {
  Em24Status s;
  s.port = _port;
  s.phaseConfig = _registerMap.getPhaseConfig();
  s.clients = _activeClients;
  s.queries = _queryCount;
  strncpy(s.lastClientIP, _lastClientIP, sizeof(s.lastClientIP) - 1);
  s.lastClientIP[sizeof(s.lastClientIP) - 1] = '\0';
  s.lastQueryAgeSec = getLastQueryAgeSec();
  s.lastFC = _lastFC;
  s.lastAddr = _lastAddr;
  s.lastQty = _lastQty;
  return s;
}

void CarloGavazziServer::loop() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  uint32_t nowMs = millis();

  // Accept pending incoming connections (poll non-blocking socket directly)
  WiFiClient newClient = _server.available();
  if (newClient) {
    bool accepted = false;
    for (uint8_t i = 0; i < MODBUS_TCP_MAX_CLIENTS; i++) {
      if (!_clients[i] || !_clients[i].connected()) {
        _clients[i] = newClient;
        _clients[i].setNoDelay(true);
        _clientLastActivity[i] = nowMs;
        accepted = true;
        IPAddress rip = newClient.remoteIP();
        Serial.printf("[Modbus TCP] Victron / Client connected from %u.%u.%u.%u (slot %u)\n",
                      rip[0], rip[1], rip[2], rip[3], i);
        break;
      }
    }
    if (!accepted) {
      // Evict the oldest idle slot to prevent half-open zombie sockets from locking out Victron
      uint8_t oldestSlot = 0;
      uint32_t oldestAge = 0;
      for (uint8_t i = 0; i < MODBUS_TCP_MAX_CLIENTS; i++) {
        uint32_t age = nowMs - _clientLastActivity[i];
        if (age >= oldestAge) {
          oldestAge = age;
          oldestSlot = i;
        }
      }
      _clients[oldestSlot].stop();
      _clients[oldestSlot] = newClient;
      _clients[oldestSlot].setNoDelay(true);
      _clientLastActivity[oldestSlot] = nowMs;
      IPAddress rip = newClient.remoteIP();
      Serial.printf("[Modbus TCP] Evicted stale slot %u (idle %lus) for %u.%u.%u.%u\n",
                    oldestSlot, (unsigned long)(oldestAge / 1000), rip[0], rip[1], rip[2], rip[3]);
    }
  }

  uint8_t active = 0;
  // Service all connected clients and reap idle half-open sockets (>60s without traffic)
  for (uint8_t i = 0; i < MODBUS_TCP_MAX_CLIENTS; i++) {
    if (_clients[i]) {
      if (_clients[i].connected()) {
        uint8_t passes = 0;
        while (_clients[i].available() >= 12 && passes < 6) {
          _clientLastActivity[i] = millis();
          handleClient(_clients[i]);
          passes++;
        }
        if (millis() - _clientLastActivity[i] > 60000UL) {
          _clients[i].stop();
        } else {
          active++;
        }
      } else {
        _clients[i].stop();
      }
    }
  }
  _activeClients = active;
}

void CarloGavazziServer::handleClient(WiFiClient &client) {
  uint8_t req[262];
  if (client.readBytes(req, 6) != 6) {
    return;
  }

  uint16_t proto = ((uint16_t)req[2] << 8) | req[3];
  uint16_t len   = ((uint16_t)req[4] << 8) | req[5];

  if (proto != 0 || len < 2 || len > 256) {
    while (client.available()) client.read();
    return;
  }

  uint32_t startWait = millis();
  while (client.available() < len && (millis() - startWait < 15)) {
    delay(1);
  }

  if (client.available() < len) {
    while (client.available()) client.read();
    return;
  }

  if (client.readBytes(req + 6, len) != len) {
    return;
  }

  uint32_t nowMs = millis();
  ChintTelemetry t = _reader.getTelemetry();
  ModbusMasterStats stats = _reader.getStats();

  uint8_t resp[260];
  Em24QueryInfo info;
  size_t respLen = _registerMap.processAdu(req, 6 + len, t, stats, nowMs, resp, sizeof(resp), &info);

  if (info.counted) {
    _queryCount++;
    IPAddress rip = client.remoteIP();
    snprintf(_lastClientIP, sizeof(_lastClientIP), "%u.%u.%u.%u", rip[0], rip[1], rip[2], rip[3]);
    _lastQueryTime = nowMs;
    _lastFC = info.fc;
    if (info.regCount > 0) {
      _lastAddr = info.startAddr;
      _lastQty = info.regCount;
    }
  }

  if (respLen > 0) {
    client.write(resp, respLen);
  }
}
