#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <PubSubClient.h>
#include "interfaces.h"
#include "carlo_gavazzi_server.h"
#include "daily_energy_tracker.h"
#include "chint_reader_config.h"

/**
 * @brief MQTT Telemetry & Home Assistant Auto-Discovery Publisher for Chint DDSU666 Reader.
 *
 * Connects to the configured MQTT broker, announces all meter and Victron EM24 emulator
 * sensors via Home Assistant MQTT Discovery, and publishes state JSON every 2 seconds.
 */
class ChintMqttPublisher {
public:
  ChintMqttPublisher(IChintMeterReader &reader, CarloGavazziServer &cgServer, DailyEnergyTracker *dailyTracker = nullptr);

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
  IChintMeterReader &_reader;
  CarloGavazziServer &_cgServer;
  DailyEnergyTracker *_dailyTracker;

  WiFiClient _wifiClient;
  PubSubClient _mqtt;

  String _broker;
  uint16_t _port = MQTT_PORT;
  String _user;
  String _pass;

  uint32_t _lastReconnectAttempt = 0;
  uint32_t _lastStatePublish = 0;
  uint32_t _lastDiscoveryPublish = 0;
  float    _lastPublishedWatts = 0.0f;
  bool     _hasPublishedPower = false;

  void connect();
  void onMqttMessage(char *topic, uint8_t *payload, unsigned int length);
};
