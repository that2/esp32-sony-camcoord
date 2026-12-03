# esp32-sony-camcoord

ESP32 Bluetooth LE remote and geotagger for Sony cameras (developed on a **ZV-1F**),
driven by an **ArduPilot** flight controller over MAVLink. It is built for mapping and
survey flights: the flight controller decides when to shoot, and every photo gets the
drone's GPS position and an accurate timestamp.

- **Trigger:** the ESP32 appears as a MAVLink camera component and fires the shutter on
  `MAV_CMD_DO_DIGICAM_CONTROL` (what ArduPilot sends with `CAM1_TYPE = 5`) or
  `MAV_CMD_IMAGE_START_CAPTURE` (single image).
- **Geotagging:** the flight controller's GPS position (`GPS_RAW_INT`, 3D fix or better) is
  sent to the camera's BLE location service once a second and again right before each
  shot. The camera writes it into each photo's EXIF (2D: latitude/longitude, no altitude).
- **Camera clock sync:** the GPS UTC time and the configured time zone are part of every
  location update, so the camera's clock is corrected from GPS even if it was set wrong.
- **Status:** an RGB LED (NeoPixel) shows the connection and geotag state, and the USB serial
  log shows pairing, GPS and trigger events.

This is the approach from the
[CamCoord](https://www.instructables.com/CamCoord-Dedicated-Geotagging-for-Sony-Cameras/)
project, ported to ESP32/Arduino and driven by MAVLink. Protocol references:
[coral/freemote](https://github.com/coral/freemote) (remote control) and
[whc2001/ILCE7M3ExternalGps](https://github.com/whc2001/ILCE7M3ExternalGps/blob/main/PROTOCOL_EN.md)
(location).

## Test results

Verified with a Sony ZV-1F and an ArduPilot flight controller (December 2026):

| Item | ESP32 DevKit V1 | XIAO ESP32-C6 |
|---|---|---|
| Pairing | Pass | Pass |
| Automatic reconnect with the stored pairing | Not tested | Pass |
| Shutter from the serial monitor (`t`) | Pass | Pass |
| Geotag with a fixed test coordinate (`test/basic-camera`, `g`) | Pass | Pass |
| Shutter from Mission Planner (`DO_DIGICAM_CONTROL` via the FC) | Not tested | Pass |
| Geotag from the FC's GPS, fresh position on every photo (outdoors) | Not tested | Pass |
| Camera clock corrected from GPS time (clock deliberately set wrong first) | Pass | Pass |

Observations:

- Five photos taken outdoors while standing still were within about 0.6 m of each other
  (normal GPS wander), each with its own GPS time.
- The photo time (`DateTimeOriginal`) trails the GPS time by 1-2 s. The GPS position and
  GPS time in the EXIF are what matter for mapping.
- Photos taken in manual focus mode fire without waiting for focus.

## Hardware

Two boards are supported, both built with Arduino core 3.x through the
[pioarduino](https://github.com/pioarduino/platform-espressif32) PlatformIO platform:

| Board | PlatformIO env | BLE stack | Use |
|---|---|---|---|
| Seeed XIAO ESP32-C6 | `xiao_esp32c6` | NimBLE | **Recommended for the drone** (small and light) |
| ESP32 DevKit V1 (classic ESP32) | `esp32dev` (default env) | Bluedroid | Bench development |

Both boards run the same firmware. Board differences:

- In Arduino core 3.x only the classic ESP32 uses Bluedroid; newer chips (C3, C6, S3, ...)
  use NimBLE. During pairing the ZV-1F reads the remote's GAP **Device Name**. NimBLE only
  publishes it once a GATT server is started, so the firmware starts an empty one on NimBLE
  boards. Without it the camera never answers the pairing request and drops the link after
  30 s.
- The ESP32-C6 has a single core, so the MAVLink task runs on core 0 there (core 1 on the
  DevKit).

### XIAO ESP32-C6 wiring

| XIAO pin | GPIO | Connects to |
|---|---|---|
| 5V | | FC telemetry port **5V** (see the power note below) |
| GND | | FC telemetry port **GND** and NeoPixel GND |
| D7 (RX) | 17 | FC telemetry port **TX** |
| D6 (TX) | 16 | FC telemetry port **RX** |
| D0 | 0 | NeoPixel DIN |
| 5V | | NeoPixel 5V / VCC |
| D1 | 1 | Optional hardware trigger input (off by default; see `ENABLE_GPIO_TRIGGER`) |

For a standard 6-pin Pixhawk TELEM port (JST-GH), the pins are 1 = 5V, 2 = TX (FC output),
3 = RX (FC input), 6 = GND. Check your flight controller's pinout. The UART signals are
3.3 V, which the XIAO accepts directly.

MAVLink uses hardware UART1. The board appears as `/dev/ttyACM0`. It uses its on-board antenna
by default; set `USE_EXTERNAL_ANTENNA 1` to use a U.FL antenna instead.

**Power:** the XIAO can be powered from the telemetry port's 5 V. It draws well under 100 mA,
plus 50-150 mA for 8 LEDs at the default brightness. If USB is plugged in at the same time
(bench work), the PC's and the FC's 5 V are joined through the board. Either disconnect the
FC's 5 V wire while USB is connected (keep GND, TX and RX), or put a Schottky diode in the 5 V
wire with the stripe toward the XIAO.

**NeoPixel:** the firmware expects an 8-LED strip (`NEOPIXEL_COUNT` in `config.h`). The XIAO's
3.3 V data signal usually drives 5 V LEDs. If colours flicker, add a 330 Ω resistor in series
with DIN, or use a level shifter such as a 74AHCT125.

### ESP32 DevKit V1 wiring

| DevKit pin | Connects to |
|---|---|
| RX2 (GPIO16) | FC telemetry port **TX** |
| TX2 (GPIO17) | FC telemetry port **RX** |
| GND | FC GND |
| GPIO4 | NeoPixel strip DIN (8 LEDs) |

MAVLink uses hardware UART2 at 3.3 V logic. The board appears as `/dev/ttyUSB0`.

All settings (pins, baud, camera name, time zone) are in [`include/config.h`](include/config.h).

### LED status

| Colour | Meaning |
|---|---|
| Red | Looking for / connecting to the camera |
| Blue | Camera connected, no GPS position being sent (no MAVLink GPS, no 3D fix, or camera has no location service) |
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
action (in Mission Planner: right-click the map → *Trigger Camera NOW*) all go through
ArduPilot's camera library, which forwards them to the ESP32. Each command is answered with
`COMMAND_ACK`; the answer is `TEMPORARILY_REJECTED` while the camera is not connected, and
those triggers are dropped rather than queued.
An ACK for a command that actually took a picture has `result_param2 = 1`, so a Lua script on
the flight controller can log each shot by watching for these ACKs (scripts cannot see the
commands ArduPilot sends to the camera).

## Camera setup (ZV-1F)

1. **Pair (first time only):** on the camera, go to MENU → Bluetooth → **Pairing** (the
   camera shows "perform pairing from the device to be connected"), then reset the ESP32.
   Pairing needs no PIN. The pairing is stored on both sides, so later connections happen
   automatically. If the camera refuses an attempt, the ESP32 retries after 3 s.
2. **Turn on Bluetooth Rmt Ctrl.** This is only possible after pairing. Until it is on, the
   camera connects and accepts location data but **ignores shutter commands**.
3. **Location Info. Link** must be on for geotagging. If your camera has the *Auto Time
   Correction* / *Auto Area Adjustment* options under the location settings, turn them on.
4. The time zone sent to the camera comes from `CAMERA_TZ_OFFSET_MIN` /
   `CAMERA_DST_OFFSET_MIN` in `config.h` (the default is UTC-6, Guatemala). Change these for
   where you fly.
5. **Focus (recommended for mapping):** set Focus Mode to **MF** and focus at infinity. The
   shutter then fires without autofocus delay or hunting over low-contrast ground. Check that
   the camera keeps the focus position after a power cycle; if it does not, refocus before
   each flight or use AF-S. Bluetooth cannot change the focus mode.

### What the camera records (verified on a ZV-1F)

- `GPSLatitude` / `GPSLongitude`, `GPSDateStamp` / `GPSTimeStamp` (UTC), datum WGS-84.
- `GPSMeasureMode = 2`: a **2D** fix with **no altitude**. The Sony protocol has no altitude
  field. To add altitude and the exact trigger positions after a flight, use Mission
  Planner's *Geo ref images* tool with the flight log (`CAM` messages); the synced camera
  clock makes the photo timestamps line up with the log.
- `OffsetTime = -06:00` (from the configured time zone).
- The camera keeps using the **last location it received**. A photo taken after location
  updates stop (for example after a GPS loss) is still tagged with that last position.

### Accuracy note

A fresh fix is pushed right before every shot, but GPS arrives at only 2 Hz, so on a moving
aircraft the EXIF position can lag the true position by up to about 0.5 s of travel.

## Serial log

Open the serial monitor at 115200 baud. Useful lines:

| Log line | Meaning |
|---|---|
| `BLE: pairing success (status 0, bonded 1)` | Paired / encrypted with the camera |
| `CAM: Camera ready (bench command: t = take picture)` | Ready for triggers; type `t` to shoot |
| `MAV: autopilot found, system ID 1` | Flight controller heartbeat received |
| `MAV: GPS no fix (fix_type 1), 4 sats - not geotagging` | GPS present but no 3D fix |
| `MAV: GPS 3D fix, 11 sats - geotagging (lat, lon)` | Positions are being sent to the camera |
| `MAV: GPS data lost` | `GPS_RAW_INT` stopped arriving; the stream is requested again |
| `MAV: DO_DIGICAM_CONTROL from 1/1 -> trigger` | Trigger received from the flight controller |
| `CAM: picture taken` | Shutter sequence sent |

GPS lines are printed only when the GPS state changes.

## Branches

| Branch | Content |
|---|---|
| `main` | Full firmware: MAVLink trigger, GPS geotag, clock sync (both boards) |
| `feature/mavlink-geotag` | Development branch for the full firmware |
| `test/basic-camera` | Bench test without a flight controller: `t` = picture, `g` = picture geotagged with a fixed Guatemala City coordinate, `h` = help |

## Development

Requirements: [VS Code](https://code.visualstudio.com/) with the
[PlatformIO IDE](https://platformio.org/install/ide?install=vscode) extension (or PlatformIO
Core), plus serial port access on Linux (membership of the `dialout` group and the
[PlatformIO udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html)).

```sh
pio run -e xiao_esp32c6             # build for the XIAO ESP32-C6
pio run -e xiao_esp32c6 -t upload   # flash the XIAO
pio run                             # build for the DevKit V1 (default env)
pio device monitor                  # serial log, 115200 baud
pio test -e native                  # host unit tests for the location packet encoder
```

In VS Code, pick the environment (`env:xiao_esp32c6` or `env:esp32dev`) in the status bar
before building or uploading.

### BLE debugging with a sniffer

`tools/ble_capture.py` records the BLE traffic to and from one device with a Nordic nRF
Sniffer (for example an Adafruit Bluefruit LE Sniffer) into a `.pcap` file for Wireshark or
tshark, without the Wireshark GUI. It needs Nordic's *nRF Sniffer for Bluetooth LE* Wireshark
plugin installed (it imports its `SnifferAPI`).

```sh
python3 tools/ble_capture.py --port /dev/serial/by-id/<sniffer> \
    --address AA:BB:CC:DD:EE:FF --out captures/test.pcap
```

Captures contain device addresses; keep them out of git.

### Layout

| Path | Purpose |
|---|---|
| `include/config.h` | Pins, baud, camera name, time zone, intervals |
| `src/main.cpp` | Main loop: connection state machine, trigger handling, LEDs |
| `src/sony_camera.*` | BLE scan, pairing, shutter (`FF00`) and location (`DD00`) services |
| `src/mavlink_link.*` | MAVLink task (UART2 on the DevKit, UART1 on the XIAO): heartbeat, GPS/time parsing, trigger commands |
| `lib/sony_protocol/` | Hardware-independent location packet encoder and UTC conversion |
| `test/` | Native unit tests (checked against the reference packet from the protocol docs) |
| `tools/ble_capture.py` | BLE sniffer capture tool |

## Possible extensions

The Sony remote protocol also has codes for video record start/stop, AF-ON, the C1 custom
button and manual focus near/far, plus a power-off command. Published sources disagree on
some of these codes and none are tested on the ZV-1F yet. Exposure settings, live view and
image download are not available over Bluetooth.
