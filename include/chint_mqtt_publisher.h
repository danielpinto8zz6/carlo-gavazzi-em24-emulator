#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <PubSubClient.h>
#include "ddsu666_master.h"
#include "carlo_gavazzi_server.h"
#include "daily_energy_tracker.h"
#include "chint_reader_config.h"

/**
 * @brief MQTT Telemetry & Home Assistant Auto-Discovery Publisher for Chint DDSU666 Reader.
 */
class ChintMqttPublisher {
public:
  ChintMqttPublisher(DDSU666Master &reader, CarloGavazziServer &cgServer, DailyEnergyTracker &dailyTracker);

  void begin(const char *broker = MQTT_BROKER_IP,
             uint16_t port = MQTT_PORT,
             const char *user = MQTT_USER,
             const char *pass = MQTT_PASSWORD);
  void loop();

  bool isConnected() { return _mqtt.connected(); }
  const String& getBroker() const { return _broker; }
  uint16_t getPort() const { return _port; }
  void publishDiscovery();
  void publishState();

private:
  DDSU666Master      &_reader;
  CarloGavazziServer &_cgServer;
  DailyEnergyTracker &_dailyTracker;

  WiFiClient   _wifiClient;
  PubSubClient _mqtt;

  String   _broker;
  uint16_t _port = MQTT_PORT;
  String   _user;
  String   _pass;

  uint32_t _lastReconnectAttempt = 0;
  uint32_t _lastStatePublish = 0;
  uint32_t _lastDiscoveryPublish = 0;
  uint32_t _lastDiscoveryStepMs = 0;
  size_t   _discoveryIdx = 0;
  bool     _discoveryPending = false;
  float    _lastPublishedWatts = 0.0f;
  bool     _hasPublishedPower = false;

  void connect();
  void stepDiscovery();
  void onMqttMessage(char *topic, uint8_t *payload, unsigned int length);
};
