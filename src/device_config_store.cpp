#include "device_config_store.h"
#include <cstring>

static void copyBounded(char *dst, size_t dstSize, const char *src) {
  if (!dst || dstSize == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  strncpy(dst, src, dstSize - 1);
  dst[dstSize - 1] = '\0';
}

// ================================================================
// InMemoryConfigStorage
// ================================================================

InMemoryConfigStorage::Entry* InMemoryConfigStorage::findOrCreate(const char *ns, const char *key, bool create) {
  for (auto &e : _entries) {
    if (e.used && strcmp(e.ns, ns) == 0 && strcmp(e.key, key) == 0) {
      return &e;
    }
  }
  if (!create) return nullptr;
  for (auto &e : _entries) {
    if (!e.used) {
      e.used = true;
      copyBounded(e.ns, sizeof(e.ns), ns);
      copyBounded(e.key, sizeof(e.key), key);
      return &e;
    }
  }
  return nullptr;
}

void InMemoryConfigStorage::getString(const char *ns, const char *key, char *out, size_t outSize, const char *fallback) {
  Entry *e = findOrCreate(ns, key, false);
  copyBounded(out, outSize, e ? e->strVal : fallback);
}

void InMemoryConfigStorage::putString(const char *ns, const char *key, const char *val) {
  if (Entry *e = findOrCreate(ns, key, true)) {
    copyBounded(e->strVal, sizeof(e->strVal), val);
  }
}

uint16_t InMemoryConfigStorage::getUShort(const char *ns, const char *key, uint16_t fallback) {
  Entry *e = findOrCreate(ns, key, false);
  return e ? (uint16_t)e->intVal : fallback;
}

void InMemoryConfigStorage::putUShort(const char *ns, const char *key, uint16_t val) {
  if (Entry *e = findOrCreate(ns, key, true)) e->intVal = val;
}

uint8_t InMemoryConfigStorage::getUChar(const char *ns, const char *key, uint8_t fallback) {
  Entry *e = findOrCreate(ns, key, false);
  return e ? (uint8_t)e->intVal : fallback;
}

void InMemoryConfigStorage::putUChar(const char *ns, const char *key, uint8_t val) {
  if (Entry *e = findOrCreate(ns, key, true)) e->intVal = val;
}

uint32_t InMemoryConfigStorage::getUInt(const char *ns, const char *key, uint32_t fallback) {
  Entry *e = findOrCreate(ns, key, false);
  return e ? e->intVal : fallback;
}

void InMemoryConfigStorage::putUInt(const char *ns, const char *key, uint32_t val) {
  if (Entry *e = findOrCreate(ns, key, true)) e->intVal = val;
}

float InMemoryConfigStorage::getFloat(const char *ns, const char *key, float fallback) {
  Entry *e = findOrCreate(ns, key, false);
  return e ? e->floatVal : fallback;
}

void InMemoryConfigStorage::putFloat(const char *ns, const char *key, float val) {
  if (Entry *e = findOrCreate(ns, key, true)) e->floatVal = val;
}

// ================================================================
// NvsConfigStorage (ESP32 Preferences)
// ================================================================

#ifdef ARDUINO
#include <Preferences.h>

void NvsConfigStorage::getString(const char *ns, const char *key, char *out, size_t outSize, const char *fallback) {
  Preferences prefs;
  prefs.begin(ns, true);
  String val = prefs.getString(key, fallback ? fallback : "");
  prefs.end();
  copyBounded(out, outSize, val.c_str());
}

void NvsConfigStorage::putString(const char *ns, const char *key, const char *val) {
  Preferences prefs;
  prefs.begin(ns, false);
  prefs.putString(key, val ? val : "");
  prefs.end();
}

uint16_t NvsConfigStorage::getUShort(const char *ns, const char *key, uint16_t fallback) {
  Preferences prefs;
  prefs.begin(ns, true);
  uint16_t v = prefs.getUShort(key, fallback);
  prefs.end();
  return v;
}

void NvsConfigStorage::putUShort(const char *ns, const char *key, uint16_t val) {
  Preferences prefs;
  prefs.begin(ns, false);
  prefs.putUShort(key, val);
  prefs.end();
}

uint8_t NvsConfigStorage::getUChar(const char *ns, const char *key, uint8_t fallback) {
  Preferences prefs;
  prefs.begin(ns, true);
  uint8_t v = prefs.getUChar(key, fallback);
  prefs.end();
  return v;
}

void NvsConfigStorage::putUChar(const char *ns, const char *key, uint8_t val) {
  Preferences prefs;
  prefs.begin(ns, false);
  prefs.putUChar(key, val);
  prefs.end();
}

uint32_t NvsConfigStorage::getUInt(const char *ns, const char *key, uint32_t fallback) {
  Preferences prefs;
  prefs.begin(ns, true);
  uint32_t v = prefs.getUInt(key, fallback);
  prefs.end();
  return v;
}

void NvsConfigStorage::putUInt(const char *ns, const char *key, uint32_t val) {
  Preferences prefs;
  prefs.begin(ns, false);
  prefs.putUInt(key, val);
  prefs.end();
}

float NvsConfigStorage::getFloat(const char *ns, const char *key, float fallback) {
  Preferences prefs;
  prefs.begin(ns, true);
  float v = prefs.getFloat(key, fallback);
  prefs.end();
  return v;
}

void NvsConfigStorage::putFloat(const char *ns, const char *key, float val) {
  Preferences prefs;
  prefs.begin(ns, false);
  prefs.putFloat(key, val);
  prefs.end();
}
#endif

// ================================================================
// DeviceConfigStore
// ================================================================

void DeviceConfigStore::load(const DeviceConfigDefaults &defaults) {
  _storage.getString("chint_cfg", "ssid",      _cfg.wifiSsid,   sizeof(_cfg.wifiSsid),   defaults.wifiSsid);
  _storage.getString("chint_cfg", "pass",      _cfg.wifiPass,   sizeof(_cfg.wifiPass),   defaults.wifiPass);
  _storage.getString("chint_cfg", "mqtt_ip",   _cfg.mqttBroker, sizeof(_cfg.mqttBroker), defaults.mqttBroker);
  _cfg.mqttPort = _storage.getUShort("chint_cfg", "mqtt_port", defaults.mqttPort);
  _storage.getString("chint_cfg", "mqtt_user", _cfg.mqttUser,   sizeof(_cfg.mqttUser),   defaults.mqttUser);
  _storage.getString("chint_cfg", "mqtt_pass", _cfg.mqttPass,   sizeof(_cfg.mqttPass),   defaults.mqttPass);

  uint8_t savedSlave = _storage.getUChar("chint", "slave_id", defaults.slaveId);
  _cfg.slaveId = (savedSlave >= 1 && savedSlave <= 247) ? savedSlave : defaults.slaveId;

  _cfg.dailyDayKey  = _storage.getUInt("chint_daily", "day_key", 0);
  _cfg.dailyImpBase = _storage.getFloat("chint_daily", "imp_base", 0.0f);
  _cfg.dailyExpBase = _storage.getFloat("chint_daily", "exp_base", 0.0f);
}

bool DeviceConfigStore::saveSetup(const char *ssid,
                                  const char *pass,
                                  const char *mqttIp,
                                  uint16_t mqttPort,
                                  const char *mqttUser,
                                  const char *mqttPass) {
  if (!ssid || ssid[0] == '\0') return false;

  copyBounded(_cfg.wifiSsid, sizeof(_cfg.wifiSsid), ssid);
  _storage.putString("chint_cfg", "ssid", _cfg.wifiSsid);

  if (pass) {
    copyBounded(_cfg.wifiPass, sizeof(_cfg.wifiPass), pass);
    _storage.putString("chint_cfg", "pass", _cfg.wifiPass);
  }
  if (mqttIp) {
    copyBounded(_cfg.mqttBroker, sizeof(_cfg.mqttBroker), mqttIp);
    _storage.putString("chint_cfg", "mqtt_ip", _cfg.mqttBroker);
  }
  if (mqttPort > 0) {
    _cfg.mqttPort = mqttPort;
    _storage.putUShort("chint_cfg", "mqtt_port", _cfg.mqttPort);
  }
  if (mqttUser) {
    copyBounded(_cfg.mqttUser, sizeof(_cfg.mqttUser), mqttUser);
    _storage.putString("chint_cfg", "mqtt_user", _cfg.mqttUser);
  }
  if (mqttPass) {
    copyBounded(_cfg.mqttPass, sizeof(_cfg.mqttPass), mqttPass);
    _storage.putString("chint_cfg", "mqtt_pass", _cfg.mqttPass);
  }
  return true;
}

void DeviceConfigStore::clearWifi() {
  _cfg.wifiSsid[0] = '\0';
  _storage.putString("chint_cfg", "ssid", "");
}

bool DeviceConfigStore::setSlaveId(uint8_t slaveId) {
  if (slaveId < 1 || slaveId > 247) return false;
  _cfg.slaveId = slaveId;
  _storage.putUChar("chint", "slave_id", slaveId);
  return true;
}

void DeviceConfigStore::saveDailyBaseline(uint32_t dayKey, float impBase, float expBase) {
  _cfg.dailyDayKey = dayKey;
  _cfg.dailyImpBase = impBase;
  _cfg.dailyExpBase = expBase;
  _storage.putUInt("chint_daily", "day_key", dayKey);
  _storage.putFloat("chint_daily", "imp_base", impBase);
  _storage.putFloat("chint_daily", "exp_base", expBase);
}
