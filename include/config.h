#pragma once
// ---------------------------------------------------------------------------
// Project configuration. Everything that is board-, camera- or site-specific
// lives here. Target board: Seeed Studio XIAO ESP32-C6 (pin names D0..D10
// are the labels printed on the board).
// ---------------------------------------------------------------------------

// --- Camera / BLE ----------------------------------------------------------
// Bluetooth name the camera advertises. If unsure, watch the serial monitor
// for "BLE: found device:" lines while the camera is in pairing mode.
#define CAMERA_BLE_NAME "ZV-1F"
// Name this ESP32 advertises (shown in the camera's paired-device list).
#define DEVICE_BLE_NAME "EZM Cam Trigger"
// Length of one BLE scan window while looking for the camera (seconds).
#define BLE_SCAN_SECONDS 5

// --- Status LEDs -------------------------------------------------------------
#define NEOPIXEL_PIN D0  // GPIO0
#define NEOPIXEL_COUNT 8
#define NEOPIXEL_BRIGHTNESS 80

// --- MAVLink (ArduPilot telemetry port) -------------------------------------
// Hardware UART1 on the XIAO's RX/TX pads.
// Wire FC TX -> D7 (RX), FC RX -> D6 (TX), and a common GND. 3.3 V logic.
#define MAVLINK_UART_RX_PIN D7  // GPIO17
#define MAVLINK_UART_TX_PIN D6  // GPIO16
#define MAVLINK_BAUD 57600
// Component ID this device uses on the MAVLink network (100 = MAV_COMP_ID_CAMERA).
#define MAVLINK_COMPONENT_ID 100
// Rate at which GPS_RAW_INT is requested from the autopilot (microseconds).
#define MAVLINK_GPS_INTERVAL_US 500000

// --- Geotagging ---------------------------------------------------------------
// How often a location packet is pushed to the camera (ms).
#define LOCATION_UPDATE_INTERVAL_MS 1000
// A GPS fix older than this is considered stale and is not sent (ms).
#define LOCATION_MAX_AGE_MS 3000
// Local time zone sent to the camera (minutes from UTC) and DST offset
// (minutes). Only used when the camera asks for it. The camera adjusts its
// clock/time-zone setting from these values, so set them for where you fly.
#define CAMERA_TZ_OFFSET_MIN (-360)  // UTC-6
#define CAMERA_DST_OFFSET_MIN 0

// --- Optional hardware trigger -------------------------------------------------
// Rising edge on this pin also fires the shutter (e.g. ArduPilot relay/servo
// camera trigger). Disabled by default: triggering is done over MAVLink.
#define ENABLE_GPIO_TRIGGER 0
#define TRIGGER_PIN D1  // GPIO1

// --- Antenna ------------------------------------------------------------------
// 0 = on-board ceramic antenna, 1 = external antenna on the U.FL connector.
#define USE_EXTERNAL_ANTENNA 0
