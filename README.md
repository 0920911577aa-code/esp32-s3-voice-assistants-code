# ESP32-S3 AI Voice Assistants
**By Marcus Hale** · [Hardware checklist and pin reference](https://aiflowparts.com/esp32-voice-kit/)

Start with the unpowered inspection. Build one project at a time. GPIO 7 and 8 change roles between projects. Disconnect power before moving wires.

| Project | Start here | What to check |
|---|---|---|
| 01 | [Bench setup](hardware/project1/) | Board marking, power branches and continuity. No firmware. |
| 02 | [Dual I2S](firmware/arduino/project2/) | Measure the microphone peak and play a test tone. |
| 03 | [Push to talk](firmware/arduino/project3/) | Supply your own gateway on an isolated test network. The HTTP demo sends unencrypted audio. Use dummy data and disposable credentials. |
| 04 | [Round display](firmware/arduino/project4/) | Draw the face on a 240 × 240 GC9A01 panel. |
| 05 | [ESPHome satellite](firmware/esphome/) | Choose the local voice or push-to-talk configuration. |
| 06 | [Serial MCP harness](firmware/arduino/project6/) | Send [sample messages](mcp/messages.json) at 115200 baud with dummy loads. Provide authentication and a safety policy before connecting an adapter. |

## N16R8 wiring and errata

Use 16 MB flash and 8 MB Octal PSRAM. Leave GPIO 35, 36 and 37 free. **Clock correction** — in BCLK/WS order the pairs are **5/4** and **16/15**. Match the signal names even when a library lists WS first.

| Peripheral | BCLK | WS | Data at MCU |
|---|---:|---:|---|
| I2S0 · INMP441 | 5 | 4 | 6 in |
| I2S1 · MAX98357A | 16 | 15 | 17 out |

Power the mic from 3.3 V and tie L/R low. Use a separate regulated 5 V amplifier branch with common ground. Observe polarity on the 1000 µF reservoir capacitor. Connect the speaker across SPK+ and SPK− only.

## Build environments

For projects 2, 3, 4 and 6 run `pio run` in the linked directory. Keep the platform URL pinned to pioarduino **54.03.20** (Arduino-ESP32 **3.2.0**) and retain the supplied partition map. Edit placeholders only in a private working copy. Never commit local credentials.

For project 5 use a separate **ESPHome 2026.11.3** environment with **ESP-IDF**. Do not import Arduino build flags. Copy `secrets.example.yaml` to `secrets.yaml` and set local values including a base64-encoded 32-byte API key. From that directory run:

```sh
esphome config s3-ptt-voice.yaml
esphome compile s3-ptt-voice.yaml
```

Substitute `s3-local-voice.yaml` for the other variant. Static examples only. No compilation, flashing, network or bench verification is claimed.

[MIT license](LICENSE) covers this repository. The book is distributed separately.
