#include "em24_register_map.h"
#include <cstring>

static inline uint16_t encodeS32Low(float scaled) {
  int32_t val = (int32_t)(scaled + (scaled >= 0.0f ? 0.5f : -0.5f));
  return (uint16_t)(val & 0xFFFF);
}

static inline uint16_t encodeS32High(float scaled) {
  int32_t val = (int32_t)(scaled + (scaled >= 0.0f ? 0.5f : -0.5f));
  return (uint16_t)((val >> 16) & 0xFFFF);
}

size_t Em24RegisterMap::writeException(const uint8_t *mbapHeader,
                                       uint8_t unitId,
                                       uint8_t fc,
                                       uint8_t exceptionCode,
                                       uint8_t *respAdu,
                                       size_t maxRespLen) {
  if (maxRespLen < 9) return 0;
  respAdu[0] = mbapHeader[0];
  respAdu[1] = mbapHeader[1];
  respAdu[2] = 0;
  respAdu[3] = 0;
  respAdu[4] = 0;
  respAdu[5] = 3;
  respAdu[6] = unitId;
  respAdu[7] = (uint8_t)(fc | 0x80);
  respAdu[8] = exceptionCode;
  return 9;
}

size_t Em24RegisterMap::processAdu(const uint8_t *reqAdu,
                                   size_t reqLen,
                                   const ChintTelemetry &telemetry,
                                   const ModbusMasterStats &stats,
                                   uint32_t nowMs,
                                   uint8_t *respAdu,
                                   size_t maxRespLen,
                                   Em24QueryInfo *outInfo) {
  if (!reqAdu || !respAdu || reqLen < 8) return 0;

  uint16_t proto = ((uint16_t)reqAdu[2] << 8) | reqAdu[3];
  uint16_t pduLen = ((uint16_t)reqAdu[4] << 8) | reqAdu[5];
  if (proto != 0 || pduLen < 2 || pduLen > 256 || reqLen < (size_t)(6 + pduLen)) {
    return 0;
  }

  const uint8_t *pdu = reqAdu + 6;
  uint8_t unitId = pdu[0];
  uint8_t fc = pdu[1];

  if (outInfo) {
    outInfo->fc = fc;
    outInfo->startAddr = 0;
    outInfo->regCount = 0;
    outInfo->counted = true;
  }

  if (fc == 0x03 || fc == 0x04) {
    if (pduLen < 6) {
      if (outInfo) outInfo->counted = false;
      return 0;
    }
    uint16_t startAddr = ((uint16_t)pdu[2] << 8) | pdu[3];
    uint16_t regCount = ((uint16_t)pdu[4] << 8) | pdu[5];

    if (outInfo) {
      outInfo->startAddr = startAddr;
      outInfo->regCount = regCount;
    }

    if (regCount < 1 || regCount > 125) {
      return writeException(reqAdu, unitId, fc, 0x03, respAdu, maxRespLen);
    }

    // Do not serve 0.0 kWh before the first valid Chint 0x4000 read, and return Exception 0x0B
    // on measurement registers when the Chint RS-485 link is offline/stale so Victron ESS
    // detects "Grid meter lost" instead of assuming 0 W. (Keep Model ID 0x000B probing working.)
    uint16_t endAddr = (uint16_t)(startAddr + regCount - 1);
    bool touchesEnergy = (endAddr >= 0x0034 && startAddr <= 0x0035) ||
                         (endAddr >= 0x0040 && startAddr <= 0x004F);
    bool touchesMeasurements = (startAddr <= 0x004F) &&
                               !(startAddr == 0x000B && regCount == 1);
    bool meterStale = (!stats.meter_online || (nowMs - telemetry.last_update > STALE_TIMEOUT_MS));

    if ((touchesEnergy && !telemetry.energy_valid) || (touchesMeasurements && meterStale)) {
      return writeException(reqAdu, unitId, fc, 0x0B, respAdu, maxRespLen);
    }

    uint16_t byteCount = (uint16_t)(regCount * 2);
    uint16_t respPduLen = (uint16_t)(3 + byteCount);
    size_t totalLen = (size_t)(6 + respPduLen);
    if (maxRespLen < totalLen) return 0;

    respAdu[0] = reqAdu[0];
    respAdu[1] = reqAdu[1];
    respAdu[2] = 0;
    respAdu[3] = 0;
    respAdu[4] = (uint8_t)((respPduLen >> 8) & 0xFF);
    respAdu[5] = (uint8_t)(respPduLen & 0xFF);
    respAdu[6] = unitId;
    respAdu[7] = fc;
    respAdu[8] = (uint8_t)byteCount;

    for (uint16_t i = 0; i < regCount; i++) {
      uint16_t val = getRegister((uint16_t)(startAddr + i), telemetry, stats, nowMs);
      respAdu[9 + i * 2] = (uint8_t)((val >> 8) & 0xFF);
      respAdu[9 + i * 2 + 1] = (uint8_t)(val & 0xFF);
    }
    return totalLen;
  }

  if (fc == 0x06) {
    if (pduLen < 6 || maxRespLen < 12) {
      if (outInfo) outInfo->counted = false;
      return 0;
    }
    uint16_t addr = ((uint16_t)pdu[2] << 8) | pdu[3];
    uint16_t val = ((uint16_t)pdu[4] << 8) | pdu[5];
    if (outInfo) {
      outInfo->startAddr = addr;
      outInfo->regCount = 1;
    }
    setRegister(addr, val);

    memcpy(respAdu, reqAdu, 6);
    respAdu[4] = 0;
    respAdu[5] = 6;
    memcpy(respAdu + 6, pdu, 6);
    return 12;
  }

  if (fc == 0x10) {
    if (pduLen < 7 || maxRespLen < 12) {
      if (outInfo) outInfo->counted = false;
      return 0;
    }
    uint16_t startAddr = ((uint16_t)pdu[2] << 8) | pdu[3];
    uint16_t regCount = ((uint16_t)pdu[4] << 8) | pdu[5];
    uint8_t byteCount = pdu[6];
    if (outInfo) {
      outInfo->startAddr = startAddr;
      outInfo->regCount = regCount;
    }

    if (pduLen >= (size_t)(7 + byteCount) && byteCount >= (size_t)(regCount * 2)) {
      for (uint16_t i = 0; i < regCount; i++) {
        uint16_t val = ((uint16_t)pdu[7 + i * 2] << 8) | pdu[7 + i * 2 + 1];
        setRegister((uint16_t)(startAddr + i), val);
      }
    }

    respAdu[0] = reqAdu[0];
    respAdu[1] = reqAdu[1];
    respAdu[2] = 0;
    respAdu[3] = 0;
    respAdu[4] = 0;
    respAdu[5] = 6;
    respAdu[6] = unitId;
    respAdu[7] = 0x10;
    respAdu[8] = (uint8_t)((startAddr >> 8) & 0xFF);
    respAdu[9] = (uint8_t)(startAddr & 0xFF);
    respAdu[10] = (uint8_t)((regCount >> 8) & 0xFF);
    respAdu[11] = (uint8_t)(regCount & 0xFF);
    return 12;
  }

  return writeException(reqAdu, unitId, fc, 0x01, respAdu, maxRespLen);
}

void Em24RegisterMap::setRegister(uint16_t address, uint16_t value) {
  if (address == 0xA000) {
    _appMode = value;
  } else if (address == 0x1002) {
    _phaseConfig = value;
  }
}

uint16_t Em24RegisterMap::getRegister(uint16_t address,
                                      const ChintTelemetry &t,
                                      const ModbusMasterStats &stats,
                                      uint32_t nowMs) const {
  bool isStale = (!stats.meter_online || (nowMs - t.last_update > STALE_TIMEOUT_MS));
  float v = isStale ? 230.0f : t.voltage;
  float a = isStale ? 0.0f : t.current;
  float w = isStale ? 0.0f : t.active_power;
  float va = isStale ? 0.0f : t.apparent_power;
  float var = isStale ? 0.0f : t.reactive_power;
  float pf = isStale ? 1.0f : t.power_factor;
  float freq = (t.frequency > 40.0f && t.frequency < 65.0f) ? t.frequency : 50.0f;
  float imp_kwh = t.import_kwh;
  float exp_kwh = t.export_kwh;

  switch (address) {
    // Phase L1, L2, L3 Voltages (0x0000 .. 0x0005) - Reg_s32l, Scale: 10 (0.1 V)
    case 0x0000: return encodeS32Low(v * 10.0f);
    case 0x0001: return encodeS32High(v * 10.0f);
    case 0x0002: case 0x0003:
    case 0x0004: case 0x0005:
      return 0;

    // Carlo Gavazzi Model Identification (0x000B): 1648 = EM24DINAV23XE1X
    case 0x000B:
      return 1648;

    // Phase Currents (0x000C .. 0x0011) - Reg_s32l, Scale: 1000 (1 mA)
    case 0x000C: return encodeS32Low(a * 1000.0f);
    case 0x000D: return encodeS32High(a * 1000.0f);
    case 0x000E: case 0x000F:
    case 0x0010: case 0x0011:
      return 0;

    // Phase Active Power (0x0012 .. 0x0017) - Reg_s32l, Scale: 10 (0.1 W)
    case 0x0012: return encodeS32Low(w * 10.0f);
    case 0x0013: return encodeS32High(w * 10.0f);
    case 0x0014: case 0x0015:
    case 0x0016: case 0x0017:
      return 0;

    // Apparent Power (0x0018 .. 0x001D) - Reg_s32l, Scale: 10 (0.1 VA)
    case 0x0018: return encodeS32Low(va * 10.0f);
    case 0x0019: return encodeS32High(va * 10.0f);

    // Reactive Power (0x001E .. 0x0023) - Reg_s32l, Scale: 10 (0.1 VAR)
    case 0x001E: return encodeS32Low(var * 10.0f);
    case 0x001F: return encodeS32High(var * 10.0f);

    // Power Factor (0x0024) - Reg_s16, Scale: 1000 (-1000 to +1000)
    case 0x0024: {
      int16_t val = (int16_t)(pf * 1000.0f);
      return (uint16_t)val;
    }

    // Total Active Power (0x0028 .. 0x0029) - Reg_s32l, Scale: 10 (0.1 W)
    case 0x0028: return encodeS32Low(w * 10.0f);
    case 0x0029: return encodeS32High(w * 10.0f);

    // Phase Sequence (0x0032) - 0: Direct
    case 0x0032: return 0x0000;

    // Grid Frequency (0x0033) - Reg_u16, Scale: 10 (0.1 Hz)
    case 0x0033: {
      uint16_t hz = (uint16_t)(freq * 10.0f + 0.5f);
      return (hz > 0) ? hz : 500;
    }

    // Total Active Forward Energy (0x0034 .. 0x0035) - Reg_s32l, Scale: 10 (0.1 kWh)
    case 0x0034: return encodeS32Low(imp_kwh * 10.0f);
    case 0x0035: return encodeS32High(imp_kwh * 10.0f);

    // Phase L1 Forward Active Energy (0x0040 .. 0x0041) - Reg_s32l, Scale: 10
    case 0x0040: return encodeS32Low(imp_kwh * 10.0f);
    case 0x0041: return encodeS32High(imp_kwh * 10.0f);
    case 0x0042: case 0x0043:
    case 0x0044: case 0x0045:
      return 0;

    // Total Active Reverse Energy (Export) (0x0046..0x0047 and 0x004E..0x004F)
    case 0x0046:
    case 0x004E: return encodeS32Low(exp_kwh * 10.0f);
    case 0x0047:
    case 0x004F: return encodeS32High(exp_kwh * 10.0f);

    // Hardware & Firmware Version (0x0302, 0x0304)
    case 0x0302: return 0x1000;
    case 0x0303: return 0x0000;
    case 0x0304: return 0x1000;

    // Phase Configuration (0x1002)
    case 0x1002: return _phaseConfig;

    // Serial Number (0x5000 .. 0x5006) - "CHINTDDSU666\0"
    case 0x5000: return ('C' << 8) | 'H';
    case 0x5001: return ('I' << 8) | 'N';
    case 0x5002: return ('T' << 8) | 'D';
    case 0x5003: return ('D' << 8) | 'S';
    case 0x5004: return ('U' << 8) | '6';
    case 0x5005: return ('6' << 8) | '6';
    case 0x5006: return 0;

    // Application Setting (0xA000) -> 7 (Application H)
    case 0xA000: return _appMode;

    // Selector Switch Position (0xA100) -> 3 (Locked)
    case 0xA100: return 3;

    default:
      return 0x0000;
  }
}
