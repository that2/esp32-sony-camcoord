#pragma once
// Pure (hardware-independent) helpers for the Sony BLE location protocol.
// Kept free of Arduino dependencies so they can be unit-tested natively
// (`pio test -e native`).
//
// Packet layout, all multi-byte fields big-endian (see
// https://github.com/whc2001/ILCE7M3ExternalGps/blob/main/PROTOCOL_EN.md):
//   0-1   payload length (excludes these two bytes)
//   2-4   08 02 FC
//   5     03 = time zone/DST included, 00 = not included
//   6-10  00 00 10 10 10
//   11-14 latitude  * 1e7 (int32)
//   15-18 longitude * 1e7 (int32)
//   19-20 UTC year, 21 month, 22 day, 23 hour, 24 minute, 25 second
//   26-90 zero padding
//   91-92 time-zone offset, minutes (int16)   } only when byte 5 == 03
//   93-94 DST offset, minutes (int16)         }
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace sony {

constexpr size_t kLocationPacketMaxLen = 95;

struct UtcTime {
  uint16_t year;
  uint8_t month, day, hour, minute, second;
};

struct Location {
  int32_t latE7;  // degrees * 1e7
  int32_t lonE7;  // degrees * 1e7
  UtcTime utc;
};

// Unix epoch microseconds -> UTC calendar time (H. Hinnant's civil_from_days;
// valid well past 2038 regardless of the platform's time_t width).
inline UtcTime utcFromEpochUsec(uint64_t epochUsec) {
  UtcTime t;
  int64_t secs = (int64_t)(epochUsec / 1000000ULL);
  int64_t days = secs / 86400;
  int32_t sod = (int32_t)(secs % 86400);
  t.hour = sod / 3600;
  t.minute = (sod % 3600) / 60;
  t.second = sod % 60;

  days += 719468;
  int64_t era = days / 146097;
  uint32_t doe = (uint32_t)(days - era * 146097);
  uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  uint32_t mp = (5 * doy + 2) / 153;
  t.day = doy - (153 * mp + 2) / 5 + 1;
  t.month = mp < 10 ? mp + 3 : mp - 9;
  t.year = (uint16_t)(yoe + era * 400 + (t.month <= 2 ? 1 : 0));
  return t;
}

// Builds a location packet into `out` (>= kLocationPacketMaxLen bytes).
// Returns its length: 95 with time zone/DST, 91 without.
inline size_t buildLocationPacket(uint8_t* out, const Location& loc,
                                  bool withTimezone, int16_t tzOffsetMin,
                                  int16_t dstOffsetMin) {
  auto put16 = [](uint8_t* p, uint16_t v) {
    p[0] = v >> 8;
    p[1] = v & 0xFF;
  };
  auto put32 = [](uint8_t* p, uint32_t v) {
    p[0] = v >> 24;
    p[1] = (v >> 16) & 0xFF;
    p[2] = (v >> 8) & 0xFF;
    p[3] = v & 0xFF;
  };

  const size_t len = withTimezone ? 95 : 91;
  memset(out, 0, len);
  put16(out + 0, (uint16_t)(len - 2));
  out[2] = 0x08;
  out[3] = 0x02;
  out[4] = 0xFC;
  out[5] = withTimezone ? 0x03 : 0x00;
  out[8] = out[9] = out[10] = 0x10;
  put32(out + 11, (uint32_t)loc.latE7);
  put32(out + 15, (uint32_t)loc.lonE7);
  put16(out + 19, loc.utc.year);
  out[21] = loc.utc.month;
  out[22] = loc.utc.day;
  out[23] = loc.utc.hour;
  out[24] = loc.utc.minute;
  out[25] = loc.utc.second;
  if (withTimezone) {
    put16(out + 91, (uint16_t)tzOffsetMin);
    put16(out + 93, (uint16_t)dstOffsetMin);
  }
  return len;
}

}  // namespace sony
