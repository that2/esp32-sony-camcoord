// ESP32-C6 (Seeed XIAO) BLE remote + geotagger for Sony cameras (ZV-1F).
//
// - Fires the shutter on MAVLink trigger commands from an ArduPilot FC.
// - Streams the FC's GPS position/time to the camera's location service so
//   photos are geotagged in EXIF (CamCoord approach, Sony DD00 service).
//
// LED status:
//   red    - looking for the camera
//   blue   - camera connected, no fresh GPS fix to send
//   green  - camera connected and receiving location
//   white  - short flash after each shot
#include <Adafruit_NeoPixel.h>
#include <Arduino.h>

#include "config.h"
#include "mavlink_link.h"
#include "sony_camera.h"

namespace {

Adafruit_NeoPixel pixels(NEOPIXEL_COUNT, NEOPIXEL_PIN, NEO_GRB + NEO_KHZ800);
SonyCamera camera;

uint32_t lastLocationSentMs = 0;
uint32_t lastFixSentRxMs = 0;  // rxMs of the fix last sent to the camera
uint32_t flashUntilMs = 0;
uint32_t currentColor = 0xFFFFFFFF;
// After a failed connect, wait before retrying: back-to-back pairing requests
// make the camera answer "Repeated Attempts" (SMP reason 9).
constexpr uint32_t CONNECT_RETRY_DELAY_MS = 3000;
uint32_t nextConnectMs = 0;

#if ENABLE_GPIO_TRIGGER
volatile bool gpioTrigger = false;
void IRAM_ATTR onTriggerPin() { gpioTrigger = true; }
#endif

void setColor(uint32_t color) {
  if (color == currentColor) return;  // show() blocks interrupts; skip no-ops
  currentColor = color;
  pixels.fill(color);
  pixels.show();
}

// Send the latest fix to the camera. With onlyIfNew, skip if this exact fix
// was already sent (used right before a shot to keep latency low).
bool pushLocation(bool onlyIfNew) {
  if (!camera.hasLocationService()) return false;
  mav::GeoFix fix;
  if (!mav::latestFix(fix)) return false;
  const uint32_t now = millis();
  if (now - fix.rxMs > LOCATION_MAX_AGE_MS) return false;
  if (onlyIfNew && fix.rxMs == lastFixSentRxMs) return true;

  // Advance the fix timestamp to "now" so the camera clock stays accurate.
  uint64_t utcNow = fix.utcUsec + (uint64_t)(now - fix.rxMs) * 1000ULL;
  sony::Location loc{fix.latE7, fix.lonE7, sony::utcFromEpochUsec(utcNow)};
  camera.sendLocation(loc, CAMERA_TZ_OFFSET_MIN, CAMERA_DST_OFFSET_MIN);
  lastFixSentRxMs = fix.rxMs;
  lastLocationSentMs = now;
  return true;
}

bool locationFresh() {
  return camera.hasLocationService() &&
         millis() - lastLocationSentMs < 2 * LOCATION_UPDATE_INTERVAL_MS + 500;
}

void takePicture() {
  pushLocation(true);  // make sure the camera has the newest position
  camera.shoot();
  Serial.println("CAM: picture taken");
  flashUntilMs = millis() + 150;
}

void updateLed() {
  if ((int32_t)(flashUntilMs - millis()) > 0) {
    setColor(pixels.Color(255, 255, 255));
  } else if (!camera.isConnected()) {
    setColor(pixels.Color(255, 0, 0));
  } else if (locationFresh()) {
    setColor(pixels.Color(0, 255, 0));
  } else {
    setColor(pixels.Color(0, 0, 255));
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);  // USB serial (console)

#if CONFIG_IDF_TARGET_ESP32C6 && USE_EXTERNAL_ANTENNA
  // XIAO ESP32-C6 RF switch: the board variant selects the on-board antenna
  // at boot; GPIO14 (WIFI_ANT_CONFIG) HIGH switches to the U.FL connector.
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, HIGH);
#endif
  pixels.begin();
  pixels.setBrightness(NEOPIXEL_BRIGHTNESS);
  updateLed();

#if ENABLE_GPIO_TRIGGER
  pinMode(TRIGGER_PIN, INPUT_PULLDOWN);
  attachInterrupt(digitalPinToInterrupt(TRIGGER_PIN), onTriggerPin, RISING);
#endif

  camera.begin(DEVICE_BLE_NAME, CAMERA_BLE_NAME);
  mav::begin();
}

void loop() {
  updateLed();

  if (!camera.isConnected()) {
    mav::setCameraReady(false);
#if ENABLE_GPIO_TRIGGER
    gpioTrigger = false;
#endif
    while (Serial.available()) Serial.read();  // drop bench keys while offline
    if ((int32_t)(millis() - nextConnectMs) < 0) {
      // waiting before the next attempt
    } else if (camera.cameraFound()) {
      if (camera.connect()) {
        mav::setCameraReady(true);
        Serial.println("CAM: Camera ready (bench command: t = take picture)");
      } else {
        Serial.printf("BLE: retrying in %u s\n", (unsigned)(CONNECT_RETRY_DELAY_MS / 1000));
        nextConnectMs = millis() + CONNECT_RETRY_DELAY_MS;
      }
    } else if (!camera.isScanning()) {
      camera.startScan(BLE_SCAN_SECONDS);
    }
    delay(10);
    return;
  }

  bool trigger = mav::takeTrigger();
  // Bench test without the flight controller: 't' in the serial monitor.
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == 't' || c == 'T') {
      Serial.println("CAM: bench trigger");
      trigger = true;
    }
  }
#if ENABLE_GPIO_TRIGGER
  if (gpioTrigger) {
    gpioTrigger = false;
    trigger = true;
  }
#endif
  if (trigger) {
    takePicture();
  } else if (millis() - lastLocationSentMs >= LOCATION_UPDATE_INTERVAL_MS) {
    pushLocation(false);
  }
  delay(5);
}
