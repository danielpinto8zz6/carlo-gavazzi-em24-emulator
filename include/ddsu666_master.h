#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <driver/uart.h>
#include "chint_telemetry.h"
#include "device_config_store.h"

/**
 * @brief High-speed FreeRTOS Modbus RTU Master for Chint DDSU666 energy meters.
 */
class DDSU666Master {
public:
  explicit DDSU666Master(DeviceConfigStore &config);
  ~DDSU666Master() = default;

  void begin(uint8_t defaultSlaveId = 1);
  void loop(); // Runs on dedicated Core 1 FreeRTOS task

  // Thread-safe accessors
  ChintTelemetry    getTelemetry(uint32_t *outSeq = nullptr);
  ModbusMasterStats getStats();

  void    setSlaveId(uint8_t slaveId);
  uint8_t getSlaveId() const { return _slaveId; }

private:
  DeviceConfigStore &_config;
  uint8_t _slaveId;

  ChintTelemetry    _telemetry;
  ModbusMasterStats _stats;
  uint32_t          _seq;
  portMUX_TYPE      _spinlock;

  uint32_t _lastEnergyPoll;
  uint32_t _lastRateCalcTime;
  uint32_t _queriesAtLastCalc;

  bool queryModbus(uint8_t slaveId, uint8_t fc, uint16_t startAddress, uint16_t count, uint8_t *responseBuffer, size_t &responseLen, float &latencyMs);
  bool queryRegisters(uint16_t startAddress, uint16_t count, uint8_t *responseBuffer, size_t &responseLen, float &latencyMs);
  uint16_t calculateCRC(const uint8_t *buffer, size_t length);
  float parseIEEE754(const uint8_t *p);
};
