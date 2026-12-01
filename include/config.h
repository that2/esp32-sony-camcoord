#pragma once
// ---------------------------------------------------------------------------
// Project configuration. Everything that is board-, camera- or site-specific
// lives here. Boards: ESP32 DevKit V1 (env esp32dev, Bluedroid BLE - the one
// the ZV-1F pairs with) and Seeed XIAO ESP32-C6 (env xiao_esp32c6, NimBLE -
// pairing with the ZV-1F not working yet).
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
#if CONFIG_IDF_TARGET_ESP32C6
#define NEOPIXEL_PIN D0  // XIAO D0 = GPIO0
#else
#define NEOPIXEL_PIN 4  // DevKit V1: GPIO4 (as in the original firmware)
#endif
#define NEOPIXEL_COUNT 8
#define NEOPIXEL_BRIGHTNESS 80

// --- MAVLink (ArduPilot telemetry port) -------------------------------------
// Wire FC TX -> ESP32 RX, FC RX -> ESP32 TX, and a common GND. 3.3 V logic.
#if CONFIG_IDF_TARGET_ESP32C6
// XIAO: hardware UART1 on the RX/TX pads.
#define MAVLINK_UART_RX_PIN D7  // GPIO17
#define MAVLINK_UART_TX_PIN D6  // GPIO16
#else
// DevKit V1: hardware UART2 on the pins labelled RX2 / TX2.
#define MAVLINK_UART_RX_PIN 16  // RX2
#define MAVLINK_UART_TX_PIN 17  // TX2
#endif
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
// XIAO ESP32-C6 only. 0 = on-board antenna, 1 = U.FL connector.
#define USE_EXTERNAL_ANTENNA 0
