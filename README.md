# ESP32-S3 AI Voice Assistants

![ESP32-S3](https://img.shields.io/badge/chip-ESP32--S3-007ACC)
![Arduino-ESP32 3.x](https://img.shields.io/badge/Arduino--ESP32-3.x-00878F)
![ESP-IDF 5.x](https://img.shields.io/badge/ESP--IDF-5.x-E7352C)
![ESPHome](https://img.shields.io/badge/ESPHome-2026.11.3-03A9F4)
[![MIT License](https://img.shields.io/badge/license-MIT-green)](LICENSE)

**By Marcus Hale**

Six companion projects for the ESP32-S3-DevKitC-1 N16R8, from an unpowered bench inspection to dual-I²S audio, a local voice satellite, and low-voltage tool control. Start with Project 01, build one circuit at a time, and disconnect power before moving wires.

> **Official hardware companion:** [Open the BOM, wiring checks, and troubleshooting notes](https://aiflowparts.com/esp32-voice-kit/) before selecting parts or powering a circuit. The external parts page contains affiliate links and displays its own disclosure.

## Project quick reference

Chapter numbers are shown where the repository identifies them; the remaining entries use chapter topics.

| Project | Directory | Stack | Core hardware | Companion chapter topic |
|---|---|---|---|---|
| 01 | [Bench inspection](hardware/project1/checklist.md) | No firmware | N16R8 board, regulated power branches, continuity meter | Ch. 1: Board identification, power and preflight checks |
| 02 | [Dual-I²S audio test](firmware/arduino/project2/) | PlatformIO / pioarduino; Arduino-ESP32 3.2.0; ESP-IDF I²S standard driver | N16R8, INMP441 microphone, MAX98357A amplifier, passive speaker | Ch. 2: Microphone capture and tone playback |
| 03 | [Push-to-talk gateway](firmware/arduino/project3/) | Same Arduino stack; HTTP gateway demo | Project 02 audio hardware plus a momentary button | Push-to-talk and gateway integration |
| 04 | [Round-display face](firmware/arduino/project4/) | Same Arduino stack; LovyanGFX | Project 02 audio hardware plus a 240 × 240 GC9A01 SPI display | Assistant state display and SPI rendering |
| 05 | [ESPHome voice satellite](firmware/esphome/) | ESPHome 2026.11.3 with ESP-IDF; Home Assistant Assist | Project 02 audio hardware, mute button and indicator; extra talk button for PTT configuration | Local voice and push-to-talk satellites |
| 06 | [Serial MCP harness](firmware/arduino/project6/) | Same Arduino stack; ArduinoJson and RMT; serial transport at 115200 baud | N16R8; low-voltage relay input and WS2812B on a bench fixture | Tool calls, actuator control and interlocks |

## Hardware Wiring & Pinout Quick Reference

This map is for the repository's **N16R8** build (16 MB flash, 8 MB Octal PSRAM), not for other ESP32-S3 boards. Leave GPIO 35–37 free. Signal direction is relative to the ESP32-S3. **GPIO 7 and 8 serve different functions in different projects. Do not stack these wiring maps.**

| Project scope | Peripheral | ESP32-S3 connections |
|---|---|---|
| 02–05 | INMP441 microphone | BCLK → GPIO 5; WS/LRCLK → GPIO 4; data in → GPIO 6 |
| 02–05 | MAX98357A amplifier | BCLK → GPIO 16; WS/LRCLK → GPIO 15; data out → GPIO 17 |
| 03 | Push-to-talk button | GPIO 7 to GND when pressed (internal pull-up) |
| 04 | GC9A01 display | SCK → GPIO 12; MOSI → GPIO 11; DC → GPIO 10; CS → GPIO 9; RST → GPIO 8; backlight control → GPIO 7; no MISO |
| 05 | ESPHome controls | Mute button → GPIO 7; mute indicator → GPIO 8; push-to-talk button → GPIO 18 in the PTT configuration only |
| 06 | Serial MCP demo outputs | Relay control → GPIO 7; WS2812B data → GPIO 8 |

Match the signal labels, not the order of arguments in an API. Power the microphone from 3.3 V and tie its L/R select low. Use a separate regulated 5 V amplifier branch with common ground and observe polarity on the 1000 µF reservoir capacitor. Connect the speaker **only** between SPK+ and SPK−, never to ground. Verify the display module's logic and backlight requirements before connecting it. Use low-voltage dummy loads for the relay demo.

## Build and use

**Projects 02, 03, 04 and 06:** Run `pio run` from the linked project directory. The platform is pinned to pioarduino **54.03.20** (Arduino-ESP32 **3.2.0**); keep the supplied partition map. Project 03's demo uses unencrypted HTTP: use your own gateway on an isolated test network with dummy audio and disposable credentials. Project 06 is a serial test harness, not an authenticated MCP service. Start with the [sample messages](mcp/messages.json) and add authentication and an actuator safety policy before connecting any external adapter.

**Project 05:** Use a separate **ESPHome 2026.11.3** environment with **ESP-IDF**. In the project directory, copy `secrets.example.yaml` to a private `secrets.yaml`, then supply your own values, including a base64-encoded 32-byte API encryption key. Do not commit local credentials.

```sh
esphome config s3-ptt-voice.yaml
esphome compile s3-ptt-voice.yaml
```

Substitute `s3-local-voice.yaml` for the wake-word variant. Static checks do not establish that firmware builds, audio works, or the wiring is correct for a particular board revision.

## License

The companion repository is released under the [MIT License](LICENSE). The book is distributed separately.
