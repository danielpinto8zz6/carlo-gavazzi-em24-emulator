#include "carlo_gavazzi_server.h"

CarloGavazziServer::CarloGavazziServer(IChintMeterReader &reader, uint16_t port)
  : _reader(reader),
    _port(port),
    _server(port),
    _activeClients(0),
    _queryCount(0),
    _lastClientIP(""),
    _lastQueryTime(0),
    _lastFC(0),
    _lastAddr(0),
    _lastQty(0),
    _phaseConfig(3), // Default: 3 = 1P (Single Phase for Chint DDSU666)
    _appMode(7)      // Default: 7 = Application H (Bidirectional standard)
{}

void CarloGavazziServer::begin() {
  _server.begin(_port);
  Serial.printf("[Victron EM24 Modbus TCP] Server active on port %u\n", _port);
}

void CarloGavazziServer::loop() {
  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  // Accept pending incoming connections (poll non-blocking socket directly)
  WiFiClient newClient = _server.available();
  if (newClient) {
    bool accepted = false;
    for (uint8_t i = 0; i < MODBUS_TCP_MAX_CLIENTS; i++) {
      if (!_clients[i] || !_clients[i].connected()) {
        _clients[i] = newClient;
        _clients[i].setNoDelay(true); // Disable Nagle algorithm for low latency (<5ms)
        accepted = true;
        Serial.printf("[Modbus TCP] Victron / Client connected from %s (slot %u)\n",
                      newClient.remoteIP().toString().c_str(), i);
        break;
      }
    }
    if (!accepted) {
      Serial.printf("[Modbus TCP] Max clients reached (%u), rejecting %s\n",
                    MODBUS_TCP_MAX_CLIENTS, newClient.remoteIP().toString().c_str());
      newClient.stop();
    }
  }

  uint8_t active = 0;
  // Service all connected clients
  for (uint8_t i = 0; i < MODBUS_TCP_MAX_CLIENTS; i++) {
    if (_clients[i]) {
      if (_clients[i].connected()) {
        active++;
        uint8_t passes = 0;
        // Standard Modbus TCP request (MBAP header 6B + Unit 1B + FC 1B + Addr 2B + Qty 2B) = 12 bytes minimum
        while (_clients[i].available() >= 12 && passes < 6) {
          handleClient(_clients[i]);
          passes++;
        }
      } else {
        _clients[i].stop();
      }
    }
  }
  _activeClients = active;
}

void CarloGavazziServer::handleClient(WiFiClient &client) {
  // Read MBAP Header (6 bytes: Transaction ID [2], Protocol ID [2], Length [2])
  uint8_t header[6];
  if (client.readBytes(header, 6) != 6) {
    return;
  }

  uint16_t proto = ((uint16_t)header[2] << 8) | header[3];
  uint16_t len   = ((uint16_t)header[4] << 8) | header[5];

  // Protocol ID must be 0 for standard Modbus TCP
  if (proto != 0 || len < 2 || len > 256) {
    while (client.available()) client.read();
    return;
  }

  // Wait for the full PDU to arrive (up to 50ms timeout)
  uint32_t startWait = millis();
  while (client.available() < len && (millis() - startWait < 50)) {
    delay(1);
  }

  if (client.available() < len) {
    while (client.available()) client.read();
    return;
  }

  uint8_t pdu[256];
  if (client.readBytes(pdu, len) != len) {
    return;
  }

  uint8_t unitId = pdu[0];
  uint8_t fc     = pdu[1];

  _queryCount++;
  _lastClientIP  = client.remoteIP().toString();
  _lastQueryTime = millis();
  _lastFC        = fc;

  ChintTelemetry t = _reader.getTelemetry();
  ModbusMasterStats stats = _reader.getStats();

  // Function Code 0x03 (Read Holding Registers) & 0x04 (Read Input Registers)
  if (fc == 0x03 || fc == 0x04) {
    if (len < 6) return;
    uint16_t startAddr = ((uint16_t)pdu[2] << 8) | pdu[3];
    uint16_t regCount  = ((uint16_t)pdu[4] << 8) | pdu[5];

    _lastAddr = startAddr;
    _lastQty  = regCount;

    Serial.printf("[Modbus TCP] FC=0x%02X Addr=0x%04X (%u) Qty=%u Unit=%u from %s\n",
                  fc, startAddr, startAddr, regCount, unitId, _lastClientIP.c_str());

    if (regCount < 1 || regCount > 125) {
      // Modbus Exception 0x03: Illegal Data Value
      uint8_t resp[9];
      resp[0] = header[0]; resp[1] = header[1];
      resp[2] = 0; resp[3] = 0;
      resp[4] = 0; resp[5] = 3; // Length
      resp[6] = unitId;
      resp[7] = fc | 0x80;
      resp[8] = 0x03;
      client.write(resp, 9);
      return;
    }

    // Do not serve 0.0 kWh before the first valid Chint 0x4000 read, and return Exception 0x0B
    // on measurement registers when the Chint RS-485 link is offline/stale so Victron ESS
    // detects "Grid meter lost" instead of assuming 0 W. (Keep Model ID 0x000B probing working.)
    uint16_t endAddr = startAddr + regCount - 1;
    bool touchesEnergy = (endAddr >= 0x0034 && startAddr <= 0x0035) ||
                         (endAddr >= 0x0040 && startAddr <= 0x004F);
    bool touchesMeasurements = (startAddr <= 0x004F) &&
                               !(startAddr == 0x000B && regCount == 1);
    bool meterStale = (!stats.meter_online || (millis() - t.last_update > 5000));
    if ((touchesEnergy && !t.energy_valid) || (touchesMeasurements && meterStale)) {
      uint8_t resp[9];
      resp[0] = header[0]; resp[1] = header[1];
      resp[2] = 0; resp[3] = 0;
      resp[4] = 0; resp[5] = 3;
      resp[6] = unitId;
      resp[7] = fc | 0x80;
      resp[8] = 0x0B; // Gateway Target Device Failed to Respond
      client.write(resp, 9);
      return;
    }

    uint16_t byteCount = regCount * 2;
    uint16_t respPduLen = 3 + byteCount; // Unit ID + FC + ByteCount + Data
    uint8_t resp[260];

    resp[0] = header[0]; resp[1] = header[1]; // Transaction ID
    resp[2] = 0; resp[3] = 0;                 // Protocol ID
    resp[4] = (uint8_t)((respPduLen >> 8) & 0xFF);
    resp[5] = (uint8_t)(respPduLen & 0xFF);
    resp[6] = unitId;
    resp[7] = fc;
    resp[8] = (uint8_t)byteCount;

    for (uint16_t i = 0; i < regCount; i++) {
      uint16_t addr = startAddr + i;
      uint16_t val = getRegister(addr, t, stats);
      resp[9 + i * 2]     = (uint8_t)((val >> 8) & 0xFF);
      resp[9 + i * 2 + 1] = (uint8_t)(val & 0xFF);
    }

    client.write(resp, 6 + respPduLen);

  } else if (fc == 0x06) {
    // Function Code 0x06: Write Single Register (e.g., AppMode or PhaseConfig)
    if (len < 6) return;
    uint16_t addr = ((uint16_t)pdu[2] << 8) | pdu[3];
    uint16_t val  = ((uint16_t)pdu[4] << 8) | pdu[5];

    setRegister(addr, val);

    // Standard echo response
    uint8_t resp[12];
    memcpy(resp, header, 6);
    resp[4] = 0; resp[5] = 6;
    memcpy(resp + 6, pdu, 6);
    client.write(resp, 12);

  } else if (fc == 0x10) {
    // Function Code 0x10: Write Multiple Registers
    if (len < 7) return;
    uint16_t startAddr = ((uint16_t)pdu[2] << 8) | pdu[3];
    uint16_t regCount  = ((uint16_t)pdu[4] << 8) | pdu[5];
    uint8_t byteCount  = pdu[6];

    if (len >= (size_t)(7 + byteCount)) {
      for (uint16_t i = 0; i < regCount; i++) {
        uint16_t addr = startAddr + i;
        uint16_t val = ((uint16_t)pdu[7 + i * 2] << 8) | pdu[7 + i * 2 + 1];
        setRegister(addr, val);
      }
    }

    uint8_t resp[12];
    resp[0] = header[0]; resp[1] = header[1];
    resp[2] = 0; resp[3] = 0;
    resp[4] = 0; resp[5] = 6;
    resp[6] = unitId;
    resp[7] = 0x10;
    resp[8] = (uint8_t)((startAddr >> 8) & 0xFF);
    resp[9] = (uint8_t)(startAddr & 0xFF);
    resp[10] = (uint8_t)((regCount >> 8) & 0xFF);
    resp[11] = (uint8_t)(regCount & 0xFF);
    client.write(resp, 12);

  } else {
    // Modbus Exception 0x01: Illegal Function
    uint8_t resp[9];
    resp[0] = header[0]; resp[1] = header[1];
    resp[2] = 0; resp[3] = 0;
    resp[4] = 0; resp[5] = 3;
    resp[6] = unitId;
    resp[7] = fc | 0x80;
    resp[8] = 0x01;
    client.write(resp, 9);
  }
}

void CarloGavazziServer::setRegister(uint16_t address, uint16_t value) {
  if (address == 0xA000) {
    _appMode = value;
    Serial.printf("[Modbus TCP] Victron set Application Mode: %u\n", value);
  } else if (address == 0x1002) {
    _phaseConfig = value;
    Serial.printf("[Modbus TCP] Victron set Phase Config: %u\n", value);
  }
}

uint16_t CarloGavazziServer::getRegister(uint16_t address, const ChintTelemetry &t, const ModbusMasterStats &stats) {
  // If telemetry is stale or meter offline, report safe neutral baseline
  bool isStale = (!stats.meter_online || (millis() - t.last_update > 4000));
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
    // --------------------------------------------------------------------
    // Phase L1, L2, L3 Voltages (0x0000 .. 0x0005)
    // Format: Reg_s32l (Little-Endian words), Scale: 10 (0.1 V)
    // --------------------------------------------------------------------
    case 0x0000: { // L1 Voltage Low Word
      int32_t val = (int32_t)(v * 10.0f + 0.5f);
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x0001: { // L1 Voltage High Word
      int32_t val = (int32_t)(v * 10.0f + 0.5f);
      return (uint16_t)((val >> 16) & 0xFFFF);
    }
    case 0x0002: case 0x0003: // L2 Voltage (0 on 1P)
    case 0x0004: case 0x0005: // L3 Voltage (0 on 1P)
      return 0;

    // --------------------------------------------------------------------
    // Carlo Gavazzi Model Identification (0x000B = 11)
    // Victron checks this register during Modbus probe.
    // 1648 = 0x0670 -> EM24DINAV23XE1X (Carlo Gavazzi EM24 Ethernet)
    // --------------------------------------------------------------------
    case 0x000B:
      return 1648;

    // --------------------------------------------------------------------
    // Phase Currents (0x000C .. 0x0011)
    // Format: Reg_s32l, Scale: 1000 (1 mA = 0.001 A)
    // --------------------------------------------------------------------
    case 0x000C: { // L1 Current Low Word
      int32_t val = (int32_t)(a * 1000.0f + 0.5f);
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x000D: { // L1 Current High Word
      int32_t val = (int32_t)(a * 1000.0f + 0.5f);
      return (uint16_t)((val >> 16) & 0xFFFF);
    }
    case 0x000E: case 0x000F: // L2 Current (0 on 1P)
    case 0x0010: case 0x0011: // L3 Current (0 on 1P)
      return 0;

    // --------------------------------------------------------------------
    // Phase Active Power (0x0012 .. 0x0017)
    // Format: Reg_s32l, Scale: 10 (0.1 W)
    // Sign: Positive (+) = Import from Grid, Negative (-) = Export to Grid
    // --------------------------------------------------------------------
    case 0x0012: { // L1 Active Power Low Word
      int32_t val = (int32_t)(w * 10.0f + (w >= 0 ? 0.5f : -0.5f));
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x0013: { // L1 Active Power High Word
      int32_t val = (int32_t)(w * 10.0f + (w >= 0 ? 0.5f : -0.5f));
      return (uint16_t)((val >> 16) & 0xFFFF);
    }
    case 0x0014: case 0x0015: // L2 Active Power (0 on 1P)
    case 0x0016: case 0x0017: // L3 Active Power (0 on 1P)
      return 0;

    // --------------------------------------------------------------------
    // Apparent Power (0x0018 .. 0x001D) - Reg_s32l, Scale: 10 (0.1 VA)
    // --------------------------------------------------------------------
    case 0x0018: {
      int32_t val = (int32_t)(va * 10.0f + 0.5f);
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x0019: {
      int32_t val = (int32_t)(va * 10.0f + 0.5f);
      return (uint16_t)((val >> 16) & 0xFFFF);
    }

    // --------------------------------------------------------------------
    // Reactive Power (0x001E .. 0x0023) - Reg_s32l, Scale: 10 (0.1 VAR)
    // --------------------------------------------------------------------
    case 0x001E: {
      int32_t val = (int32_t)(var * 10.0f + (var >= 0 ? 0.5f : -0.5f));
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x001F: {
      int32_t val = (int32_t)(var * 10.0f + (var >= 0 ? 0.5f : -0.5f));
      return (uint16_t)((val >> 16) & 0xFFFF);
    }

    // --------------------------------------------------------------------
    // Power Factor (0x0024) - Reg_s16, Scale: 1000 (-1000 to +1000)
    // --------------------------------------------------------------------
    case 0x0024: {
      int16_t val = (int16_t)(pf * 1000.0f);
      return (uint16_t)val;
    }

    // --------------------------------------------------------------------
    // Total Active Power (0x0028 .. 0x0029) - Reg_s32l, Scale: 10 (0.1 W)
    // --------------------------------------------------------------------
    case 0x0028: { // Total Active Power Low Word
      int32_t val = (int32_t)(w * 10.0f + (w >= 0 ? 0.5f : -0.5f));
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x0029: { // Total Active Power High Word
      int32_t val = (int32_t)(w * 10.0f + (w >= 0 ? 0.5f : -0.5f));
      return (uint16_t)((val >> 16) & 0xFFFF);
    }

    // --------------------------------------------------------------------
    // Phase Sequence (0x0032) - 0: Direct, 0xFFFF: Reverse
    // --------------------------------------------------------------------
    case 0x0032: return 0x0000;

    // --------------------------------------------------------------------
    // Grid Frequency (0x0033) - Reg_u16, Scale: 10 (0.1 Hz) -> 500 = 50.0 Hz
    // --------------------------------------------------------------------
    case 0x0033: {
      uint16_t hz = (uint16_t)(freq * 10.0f + 0.5f);
      return (hz > 0) ? hz : 500;
    }

    // --------------------------------------------------------------------
    // Total Active Forward Energy (0x0034 .. 0x0035) - Reg_s32l, Scale: 10 (0.1 kWh)
    // --------------------------------------------------------------------
    case 0x0034: {
      int32_t val = (int32_t)(imp_kwh * 10.0f + 0.5f);
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x0035: {
      int32_t val = (int32_t)(imp_kwh * 10.0f + 0.5f);
      return (uint16_t)((val >> 16) & 0xFFFF);
    }

    // --------------------------------------------------------------------
    // Phase L1 Forward Active Energy (0x0040 .. 0x0041) - Reg_s32l, Scale: 10
    // --------------------------------------------------------------------
    case 0x0040: {
      int32_t val = (int32_t)(imp_kwh * 10.0f + 0.5f);
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x0041: {
      int32_t val = (int32_t)(imp_kwh * 10.0f + 0.5f);
      return (uint16_t)((val >> 16) & 0xFFFF);
    }
    case 0x0042: case 0x0043: // L2 Forward Energy (0 on 1P)
    case 0x0044: case 0x0045: // L3 Forward Energy (0 on 1P)
      return 0;

    // --------------------------------------------------------------------
    // Total Active Reverse Energy (Export) (0x0046..0x0047 and 0x004E..0x004F)
    // --------------------------------------------------------------------
    case 0x0046:
    case 0x004E: {
      int32_t val = (int32_t)(exp_kwh * 10.0f + 0.5f);
      return (uint16_t)(val & 0xFFFF);
    }
    case 0x0047:
    case 0x004F: {
      int32_t val = (int32_t)(exp_kwh * 10.0f + 0.5f);
      return (uint16_t)((val >> 16) & 0xFFFF);
    }

    // --------------------------------------------------------------------
    // Hardware & Firmware Version (0x0302, 0x0304)
    // Victron Reg_ver decodes %d.%d.%d -> 0x1000 = "1.0.0"
    // --------------------------------------------------------------------
    case 0x0302: return 0x1000; // HW Version 1.0.0
    case 0x0303: return 0x0000; // Reserved
    case 0x0304: return 0x1000; // FW Version 1.0.0

    // --------------------------------------------------------------------
    // Phase Configuration (0x1002) - 0: 3P.n, 1: 3P.1, 2: 2P, 3: 1P, 4: 3P
    // --------------------------------------------------------------------
    case 0x1002: return _phaseConfig;

    // --------------------------------------------------------------------
    // Serial Number (0x5000 .. 0x5006) - 7 registers ASCII text (Big-Endian)
    // "CHINTDDSU666\0" (MUST contain only [A-Za-z0-9_] for D-Bus object path)
    // --------------------------------------------------------------------
    case 0x5000: return ('C' << 8) | 'H';
    case 0x5001: return ('I' << 8) | 'N';
    case 0x5002: return ('T' << 8) | 'D';
    case 0x5003: return ('D' << 8) | 'S';
    case 0x5004: return ('U' << 8) | '6';
    case 0x5005: return ('6' << 8) | '6';
    case 0x5006: return 0;

    // --------------------------------------------------------------------
    // Application Setting (0xA000 = 40960) -> 7 (Application H)
    // --------------------------------------------------------------------
    case 0xA000: return _appMode;

    // --------------------------------------------------------------------
    // Selector Switch Position (0xA100 = 41216)
    // 0: kVARh, 1: 2, 2: 1, 3: Locked (Normal running state for Victron)
    // --------------------------------------------------------------------
    case 0xA100: return 3;

    default:
      return 0x0000;
  }
}
