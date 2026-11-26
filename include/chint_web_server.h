#pragma once

#include <Arduino.h>
#include <WebServer.h>
#include <Update.h>
#include <ArduinoJson.h>
#include "interfaces.h"

class CarloGavazziServer;
class ChintMqttPublisher;
class DailyEnergyTracker;

/**
 * @brief HTTP Web Server managing Dashboard UI, Health JSON, Settings, and OTA (SRP).
 */
class ChintWebServer {
public:
  ChintWebServer(IChintMeterReader &reader, ITelemetryPublisher &publisher, CarloGavazziServer &cgServer, uint16_t port = 80, ChintMqttPublisher *mqttPublisher = nullptr, DailyEnergyTracker *dailyTracker = nullptr);

  void begin();
  void loop();

private:
  IChintMeterReader &_reader;
  ITelemetryPublisher &_publisher;
  CarloGavazziServer &_cgServer;
  ChintMqttPublisher *_mqttPublisher;
  DailyEnergyTracker *_dailyTracker;
  WebServer _server;

  void handleRoot();
  void handleHealthJson();
  void handleSettingsApi();
  void handleReboot();
  void setupOtaRoutes();
};
