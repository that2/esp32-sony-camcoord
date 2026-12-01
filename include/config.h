#pragma once
// ---------------------------------------------------------------------------
// Basic camera test configuration (no flight controller).
// Boards: ESP32 DevKit V1 (env esp32dev) and Seeed XIAO ESP32-C6
// (env xiao_esp32c6).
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
#define NEOPIXEL_PIN 4  // ESP32 DevKit V1: GPIO4 (as in the original firmware)
#endif
#define NEOPIXEL_COUNT 8
#define NEOPIXEL_BRIGHTNESS 80

// --- Test geotag ---------------------------------------------------------------
// Fixed coordinate sent with the "g" command: Guatemala City (Plaza de la
// Constitucion), degrees * 1e7.
#define TEST_LAT_E7 146425000    //  14.6425000 N
#define TEST_LON_E7 (-905133000) // -90.5133000 W
// Local time zone sent to the camera (minutes from UTC) and DST offset.
#define CAMERA_TZ_OFFSET_MIN (-360)  // UTC-6 (Guatemala)
#define CAMERA_DST_OFFSET_MIN 0

// --- Antenna ------------------------------------------------------------------
// XIAO ESP32-C6 only. 0 = on-board antenna, 1 = U.FL connector.
#define USE_EXTERNAL_ANTENNA 0
