#include "chint_mqtt_publisher.h"
#include "system_snapshot.h"
#include <ArduinoJson.h>
#include <cmath>

static inline float round2(float v) { return std::round(v * 100.0f) / 100.0f; }

struct ChintHaEntityDef {
  const char *component;    // "sensor" or "binary_sensor"
  const char *id;
  const char *name;
  const char *val_key;
  const char *unit;
  const char *device_class;
  const char *state_class;
  const char *icon;
  const char *entity_category;
  int8_t      display_precision; // -1 = default
};

static const ChintHaEntityDef CHINT_HA_ENTITIES[] = {
  // Primary Grid Telemetry
  {"sensor",        "active_power",       "Grid Active Power",          "active_power",       "W",   "power",          "measurement",      "mdi:transmission-tower", nullptr,      2},
  {"sensor",        "voltage",            "Grid Voltage",               "voltage",            "V",   "voltage",        "measurement",      nullptr,                  nullptr,      2},
  {"sensor",        "current",            "Grid Current",               "current",            "A",   "current",        "measurement",      nullptr,                  nullptr,      2},
  {"sensor",        "power_factor",       "Grid Power Factor",          "power_factor",       nullptr, "power_factor", "measurement",      nullptr,                  nullptr,      2},
  {"sensor",        "frequency",          "Grid Frequency",             "frequency",          "Hz",  "frequency",      "measurement",      nullptr,                  nullptr,      2},
  {"sensor",        "reactive_power",     "Grid Reactive Power",        "reactive_power",     "var", "reactive_power", "measurement",      nullptr,                  nullptr,      2},
  {"sensor",        "apparent_power",     "Grid Apparent Power",        "apparent_power",     "VA",  "apparent_power", "measurement",      nullptr,                  nullptr,      2},
  {"sensor",        "import_energy",      "Grid Import Energy",         "import_kwh",         "kWh", "energy",         "total_increasing", nullptr,                  nullptr,      2},
  {"sensor",        "export_energy",      "Grid Export Energy",         "export_kwh",         "kWh", "energy",         "total_increasing", nullptr,                  nullptr,      2},
  {"sensor",        "daily_import_energy","Grid Import Energy Today",   "daily_import_kwh",   "kWh", "energy",         "total_increasing", nullptr,                  nullptr,      2},
  {"sensor",        "daily_export_energy","Grid Export Energy Today",   "daily_export_kwh",   "kWh", "energy",         "total_increasing", nullptr,                  nullptr,      2},

  // Diagnostics & Victron EM24 Emulator Status
  {"binary_sensor", "meter_online",       "Chint Meter Online",         "meter_online",       nullptr, "connectivity", nullptr,            "mdi:meter-electric",     "diagnostic", -1},
  {"binary_sensor", "victron_connected",  "Victron GX Connected",       "victron_connected",  nullptr, "connectivity", nullptr,            "mdi:lan-connect",        "diagnostic", -1},
  {"sensor",        "query_rate_hz",      "Modbus Query Rate",          "query_rate_hz",      "Hz",  nullptr,          "measurement",      "mdi:speedometer",        "diagnostic", 2},
  {"sensor",        "response_latency",   "Modbus Response Latency",    "response_latency_ms","ms",  "duration",       "measurement",      "mdi:timer-outline",      "diagnostic", 2},
  {"sensor",        "crc_errors",         "Modbus CRC Errors",          "crc_errors",         nullptr, nullptr,        "total_increasing", "mdi:alert-circle-outline","diagnostic", 0},
  {"sensor",        "timeout_errors",     "Modbus Timeout Errors",      "timeout_errors",     nullptr, nullptr,        "total_increasing", "mdi:timer-alert-outline", "diagnostic", 0},
  {"sensor",        "victron_clients",    "Victron Modbus TCP Clients", "victron_clients",    nullptr, nullptr,        "measurement",      "mdi:lan",                "diagnostic", 0},
  {"sensor",        "victron_queries",    "Victron Modbus TCP Queries", "victron_queries",    nullptr, nullptr,        "total_increasing", "mdi:counter",            "diagnostic", 0},
  {"sensor",        "wifi_rssi",          "Wi-Fi Signal",               "wifi_rssi",          "dBm", "signal_strength","measurement",      nullptr,                  "diagnostic", 0}
};

ChintMqttPublisher::ChintMqttPublisher(DDSU666Master &reader, CarloGavazziServer &cgServer, DailyEnergyTracker &dailyTracker)
  : _reader(reader), _cgServer(cgServer), _dailyTracker(dailyTracker), _mqtt(_wifiClient) {
}

void ChintMqttPublisher::begin(const char *broker, uint16_t port, const char *user, const char *pass) {
  _broker = broker ? broker : "";
  _port = port;
  _user = user ? user : "";
  _pass = pass ? pass : "";

  _wifiClient.setTimeout(1);
  _mqtt.setServer(_broker.c_str(), _port);
  _mqtt.setBufferSize(1280);
  _mqtt.setKeepAlive(15);
  _mqtt.setCallback([this](char *topic, uint8_t *payload, unsigned int length) {
    this->onMqttMessage(topic, payload, length);
  });

  Serial.printf("[MQTT] Configured broker %s:%u\n", _broker.c_str(), _port);
}

void ChintMqttPublisher::loop() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  if (!_mqtt.connected()) {
    connect();
    return;
  }

  _mqtt.loop();

  if (_discoveryPending) {
    stepDiscovery();
  }

  uint32_t now = millis();

  // Periodic rediscovery every 1 hour for broker restart resilience
  if (_lastDiscoveryPublish > 0 && (now - _lastDiscoveryPublish >= 3600000UL)) {
    publishDiscovery();
  }

  bool intervalElapsed = (now - _lastStatePublish >= MQTT_PUBLISH_INTERVAL_MS);
  bool rateLimitOk = (now - _lastStatePublish >= 500);
  bool powerSpike = false;

  if (rateLimitOk && !intervalElapsed && _hasPublishedPower) {
    ChintTelemetry data = _reader.getTelemetry();
    if (data.last_update > 0 && std::fabs(data.active_power - _lastPublishedWatts) > 100.0f) {
      powerSpike = true;
    }
  }

  if (intervalElapsed || powerSpike) {
    _lastStatePublish = now;
    publishState();
  }
}

void ChintMqttPublisher::onMqttMessage(char *topic, uint8_t *payload, unsigned int length) {
  (void)payload;
  (void)length;
  if (strcmp(topic, CHINT_MQTT_BASE_TOPIC "/cmd/rediscover") == 0) {
    Serial.println("[MQTT] Rediscovery requested via HA button");
    publishDiscovery();
    publishState();
  }
}

void ChintMqttPublisher::connect() {
  if (_broker.length() == 0 || _broker == "0.0.0.0") return;

  uint32_t now = millis();
  if (now - _lastReconnectAttempt < 5000) return;
  _lastReconnectAttempt = now;

  Serial.printf("[MQTT] Connecting to %s:%u...", _broker.c_str(), _port);

  const char *willTopic = CHINT_MQTT_BASE_TOPIC "/status";
  bool ok = false;
  if (_user.length() > 0) {
    ok = _mqtt.connect(CHINT_MQTT_CLIENT_ID, _user.c_str(), _pass.c_str(), willTopic, 1, true, "offline");
  } else {
    ok = _mqtt.connect(CHINT_MQTT_CLIENT_ID, willTopic, 1, true, "offline");
  }

  if (ok) {
    Serial.println(" Connected!");
    _mqtt.publish(willTopic, "online", true);
    _mqtt.subscribe(CHINT_MQTT_BASE_TOPIC "/cmd/rediscover");
    publishDiscovery();
    publishState();
  } else {
    Serial.printf(" Failed (rc=%d). Retrying in 5s\n", _mqtt.state());
  }
}

void ChintMqttPublisher::publishDiscovery() {
  if (!_mqtt.connected()) return;
  _discoveryPending = true;
  _discoveryIdx = 0;
  _lastDiscoveryStepMs = 0;
}

void ChintMqttPublisher::stepDiscovery() {
  if (!_mqtt.connected() || !_discoveryPending) return;
  uint32_t now = millis();
  if (_lastDiscoveryStepMs != 0 && (now - _lastDiscoveryStepMs < 10)) {
    return;
  }
  _lastDiscoveryStepMs = now;

  const size_t count = sizeof(CHINT_HA_ENTITIES) / sizeof(CHINT_HA_ENTITIES[0]);

  if (_discoveryIdx < count) {
    const auto &e = CHINT_HA_ENTITIES[_discoveryIdx++];
    StaticJsonDocument<768> doc;

    char topic[128];
    snprintf(topic, sizeof(topic), "homeassistant/%s/" CHINT_MQTT_BASE_TOPIC "/%s/config", e.component, e.id);

    char uniqueId[64];
    snprintf(uniqueId, sizeof(uniqueId), CHINT_MQTT_BASE_TOPIC "_%s", e.id);

    char valTpl[64];
    snprintf(valTpl, sizeof(valTpl), "{{ value_json.%s }}", e.val_key);

    doc["name"] = e.name;
    doc["stat_t"] = CHINT_MQTT_BASE_TOPIC "/state";
    doc["val_tpl"] = valTpl;
    doc["uniq_id"] = uniqueId;
    doc["avty_t"] = CHINT_MQTT_BASE_TOPIC "/status";

    if (e.unit) doc["unit_of_meas"] = e.unit;
    if (e.device_class) doc["dev_cla"] = e.device_class;
    if (e.state_class) doc["stat_cla"] = e.state_class;
    if (e.icon) doc["icon"] = e.icon;
    if (e.entity_category) doc["ent_cat"] = e.entity_category;
    if (e.display_precision >= 0) doc["sug_dsp_prc"] = e.display_precision;

    JsonObject dev = doc.createNestedObject("dev");
    JsonArray ids = dev.createNestedArray("ids");
    ids.add("chint_ddsu666_reader");
    dev["name"] = "Chint DDSU666 Reader & Victron EM24";
    dev["mf"] = "Chint / Victron Bridge";
#if defined(BOARD_LILYGO_TCAN485)
    dev["mdl"] = "LilyGO T-CAN485";
#else
    dev["mdl"] = "Seeed XIAO ESP32-S3 RS485";
#endif
    dev["sw"] = "v2.0.0";
    dev["cu"] = "http://chint-reader.local";

    char payload[640];
    serializeJson(doc, payload, sizeof(payload));
    _mqtt.publish(topic, payload, true);
    return;
  }

  // Publish Rediscovery Button entity as final step
  {
    StaticJsonDocument<768> doc;
    doc["name"] = "Rediscover MQTT Entities";
    doc["cmd_t"] = CHINT_MQTT_BASE_TOPIC "/cmd/rediscover";
    doc["pl_prs"] = "PRESS";
    doc["uniq_id"] = CHINT_MQTT_BASE_TOPIC "_rediscover";
    doc["avty_t"] = CHINT_MQTT_BASE_TOPIC "/status";
    doc["icon"] = "mdi:refresh";
    doc["ent_cat"] = "diagnostic";

    JsonObject dev = doc.createNestedObject("dev");
    JsonArray ids = dev.createNestedArray("ids");
    ids.add("chint_ddsu666_reader");
    dev["name"] = "Chint DDSU666 Reader & Victron EM24";

    char payload[640];
    serializeJson(doc, payload, sizeof(payload));
    _mqtt.publish("homeassistant/button/" CHINT_MQTT_BASE_TOPIC "/rediscover/config", payload, true);
  }

  _discoveryPending = false;
  _lastDiscoveryPublish = millis();
  Serial.printf("[HA Discovery] Published %u entity discovery configs + rediscover button\n", (unsigned int)count);
}

void ChintMqttPublisher::publishState() {
  if (!_mqtt.connected()) return;

  Em24Status em24 = _cgServer.getStatus();
  SystemSnapshot snap = captureSystemSnapshot(
    _reader.getTelemetry(),
    _reader.getStats(),
    _dailyTracker.state(),
    &em24
  );

  StaticJsonDocument<768> doc;

  // Avoid publishing initial zeroed telemetry before first Modbus read
  if (snap.telemetry.last_update > 0) {
    _lastPublishedWatts = snap.telemetry.active_power;
    _hasPublishedPower = true;
    doc["active_power"]   = round2(snap.telemetry.active_power);
    doc["voltage"]        = round2(snap.telemetry.voltage);
    doc["current"]        = round2(snap.telemetry.current);
    doc["power_factor"]   = round2(snap.telemetry.power_factor);
    doc["frequency"]      = round2(snap.telemetry.frequency);
    doc["reactive_power"] = round2(snap.telemetry.reactive_power);
    doc["apparent_power"] = round2(snap.telemetry.apparent_power);

    if (snap.telemetry.energy_valid && (snap.telemetry.import_kwh > 0.0f || snap.telemetry.export_kwh > 0.0f)) {
      doc["import_kwh"] = round2(snap.telemetry.import_kwh);
      doc["export_kwh"] = round2(snap.telemetry.export_kwh);
    }
    if (snap.dailySynced) {
      doc["daily_import_kwh"] = round2(snap.dailyImportKwh);
      doc["daily_export_kwh"] = round2(snap.dailyExportKwh);
    }
  }

  doc["meter_online"]        = snap.stats.meter_online ? "ON" : "OFF";
  doc["victron_connected"]   = snap.victronConnected ? "ON" : "OFF";

  doc["query_rate_hz"]       = round2(snap.stats.query_rate_hz);
  doc["response_latency_ms"] = round2(snap.stats.response_latency_ms);
  doc["crc_errors"]          = snap.stats.crc_errors;
  doc["timeout_errors"]      = snap.stats.timeout_errors;
  doc["victron_clients"]     = snap.em24.clients;
  doc["victron_queries"]     = snap.em24.queries;
  doc["wifi_rssi"]           = WiFi.RSSI();

  char payload[640];
  serializeJson(doc, payload, sizeof(payload));
  _mqtt.publish(CHINT_MQTT_BASE_TOPIC "/state", payload, false);
}
