# esp32-sony-camcoord

ESP32 Bluetooth LE remote and geotagger for Sony cameras (developed on a **ZV-1F**),
driven by an **ArduPilot** flight controller over MAVLink.

- **Trigger:** the ESP32 appears as a MAVLink camera component and fires the shutter on
  `MAV_CMD_DO_DIGICAM_CONTROL` (what ArduPilot sends with `CAM1_TYPE = 5`) or
  `MAV_CMD_IMAGE_START_CAPTURE` (single image).
- **Geotagging and clock sync:** the flight controller's GPS position and UTC time
  (`GPS_RAW_INT`, with `SYSTEM_TIME` as a time fallback) are pushed to the camera's BLE
  location service once a second. The camera writes the position into each photo's EXIF
  (2D: latitude/longitude, no altitude), and the GPS time keeps the camera's clock in sync with
  the flight controller. This is the approach from the
  [CamCoord](https://www.instructables.com/CamCoord-Dedicated-Geotagging-for-Sony-Cameras/)
  project, ported to ESP32/Arduino.

Based on [coral/freemote](https://github.com/coral/freemote) (remote-control protocol) and
[whc2001/ILCE7M3ExternalGps](https://github.com/whc2001/ILCE7M3ExternalGps/blob/main/PROTOCOL_EN.md)
(location protocol).

## Hardware

Two boards are supported, both built with Arduino core 3.x through the
[pioarduino](https://github.com/pioarduino/platform-espressif32) PlatformIO platform:

| Board | PlatformIO env | BLE stack | Status with the ZV-1F |
|---|---|---|---|
| ESP32 DevKit V1 (classic ESP32) | `esp32dev` (default) | Bluedroid | **Works:** pairing, shutter, geotag |
| Seeed XIAO ESP32-C6 | `xiao_esp32c6` | NimBLE | Camera refuses pairing (drops the link) |

In Arduino core 3.x only the classic ESP32 uses Bluedroid; all newer chips (C3, C6, S3, ...)
use NimBLE.

### ESP32 DevKit V1 wiring

| DevKit pin | Connects to |
|---|---|
| RX2 (GPIO16) | FC telemetry port **TX** |
| TX2 (GPIO17) | FC telemetry port **RX** |
| GND | FC GND |
| GPIO4 | NeoPixel strip DIN (8 LEDs) |

MAVLink uses hardware UART2 at 3.3 V logic. The board appears as `/dev/ttyUSB0`.

### XIAO ESP32-C6 wiring

| XIAO pin | GPIO | Connects to |
|---|---|---|
| D7 (RX) | 17 | FC telemetry port **TX** |
| D6 (TX) | 16 | FC telemetry port **RX** |
| GND | | FC GND |
| D0 | 0 | NeoPixel strip DIN (8 LEDs) |
| D1 | 1 | Optional hardware trigger input (off by default; see `ENABLE_GPIO_TRIGGER`) |

MAVLink uses hardware UART1. The board appears as `/dev/ttyACM0`. It uses its on-board antenna
by default; set `USE_EXTERNAL_ANTENNA 1` to use a U.FL antenna instead.

All settings (pins, baud, camera name, time zone) are in [`include/config.h`](include/config.h).

### LED status

| Colour | Meaning |
|---|---|
| Red | Looking for / connecting to the camera |
| Blue | Camera connected, no fresh GPS fix being sent (no MAVLink GPS, no 3D fix, or camera has no location service) |
| Green | Camera connected and receiving location |
| White flash | Picture taken |

## ArduPilot setup

For the telemetry port the ESP32 is wired to (`SERIALx`):

| Parameter | Value |
|---|---|
| `SERIALx_PROTOCOL` | `2` (MAVLink 2) |
| `SERIALx_BAUD` | `57` (57600) |
| `CAM1_TYPE` | `5` (MAVLink) |

GPS streaming does not need `SRx_` stream rates set. The ESP32 requests `GPS_RAW_INT` (2 Hz)
and `SYSTEM_TIME` (1 Hz) with `MAV_CMD_SET_MESSAGE_INTERVAL` whenever they stop arriving, and
asks again after the flight controller reboots.

Mission `DO_DIGICAM_CONTROL` / `DO_SET_CAM_TRIGG_DIST` items and the GCS "trigger camera"
action all go through ArduPilot's camera library, which forwards them to the ESP32. Each
command is answered with `COMMAND_ACK`; the answer is `TEMPORARILY_REJECTED` while the camera
is not connected, and those triggers are dropped rather than queued.

## Camera setup (ZV-1F)

1. **Pair (first time only):** on the camera, go to MENU → Bluetooth → **Pairing** (the
   camera shows "perform pairing from the device to be connected"), then reset the ESP32.
   The pairing is stored on both sides, so later connections happen automatically.
2. **Turn on Bluetooth Rmt Ctrl.** This is only possible after pairing. Until it is on, the
   camera connects and accepts location data but **ignores shutter commands**.
3. **Location Info. Link** must be on for geotagging. If your camera has the *Auto Time
   Correction* / *Auto Area Adjustment* options under the location settings, turn them on: they
   let the camera set its clock and time zone from the GPS time the ESP32 sends.
4. The time zone sent to the camera comes from `CAMERA_TZ_OFFSET_MIN` /
   `CAMERA_DST_OFFSET_MIN` in `config.h` (the default is UTC-6, Guatemala). Change these for
   where you fly.

For a bench test without the flight controller, type `t` in the serial monitor to take a
picture once the log shows `CAM: Camera ready`.

### What the camera records (verified on a ZV-1F)

- `GPSLatitude` / `GPSLongitude`, `GPSDateStamp` / `GPSTimeStamp` (UTC), datum WGS-84.
- `GPSMeasureMode = 2`: a **2D** fix with **no altitude**. The Sony protocol has no altitude
  field. To add altitude and the exact trigger positions after a flight, use Mission
  Planner's *Geo ref images* tool with the flight log (`CAM` messages); the synced camera
  clock makes the photo timestamps line up with the log.
- The camera keeps using the **last location it received**. A photo taken after location
  updates stop (for example after a GPS loss) is still tagged with that last position.

### Accuracy note

A fresh fix is pushed right before every shot, but GPS arrives at only 2 Hz, so on a moving
aircraft the EXIF position can lag the true position by up to about 0.5 s of travel.

## Development

Requirements: [VS Code](https://code.visualstudio.com/) with the
[PlatformIO IDE](https://platformio.org/install/ide?install=vscode) extension (or PlatformIO
Core), plus serial port access on Linux (membership of the `dialout` group and the
[PlatformIO udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html)).
The DevKit V1 appears as `/dev/ttyUSB0`, and the XIAO as `/dev/ttyACM0`.

```sh
pio run                 # build firmware (ESP32 DevKit V1)
pio run -e xiao_esp32c6 # build for the XIAO ESP32-C6
pio run -t upload       # flash (DevKit)
pio device monitor      # serial log, 115200 baud
pio test -e native      # host unit tests for the location packet encoder
```

### Layout

| Path | Purpose |
|---|---|
| `include/config.h` | Pins, baud, camera name, time zone, intervals |
| `src/main.cpp` | Main loop: connection state machine, trigger handling, LEDs |
| `src/sony_camera.*` | BLE scan, pairing, shutter (`FF00`) and location (`DD00`) services |
| `src/mavlink_link.*` | MAVLink task (UART2 on the DevKit, UART1 on the XIAO): heartbeat, GPS/time parsing, trigger commands |
| `lib/sony_protocol/` | Hardware-independent location packet encoder and UTC conversion |
| `test/` | Native unit tests (checked against the reference packet from the protocol docs) |
