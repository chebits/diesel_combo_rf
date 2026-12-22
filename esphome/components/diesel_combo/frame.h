// Pure frame decoding (no ESPHome includes) so it can be unit-tested on a desktop.
// Mirrors src/diesel_combo_rf/framing.py: Manchester (01=1, 10=0, MSB first), then
// len | channel | id | payload | crc_hi | crc_lo, CRC-16 poly 0x1021 init 0x2345 over len..payload.
#pragma once
#include <cstddef>
#include <cstdint>

namespace esphome {
namespace diesel_combo {

static const size_t MAX_FRAME = 40;

struct Frame {
  uint8_t length{0};  // the on-air len byte (bytes after it, CRC excluded)
  uint8_t channel{0};
  uint8_t id{0};
  uint8_t payload[MAX_FRAME]{};
  size_t payload_len{0};
};

inline uint16_t crc16(const uint8_t *data, size_t n) {
  uint16_t reg = 0x2345;
  for (size_t i = 0; i < n; i++) {
    reg ^= static_cast<uint16_t>(data[i]) << 8;
    for (int k = 0; k < 8; k++)
      reg = (reg & 0x8000) ? static_cast<uint16_t>((reg << 1) ^ 0x1021) : static_cast<uint16_t>(reg << 1);
  }
  return reg;
}

// Raw chips (what the CC1101 hands over after the sync word) -> bytes. Stops at the first
// invalid pair (the trailing zeros). Returns the number of bytes written.
inline size_t manchester_decode(const uint8_t *raw, size_t n, uint8_t *out, size_t max_out) {
  size_t nbits = 0;
  uint8_t cur = 0;
  size_t nout = 0;
  for (size_t i = 0; i + 1 < n * 8 && nout < max_out; i += 2) {
    uint8_t a = (raw[i / 8] >> (7 - i % 8)) & 1;
    uint8_t b = (raw[(i + 1) / 8] >> (7 - (i + 1) % 8)) & 1;
    if (a == b)
      break;
    cur = static_cast<uint8_t>((cur << 1) | b);  // 01 -> 1, 10 -> 0
    if (++nbits == 8) {
      out[nout++] = cur;
      nbits = 0;
      cur = 0;
    }
  }
  return nout;
}

// Returns true when the bytes hold a complete frame with a good CRC.
inline bool parse_frame(const uint8_t *bytes, size_t n, Frame *f) {
  if (n < 5)
    return false;
  size_t len = bytes[0];
  if (len < 2 || len - 2 > MAX_FRAME || n < len + 3)
    return false;
  uint16_t want = static_cast<uint16_t>((bytes[len + 1] << 8) | bytes[len + 2]);
  if (crc16(bytes, len + 1) != want)
    return false;
  f->length = bytes[0];
  f->channel = bytes[1];
  f->id = bytes[2];
  f->payload_len = len - 2;
  for (size_t i = 0; i < f->payload_len; i++)
    f->payload[i] = bytes[3 + i];
  return true;
}

// bytes -> Manchester chips (01 = 1, 10 = 0, MSB first); returns bytes written (2 per input byte).
inline size_t manchester_encode(const uint8_t *in, size_t n, uint8_t *out) {
  for (size_t i = 0; i < n; i++) {
    uint16_t chips = 0;
    for (int k = 7; k >= 0; k--)
      chips = static_cast<uint16_t>((chips << 2) | (((in[i] >> k) & 1) ? 0b01 : 0b10));
    out[2 * i] = static_cast<uint8_t>(chips >> 8);
    out[2 * i + 1] = static_cast<uint8_t>(chips & 0xFF);
  }
  return 2 * n;
}

// len | channel | id | payload | crc_hi | crc_lo. Returns the byte count (payload_len + 5).
inline size_t build_frame(uint8_t channel, uint8_t id, const uint8_t *payload, size_t payload_len, uint8_t *out) {
  out[0] = static_cast<uint8_t>(2 + payload_len);
  out[1] = channel;
  out[2] = id;
  for (size_t i = 0; i < payload_len; i++)
    out[3 + i] = payload[i];
  uint16_t crc = crc16(out, 3 + payload_len);
  out[3 + payload_len] = static_cast<uint8_t>(crc >> 8);
  out[4 + payload_len] = static_cast<uint8_t>(crc & 0xFF);
  return payload_len + 5;
}

}  // namespace diesel_combo
}  // namespace esphome
