#include "mavlink_link.h"

#include <atomic>

#include <common/mavlink.h>

#include "config.h"

namespace mav {
namespace {

constexpr uint64_t kMinValidEpochUsec = 1600000000ULL * 1000000ULL;  // 2020
constexpr uint32_t kHeartbeatPeriodMs = 1000;
constexpr uint32_t kAutopilotTimeoutMs = 3000;
constexpr uint32_t kGpsStaleMs = 3000;
constexpr uint32_t kStreamRequestPeriodMs = 5000;
constexpr int kMaxPendingTriggers = 5;

#if CONFIG_IDF_TARGET_ESP32C6
// UART1. (On the ESP32-C6, Serial2 is the low-power UART, which is fixed
// to GPIO4/5 and cannot be routed to the RX/TX pads.)
HardwareSerial& uart = Serial1;
#else
// Classic ESP32 (DevKit V1): UART2, the RX2/TX2 pins.
HardwareSerial& uart = Serial2;
#endif

portMUX_TYPE fixMux = portMUX_INITIALIZER_UNLOCKED;
GeoFix fix = {};
bool fixValid = false;

std::atomic<bool> cameraReady{false};
std::atomic<int> pendingTriggers{0};
std::atomic<uint32_t> lastAutopilotMs{0};

// Learned from the autopilot heartbeat; we share its system ID so ArduPilot
// routes component-directed messages (e.g. camera triggers) to us.
uint8_t vehicleSysId = 1;
bool vehicleSeen = false;

// SYSTEM_TIME fallback for UTC when GPS_RAW_INT carries boot time only.
uint64_t sysTimeUsec = 0;
uint32_t sysTimeRxMs = 0;

uint32_t lastGpsMs = 0;

void send(const mavlink_message_t& msg) {
  uint8_t buf[MAVLINK_MAX_PACKET_LEN];
  uint16_t len = mavlink_msg_to_send_buffer(buf, &msg);
  uart.write(buf, len);
}

void sendHeartbeat() {
  mavlink_message_t msg;
  mavlink_msg_heartbeat_pack(vehicleSysId, MAVLINK_COMPONENT_ID, &msg,
                             MAV_TYPE_CAMERA, MAV_AUTOPILOT_INVALID, 0, 0,
                             MAV_STATE_ACTIVE);
  send(msg);
}

void requestMessageInterval(uint32_t msgId, int32_t intervalUs) {
  mavlink_message_t msg;
  mavlink_msg_command_long_pack(vehicleSysId, MAVLINK_COMPONENT_ID, &msg,
                                vehicleSysId, MAV_COMP_ID_AUTOPILOT1,
                                MAV_CMD_SET_MESSAGE_INTERVAL, 0, msgId,
                                intervalUs, 0, 0, 0, 0, 0);
  send(msg);
}

// shotQueued: result_param2 = 1 marks an ACK for a command that actually
// queued a picture, so FC-side scripts can log each shot from the ACK alone
// (other DO_DIGICAM_CONTROL commands are also ACCEPTED, with result_param2 0).
void sendAck(const mavlink_message_t& req, uint16_t command, uint8_t result,
             bool shotQueued = false) {
  mavlink_message_t msg;
  mavlink_msg_command_ack_pack(vehicleSysId, MAVLINK_COMPONENT_ID, &msg,
                               command, result, 0, shotQueued ? 1 : 0,
                               req.sysid, req.compid);
  send(msg);
}

bool queueTrigger() {
  if (!cameraReady) return false;
  int n = pendingTriggers.load();
  while (n < kMaxPendingTriggers &&
         !pendingTriggers.compare_exchange_weak(n, n + 1)) {
  }
  return n < kMaxPendingTriggers;
}

void handleCommandLong(const mavlink_message_t& msg) {
  mavlink_command_long_t cmd;
  mavlink_msg_command_long_decode(&msg, &cmd);

  const bool forUs = cmd.target_component == MAVLINK_COMPONENT_ID;
  const bool broadcast = cmd.target_component == 0;
  if ((!forUs && !broadcast) ||
      (cmd.target_system != 0 && cmd.target_system != vehicleSysId)) {
    return;
  }

  switch (cmd.command) {
    case MAV_CMD_DO_DIGICAM_CONTROL: {
      // param5 = "shoot" command; ArduPilot sends 1 for a single picture.
      if (lroundf(cmd.param5) != 1) {
        sendAck(msg, cmd.command, MAV_RESULT_ACCEPTED);  // nothing to do
        return;
      }
      bool ok = queueTrigger();
      Serial.printf("MAV: DO_DIGICAM_CONTROL from %u/%u -> %s\n", msg.sysid,
                    msg.compid, ok ? "trigger" : "rejected (camera not ready)");
      sendAck(msg, cmd.command,
              ok ? MAV_RESULT_ACCEPTED : MAV_RESULT_TEMPORARILY_REJECTED, ok);
      return;
    }
    case MAV_CMD_IMAGE_START_CAPTURE: {
      // param3 = total images; only single shots are supported.
      if (lroundf(cmd.param3) != 1) {
        sendAck(msg, cmd.command, MAV_RESULT_UNSUPPORTED);
        return;
      }
      bool ok = queueTrigger();
      Serial.printf("MAV: IMAGE_START_CAPTURE from %u/%u -> %s\n", msg.sysid,
                    msg.compid, ok ? "trigger" : "rejected (camera not ready)");
      sendAck(msg, cmd.command,
              ok ? MAV_RESULT_ACCEPTED : MAV_RESULT_TEMPORARILY_REJECTED, ok);
      return;
    }
    default:
      // Only answer commands explicitly addressed to us; stay quiet on
      // broadcasts meant for other components.
      if (forUs) sendAck(msg, cmd.command, MAV_RESULT_UNSUPPORTED);
      return;
  }
}

// Last GPS state printed to the console (-1 = none / GPS data lost), so the
// log shows a line only when the state changes.
int lastGpsState = -1;
constexpr int kGpsStateNoTime = 100;  // 3D fix but no valid UTC time yet

const char* fixTypeName(uint8_t t) {
  switch (t) {
    case GPS_FIX_TYPE_NO_GPS: return "no GPS";
    case GPS_FIX_TYPE_NO_FIX: return "no fix";
    case GPS_FIX_TYPE_2D_FIX: return "2D fix";
    case GPS_FIX_TYPE_3D_FIX: return "3D fix";
    case GPS_FIX_TYPE_DGPS: return "DGPS fix";
    case GPS_FIX_TYPE_RTK_FLOAT: return "RTK float";
    case GPS_FIX_TYPE_RTK_FIXED: return "RTK fixed";
    default: return "other fix";
  }
}

void reportGpsState(int state, const mavlink_gps_raw_int_t& gps) {
  if (state == lastGpsState) return;
  lastGpsState = state;
  if (state == kGpsStateNoTime) {
    Serial.printf("MAV: GPS %s, %u sats, waiting for UTC time - not geotagging yet\n",
                  fixTypeName(gps.fix_type), gps.satellites_visible);
  } else if (gps.fix_type >= GPS_FIX_TYPE_3D_FIX) {
    Serial.printf("MAV: GPS %s, %u sats - geotagging (%.6f, %.6f)\n",
                  fixTypeName(gps.fix_type), gps.satellites_visible,
                  gps.lat / 1e7, gps.lon / 1e7);
  } else {
    Serial.printf("MAV: GPS %s (fix_type %u), %u sats - not geotagging\n",
                  fixTypeName(gps.fix_type), gps.fix_type,
                  gps.satellites_visible);
  }
}

void handleGpsRaw(const mavlink_message_t& msg) {
  mavlink_gps_raw_int_t gps;
  mavlink_msg_gps_raw_int_decode(&msg, &gps);
  const uint32_t now = millis();
  lastGpsMs = now;
  if (gps.fix_type < GPS_FIX_TYPE_3D_FIX) {
    reportGpsState(gps.fix_type, gps);
    return;
  }

  uint64_t utc = 0;
  if (gps.time_usec >= kMinValidEpochUsec) {
    utc = gps.time_usec;  // ArduPilot sends GPS epoch time here
  } else if (sysTimeUsec != 0) {
    utc = sysTimeUsec + (uint64_t)(now - sysTimeRxMs) * 1000ULL;
  } else {
    reportGpsState(kGpsStateNoTime, gps);
    return;  // position without a valid UTC time is useless to the camera
  }
  // One state for all fixes >= 3D: they are all used the same way.
  reportGpsState(GPS_FIX_TYPE_3D_FIX, gps);

  portENTER_CRITICAL(&fixMux);
  fix.latE7 = gps.lat;
  fix.lonE7 = gps.lon;
  fix.utcUsec = utc;
  fix.rxMs = now;
  fixValid = true;
  portEXIT_CRITICAL(&fixMux);
}

void handleMessage(const mavlink_message_t& msg) {
  switch (msg.msgid) {
    case MAVLINK_MSG_ID_HEARTBEAT: {
      if (msg.compid != MAV_COMP_ID_AUTOPILOT1) break;
      if (mavlink_msg_heartbeat_get_autopilot(&msg) == MAV_AUTOPILOT_INVALID)
        break;
      if (!vehicleSeen || vehicleSysId != msg.sysid) {
        Serial.printf("MAV: autopilot found, system ID %u\n", msg.sysid);
      }
      vehicleSysId = msg.sysid;
      vehicleSeen = true;
      lastAutopilotMs = millis();
      break;
    }
    case MAVLINK_MSG_ID_SYSTEM_TIME: {
      if (msg.compid != MAV_COMP_ID_AUTOPILOT1) break;
      uint64_t t = mavlink_msg_system_time_get_time_unix_usec(&msg);
      if (t >= kMinValidEpochUsec) {
        sysTimeUsec = t;
        sysTimeRxMs = millis();
      }
      break;
    }
    case MAVLINK_MSG_ID_GPS_RAW_INT:
      if (msg.compid == MAV_COMP_ID_AUTOPILOT1) handleGpsRaw(msg);
      break;
    case MAVLINK_MSG_ID_COMMAND_LONG:
      handleCommandLong(msg);
      break;
    default:
      break;
  }
}

void task(void*) {
  mavlink_message_t msg;
  mavlink_status_t status;
  uint32_t lastHeartbeat = 0;
  uint32_t lastStreamRequest = 0;

  for (;;) {
    while (uart.available()) {
      if (mavlink_parse_char(MAVLINK_COMM_0, (uint8_t)uart.read(), &msg,
                             &status)) {
        handleMessage(msg);
      }
    }

    const uint32_t now = millis();
    if (vehicleSeen && now - lastHeartbeat >= kHeartbeatPeriodMs) {
      lastHeartbeat = now;
      sendHeartbeat();
    }
    // Telemetry ports may not stream GPS by default (SRx_ params); ask for
    // it whenever it is missing. Not persistent, so re-ask after FC reboot.
    if (autopilotAlive() && now - lastGpsMs > kGpsStaleMs &&
        now - lastStreamRequest >= kStreamRequestPeriodMs) {
      lastStreamRequest = now;
      if (lastGpsState != -1) {
        Serial.println("MAV: GPS data lost");
        lastGpsState = -1;  // print the state again when data returns
      }
      Serial.println("MAV: requesting GPS_RAW_INT and SYSTEM_TIME streams");
      requestMessageInterval(MAVLINK_MSG_ID_GPS_RAW_INT,
                             MAVLINK_GPS_INTERVAL_US);
      requestMessageInterval(MAVLINK_MSG_ID_SYSTEM_TIME, 1000000);
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

}  // namespace

void begin() {
  uart.setRxBufferSize(2048);
  uart.begin(MAVLINK_BAUD, SERIAL_8N1, MAVLINK_UART_RX_PIN,
             MAVLINK_UART_TX_PIN);
  // Same core as loop() but higher priority: it preempts the main loop while
  // it is blocked on BLE, and sleeps between UART polls.
  // Last core: core 1 on the dual-core classic ESP32, core 0 on the single-core C6.
  xTaskCreatePinnedToCore(task, "mavlink", 4096, nullptr, 2, nullptr, portNUM_PROCESSORS - 1);
}

bool latestFix(GeoFix& out) {
  portENTER_CRITICAL(&fixMux);
  bool valid = fixValid;
  out = fix;
  portEXIT_CRITICAL(&fixMux);
  return valid;
}

bool autopilotAlive() {
  uint32_t last = lastAutopilotMs;
  return last != 0 && millis() - last < kAutopilotTimeoutMs;
}

void setCameraReady(bool ready) {
  cameraReady = ready;
  if (!ready) pendingTriggers = 0;  // never fire stale triggers on reconnect
}

bool takeTrigger() {
  int n = pendingTriggers.load();
  while (n > 0 && !pendingTriggers.compare_exchange_weak(n, n - 1)) {
  }
  return n > 0;
}

}  // namespace mav
