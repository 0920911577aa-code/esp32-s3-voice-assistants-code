## 1.4 Pin Ownership on the N16R8

Before writing a wiring table, make a list of pins that belong to the system rather than to your project. On the N16R8 module, GPIO 35, GPIO 36, and GPIO 37 are consumed by the Octal PSRAM interface. Treat those pins as unavailable for every external signal, even if a particular breakout board prints their names on the header silkscreen. They are the forbidden zone of this book, and no wiring table, macro definition, or configuration file in any project uses them.

Other pin groups also need respect. GPIO 0, GPIO 3, GPIO 45, and GPIO 46 are strap pins sampled at reset; do not load them. GPIO 19 and GPIO 20 carry native USB, and GPIO 43 and GPIO 44 carry UART0 for the serial monitor. Pins in the ADC2 range, GPIO 11 through GPIO 20, are unreliable for analog sampling while Wi-Fi is active. The projects use GPIO 15, GPIO 16, and GPIO 17 only as digital I2S transmit signals, never as analog inputs. Use an ADC1 pin carefully or add an external ADC for analog sensors.

GPIO 7 and GPIO 8 are reused by role across projects, never stacked within one build. Project 3 uses GPIO 7 for push-to-talk. The round-display build uses GPIO 7 for backlight enable and GPIO 8 for reset, the satellite build for a mute button and status LED, and the voice-control build for relay drive and level-shifted LED data.

### 1.4.1 Core audio wiring table

The following table is the complete audio baseline for the N16R8. Every wire has one owner. Signal directions are written from the ESP32-S3 point of view.

| Signal | Module | Module pin | ESP32-S3 pin | Direction | Notes |
|---|---|---|---|---|---|
| I2S0 bit clock | INMP441 | SCK | GPIO 5 | Output from MCU | Digital 3.3 V clock |
| I2S0 word select | INMP441 | WS | GPIO 4 | Output from MCU | Left-channel select with L/R tied low |
| I2S0 serial data | INMP441 | SD | GPIO 6 | Input to MCU | Microphone data into receiver |
| I2S1 bit clock | MAX98357A | BCLK | GPIO 16 | Output from MCU | Independent transmit clock |
| I2S1 word select | MAX98357A | LRC | GPIO 15 | Output from MCU | Transmit frame clock |
| I2S1 serial data | MAX98357A | DIN | GPIO 17 | Output from MCU | Audio data to amplifier |
| Microphone supply | INMP441 | VDD | 3V3 rail | Power | Stable 3.3 V, decoupled near module |
| Microphone ground | INMP441 | GND | GND | Return | Common ground |
| Microphone channel | INMP441 | L/R | GND | Strap | Selects left slot |
| Amplifier supply | MAX98357A | VIN | Separate 5 V branch | Power | Regulated branch, not the MCU 3.3 V rail |
| Amplifier ground | MAX98357A | GND | GND | Return | Common ground star point |
| Speaker output | Speaker | SPK+ and SPK- | Amplifier outputs | Output | Speaker bridges the two outputs; neither side ties to ground |

## 1.10 Chapter Checklist

Confirm each item in your own notes:

| Check | Pass condition |
|---|---|
| Board identity | Module shield says N16R8 and PCB revision is recorded |
| Pin plan | Every wired signal appears in the core audio wiring table |
| Forbidden zone | No external wire lands on an Octal PSRAM reserved pin |
| Power tree | 3.3 V logic and 5 V amplifier branch are separate with one common ground |
| Pre-power inspection | Continuity, polarity, and speaker wiring checks pass with power off |
| Cold boot | ROM banner captured and recorded as observed data |
| Budget | Parts list sits inside the project budget range with no skipped conditioning |

Chapter 2 turns this bench into a repeatable software environment. You will install a pinned Arduino-ESP32 3.x toolchain, create a two-slot partition table, fix the clock-order errata in the reference sketch, and run the first dual-I2S test with a synthetic tone and a measured microphone peak.

