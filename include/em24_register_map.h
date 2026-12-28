#pragma once

#include <cstddef>
#include <cstdint>
#include "chint_telemetry.h"

/**
 * @brief Metadata extracted from a processed Modbus TCP request ADU.
 */
struct Em24QueryInfo {
  uint8_t  fc = 0;
  uint16_t startAddr = 0;
  uint16_t regCount = 0;
  bool     counted = false;
};

/**
 * @brief Transport-agnostic Carlo Gavazzi EM24 register map & Modbus TCP ADU processor.
 *
 * Owns MBAP framing, Modbus exception policy, single staleness threshold,
 * and EM24 register encoding (model 1648, 1P measurements, Reg_s32l scaling).
 */
class Em24RegisterMap {
public:
  static constexpr uint32_t STALE_TIMEOUT_MS = 5000;

  Em24RegisterMap() = default;

  /**
   * @brief Process a complete Modbus TCP ADU (6-byte MBAP header + PDU) into respAdu.
   * @return Number of bytes written to respAdu, or 0 if the request is malformed.
   */
  size_t processAdu(const uint8_t *reqAdu,
                    size_t reqLen,
                    const ChintTelemetry &telemetry,
                    const ModbusMasterStats &stats,
                    uint32_t nowMs,
                    uint8_t *respAdu,
                    size_t maxRespLen,
                    Em24QueryInfo *outInfo = nullptr);

  uint16_t getRegister(uint16_t address,
                       const ChintTelemetry &telemetry,
                       const ModbusMasterStats &stats,
                       uint32_t nowMs) const;
  void setRegister(uint16_t address, uint16_t value);

  uint16_t getPhaseConfig() const { return _phaseConfig; }
  void     setPhaseConfig(uint16_t cfg) { _phaseConfig = cfg; }
  uint16_t getAppMode() const { return _appMode; }

private:
  uint16_t _phaseConfig = 3; // 0: 3P.n, 1: 3P.1, 2: 2P, 3: 1P, 4: 3P
  uint16_t _appMode = 7;     // 7 = Application H (Bidirectional standard)

  static size_t writeException(const uint8_t *mbapHeader,
                               uint8_t unitId,
                               uint8_t fc,
                               uint8_t exceptionCode,
                               uint8_t *respAdu,
                               size_t maxRespLen);
};
