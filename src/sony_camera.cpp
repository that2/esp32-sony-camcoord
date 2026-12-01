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

// Sony manufacturer data: 2D 01 (Sony) 03 00 (camera), protocol version,
// model code, then 3-byte status groups [type, bitmap, unused] (see
// PROTOCOL_EN.md). Type 0x22 = pairing / location-sync status.
void logCameraStatus(BLEAdvertisedDevice& dev) {
  if (!dev.haveManufacturerData()) return;
  String md = dev.getManufacturerData();
  const uint8_t* d = (const uint8_t*)md.c_str();
  const size_t n = md.length();
  Serial.print("CAM: advertised data: ");
  printHex(d, n);
  Serial.println();
  for (size_t i = 8; i + 1 < n; i += 3) {
    if (d[i] == 0x00) break;
    if (d[i] == 0x22) {
      const uint8_t b = d[i + 1];
      Serial.printf(
          "CAM: status 0x22=%02X: pairing supported=%d, paired=%d, "
          "location sync supported=%d, location sync enabled=%d\n",
          b, !!(b & 0x80), !!(b & 0x40), !!(b & 0x20), !!(b & 0x10));
    }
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
  uint32_t onPassKeyRequest() override {
    Serial.println("BLE: pairing - passkey requested, answering 123456");
    return 123456;
  }
  void onPassKeyNotify(uint32_t pass_key) override {
    Serial.printf("BLE: pairing - passkey to show: %06u\n", pass_key);
  }
  bool onSecurityRequest() override {
    Serial.println("BLE: pairing - security request from camera, accepting");
    return true;
  }
  bool onConfirmPIN(uint32_t pin) override {
    Serial.printf("BLE: pairing - numeric comparison %06u, accepting "
                  "(confirm on the camera)\n", pin);
    return true;
  }
#if defined(CONFIG_BLUEDROID_ENABLED)
  // Bluedroid (classic ESP32).
  void onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) override {
    Serial.printf("BLE: pairing %s (reason 0x%02X)\n",
                  cmpl.success ? "success" : "FAILED", cmpl.fail_reason);
  }
#else
  // NimBLE (ESP32-C6): called on success and failure; status 0 = success.
  void onAuthenticationComplete(ble_gap_conn_desc* desc, int status) override {
    Serial.printf("BLE: pairing %s (status %d, bonded %d)\n",
                  status == 0 ? "success" : "FAILED", status,
                  desc ? desc->sec_state.bonded : 0);
  }
#endif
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
#if defined(CONFIG_BLUEDROID_ENABLED)
  // Classic ESP32 (Bluedroid): reproduce the original, known-working
  // firmware - request encryption (ESP_BLE_SEC_ENCRYPT) on the connect event
  // with the stack's default IO capability. setAuthenticationMode() is what
  // enables security in Arduino core 3.x (and with it encrypt-on-connect).
  BLESecurity::setAuthenticationMode(true /*bond*/, false /*mitm*/,
                                     true /*secure connections*/);
  BLESecurity::setEncryptionLevel(ESP_BLE_SEC_ENCRYPT);
#else
  // ESP32-C6 (NimBLE). NOTE: the ZV-1F has so far refused every pairing
  // attempt from this stack (drops the link, no SMP error).
  // Mirror the security the original (Bluedroid) firmware offered: keyboard
  // + display capability with MITM protection and bonding. The camera has a
  // screen and an OK button, so this leads to numeric-comparison pairing,
  // which we auto-accept (onConfirmPIN). "Just Works" (no I/O, no MITM) was
  // rejected by the ZV-1F: it dropped the link without an SMP error.
  // Keys are stored in NVS, so pairing happens only once.
  BLESecurity::setCapability(ESP_IO_CAP_KBDISP);
  BLESecurity::setAuthenticationMode(true /*bond*/, true /*mitm*/,
                                     true /*secure connections*/);

  // Publish the standard GAP service (Device Name). During pairing the
  // camera reads our Device Name (Read By Type 0x2A00) before answering the
  // Pairing Request; with no GATT server NimBLE has no attributes at all,
  // answers "Attribute Not Found", and the camera stalls until the 30 s SMP
  // timeout (seen with the nRF sniffer). Bluedroid always publishes it.
  // Creating + starting a server registers GAP/GATT and sets the name; no
  // advertising is started.
  BLEDevice::createServer()->start();
#endif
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
  // Ignore late results: the scan stops asynchronously, and a stray callback
  // must not overwrite address_ while connect() is using it.
  if (found_ || !scanning_ || !dev.haveName()) return;
  Serial.printf("BLE: found device: %s\n", dev.getName().c_str());
  if (dev.getName() != cameraName_) return;

  address_ = dev.getAddress();
  addressType_ = dev.getAddressType();  // stored separately on Bluedroid
  logCameraStatus(dev);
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
  // cannot clear them, so reusing it would keep stale objects. Deleting a
  // disconnected client is safe (its destructor waits for the disconnect).
  if (client_ && !client_->isConnected()) {
    delete client_;
    client_ = nullptr;
  }
  if (!client_) {
    client_ = BLEDevice::createClient();
    client_->setClientCallbacks(&s_clientCallbacks);
  }

  // The library keeps a global "security started" flag that is not always
  // cleared after a failed attempt; a stale flag makes secureConnection()
  // skip pairing and wait forever.
  BLESecurity::resetSecurity();

  Serial.printf("BLE: connecting to %s\n", address_.toString().c_str());
  if (!client_->connect(address_, addressType_)) {
    Serial.println("BLE: connect failed");
    return false;
  }

  // Encrypt/pair immediately, before any other traffic (no MTU exchange, no
  // service discovery) - this is what the original Bluedroid firmware did
  // (it requested encryption on the connect event). Pairing started after
  // GATT activity made the ZV-1F drop the link. First time: camera must be
  // on its Bluetooth "Pairing" screen; afterwards the stored bond is reused.
  // No MTU change: 95-byte location writes are split automatically.
  Serial.println("BLE: requesting encryption / pairing...");
  if (!client_->secureConnection()) {
    Serial.println("BLE: pairing/encryption FAILED");
    if (client_->isConnected()) client_->disconnect();
    return false;
  }
  Serial.println("BLE: link encrypted");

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

  // The camera may have dropped the link during setup (e.g. it refused to
  // pair); the disconnect callback can fire before we get here.
  if (!client_->isConnected()) {
    Serial.println("BLE: camera disconnected during setup (pairing refused?)");
    remoteCommand_ = nullptr;
    locWrite_ = nullptr;
    return false;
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
    String cfg = config->readValue();
    if (cfg.length() > 4) locNeedsTimezone_ = (cfg[4] & 0x02) != 0;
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
