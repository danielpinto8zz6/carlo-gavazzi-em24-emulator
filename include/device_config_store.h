#pragma once

#include <cstddef>
#include <cstdint>

struct DeviceConfig {
  char     wifiSsid[32] = {0};
  char     wifiPass[64] = {0};
  char     mqttBroker[32] = {0};
  uint16_t mqttPort = 1883;
  char     mqttUser[32] = {0};
  char     mqttPass[32] = {0};
  uint8_t  slaveId = 1;
  uint32_t dailyDayKey = 0;
  float    dailyImpBase = 0.0f;
  float    dailyExpBase = 0.0f;
};

struct DeviceConfigDefaults {
  const char *wifiSsid = "YOUR_WIFI_SSID";
  const char *wifiPass = "YOUR_WIFI_PASSWORD";
  const char *mqttBroker = "10.0.0.1";
  uint16_t    mqttPort = 1883;
  const char *mqttUser = "";
  const char *mqttPass = "";
  uint8_t     slaveId = 1;
};

/**
 * @brief Seam for persisting device configuration across NVS (prod) and memory (tests).
 */
class IConfigStorage {
public:
  virtual ~IConfigStorage() = default;
  virtual void     getString(const char *ns, const char *key, char *out, size_t outSize, const char *fallback) = 0;
  virtual void     putString(const char *ns, const char *key, const char *val) = 0;
  virtual uint16_t getUShort(const char *ns, const char *key, uint16_t fallback) = 0;
  virtual void     putUShort(const char *ns, const char *key, uint16_t val) = 0;
  virtual uint8_t  getUChar(const char *ns, const char *key, uint8_t fallback) = 0;
  virtual void     putUChar(const char *ns, const char *key, uint8_t val) = 0;
  virtual uint32_t getUInt(const char *ns, const char *key, uint32_t fallback) = 0;
  virtual void     putUInt(const char *ns, const char *key, uint32_t val) = 0;
  virtual float    getFloat(const char *ns, const char *key, float fallback) = 0;
  virtual void     putFloat(const char *ns, const char *key, float val) = 0;
};

/**
 * @brief In-memory storage adapter for host unit testing.
 */
class InMemoryConfigStorage : public IConfigStorage {
public:
  void     getString(const char *ns, const char *key, char *out, size_t outSize, const char *fallback) override;
  void     putString(const char *ns, const char *key, const char *val) override;
  uint16_t getUShort(const char *ns, const char *key, uint16_t fallback) override;
  void     putUShort(const char *ns, const char *key, uint16_t val) override;
  uint8_t  getUChar(const char *ns, const char *key, uint8_t fallback) override;
  void     putUChar(const char *ns, const char *key, uint8_t val) override;
  uint32_t getUInt(const char *ns, const char *key, uint32_t fallback) override;
  void     putUInt(const char *ns, const char *key, uint32_t val) override;
  float    getFloat(const char *ns, const char *key, float fallback) override;
  void     putFloat(const char *ns, const char *key, float val) override;

private:
  struct Entry {
    char ns[16] = {0};
    char key[16] = {0};
    char strVal[64] = {0};
    uint32_t intVal = 0;
    float floatVal = 0.0f;
    bool used = false;
  };
  Entry _entries[24];
  Entry* findOrCreate(const char *ns, const char *key, bool create);
};

#ifdef ARDUINO
/**
 * @brief ESP32 NVS Preferences adapter.
 */
class NvsConfigStorage : public IConfigStorage {
public:
  void     getString(const char *ns, const char *key, char *out, size_t outSize, const char *fallback) override;
  void     putString(const char *ns, const char *key, const char *val) override;
  uint16_t getUShort(const char *ns, const char *key, uint16_t fallback) override;
  void     putUShort(const char *ns, const char *key, uint16_t val) override;
  uint8_t  getUChar(const char *ns, const char *key, uint8_t fallback) override;
  void     putUChar(const char *ns, const char *key, uint8_t val) override;
  uint32_t getUInt(const char *ns, const char *key, uint32_t fallback) override;
  void     putUInt(const char *ns, const char *key, uint32_t val) override;
  float    getFloat(const char *ns, const char *key, float fallback) override;
  void     putFloat(const char *ns, const char *key, float val) override;
};
#endif

/**
 * @brief Deep configuration module owning all NVS namespaces, defaults, and validation.
 */
class DeviceConfigStore {
public:
  explicit DeviceConfigStore(IConfigStorage &storage) : _storage(storage) {}

  void load(const DeviceConfigDefaults &defaults);
  const DeviceConfig& get() const { return _cfg; }

  bool saveSetup(const char *ssid,
                 const char *pass,
                 const char *mqttIp,
                 uint16_t mqttPort,
                 const char *mqttUser,
                 const char *mqttPass);
  void clearWifi();
  bool setSlaveId(uint8_t slaveId);
  void saveDailyBaseline(uint32_t dayKey, float impBase, float expBase);

private:
  IConfigStorage &_storage;
  DeviceConfig    _cfg;
};
