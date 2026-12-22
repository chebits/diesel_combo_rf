// c++ -std=c++11 -I../components/diesel_combo test_frame.cpp && ./a.out
#include <cstdio>
#include <cstring>
#include "frame.h"
using namespace esphome::diesel_combo;
struct V { const char *name; int plen; uint8_t raw[38]; };
static const V vectors[] = {
#include "vectors.inc"
};
int main() {
  int fail = 0;
  for (const V &v : vectors) {
    uint8_t bytes[48];
    size_t n = manchester_decode(v.raw, 38, bytes, sizeof(bytes));
    Frame f;
    bool ok = parse_frame(bytes, n, &f);
    printf("%-7s bytes=%zu parsed=%d channel=%u id=%u payload=%zu\n", v.name, n, ok, f.channel, f.id, f.payload_len);
    if (!ok || f.channel != 0x51 || f.id != 0x3a || (int) f.payload_len != v.plen) fail++;
    uint8_t bad[38];
    memcpy(bad, v.raw, 38);
    bad[8] ^= 0x04;  // corrupt a chip
    n = manchester_decode(bad, 38, bytes, sizeof(bytes));
    if (parse_frame(bytes, n, &f)) { printf("corrupted frame accepted!\n"); fail++; }
  }
  Frame f; uint8_t bytes[48]; manchester_decode(vectors[0].raw, 38, bytes, 48); parse_frame(bytes, 19, &f);
  int rpm = (f.payload[0] << 8) | f.payload[1];
  printf("status rpm=%d T=%u V=%.2f\n", rpm, f.payload[7], ((f.payload[10] << 8) | f.payload[11]) / 100.0);
  if (rpm != 2640 || f.payload[7] != 154) fail++;
  // build -> Manchester -> decode -> parse round trip, and the exact bytes the Python library gives
  uint8_t pl[9] = {5, 0, 0, 0, 0, 0, 0, 0, 0}, fr[16], chips[40];
  size_t fn = build_frame(0x51, 0x3a, pl, 9, fr), cn = manchester_encode(fr, fn, chips);
  uint8_t back[20]; size_t bn = manchester_decode(chips, cn, back, 20);
  Frame g;
  bool rt = parse_frame(back, bn, &g) && g.channel == 0x51 && g.payload[0] == 5 && cn == 28;
  printf("roundtrip=%d chips=%zu\n", rt, cn);
  uint8_t cmp[38] = {0};
  memcpy(cmp, chips, cn);
  if (!rt || memcmp(cmp, vectors[1].raw, 38) != 0) { printf("build differs from python vector\n"); fail++; }
  printf(fail ? "FAIL\n" : "PASS\n");
  return fail;
}
