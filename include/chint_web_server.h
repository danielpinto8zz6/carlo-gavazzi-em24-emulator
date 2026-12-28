#pragma once

#include <Arduino.h>
#include <WebServer.h>
#include <Update.h>
#include <ArduinoJson.h>
#include "ddsu666_master.h"
#include "websocket_server_mgr.h"
#include "carlo_gavazzi_server.h"
#include "daily_energy_tracker.h"
#include "device_config_store.h"

class ChintMqttPublisher;

/**
 * @brief HTTP Web Server managing Dashboard UI, Health JSON, Settings, and OTA.
 */
class ChintWebServer {
public:
  ChintWebServer(DDSU666Master &reader,
                 WebSocketServerManager &publisher,
                 CarloGavazziServer &cgServer,
                 DeviceConfigStore &configStore,
                 DailyEnergyTracker &dailyTracker,
                 uint16_t port = 80,
                 ChintMqttPublisher *mqttPublisher = nullptr);

  void begin();
  void loop();

private:
  DDSU666Master          &_reader;
  WebSocketServerManager &_publisher;
  CarloGavazziServer     &_cgServer;
  DeviceConfigStore      &_configStore;
  DailyEnergyTracker     &_dailyTracker;
  ChintMqttPublisher     *_mqttPublisher;
  WebServer               _server;

  void handleRoot();
  void handleHealthJson();
  void handleSettingsApi();
  void handleReboot();
  void setupOtaRoutes();
  bool isOtaAuthorized();
};
