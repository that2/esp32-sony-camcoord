# esp32-sony-camcoord

> **Branch `test/basic-camera`:** a stripped-down test firmware with no flight controller. It
> pairs with the camera over BLE and takes commands from the serial monitor: `t` takes a
> picture, `g` sends a fixed Guatemala City location and then takes a picture (geotagged), and
> `h` shows help. The full MAVLink version is on `feature/mavlink-geotag`.

ESP32 Bluetooth LE remote and geotagger for Sony cameras (developed on a **ZV-1F**),
driven by an **ArduPilot** flight controller over MAVLink.

- **Trigger:** the ESP32 appears as a MAVLink camera component and fires the shutter on
  `MAV_CMD_DO_DIGICAM_CONTROL` (what ArduPilot sends with `CAM1_TYPE = 5`) or
  `MAV_CMD_IMAGE_START_CAPTURE` (single image).
- **Geotagging:** the flight controller's GPS position and UTC time (`GPS_RAW_INT`, with
  `SYSTEM_TIME` as a time fallback) are pushed to the camera's BLE location service once a
  second, so the camera writes them into each photo's EXIF. This is the approach from the
  [CamCoord](https://www.instructables.com/CamCoord-Dedicated-Geotagging-for-Sony-Cameras/)
  project, ported to ESP32/Arduino.

Based on [coral/freemote](https://github.com/coral/freemote) (remote-control protocol) and
[whc2001/ILCE7M3ExternalGps](https://github.com/whc2001/ILCE7M3ExternalGps/blob/main/PROTOCOL_EN.md)
(location protocol).

## Hardware

Board: **Seeed Studio XIAO ESP32-C6**. It uses Arduino core 3.x through the
[pioarduino](https://github.com/pioarduino/platform-espressif32) PlatformIO platform; the
BLE library runs on the NimBLE stack on this chip.

| XIAO pin | GPIO | Connects to |
|---|---|---|
| D7 (RX) | 17 | FC telemetry port **TX** |
| D6 (TX) | 16 | FC telemetry port **RX** |
| GND | | FC GND |
| D0 | 0 | NeoPixel strip DIN (8 LEDs) |
| D1 | 1 | Optional hardware trigger input (off by default; see `ENABLE_GPIO_TRIGGER`) |

The MAVLink link uses hardware UART1 at 3.3 V logic. The board uses its on-board antenna by
default; set `USE_EXTERNAL_ANTENNA 1` to use a U.FL antenna instead.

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

## Camera setup

1. Enable **Bluetooth** and **Bluetooth Rmt Ctrl** on the camera, and open the pairing screen
   the first time.
2. Turn on **Location Info. Link** in the camera menu. Some models only let you turn it on
   after pairing with Sony's phone app once.
3. The camera's time zone is set from `CAMERA_TZ_OFFSET_MIN` / `CAMERA_DST_OFFSET_MIN` in
   `config.h` when the camera asks for it (the default is UTC-6). Change these for where you
   fly.

> **Not yet verified on hardware:** that the ZV-1F exposes the location service (`DD00`). The
> serial log reports this on connect: `CAM: location service ready` means it does, and
> `CAM: no location service (DD00)` means it doesn't (the shutter still works either way).

### Accuracy note

The camera tags each photo with the **last position it received**. A fresh fix is pushed
right before every shot, but GPS arrives at only 2 Hz, so on a moving aircraft the EXIF
position can lag the true position by up to about 0.5 s of travel. That is fine for photo
cataloguing, but use ArduPilot's own camera log (`CAM` messages) for survey-grade work.

## Development

Requirements: [VS Code](https://code.visualstudio.com/) with the
[PlatformIO IDE](https://platformio.org/install/ide?install=vscode) extension (or PlatformIO
Core), plus serial port access on Linux (membership of the `dialout` group and the
[PlatformIO udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html)).
The XIAO appears as `/dev/ttyACM0` (the chip's built-in USB serial/JTAG).

```sh
pio run                 # build firmware (XIAO ESP32-C6)
pio run -t upload       # flash
pio device monitor      # serial log, 115200 baud
pio test -e native      # host unit tests for the location packet encoder
```

### Layout

| Path | Purpose |
|---|---|
| `include/config.h` | Pins, baud, camera name, time zone, intervals |
| `src/main.cpp` | Main loop: connection state machine, trigger handling, LEDs |
| `src/sony_camera.*` | BLE scan, pairing, shutter (`FF00`) and location (`DD00`) services |
| `src/mavlink_link.*` | UART1 MAVLink task: heartbeat, GPS/time parsing, trigger commands |
| `lib/sony_protocol/` | Hardware-independent location packet encoder and UTC conversion |
| `test/` | Native unit tests (checked against the reference packet from the protocol docs) |
