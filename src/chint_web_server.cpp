#include "chint_web_server.h"
#include "chint_reader_config.h"
#include "chint_mqtt_publisher.h"
#include "system_snapshot.h"
#include "web_dashboard.h"
#include <WiFi.h>
#include <esp_task_wdt.h>

ChintWebServer::ChintWebServer(DDSU666Master &reader,
                               WebSocketServerManager &publisher,
                               CarloGavazziServer &cgServer,
                               DeviceConfigStore &configStore,
                               DailyEnergyTracker &dailyTracker,
                               uint16_t port,
                               ChintMqttPublisher *mqttPublisher)
  : _reader(reader),
    _publisher(publisher),
    _cgServer(cgServer),
    _configStore(configStore),
    _dailyTracker(dailyTracker),
    _mqttPublisher(mqttPublisher),
    _server(port) {}

void ChintWebServer::begin() {
  const char *headerkeys[] = {"X-OTA-Password", "Authorization"};
  _server.collectHeaders(headerkeys, 2);

  _server.on("/", HTTP_ANY, [this]() { handleRoot(); });
  _server.on("/health", HTTP_ANY, [this]() { handleHealthJson(); });
  _server.on("/status", HTTP_ANY, [this]() { handleHealthJson(); });

  _server.on("/api/settings", HTTP_ANY, [this]() { handleSettingsApi(); });
  _server.on("/set_slave", HTTP_ANY, [this]() { handleSettingsApi(); });

  _server.on("/api/mqtt/rediscover", HTTP_ANY, [this]() {
    if (_mqttPublisher && _mqttPublisher->isConnected()) {
      _mqttPublisher->publishDiscovery();
      _mqttPublisher->publishState();
      _server.sendHeader("Access-Control-Allow-Origin", "*");
      _server.send(200, "application/json", "{\"status\":\"OK\"}");
    } else {
      _server.sendHeader("Access-Control-Allow-Origin", "*");
      _server.send(503, "application/json", "{\"error\":\"MQTT not connected\"}");
    }
  });

  _server.on("/reboot", HTTP_POST, [this]() { handleReboot(); });

  static const char SETUP_HTML[] PROGMEM =
    "<!DOCTYPE html><html lang='en'><head>"
    "<meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Chint Reader Setup</title><style>"
    "*{box-sizing:border-box;margin:0;padding:0;font-family:system-ui,-apple-system,sans-serif}"
    "body{background:#fafafa;color:#111;display:flex;justify-content:center;align-items:center;min-height:100vh;padding:16px}"
    ".card{background:#fff;padding:20px;border-radius:6px;border:1px solid #e5e5e5;max-width:360px;width:100%}"
    "h2{font-size:16px;font-weight:600;margin-bottom:4px}p{font-size:13px;color:#6b7280;margin-bottom:14px}"
    "label{display:block;font-size:12px;color:#6b7280;margin:10px 0 4px}"
    "input{width:100%;padding:7px 9px;background:#fff;border:1px solid #e5e5e5;border-radius:4px;color:#111;font-size:13px}"
    "button{margin-top:16px;width:100%;padding:8px;border:1px solid #111;border-radius:4px;background:#111;color:#fff;font-weight:500;font-size:13px;cursor:pointer}"
    "button:hover{opacity:.85}"
    ".bk{display:block;text-align:center;margin-top:12px;font-size:12px;color:#6b7280;text-decoration:none}"
    ".bk:hover{color:#111}</style></head><body><div class='card'>"
    "<h2>Wi-Fi &amp; MQTT Setup</h2>"
    "<p>Save settings to reboot and connect.</p>"
    "<form method='POST' action='/setup'>"
    "<label>Wi-Fi SSID</label><input id='ssid' name='ssid' required maxlength='31'>"
    "<label>Wi-Fi Password</label><input name='pass' type='password' maxlength='63'>"
    "<label>MQTT Broker IP</label><input id='mqtt_ip' name='mqtt_ip' value='10.0.0.1' maxlength='31'>"
    "<label>MQTT Port</label><input id='mqtt_port' name='mqtt_port' type='number' value='1883'>"
    "<label>MQTT User (optional)</label><input id='mqtt_user' name='mqtt_user' maxlength='31'>"
    "<label>MQTT Password (optional)</label><input name='mqtt_pass' type='password' maxlength='31'>"
    "<button type='submit'>Save &amp; Reboot</button></form>"
    "<a class='bk' href='/'>&larr; Back to dashboard</a></div>"
    "<script>fetch('/api/setup_info').then(r=>r.json()).then(d=>{"
    "if(d.ssid&&d.ssid!=='YOUR_WIFI_SSID')document.getElementById('ssid').value=d.ssid;"
    "if(d.mqtt_ip)document.getElementById('mqtt_ip').value=d.mqtt_ip;"
    "if(d.mqtt_port)document.getElementById('mqtt_port').value=d.mqtt_port;"
    "if(d.mqtt_user)document.getElementById('mqtt_user').value=d.mqtt_user;"
    "}).catch(()=>{});</script></body></html>";

  _server.on("/setup", HTTP_GET, [this]() {
    _server.sendHeader("Cache-Control", "no-store");
    _server.send_P(200, "text/html; charset=utf-8", SETUP_HTML);
  });

  _server.on("/api/setup_info", HTTP_GET, [this]() {
    const DeviceConfig &cfg = _configStore.get();
    StaticJsonDocument<256> doc;
    doc["ssid"] = cfg.wifiSsid;
    doc["mqtt_ip"] = cfg.mqttBroker;
    doc["mqtt_port"] = cfg.mqttPort;
    doc["mqtt_user"] = cfg.mqttUser;
    char out[256];
    serializeJson(doc, out, sizeof(out));
    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", out);
  });

  _server.on("/setup", HTTP_POST, [this]() {
    if (WiFi.getMode() != WIFI_AP && !isOtaAuthorized()) {
      _server.requestAuthentication();
      return;
    }
    if (!_server.hasArg("ssid") || _server.arg("ssid").length() == 0) {
      _server.send(400, "text/plain", "Missing SSID");
      return;
    }
    uint16_t mqttPort = _server.hasArg("mqtt_port") ? (uint16_t)_server.arg("mqtt_port").toInt() : 0;
    _configStore.saveSetup(
      _server.arg("ssid").c_str(),
      _server.hasArg("pass") ? _server.arg("pass").c_str() : nullptr,
      _server.hasArg("mqtt_ip") ? _server.arg("mqtt_ip").c_str() : nullptr,
      mqttPort,
      _server.hasArg("mqtt_user") ? _server.arg("mqtt_user").c_str() : nullptr,
      _server.hasArg("mqtt_pass") ? _server.arg("mqtt_pass").c_str() : nullptr
    );

    _server.send(200, "text/html; charset=utf-8",
      "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Saved</title></head><body style='background:#fafafa;color:#111;font-family:system-ui,-apple-system,sans-serif;display:flex;justify-content:center;align-items:center;min-height:100vh'>"
      "<div style='background:#fff;padding:20px 24px;border-radius:6px;border:1px solid #e5e5e5;text-align:center'>"
      "<h2 style='font-size:16px;color:#15803d'>Settings Saved</h2><p style='font-size:13px;color:#6b7280;margin-top:6px'>Rebooting...</p></div></body></html>");
    delay(600);
    ESP.restart();
  });

  _server.on("/api/wifi/reset", HTTP_POST, [this]() {
    if (WiFi.getMode() != WIFI_AP && !isOtaAuthorized()) {
      _server.requestAuthentication();
      return;
    }
    _configStore.clearWifi();
    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", "{\"status\":\"OK\",\"msg\":\"Wi-Fi cleared, rebooting into AP setup\"}");
    delay(400);
    ESP.restart();
  });

  _server.onNotFound([this]() {
    if (WiFi.getMode() == WIFI_AP) {
      _server.sendHeader("Location", "http://192.168.4.1/setup", true);
      _server.sendHeader("Cache-Control", "no-store");
      _server.send(302, "text/plain", "Redirecting to setup...");
      return;
    }
    _server.send(404, "text/plain", "Not Found");
  });

  setupOtaRoutes();

  _server.begin();
  Serial.println("[Web Server] HTTP Web Server ready on port 80");
}

void ChintWebServer::loop() {
  _server.handleClient();
}

void ChintWebServer::handleRoot() {
  if (WiFi.getMode() == WIFI_AP) {
    _server.sendHeader("Location", "http://192.168.4.1/setup", true);
    _server.sendHeader("Cache-Control", "no-store");
    _server.send(302, "text/plain", "Redirecting to setup...");
    return;
  }
  _server.sendHeader("Content-Encoding", "gzip");
  _server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  _server.sendHeader("Pragma", "no-cache");
  _server.sendHeader("Expires", "0");
  _server.send_P(200, "text/html; charset=utf-8", (const char *)CHINT_DASHBOARD_HTML_GZ, CHINT_DASHBOARD_HTML_GZ_LEN);
}

void ChintWebServer::handleHealthJson() {
  Em24Status em24 = _cgServer.getStatus();
  SystemSnapshot snap = captureSystemSnapshot(
    _reader.getTelemetry(),
    _reader.getStats(),
    _dailyTracker.state(),
    &em24
  );

  StaticJsonDocument<1536> doc;
  doc["status"] = snap.stats.meter_online ? "HEALTHY" : "DEGRADED";
#if defined(BOARD_LILYGO_TCAN485)
  doc["device"] = "LilyGO T-CAN485 Chint Master (Clean Core Split)";
#else
  doc["device"] = "Seeed Studio XIAO ESP32-S3 Chint Master (Clean Core Split)";
#endif
  doc["uptime_sec"] = (uint32_t)(millis() / 1000);
  doc["free_heap"] = (uint32_t)ESP.getFreeHeap();

  JsonObject wifi = doc.createNestedObject("wifi");
  wifi["connected"] = (WiFi.status() == WL_CONNECTED);
  IPAddress lip = WiFi.localIP();
  char lipBuf[16];
  snprintf(lipBuf, sizeof(lipBuf), "%u.%u.%u.%u", lip[0], lip[1], lip[2], lip[3]);
  wifi["ip"] = lipBuf;
  wifi["rssi"] = WiFi.RSSI();

  JsonObject mb = doc.createNestedObject("modbus");
  mb["meter_online"] = snap.stats.meter_online;
  mb["slave_id"] = snap.stats.slave_id;
  mb["rate_hz"] = snap.stats.query_rate_hz;
  mb["latency_ms"] = snap.stats.response_latency_ms;
  mb["total_queries"] = snap.stats.total_queries;
  mb["success"] = snap.stats.successful_queries;
  mb["timeouts"] = snap.stats.timeout_errors;
  mb["crc_errors"] = snap.stats.crc_errors;

  JsonObject tel = doc.createNestedObject("telemetry");
  tel["watts"] = snap.telemetry.active_power;
  tel["volts"] = snap.telemetry.voltage;
  tel["amps"] = snap.telemetry.current;
  tel["pf"] = snap.telemetry.power_factor;
  tel["freq"] = snap.telemetry.frequency;
  tel["va"] = snap.telemetry.apparent_power;
  tel["var"] = snap.telemetry.reactive_power;
  tel["import_kwh"] = snap.telemetry.import_kwh;
  tel["export_kwh"] = snap.telemetry.export_kwh;
  if (snap.dailySynced) {
    tel["daily_import_kwh"] = snap.dailyImportKwh;
    tel["daily_export_kwh"] = snap.dailyExportKwh;
  }
  tel["last_update_ms"] = snap.telemetry.last_update;

  JsonObject ws = doc.createNestedObject("websocket");
  ws["port"] = 81;
  ws["clients"] = _publisher.getClientCount();
  ws["packets_sent"] = _publisher.getPacketsBroadcast();
  JsonArray clientIps = ws.createNestedArray("client_ips");
  char wsIps[4][16];
  size_t wsIpCount = 0;
  _publisher.getClientIPs(wsIps, 4, wsIpCount);
  for (size_t i = 0; i < wsIpCount; ++i) {
    clientIps.add(wsIps[i]);
  }

  JsonObject mbTcp = doc.createNestedObject("modbus_tcp");
  mbTcp["port"] = snap.em24.port;
  mbTcp["emulation"] = "Carlo Gavazzi EM24";
  mbTcp["model_id"] = 1648;
  mbTcp["phase_config"] = (snap.em24.phaseConfig == 3) ? "1P" : "3P";
  mbTcp["clients"] = snap.em24.clients;
  mbTcp["queries"] = snap.em24.queries;
  mbTcp["last_client_ip"] = snap.em24.lastClientIP;
  mbTcp["last_query_age_s"] = snap.em24.lastQueryAgeSec;
  mbTcp["last_fc"] = snap.em24.lastFC;
  mbTcp["last_addr"] = snap.em24.lastAddr;
  mbTcp["last_qty"] = snap.em24.lastQty;

  JsonObject mqtt = doc.createNestedObject("mqtt");
  mqtt["connected"] = _mqttPublisher ? _mqttPublisher->isConnected() : false;
  mqtt["broker"] = _mqttPublisher ? _mqttPublisher->getBroker() : String("");
  mqtt["port"] = _mqttPublisher ? _mqttPublisher->getPort() : 0;

  char buf[1536];
  serializeJson(doc, buf, sizeof(buf));
  _server.sendHeader("Access-Control-Allow-Origin", "*");
  _server.send(200, "application/json", buf);
}

void ChintWebServer::handleSettingsApi() {
  uint8_t slaveId = 0;
  if (_server.hasArg("slave")) {
    slaveId = (uint8_t)_server.arg("slave").toInt();
  } else if (_server.hasArg("id")) {
    slaveId = (uint8_t)_server.arg("id").toInt();
  }

  if (slaveId >= 1 && slaveId <= 247) {
    _reader.setSlaveId(slaveId);
    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", "{\"status\":\"OK\",\"slave_id\":" + String(slaveId) + "}");
    return;
  }

  _server.sendHeader("Access-Control-Allow-Origin", "*");
  _server.send(400, "application/json", "{\"error\":\"Invalid slave ID. Must be 1-247.\"}");
}

bool ChintWebServer::isOtaAuthorized() {
  if (strlen(OTA_PASSWORD) == 0) {
    return true;
  }
  if (_server.hasArg("password") && _server.arg("password") == OTA_PASSWORD) {
    return true;
  }
  if (_server.hasHeader("X-OTA-Password") && _server.header("X-OTA-Password") == OTA_PASSWORD) {
    return true;
  }
  return _server.authenticate("admin", OTA_PASSWORD);
}

void ChintWebServer::handleReboot() {
  if (!isOtaAuthorized()) {
    _server.send(401, "text/plain", "Unauthorized");
    return;
  }
  _server.sendHeader("Connection", "close");
  _server.send(200, "text/plain", "Rebooting device...");
  delay(500);
  ESP.restart();
}

void ChintWebServer::setupOtaRoutes() {
  // Web OTA Upload Form
  _server.on("/update", HTTP_GET, [this]() {
    _server.send(200, "text/html; charset=utf-8",
      "<!DOCTYPE html><html lang='en'><head>"
      "<meta charset='utf-8'>"
      "<meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Chint Reader OTA Update</title>"
      "<style>"
      ":root { --bg: #0f172a; --card-bg: #1e293b; --accent: #38bdf8; --green: #10b981; --border: rgba(255,255,255,0.1); --text: #f8fafc; --muted: #94a3b8; }"
      "* { box-sizing: border-box; margin: 0; padding: 0; font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, sans-serif; }"
      "body { background: var(--bg); color: var(--text); display: flex; justify-content: center; align-items: center; min-height: 100vh; padding: 20px; }"
      ".card { background: var(--card-bg); padding: 32px; border-radius: 16px; border: 1px solid var(--border); text-align: center; box-shadow: 0 10px 25px -5px rgba(0,0,0,0.5); max-width: 400px; width: 100%; }"
      "h2 { font-size: 1.3rem; margin-bottom: 8px; }"
      "p { font-size: 0.85rem; color: var(--muted); margin-bottom: 20px; }"
      "input[type=file] { width: 100%; padding: 10px; background: rgba(0,0,0,0.2); border: 1px dashed var(--border); border-radius: 8px; color: var(--muted); font-size: 0.85rem; cursor: pointer; }"
      "button { margin-top: 16px; width: 100%; padding: 12px; border-radius: 8px; border: none; background: #0284c7; color: #fff; font-weight: 700; font-size: 0.95rem; cursor: pointer; transition: background 0.2s; }"
      "button:hover { background: #0369a1; }"
      "a { display: inline-block; margin-top: 16px; color: var(--accent); text-decoration: none; font-size: 0.85rem; }"
      "a:hover { text-decoration: underline; }"
      "</style></head><body>"
      "<div class='card'>"
      "<h2>📦 Chint Reader OTA Update</h2>"
#if defined(BOARD_LILYGO_TCAN485)
      "<p>Upload a compiled firmware (.bin) to update LilyGO T-CAN485 wirelessly.</p>"
#else
      "<p>Upload a compiled firmware (.bin) to update Seeed Studio XIAO ESP32-S3 wirelessly.</p>"
#endif
      "<form method='POST' action='/update' enctype='multipart/form-data'>"
      "<input type='file' name='file' accept='.bin' required><br>"
      "<button type='submit'>Upload &amp; Flash Firmware</button>"
      "</form>"
      "<a href='/'>&larr; Back to Live Dashboard</a>"
      "</div></body></html>");
  });

  // Web OTA Post Handler (enforces OTA_PASSWORD when configured)
  _server.on("/update", HTTP_POST, [this]() {
    if (!isOtaAuthorized()) {
      _server.sendHeader("Connection", "close");
      _server.send(401, "text/plain", "Unauthorized");
      return;
    }
    _server.sendHeader("Connection", "close");
    _server.send(200, "text/plain", (Update.hasError()) ? "FAIL" : "OK");
    delay(500);
    ESP.restart();
  }, [this]() {
    if (!isOtaAuthorized()) {
      return;
    }
    HTTPUpload &upload = _server.upload();
    esp_task_wdt_reset();
    if (upload.status == UPLOAD_FILE_START) {
      Serial.printf("[OTA] Starting firmware update: %s\n", upload.filename.c_str());
      if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
        Update.printError(Serial);
      }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
      if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
        Update.printError(Serial);
      }
    } else if (upload.status == UPLOAD_FILE_END) {
      if (Update.end(true)) {
        Serial.printf("[OTA] Update Success! Size: %u bytes. Rebooting...\n", upload.totalSize);
      } else {
        Update.printError(Serial);
      }
    }
  });
}
