# JalDoot: Hyperlocal Flood Early-Warning System

A low-cost LoRa-based hyperlocal flood monitoring and early-warning prototype built to alert housing societies and nearby communities before rising drain/road water enters residential premises.

> **Academic Project:** B.E. Electronics & Computer Science Engineering (SE, Sem III) · AY 2026–27 · Group 12 · TSDCEM (University of Mumbai)

---

## Overview

In many flood-prone neighbourhoods, residents learn about rising water late through informal WhatsApp messages or watchmen, while commercial IoT systems rely on recurring cellular/cloud subscriptions. **JalDoot** monitors water level contact-free using a waterproof ultrasonic probe and transmits readings over **433 MHz LoRa** to a gateway unit that drives local status LEDs, an audible buzzer, an optional relay output, and **Telegram Bot** alerts.

### Key Features
- **Contact-Free Ultrasonic Sensing:** Uses an **SR04M-2** waterproof ultrasonic sensor (`25–450 cm` valid range) taking the median of 5 pings every `2 s` and computing water rise rate (`cm/min`).
- **433 MHz LoRa Link:** Transmits compact packets from the sensor node to the gateway with CRC enabled (`LORA_SYNC_WORD = 0x34`).
- **Multi-Level Alert Logic:** Distinguishes `GREEN / SAFE`, `YELLOW / WATCH`, `RED / DANGER`, and `FAULT / NODE LOST` based on both absolute water level and rise rate.
- **Fault & Node-Loss Safety:** Flags `FAULT` after 3 consecutive invalid sensor readings or a `15 s` node timeout, and latches `RED` if the node drops out during an active danger state.
- **Telegram Notifications:** Sends state-change alerts and `5 min` `RED` reminders over Wi-Fi via the Telegram Bot API.

---

## System Architecture

```text
[SR04M-2 Ultrasonic] ──► [Node: ESP32 + Ra-02 SX1278]
                                │
                         LoRa 433 MHz
               JD,<id>,<seq>,<dist_cm>,<rate>,<OK|FAULT>
                                │
                                ▼
                     [Gateway: ESP32 + Ra-02 SX1278]
                        ├──► Status LEDs (Green / Yellow / Red)
                        ├──► Buzzer (pulsed on RED)
                        ├──► Optional Relay (GPIO25, disabled by default)
                        └──► Wi-Fi ──► Telegram Bot Alerts
```

### LoRa Packet Format
```text
JD,<node_id>,<sequence>,<distance_cm>,<rise_cm_per_min>,<OK|FAULT>
```

### Default Alert Thresholds (`jaldoot_gateway.ino`)
| Parameter | Default Value | Description |
| --- | --- | --- |
| `BASELINE_CM` | `200.0 cm` | Sensor-to-ground distance when channel is empty |
| `YELLOW_LEVEL_CM` | `80.0 cm` | Water height above baseline for `YELLOW / WATCH` |
| `RED_LEVEL_CM` | `120.0 cm` | Water height above baseline for `RED / DANGER` |
| `YELLOW_RISE_CM_PER_MIN` | `5.0 cm/min` | Rise rate trigger for `YELLOW / WATCH` |
| `RED_RISE_CM_PER_MIN` | `10.0 cm/min` | Rise rate trigger for `RED / DANGER` |
| `NODE_LOST_TIMEOUT_MS` | `15000 ms` | Timeout before flagging `FAULT / NODE LOST` |

---

## Hardware & Pin Mapping

> **Hardware Safety Rules**
> 1. Always attach the 433 MHz antenna before powering an SX1278 (Ra-02) module.
> 2. Power the SX1278 from **3.3 V only** — never connect it to 5 V.
> 3. The SR04M-2 `TX` (ECHO) pin outputs **5 V**; step it down with a **10 kΩ / 20 kΩ voltage divider** before connecting to ESP32 `GPIO34`.

### Sensor Node (`Jaldoot-Claude-new/jaldoot_node/jaldoot_node.ino`)
| Module | Pin | ESP32 DevKit V1 GPIO | Notes |
| --- | --- | --- | --- |
| Ra-02 SX1278 | `VCC` / `GND` | `3V3` / `GND` | 3.3 V only |
| Ra-02 SX1278 | `SCK` / `MISO` / `MOSI` | `GPIO18` / `GPIO19` / `GPIO23` | SPI bus |
| Ra-02 SX1278 | `NSS` / `RST` / `DIO0` | `GPIO5` / `GPIO14` / `GPIO26` | LoRa control |
| SR04M-2 | `5V` / `GND` | `VIN (5V)` / `GND` | Sensor power |
| SR04M-2 | `RX` (`TRIG`) | `GPIO27` | Trigger input |
| SR04M-2 | `TX` (`ECHO`) | `GPIO34` | Via `10 kΩ` series + `20 kΩ` to `GND` |

### Gateway (`Jaldoot-Claude-new/jaldoot_gateway/jaldoot_gateway.ino`)
| Module | Pin | ESP32 DevKit V1 GPIO | Notes |
| --- | --- | --- | --- |
| Ra-02 SX1278 | `VCC` / `GND` | `3V3` / `GND` | 3.3 V only |
| Ra-02 SX1278 | `SCK` / `MISO` / `MOSI` | `GPIO18` / `GPIO19` / `GPIO23` | SPI bus |
| Ra-02 SX1278 | `NSS` / `RST` / `DIO0` | `GPIO5` / `GPIO14` / `GPIO26` | LoRa control |
| LEDs | Green / Yellow / Red | `GPIO32` / `GPIO33` / `GPIO27` | Status indicators (`FAULT` lights Yellow + Red) |
| Buzzer | `+` | `GPIO13` | `BUZZER_PASSIVE 0` (active) by default |
| Relay (optional) | `IN` | `GPIO25` | Active-low; `RELAY_ENABLED 0` by default |

For full wiring diagrams, see [JalDoot_Wiring_Guide.pdf](Jaldoot-Claude-new/JalDoot_Wiring_Guide.pdf).

---

## Getting Started

### Prerequisites
- **Arduino IDE** with the **ESP32** board package installed (select board **`ESP32 Dev Module`**).
- **LoRa** library by **Sandeep Mistry** (via Arduino Library Manager).
- Serial Monitor set to **`115200` baud**.

### Configuration & Flashing
1. **Sensor quick check (optional):** Flash [sensor_quick_test.ino](Jaldoot-Claude-new/sensor_quick_test/sensor_quick_test.ino) to verify SR04M-2 wiring and echo readings before testing LoRa.
2. **Flash the Node:** Open [jaldoot_node.ino](Jaldoot-Claude-new/jaldoot_node/jaldoot_node.ino) and upload it to the node ESP32.
3. **Configure & Flash the Gateway:** Open [jaldoot_gateway.ino](Jaldoot-Claude-new/jaldoot_gateway/jaldoot_gateway.ino). Wi-Fi and Telegram credentials are intentionally left blank (`""`) in the repository — fill in your own values before uploading if you want Telegram alerts enabled:
   ```cpp
   #define WIFI_SSID          "YOUR_2_4GHZ_WIFI_SSID"
   #define WIFI_PASSWORD      "YOUR_WIFI_PASSWORD"
   #define TELEGRAM_BOT_TOKEN "YOUR_TELEGRAM_BOT_TOKEN"
   #define TELEGRAM_CHAT_ID   "YOUR_TELEGRAM_CHAT_ID"
   ```
   *(If left blank, the gateway still runs locally with LoRa, LEDs, and buzzer.)*
4. **Calibrate `BASELINE_CM`:** Measure the empty sensor-to-surface distance and update `BASELINE_CM` in `jaldoot_gateway.ino` along with `YELLOW_LEVEL_CM` and `RED_LEVEL_CM` for your test rig or site.

---

## Bench Prototype Results

From the bench evaluation of this prototype:
- **LoRa Packet Delivery:** `96%` (`120` of `125` packets received, sequence `0–124`)
- **Link Quality (433 MHz, indoor bench):** RSSI `-49` to `-62 dBm`, SNR `9.0` to `10.5 dB`
- **Reading Repeatability:** `187.6` to `188.9 cm` (~`0.7 cm` spread on fixed target)
- **State Transitions Verified:** `GREEN` → `YELLOW` → `RED` → `GREEN`, plus `FAULT` on dropped echoes
- **Telegram Delivery:** `HTTP 200` on every logged state-change send

---

## Repository Structure

```text
.
├── Jaldoot-Claude-new/
│   ├── jaldoot_gateway/jaldoot_gateway.ino       # ESP32 LoRa gateway + LEDs/buzzer/Telegram
│   ├── jaldoot_node/jaldoot_node.ino             # ESP32 LoRa ultrasonic sensing node
│   ├── sensor_quick_test/sensor_quick_test.ino   # Standalone SR04M-2 diagnostic sketch
│   └── JalDoot_Wiring_Guide.pdf                  # Hardware wiring reference
├── Flood evidences/                              # Local flooding photos
├── Project related Images-setup/                 # Bench prototype & Telegram alert screenshots
├── flood.mp4                                     # Local flooding video evidence
├── jaldoot_demo_layout.png                       # System block layout diagram
└── jaldoot_realistic_bench_demo.png              # Bench demo illustration
```

---

## Limitations & Future Work

- **Current Prototype Limits:** Single USB-powered node; indoor test plate caused intermittent ultrasonic no-echo `FAULT` readings (`33%` valid cycles in indoor bench test); rate-of-rise spikes can occur immediately after fault dropouts; Telegram requires `2.4 GHz` Wi-Fi; long-range outdoor trials pending.
- **Planned Enhancements:** Relay-driven 12 V siren, tipping-bucket rain gauge integration, solar + battery power, multi-node network, fault-aware rise-rate filtering, weatherproof enclosure, and a live monitoring dashboard.

---

## Team & Acknowledgements

**Group 12 — B.E. Electronics & Computer Science Engineering (TSDCEM, University of Mumbai)**
- **Aman Gupta** (F10) — Team Leader · Hardware, Firmware, Prototype Implementation, Documentation
- **Sagun Chauhan** (F04) — Field Research, Prototype Development, Documentation
- **Nishi Aghera** (F01) — Field Report, Community Problem Analysis, Documentation
- **Chetan Chavandke** (F06) — BOM, Hardware Feasibility, Documentation

**Mentor:** Prof. Pandey K K  
**Acknowledgements:** Residents and security staff of Ornate Heights and the nearby chawl in Vasai East for their community feedback.
