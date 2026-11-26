# Carlo Gavazzi EM24 Ethernet Emulator (Chint DDSU666 → Victron GX)

ESP32 firmware that reads a physical **Chint DDSU666** energy meter over RS-485 Modbus RTU (~14.7 Hz) and emulates a **Carlo Gavazzi EM24 Ethernet (`EM24DINAV23XE1X`)** over **Modbus TCP (port 502)** for native discovery by **Victron Venus OS / Cerbo GX / MultiPlus-II GX**.

## Features

* **Dual-Core Architecture:**
  * **Core 1 (`modbusEngineTask`):** Dedicated real-time Modbus RTU master polling the physical Chint DDSU666 at 9600 8N1 (~14.7 Hz).
  * **Core 0:** Non-blocking Carlo Gavazzi EM24 Modbus TCP server (`:502`), Web Dashboard (`:80`), WebSocket telemetry stream (`:81`), and MQTT publisher.
* **Victron GX Native Discovery:** Implements Carlo Gavazzi EM24 Model ID `1648` (`0x0670`), phase configuration (`1P` / `3P`), live voltage, current, active/apparent/reactive power, frequency, and import/export energy accumulators.
* **Home Assistant MQTT Auto-Discovery:** Publishes grid telemetry (rounded to 2 decimal places with `suggested_display_precision`), daily import/export kWh (NTP midnight rollover + NVS persistence), and Modbus/Victron diagnostics every 2 seconds (with immediate push on `>100 W` power spikes).
* **Embedded Web Dashboard & OTA:** Real-time Alpine.js UI at `http://chint-reader.local`, `/health` JSON diagnostics, and wireless OTA firmware updates at `/update`.

## Supported Hardware

| Board | TX | RX | DE/RE | Extra |
| :--- | :--- | :--- | :--- | :--- |
| **LilyGO T-CAN485** (Default) | GPIO22 | GPIO21 | GPIO17 | 5V EN: GPIO16, Chip EN: GPIO19 |
| **Seeed XIAO ESP32-S3 + RS485** | GPIO5 | GPIO6 | GPIO3 | Status LED: GPIO21 |

## Setup & Flashing

1. Copy `include/secrets.h.example` to `include/secrets.h` and configure your Wi-Fi and MQTT broker credentials.
2. Build and flash via PlatformIO:

```bash
# USB Flash (LilyGO T-CAN485)
pio run -e lilygo-t-can485 -t upload

# Wireless OTA
pio run -e lilygo-t-can485-ota -t upload

# Seeed XIAO ESP32-S3
pio run -e xiao-esp32-s3 -t upload
```
