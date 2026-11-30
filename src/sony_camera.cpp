#include "sony_camera.h"

namespace {

SonyCamera* s_camera = nullptr;  // for C-style BLE callbacks

const char* REMOTE_SERVICE_UUID = "8000FF00-FF00-FFFF-FFFF-FFFFFFFFFFFF";
const char* LOCATION_SERVICE_UUID = "8000DD00-DD00-FFFF-FFFF-FFFFFFFFFFFF";

// Remote-control commands written to FF01 (see freemote).
uint8_t FOCUS_DOWN[] = {0x01, 0x07};
uint8_t FOCUS_UP[] = {0x01, 0x06};
uint8_t SHUTTER_DOWN[] = {0x01, 0x09};
uint8_t SHUTTER_UP[] = {0x01, 0x08};

void printHex(const uint8_t* data, size_t length) {
  for (size_t i = 0; i < length; i++) {
    Serial.printf("%02X%s", data[i], i + 1 < length ? " " : "");
  }
}

void logNotify(BLERemoteCharacteristic* chr, uint8_t* data, size_t length,
               bool) {
  Serial.printf("BLE: notify from %s: ", chr->getUUID().toString().c_str());
  printHex(data, length);
  Serial.println();
}

// DD01: location-link status from the camera.
void locationStatusNotify(BLERemoteCharacteristic*, uint8_t* data,
                          size_t length, bool) {
  if (length >= 4 && data[0] == 0x03 && data[1] == 0x01 && data[2] == 0x02) {
    Serial.printf("CAM: location link %s on camera\n",
                  data[3] ? "ENABLED" : "DISABLED");
  } else {
    Serial.print("CAM: location status: ");
    printHex(data, length);
    Serial.println();
  }
}

class ScanCallbacks : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice dev) override {
    if (s_camera) s_camera->handleAdvertisement(dev);
  }
};

class ClientCallbacks : public BLEClientCallbacks {
  void onConnect(BLEClient*) override { Serial.println("BLE: connected"); }
  void onDisconnect(BLEClient*) override {
    if (s_camera) s_camera->handleDisconnect();
  }
};

// Accept any pairing request from the camera.
class SecurityCallbacks : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 123456; }
  void onPassKeyNotify(uint32_t pass_key) override {
    Serial.printf("BLE: passkey notify %u\n", pass_key);
  }
  bool onSecurityRequest() override { return true; }
  bool onConfirmPIN(uint32_t) override { return true; }
  void onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) override {
    Serial.printf("BLE: pairing %s\n", cmpl.success ? "success" : "FAILED");
  }
};

ClientCallbacks s_clientCallbacks;

void onScanComplete(BLEScanResults) {
  if (s_camera) s_camera->handleScanEnd();
}

}  // namespace

void SonyCamera::begin(const char* deviceName, const char* cameraName) {
  s_camera = this;
  cameraName_ = cameraName;

  BLEDevice::init(deviceName);
  BLEDevice::setEncryptionLevel(ESP_BLE_SEC_ENCRYPT);
  BLEDevice::setSecurityCallbacks(new SecurityCallbacks());

  BLEScan* scan = BLEDevice::getScan();
  scan->setAdvertisedDeviceCallbacks(new ScanCallbacks());
  scan->setActiveScan(true);
}

void SonyCamera::startScan(uint32_t seconds) {
  if (scanning_ || connected_) return;
  found_ = false;
  scanning_ = true;
  Serial.println("BLE: scanning for camera...");
  BLEScan* scan = BLEDevice::getScan();
  scan->clearResults();
  if (!scan->start(seconds, onScanComplete, false)) {
    scanning_ = false;
  }
}

void SonyCamera::handleAdvertisement(BLEAdvertisedDevice& dev) {
  if (found_ || !dev.haveName()) return;
  Serial.printf("BLE: found device: %s\n", dev.getName().c_str());
  if (dev.getName() != cameraName_) return;

  memcpy(address_, *dev.getAddress().getNative(), sizeof(address_));
  addressType_ = dev.getAddressType();
  found_ = true;
  dev.getScan()->stop();
  scanning_ = false;
  Serial.printf("BLE: camera found at %s\n",
                dev.getAddress().toString().c_str());
}

void SonyCamera::handleDisconnect() {
  connected_ = false;
  remoteCommand_ = nullptr;
  locWrite_ = nullptr;
  Serial.println("BLE: disconnected");
}

bool SonyCamera::connect() {
  found_ = false;  // next attempt starts with a fresh scan
  // A fresh client per connection: BLEClient caches discovered services and
  // cannot clear them, so reusing it would keep stale objects. The previous
  // client is already unregistered by its disconnect event and safe to free.
  if (client_ && !client_->isConnected()) {
    delete client_;
    client_ = nullptr;
  }
  if (!client_) {
    client_ = BLEDevice::createClient();
    client_->setClientCallbacks(&s_clientCallbacks);
  }

  BLEAddress addr(address_);
  Serial.printf("BLE: connecting to %s\n", addr.toString().c_str());
  if (!client_->connect(addr, addressType_)) {
    Serial.println("BLE: connect failed");
    return false;
  }
  // Larger MTU lets the 95-byte location packet go out in one write
  // (the stack falls back to a long write otherwise).
  client_->setMTU(128);

  BLERemoteService* remote = client_->getService(REMOTE_SERVICE_UUID);
  if (!remote || !setupRemoteControl(remote)) {
    Serial.println("BLE: remote-control service not found");
    client_->disconnect();
    return false;
  }

  BLERemoteService* location = client_->getService(LOCATION_SERVICE_UUID);
  if (location) {
    setupLocation(location);
  } else {
    Serial.println(
        "CAM: no location service (DD00) - geotagging unavailable, "
        "shutter still works");
  }

  connected_ = true;
  return true;
}

bool SonyCamera::setupRemoteControl(BLERemoteService* svc) {
  remoteCommand_ = svc->getCharacteristic(BLEUUID((uint16_t)0xFF01));
  BLERemoteCharacteristic* notify =
      svc->getCharacteristic(BLEUUID((uint16_t)0xFF02));
  if (!remoteCommand_) return false;
  if (notify && notify->canNotify()) notify->registerForNotify(logNotify);
  return true;
}

void SonyCamera::setupLocation(BLERemoteService* svc) {
  BLERemoteCharacteristic* status = svc->getCharacteristic(BLEUUID((uint16_t)0xDD01));
  BLERemoteCharacteristic* write = svc->getCharacteristic(BLEUUID((uint16_t)0xDD11));
  BLERemoteCharacteristic* config = svc->getCharacteristic(BLEUUID((uint16_t)0xDD21));
  BLERemoteCharacteristic* lock = svc->getCharacteristic(BLEUUID((uint16_t)0xDD30));
  BLERemoteCharacteristic* enable = svc->getCharacteristic(BLEUUID((uint16_t)0xDD31));

  if (!write) {
    Serial.println("CAM: location write characteristic (DD11) missing");
    return;
  }
  if (status && status->canNotify()) {
    status->registerForNotify(locationStatusNotify);
  }

  // DD21 byte 4 bit 1: camera wants time-zone + DST offsets in each packet.
  locNeedsTimezone_ = true;
  if (config && config->canRead()) {
    std::string cfg = config->readValue();
    if (cfg.size() > 4) locNeedsTimezone_ = (cfg[4] & 0x02) != 0;
  }

  // Newer firmware: lock the location endpoint and enable updates.
  uint8_t one = 0x01;
  if (lock) lock->writeValue(&one, 1, true);
  if (enable) enable->writeValue(&one, 1, true);

  locWrite_ = write;
  Serial.printf("CAM: location service ready (timezone %s)\n",
                locNeedsTimezone_ ? "required" : "not required");
}

void SonyCamera::shoot() {
  // Snapshot: the disconnect callback (BLE task) may clear the member. The
  // object itself stays alive until the client is deleted on next connect().
  BLERemoteCharacteristic* cmd = remoteCommand_;
  if (!connected_ || !cmd) return;
  cmd->writeValue(FOCUS_DOWN, 2, true);
  delay(100);
  cmd->writeValue(SHUTTER_DOWN, 2, true);
  delay(100);
  cmd->writeValue(SHUTTER_UP, 2, true);
  delay(100);
  cmd->writeValue(FOCUS_UP, 2, true);
}

bool SonyCamera::sendLocation(const sony::Location& loc, int16_t tzOffsetMin,
                              int16_t dstOffsetMin) {
  BLERemoteCharacteristic* chr = locWrite_;  // see shoot()
  if (!connected_ || !chr) return false;
  uint8_t packet[sony::kLocationPacketMaxLen];
  size_t len = sony::buildLocationPacket(packet, loc, locNeedsTimezone_,
                                         tzOffsetMin, dstOffsetMin);
  chr->writeValue(packet, len, true);
  return true;
}
