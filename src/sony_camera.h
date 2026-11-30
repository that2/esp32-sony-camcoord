#pragma once
// BLE link to a Sony camera: remote-control service (shutter) and location
// service (geotagging). Protocol references:
//   - https://github.com/coral/freemote (remote control, service FF00)
//   - https://github.com/whc2001/ILCE7M3ExternalGps/blob/main/PROTOCOL_EN.md
//     (location, service DD00)
#include <Arduino.h>
#include <BLEDevice.h>
#include <sony_protocol.h>

#include <atomic>

class SonyCamera {
 public:
  void begin(const char* deviceName, const char* cameraName);

  // Non-blocking scan for the camera; cameraFound() turns true on a match.
  void startScan(uint32_t seconds);
  bool isScanning() const { return scanning_; }
  bool cameraFound() const { return found_; }

  // Blocking (a few seconds): connect, pair if needed, discover services.
  bool connect();
  bool isConnected() const { return connected_; }
  bool hasLocationService() const { return locWrite_ != nullptr; }

  // Full press-and-release shutter sequence (~300 ms).
  void shoot();
  // Push a location packet to the camera. Returns false if unsupported.
  bool sendLocation(const sony::Location& loc, int16_t tzOffsetMin,
                    int16_t dstOffsetMin);

  // Called from BLE stack callbacks.
  void handleAdvertisement(BLEAdvertisedDevice& dev);
  void handleScanEnd() { scanning_ = false; }
  void handleDisconnect();

 private:
  bool setupRemoteControl(BLERemoteService* svc);
  void setupLocation(BLERemoteService* svc);

  const char* cameraName_ = nullptr;
  BLEClient* client_ = nullptr;
  esp_bd_addr_t address_ = {};
  esp_ble_addr_type_t addressType_ = BLE_ADDR_TYPE_PUBLIC;

  BLERemoteCharacteristic* remoteCommand_ = nullptr;  // FF01
  BLERemoteCharacteristic* locWrite_ = nullptr;       // DD11
  bool locNeedsTimezone_ = true;                      // from DD21

  std::atomic<bool> scanning_{false};
  std::atomic<bool> found_{false};
  std::atomic<bool> connected_{false};
};
