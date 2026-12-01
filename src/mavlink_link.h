#pragma once
// MAVLink link to an ArduPilot flight controller (UART2 on the DevKit V1,
// UART1 on the XIAO ESP32-C6).
//
// Runs in its own FreeRTOS task so the UART is drained continuously, even
// while the main loop is blocked in a BLE connect or write.
//
//  - Announces itself as a camera component (HEARTBEAT, MAV_TYPE_CAMERA).
//  - Requests and parses GPS_RAW_INT (+ SYSTEM_TIME as a time fallback).
//  - Accepts trigger commands addressed to it (or broadcast):
//      MAV_CMD_DO_DIGICAM_CONTROL (param5 == 1)  <- ArduPilot CAM1_TYPE = 5
//      MAV_CMD_IMAGE_START_CAPTURE (1 image)
//    and replies with COMMAND_ACK.
#include <Arduino.h>

namespace mav {

struct GeoFix {
  int32_t latE7;     // degrees * 1e7
  int32_t lonE7;     // degrees * 1e7
  uint64_t utcUsec;  // UTC epoch time of the fix (microseconds)
  uint32_t rxMs;     // millis() when the fix was received
};

void begin();

// Latest 3D GPS fix with a known UTC time. Returns false if none yet.
bool latestFix(GeoFix& out);

// True if an autopilot heartbeat was seen in the last few seconds.
bool autopilotAlive();

// Tell the link whether the camera can take pictures right now; trigger
// commands are rejected (MAV_RESULT_TEMPORARILY_REJECTED) when it cannot.
void setCameraReady(bool ready);

// Consume one pending trigger request. Returns true if there was one.
bool takeTrigger();

}  // namespace mav
