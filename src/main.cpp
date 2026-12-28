#include <Arduino.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <Update.h>
#include <esp_task_wdt.h>
#include <ESPmDNS.h>
#include <cstring>
#include "chint_reader_config.h"
#include "device_config_store.h"
#include "ddsu666_master.h"
#include "websocket_server_mgr.h"
#include "carlo_gavazzi_server.h"
#include "chint_web_server.h"
#include "chint_mqtt_publisher.h"
#include "daily_energy_tracker.h"
#include "system_snapshot.h"

static NvsConfigStorage       s_nvsStorage;
static DeviceConfigStore      s_configStore(s_nvsStorage);
static DDSU666Master          s_modbusMaster(s_configStore);
static DailyEnergyTracker     s_dailyTracker(s_configStore);
static WebSocketServerManager s_wsManager(s_modbusMaster, s_dailyTracker, WS_SERVER_PORT);
static CarloGavazziServer     s_cgServer(s_modbusMaster, MODBUS_TCP_PORT);
static ChintMqttPublisher     s_mqttPublisher(s_modbusMaster, s_cgServer, s_dailyTracker);
static ChintWebServer         s_webServer(s_modbusMaster, s_wsManager, s_cgServer, s_configStore, s_dailyTracker, 80, &s_mqttPublisher);

static bool      s_mdnsStarted = false;
static bool      s_apActive = false;
static uint32_t  s_apStartMs = 0;
static uint32_t  s_lastTelemetrySeq = 0;
static DNSServer s_dnsServer;

static bool isWifiConfigured(const DeviceConfig &cfg) {
  return cfg.wifiSsid[0] != '\0' && strcmp(cfg.wifiSsid, "YOUR_WIFI_SSID") != 0;
}

static void startCaptivePortalAp() {
  if (s_apActive) return;
  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  WiFi.softAP("chint-reader-setup");
  s_dnsServer.start(53, "*", WiFi.softAPIP());
  s_apActive = true;
  s_apStartMs = millis();
  Serial.printf("[WiFi] Captive Portal AP 'chint-reader-setup' active at %s\n", WiFi.softAPIP().toString().c_str());
}

static void checkMdns() {
  if (WiFi.status() == WL_CONNECTED && !s_mdnsStarted) {
    Serial.printf("[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
    if (MDNS.begin("chint-reader")) {
      Serial.println("[mDNS] Responder active at http://chint-reader.local");
      MDNS.addService("http", "tcp", 80);
      MDNS.addService("ws", "tcp", WS_SERVER_PORT);
      MDNS.addService("modbus", "tcp", MODBUS_TCP_PORT);
      s_mdnsStarted = true;
    }
  } else if (WiFi.status() != WL_CONNECTED) {
    s_mdnsStarted = false;
  }
}

static void modbusEngineTask(void *param) {
  Serial.printf("[Modbus Engine] Dedicated Modbus RTU Task active on Core %d\n", xPortGetCoreID());
  esp_task_wdt_add(NULL);

  while (true) {
    esp_task_wdt_reset();
    s_modbusMaster.loop();
    taskYIELD();
  }
}

void setup() {
  Serial.begin(115200);

#ifdef STATUS_LED_PIN
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, HIGH); // OFF (active LOW)
#endif

  DeviceConfigDefaults defaults;
  defaults.wifiSsid   = WIFI_SSID;
  defaults.wifiPass   = WIFI_PASSWORD;
  defaults.mqttBroker = MQTT_BROKER_IP;
  defaults.mqttPort   = MQTT_PORT;
  defaults.mqttUser   = MQTT_USER;
  defaults.mqttPass   = MQTT_PASSWORD;
  defaults.slaveId    = DEFAULT_SLAVE_ID;
  s_configStore.load(defaults);

  const DeviceConfig &cfg = s_configStore.get();
  if (!isWifiConfigured(cfg)) {
    startCaptivePortalAp();
  } else {
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("chint-reader");
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);
    WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
    Serial.printf("[WiFi] Connecting to %s", cfg.wifiSsid);
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
      delay(200);
      Serial.print(".");
    }
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("\n[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
      checkMdns();
    } else {
      Serial.println("\n[WiFi] Offline start — will reconnect in background.");
    }
  }

  s_modbusMaster.begin(DEFAULT_SLAVE_ID);
  s_wsManager.begin();
  s_cgServer.begin();
  s_webServer.begin();
  s_dailyTracker.begin();
  s_mqttPublisher.begin(cfg.mqttBroker, cfg.mqttPort, cfg.mqttUser, cfg.mqttPass);

  esp_task_wdt_init(30, true);
  esp_task_wdt_add(NULL);

  xTaskCreatePinnedToCore(
    modbusEngineTask,
    "ChintModbus",
    4096,
    NULL,
    3,
    NULL,
    1 // Core 1
  );

  Serial.println("[System] Chint Reader Initialized successfully.");
}

void loop() {
  esp_task_wdt_reset();

  const DeviceConfig &cfg = s_configStore.get();
  static uint32_t s_lastWifiCheck = 0;
  if (s_apActive) {
    s_dnsServer.processNextRequest();
    if (isWifiConfigured(cfg) && (millis() - s_apStartMs > 300000UL)) {
      Serial.println("[WiFi] AP fallback timeout (5m) -> rebooting to retry STA");
      ESP.restart();
    }
  } else if (WiFi.status() != WL_CONNECTED) {
    s_mdnsStarted = false;
    if (millis() - s_lastWifiCheck > 5000) {
      s_lastWifiCheck = millis();
      Serial.println("[WiFi] Reconnecting to Wi-Fi...");
      WiFi.disconnect();
      WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
    }
  } else {
    checkMdns();
  }

  s_webServer.loop();
  s_wsManager.loop();
  s_cgServer.loop();
  s_mqttPublisher.loop();

  uint32_t seq = 0;
  ChintTelemetry data = s_modbusMaster.getTelemetry(&seq);
  if (seq != s_lastTelemetrySeq) {
    s_lastTelemetrySeq = seq;
    s_dailyTracker.update(data.import_kwh, data.export_kwh);

    if (s_wsManager.hasClients()) {
      SystemSnapshot snap = captureSystemSnapshot(data, s_modbusMaster.getStats(), s_dailyTracker.state());
      s_wsManager.broadcastIfReady(snap, seq, millis());
    }
  }

  vTaskDelay(pdMS_TO_TICKS(1));
}
