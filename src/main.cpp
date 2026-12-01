// Basic camera test: ESP32 DevKit V1 or Seeed XIAO ESP32-C6 + Sony ZV-1F (no flight
// controller).
//
//  1. Scans for the camera, connects and pairs/bonds over BLE.
//  2. Waits for commands typed in the serial monitor:
//       t  take a picture (no geotag)
//       g  send a fixed Guatemala City location to the camera, then take a
//          picture (geotagged)
//       h  show help / status
//
// LED status: red = looking for camera, green = connected, white flash = shot.
#include <Adafruit_NeoPixel.h>
#include <Arduino.h>

#include "config.h"
#include "sony_camera.h"

namespace {

Adafruit_NeoPixel pixels(NEOPIXEL_COUNT, NEOPIXEL_PIN, NEO_GRB + NEO_KHZ800);
SonyCamera camera;

uint32_t flashUntilMs = 0;
uint32_t currentColor = 0xFFFFFFFF;
bool wasConnected = false;

// There is no GPS or network time in this test, so the clock sent to the
// camera = firmware build time (UTC, injected by PlatformIO as BUILD_UNIX_TIME)
// + uptime. Close enough for testing, and avoids setting the camera's clock
// to a fixed fake date.
void setColor(uint32_t color) {
  if (color == currentColor) return;
  currentColor = color;
  pixels.fill(color);
  pixels.show();
}

void updateLed() {
  if ((int32_t)(flashUntilMs - millis()) > 0) {
    setColor(pixels.Color(255, 255, 255));
  } else if (camera.isConnected()) {
    setColor(pixels.Color(0, 255, 0));
  } else {
    setColor(pixels.Color(255, 0, 0));
  }
}

void printHelp() {
  Serial.println();
  Serial.println("Commands:  t = take picture   g = geotagged picture   h = help");
  Serial.printf("Camera: %s, location service: %s\n",
                camera.isConnected() ? "connected" : "not connected",
                camera.hasLocationService() ? "available" : "not available");
}

void takePicture() {
  camera.shoot();
  flashUntilMs = millis() + 150;
  Serial.println("CAM: picture taken");
}

bool sendTestLocation() {
  if (!camera.hasLocationService()) {
    Serial.println("CAM: camera has no location service - cannot geotag");
    return false;
  }
  const uint64_t nowUsec =
      (uint64_t)BUILD_UNIX_TIME * 1000000ULL + (uint64_t)millis() * 1000ULL;
  sony::Location loc{TEST_LAT_E7, TEST_LON_E7, sony::utcFromEpochUsec(nowUsec)};
  camera.sendLocation(loc, CAMERA_TZ_OFFSET_MIN, CAMERA_DST_OFFSET_MIN);
  Serial.printf(
      "CAM: location sent: %.7f, %.7f  %04u-%02u-%02u %02u:%02u:%02u UTC\n",
      TEST_LAT_E7 / 1e7, TEST_LON_E7 / 1e7, loc.utc.year, loc.utc.month,
      loc.utc.day, loc.utc.hour, loc.utc.minute, loc.utc.second);
  return true;
}

void handleCommand(char c) {
  switch (c) {
    case 't':
    case 'T':
      if (!camera.isConnected()) break;
      takePicture();
      return;
    case 'g':
    case 'G':
      if (!camera.isConnected()) break;
      if (sendTestLocation()) {
        delay(500);  // give the camera a moment to apply the location
        takePicture();
      }
      return;
    case 'h':
    case 'H':
    case '?':
      printHelp();
      return;
    default:
      return;  // ignore newlines and other keys
  }
  Serial.println("CAM: not connected yet - wait for 'Camera ready'");
}

}  // namespace

void setup() {
  Serial.begin(115200);  // USB serial (console)
  delay(1500);           // give the USB serial monitor time to attach

#if CONFIG_IDF_TARGET_ESP32C6 && USE_EXTERNAL_ANTENNA
  // XIAO ESP32-C6 RF switch: GPIO14 (WIFI_ANT_CONFIG) HIGH selects U.FL.
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, HIGH);
#endif

  pixels.begin();
  pixels.setBrightness(NEOPIXEL_BRIGHTNESS);
  updateLed();

  Serial.println("\n=== Sony camera basic test ===");
  Serial.printf("Looking for camera \"%s\". Put it on the Bluetooth pairing "
                "screen the first time.\n", CAMERA_BLE_NAME);
  camera.begin(DEVICE_BLE_NAME, CAMERA_BLE_NAME);
}

void loop() {
  updateLed();

  if (!camera.isConnected()) {
    if (wasConnected) {
      wasConnected = false;
      Serial.println("CAM: connection lost, searching again...");
    }
    if (camera.cameraFound()) {
      camera.connect();
    } else if (!camera.isScanning()) {
      camera.startScan(BLE_SCAN_SECONDS);
    }
  } else if (!wasConnected) {
    wasConnected = true;
    Serial.println("CAM: Camera ready");
    printHelp();
  }

  while (Serial.available()) handleCommand((char)Serial.read());
  delay(10);
}
