# Zigbee on the ESP32-S3 Wi-Fi radio

**Two ESP32-S3 boards joined Home Assistant ZHA over the air.** On the Adafruit Feather ESP32-S3 Reverse TFT, Home Assistant can switch the display backlight and set the onboard NeoPixel's color and brightness. The Feather shows live link statistics while it runs.

The S3 itself generates and decodes the 2.4 GHz IEEE 802.15.4 waveform in software. Neither board needed an added transceiver. USB supplies power and diagnostic access. Wi-Fi networking stays off.

| PlatformIO target | Tested hardware | What ZHA saw |
| --- | --- | --- |
| `s3` | Waveshare-based ThermTerm, 16 MiB flash, octal PSRAM | A Basic server that answered a live model read with `ThermTerm S3 SDR` |
| `feather` | Adafruit Feather ESP32-S3 **Reverse TFT**, 4 MiB flash, 2 MiB PSRAM | `Feather S3 SDR` with two independent light entities |

This is a bench experiment. The receiver misses frames and a command can take several seconds or time out. Resetting the board loses the network key and requires pairing again. The implementation covers a small subset of Zigbee. Use a spare board and an isolated network you control. The radio path uses undocumented hardware features and has had no RF compliance testing.

[Bench results and radio timing](docs/bench.md) · [Lighting logic](src/lighting.h) · [Host tests](test/)

## Reproduce it

Install PlatformIO Core, Git, curl and shasum. The setup script fetches pinned radio dependencies into `.cache/`. The PlatformIO project pins the Arduino platform and Feather display libraries.

```sh
git clone https://github.com/daniloc/esp32s3-zigbee-sdr.git
cd esp32s3-zigbee-sdr
./setup.sh
cp src/network.example.h src/network.local.h
```

Edit `src/network.local.h` to match your test coordinator's channel (11–26) and **16-bit PAN ID**. The default `0xFFFF` disables commissioning. The local file is ignored by Git. No Home Assistant token, network key or Wi-Fi credentials go in it.

```sh
pio run -e feather     # Reverse TFT
pio run -e s3          # 16 MiB ThermTerm configuration
pio device list
```

### Flash the application

Verify the USB port, flash layout, bootloader and active application slot first. Flashing replaces the running application. The tested Feather already had the 4 MiB TinyUF2 layout and active app0 at `0x10000`. The s3 target uses [this 16 MiB partition table](partitions.csv). A blank board needs a compatible bootloader and partition table first.

For **that verified Feather layout only**, this is the application-only write used with esptool 4.8.6. Substitute the correct port. This leaves the existing bootloader, partition table and NVS in place.

```sh
PORT=/dev/your-board
esptool.py --chip esp32s3 --port "$PORT" --after watchdog_reset \
  write_flash 0x10000 .pio/build/feather/firmware.bin
pio device monitor --port "$PORT" --baud 115200
```

Keep the CPU at 240 MHz. The build checks SRAM placement for the radio. Changing the board definition, clock, optimization flags or SDK can affect timing.

### Join and verify

1. Open **Add device** in ZHA for the coordinator. Place the board near it. This experiment talks directly to the coordinator.
2. After boot, press **D0** on the Feather or send uppercase `J` over USB. If the board misses the beacon or returns to `READY`, retry within the pairing window.
3. Close pairing once the board joins. Send `?` to check `secure=1`, then verify the ZHA interview and read the Basic cluster's Model Identifier (attribute `0x0005`) from the device. A short address alone only proves MAC association.
4. On the Feather, try the two lights below. A previously interviewed version of the firmware may need **Reconfigure** in ZHA to refresh its endpoint list. Identify the lights by their endpoint and supported color modes if Home Assistant gives both the same name.

| Endpoint | HA device type | Server clusters | Control |
| --- | --- | --- | --- |
| 1 | On/Off Light `0x0100` | Basic, On/Off `0x0006` | TFT backlight on GPIO 45. Switching it off leaves the receiver and display updates running. |
| 2 | Color Dimmable Light `0x0102` | Basic, On/Off, Level Control `0x0008`, Color Control `0x0300` | RGB NeoPixel on GPIO 33. Use the color picker and brightness slider. |

The pixel accepts Move to Color (CIE xy), Move to Level and Move to Level with On/Off. Absolute targets take effect immediately. Both endpoints support On, Off and Toggle. The firmware answers attribute reads. Binding, configured reporting, scenes, fades and relative moves are outside this proof. If a command times out, read the device state before retrying a toggle.

## Reading the display

- **SECURE** means the board accepted the trust center's key transport. **STALE** means more than 15 seconds without recent contact or no contact recorded yet.
- **POLL ACK** counts matching acknowledgments decoded by the S3 divided by polls sent. The newest of 24 marks is at right. Amber means the receiver missed a match.
- **LAST RX** measures time since a matching poll ACK or an addressed frame from the coordinator. **ZHA READS** counts received ZCL read requests.
- USB `?` prints the link counters and, on Feather, the backlight pin, level, xy and RGB output. `A` repeats the device announcement after commissioning. `V` on Feather writes a header and 240 × 135 little-endian RGB565 pixels. The screen and raw logs include network identifiers. Redact them before sharing.

## Tests

Run `./test/run.sh` with a C++17 compiler. This covers 144 synthetic waveforms, invalid frames, light state, color conversion and requests at the APS boundary. The real-time receiver, acknowledgments, commissioning and GPIO require hardware for end-to-end verification.

## Credits and licensing

The original code in this repository is licensed under the [MIT License](LICENSE). This repository publishes source only. Dependencies are fetched separately and retain their own terms.

- [Jonathan Muller's NoModem](https://github.com/jonathanmuller/NoModem/tree/894ad5ba5fbcc533729b2a003d1a88e1adf56fc5) supplied the radio driver and OS support. This build uses `esp_sdr` (GPL-3.0-or-later) and `sdr_os` (AGPL-3.0-or-later). The radio work builds on [ESPARGOS ESP-SDR](https://github.com/ESPARGOS/esp-sdr) and [esp-sdr-zephyr](https://github.com/cyber-murmel/esp-sdr-zephyr).
- [Espressif's ESP32-S3 RF library](https://github.com/espressif/esp-phy-lib/tree/1f551c5367daa87a29e0c4f724d6cf809a1841ad/esp32s3), [Arduino-ESP32](https://github.com/espressif/arduino-esp32) and [pioarduino](https://github.com/pioarduino/platform-espressif32) provide the platform. The setup script checks the RF archive's SHA-256.
- [Adafruit GFX](https://github.com/adafruit/Adafruit-GFX-Library), [ST7789](https://github.com/adafruit/Adafruit-ST7735-Library) and [BusIO](https://github.com/adafruit/Adafruit_BusIO) drive the Feather display.

Review the upstream license terms before distributing a combined firmware image.
