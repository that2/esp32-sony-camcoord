// Native unit tests for the Sony location protocol helpers.
// Run with: pio test -e native
#include <sony_protocol.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

using namespace sony;

void setUp() {}
void tearDown() {}

static size_t hexToBytes(const char* hex, uint8_t* out) {
  size_t n = 0;
  for (; hex[0] && hex[1]; hex += 2) {
    unsigned v;
    sscanf(hex, "%2x", &v);
    out[n++] = (uint8_t)v;
  }
  return n;
}

// Reference packet from PROTOCOL_EN.md / the CamCoord article:
// lat 20.077731, lon 110.3332775, 2020-11-05 04:02:42 UTC, UTC+8, no DST.
static void test_reference_packet_with_timezone() {
  char hex[2 * 95 + 1] = {0};
  strcat(hex, "005d" "0802fc" "03" "0000101010"  // header
              "0bf79e5e" "41c385a7"              // lat, lon
              "07e4" "0b" "05" "04" "02" "2a");  // 2020-11-05 04:02:42
  while (strlen(hex) < 2 * 91) strcat(hex, "0");
  strcat(hex, "01e00000");
  uint8_t expected[95];
  TEST_ASSERT_EQUAL(95, hexToBytes(hex, expected));

  Location loc{200777310, 1103332775, {2020, 11, 5, 4, 2, 42}};
  uint8_t out[kLocationPacketMaxLen];
  size_t len = buildLocationPacket(out, loc, true, 480, 0);
  TEST_ASSERT_EQUAL(95, len);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, out, 95);
}

static void test_packet_without_timezone() {
  Location loc{200777310, 1103332775, {2020, 11, 5, 4, 2, 42}};
  uint8_t out[kLocationPacketMaxLen];
  size_t len = buildLocationPacket(out, loc, false, 480, 0);
  TEST_ASSERT_EQUAL(91, len);
  TEST_ASSERT_EQUAL_HEX8(0x00, out[0]);
  TEST_ASSERT_EQUAL_HEX8(0x59, out[1]);  // 89 = 91 - 2
  TEST_ASSERT_EQUAL_HEX8(0x00, out[5]);
}

static void test_negative_coordinates_and_offsets() {
  // Guatemala City area: 14.6349 N, -90.5069 W, UTC-6
  Location loc{146349000, -905069000, {2026, 11, 30, 16, 30, 0}};
  uint8_t out[kLocationPacketMaxLen];
  buildLocationPacket(out, loc, true, -360, 0);
  // -905069000 = 0xCA0DBE38 two's complement
  const uint8_t lon[] = {0xCA, 0x0D, 0xBE, 0x38};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(lon, out + 15, 4);
  // -360 = 0xFE98
  TEST_ASSERT_EQUAL_HEX8(0xFE, out[91]);
  TEST_ASSERT_EQUAL_HEX8(0x98, out[92]);
}

static void test_epoch_conversion() {
  // 2020-11-05 04:02:42 UTC
  UtcTime t = utcFromEpochUsec(1604548962ULL * 1000000ULL + 999999ULL);
  TEST_ASSERT_EQUAL(2020, t.year);
  TEST_ASSERT_EQUAL(11, t.month);
  TEST_ASSERT_EQUAL(5, t.day);
  TEST_ASSERT_EQUAL(4, t.hour);
  TEST_ASSERT_EQUAL(2, t.minute);
  TEST_ASSERT_EQUAL(42, t.second);

  // Leap day, and a date past the 32-bit time_t limit (2038-01-19).
  t = utcFromEpochUsec(1709164800ULL * 1000000ULL);  // 2024-02-29 00:00:00
  TEST_ASSERT_EQUAL(2024, t.year);
  TEST_ASSERT_EQUAL(2, t.month);
  TEST_ASSERT_EQUAL(29, t.day);
  t = utcFromEpochUsec(2147483648ULL * 1000000ULL);  // 2038-01-19 03:14:08
  TEST_ASSERT_EQUAL(2038, t.year);
  TEST_ASSERT_EQUAL(1, t.month);
  TEST_ASSERT_EQUAL(19, t.day);
  TEST_ASSERT_EQUAL(3, t.hour);
  TEST_ASSERT_EQUAL(14, t.minute);
  TEST_ASSERT_EQUAL(8, t.second);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reference_packet_with_timezone);
  RUN_TEST(test_packet_without_timezone);
  RUN_TEST(test_negative_coordinates_and_offsets);
  RUN_TEST(test_epoch_conversion);
  return UNITY_END();
}
