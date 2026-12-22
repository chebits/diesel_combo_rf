// SX1262 sweeper for LilyGo T-Deck. Receives; transmits only a CW ping (do_pings) and, on request,
// one framed 2-GFSK burst (do_tx: diesel heater poll, power capped at +10 dBm).
#pragma once
#include <string>
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esphome/core/log.h"
namespace sx {
const gpio_num_t PWR = GPIO_NUM_10, SCK = GPIO_NUM_40, MOSI = GPIO_NUM_41, MISO = GPIO_NUM_38, CS = GPIO_NUM_9,
  BUSY = GPIO_NUM_13, RST = GPIO_NUM_17, TFT_CS = GPIO_NUM_12, SD_CS = GPIO_NUM_39;
inline uint8_t xfer(uint8_t o) {
  uint8_t in = 0;
  for (int b = 7; b >= 0; b--) {
    gpio_set_level(MOSI, (o >> b) & 1); gpio_set_level(SCK, 1); esp_rom_delay_us(1);
    in = (in << 1) | gpio_get_level(MISO); gpio_set_level(SCK, 0); esp_rom_delay_us(1);
  }
  return in;
}
inline void busy() { for (int i = 0; i < 20000 && gpio_get_level(BUSY); i++) esp_rom_delay_us(1); }
inline void cmd(std::initializer_list<uint8_t> b) { busy(); gpio_set_level(CS, 0); for (auto x : b) xfer(x); gpio_set_level(CS, 1); }
inline int rssi() { busy(); gpio_set_level(CS, 0); xfer(0x15); xfer(0); uint8_t v = xfer(0); gpio_set_level(CS, 1); return -(v / 2); }
volatile float LO = 150.0f, STEP = 0.3f; volatile int N = 2701;  // set at runtime
const int MAXN = 2701;
int8_t peak[MAXN];
volatile int pings = 0;
volatile float parkf = 0;
volatile int pendbw = -1;
inline void setbw(int code) { if (code >= 0x09 && code <= 0x1F) pendbw = code; }
volatile float envf = 0; volatile int envthr = -80;
inline void env(float f, int thr) { envthr = thr; envf = f; }
inline void park(float f) { parkf = f; }
volatile int rawdump = 0;
inline void setraw(int n) { rawdump = n < 0 ? 0 : (n > 5 ? 5 : n); }
volatile float pingf = 915.0f; volatile int pingdbm = -3;
inline void ping(int n, float f, int dbm) { if (f < 300 || f > 960) return; pingf = f; pingdbm = dbm < -9 ? -9 : (dbm > -3 ? -3 : dbm); pings = n > 10 ? 10 : n; }
// 915.0 MHz unmodulated carrier, -3 dBm, 1 s on / 1 s off -- the only transmit path
inline void do_pings() {
  const uint32_t w = (uint32_t) (pingf * 1048576.0f);
  cmd({0x80, 0x01});
  cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
  cmd({0x95, 0x02, 0x02, 0x00, 0x01});   // SX1262 low-power PA config
  cmd({0x8E, (uint8_t) (int8_t) pingdbm, 0x04});  // -9..-3 dBm, 200 us ramp
  while (pings > 0) {
    ESP_LOGI("sx", "TX ping on, left=%d", pings);
    cmd({0x07, 0x00, 0x00});
    cmd({0xD1}); vTaskDelay(pdMS_TO_TICKS(500));
    busy(); gpio_set_level(CS, 0); xfer(0xC0); uint8_t st = xfer(0); gpio_set_level(CS, 1);
    busy(); gpio_set_level(CS, 0); xfer(0x17); xfer(0); uint8_t e1 = xfer(0), e2 = xfer(0); gpio_set_level(CS, 1);
    ESP_LOGI("sx", "TX status=%02X mode=%d err=%02X%02X", st, (st >> 4) & 7, e1, e2);
    vTaskDelay(pdMS_TO_TICKS(500));
    cmd({0x80, 0x01}); vTaskDelay(pdMS_TO_TICKS(1000));
    pings = pings - 1;
  }
  ESP_LOGI("sx", "TX ping done");
}
volatile int txrep = 0; volatile float txf = 409.97f; volatile int txdbm = -3; uint8_t txbuf[64]; volatile int txn = 0;
inline int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : (c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1)); }
// raw chips as hex (already Manchester coded); sent as 2-GFSK 50 kBd, dev 53 kHz, sync 2D D4, 8 preamble bytes
inline void sendframe(float f, int dbm, int rep, const std::string &hex) {
  if (f < 387 || f > 464) return;
  int n = 0; for (size_t i = 0; i + 1 < hex.size() && n < 64; i += 2) { int a = hexv(hex[i]), b = hexv(hex[i + 1]); if (a < 0 || b < 0) return; txbuf[n++] = (uint8_t) (a * 16 + b); }
  if (n < 4) return;
  txf = f; txdbm = dbm < -9 ? -9 : (dbm > 10 ? 10 : dbm); txn = n; txrep = rep > 5 ? 5 : rep;
}
inline void do_tx() {
  const uint32_t w = (uint32_t) (txf * 1048576.0f);
  const int n = txn;
  cmd({0x80, 0x01});
  cmd({0x8A, 0x00});
  cmd({0x8B, 0x00, 0x50, 0x00, 0x09, 0x09, 0x00, 0xD9, 0x17});  // 50 kBd, Gaussian BT0.5, dev ~53 kHz
  cmd({0x8C, 0x00, 0x40, 0x04, 0x10, 0x00, 0x00, (uint8_t) n, 0x01, 0x00});  // 64 preamble bits, 16 sync bits, fixed length n, no CRC
  cmd({0x0D, 0x06, 0xC0, 0x2D, 0xD4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});  // sync word 2D D4
  cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
  cmd({0x95, 0x02, 0x02, 0x00, 0x01});
  cmd({0x8E, (uint8_t) (int8_t) txdbm, 0x04});
  cmd({0x8F, 0x00, 0x00});
  while (txrep > 0) {
    busy(); gpio_set_level(CS, 0); xfer(0x0E); xfer(0x00); for (int i = 0; i < n; i++) xfer(txbuf[i]); gpio_set_level(CS, 1);
    cmd({0x02, 0xFF, 0xFF}); cmd({0x83, 0x00, 0x00, 0x00});
    vTaskDelay(pdMS_TO_TICKS(40));
    busy(); gpio_set_level(CS, 0); xfer(0xC0); uint8_t st = xfer(0); gpio_set_level(CS, 1);
    ESP_LOGI("sx", "TX frame %d bytes at %.3f MHz %d dBm, status=%02X mode=%d", n, txf, txdbm, st, (st >> 4) & 7);
    txrep = txrep - 1;
    vTaskDelay(pdMS_TO_TICKS(700));
  }
  cmd({0x80, 0x01});
  cmd({0x8B, 0x00, 0x34, 0x15, 0x00, 0x09, 0x00, 0x66, 0x66});  // back to the sweeper's receive settings
  txn = 0;
}
// ---- heater listen mode: 2-GFSK 50 kBd, sync 2D D4, fixed 38 raw bytes, frames decoded on the device ----
volatile int listen_s = 0; volatile float listen_f = 409.97f;
inline void listen(float f, int secs) { if (f < 387 || f > 464) return; listen_f = f; listen_s = secs > 300 ? 300 : secs; }
inline uint16_t crc16h(const uint8_t *d, int n) { uint16_t r = 0x2345; for (int i = 0; i < n; i++) { r ^= (uint16_t) d[i] << 8; for (int k = 0; k < 8; k++) r = (r & 0x8000) ? (uint16_t) ((r << 1) ^ 0x1021) : (uint16_t) (r << 1); } return r; }
inline int manch(const uint8_t *raw, int n, uint8_t *out, int mx) {
  int nb = 0, no = 0; uint8_t cur = 0;
  for (int i = 0; i + 1 < n * 8 && no < mx; i += 2) {
    int a = (raw[i / 8] >> (7 - i % 8)) & 1, b = (raw[(i + 1) / 8] >> (7 - (i + 1) % 8)) & 1;
    if (a == b) break; cur = (uint8_t) ((cur << 1) | b); if (++nb == 8) { out[no++] = cur; nb = 0; cur = 0; }
  }
  return no;
}
inline void do_listen() {
  const uint32_t w = (uint32_t) (listen_f * 1048576.0f);
  cmd({0x80, 0x01}); cmd({0x8A, 0x00});
  cmd({0x8B, 0x00, 0x50, 0x00, 0x09, 0x0A, 0x00, 0xD9, 0x17});  // 50 kBd, BT0.5, rx bw 234 kHz, dev 53 kHz
  cmd({0x8C, 0x00, 0x10, 0x00, 0x10, 0x00, 0x00, 0x26, 0x01, 0x00});  // no preamble detector, 16-bit sync, fixed 38 bytes, no CRC
  cmd({0x0D, 0x06, 0xC0, 0x2D, 0xD4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
  cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
  cmd({0x08, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});  // IRQ mask: RxDone + SyncWordValid
  cmd({0x8F, 0x00, 0x00}); cmd({0x02, 0xFF, 0xFF});
  cmd({0x82, 0xFF, 0xFF, 0xFF});
  ESP_LOGI("sx", "LISTEN %.3f MHz for %d s", listen_f, listen_s);
  int ok = 0, bad = 0, syncs = 0, peak = -200; int64_t t0 = esp_timer_get_time(), tlog = t0;
  while ((esp_timer_get_time() - t0) < (int64_t) listen_s * 1000000) {
    int r = rssi(); if (r > peak) peak = r;
    busy(); gpio_set_level(CS, 0); xfer(0x12); xfer(0); uint8_t ih = xfer(0), il = xfer(0); gpio_set_level(CS, 1);
    uint16_t irq = (ih << 8) | il;
    if (irq & 0x0008) syncs++;
    if (irq & 0x0002) {
      uint8_t raw[38]; busy(); gpio_set_level(CS, 0); xfer(0x1E); xfer(0x00); xfer(0); for (int i = 0; i < 38; i++) raw[i] = xfer(0); gpio_set_level(CS, 1);
      uint8_t b[24]; int nb = manch(raw, 38, b, 24); bool good = nb >= 5 && b[0] >= 2 && b[0] + 3 <= nb && crc16h(b, b[0] + 1) == (uint16_t) ((b[b[0] + 1] << 8) | b[b[0] + 2]);
      if (good) { ok++; std::string h; char t[4]; for (int i = 0; i < b[0] + 3; i++) { snprintf(t, 4, "%02x ", b[i]); h += t; } ESP_LOGI("sx", "RX FRAME %s", h.c_str()); }
      else bad++;
    }
    if (irq) cmd({0x02, 0xFF, 0xFF});
    if (esp_timer_get_time() - tlog > 3000000) { tlog = esp_timer_get_time(); ESP_LOGI("sx", "listen: ok=%d bad=%d syncs=%d rssi_peak=%d dBm", ok, bad, syncs, peak); peak = -200; }
    vTaskDelay(1);
  }
  ESP_LOGI("sx", "LISTEN done: ok=%d bad=%d syncs=%d", ok, bad, syncs);
  cmd({0x80, 0x01}); cmd({0x8B, 0x00, 0x34, 0x15, 0x00, 0x09, 0x00, 0x66, 0x66});
  listen_s = 0;
}
// ---- heater bridge: poll the heater, decode its status frames, expose the values ----
volatile bool heater_on = false;   // persistent mode, set at boot from the yaml
volatile bool poll_on = true;      // keep the heater talking (it is silent until polled)
volatile int hchan = 81, hid = 58, hdbm = -3;
volatile int gear_cmd = 0;         // pending gear 1..7 (0 = none)
volatile int wtr_cmd = 0;          // pending 'water' key press (the 4th remote key; alternates 00 01 01 / 00 00 02, meaning untested)
volatile int wtr_phase = 0;
volatile int pwr_cmd = 0;          // pending power command: 1 = on, 2 = off (observed remote codes: on 00 01 00, off 00 02 02)
volatile float hfreq = 409.97f;
struct HState { volatile int rpm = -1, pa = -1, temp = -1, rgear = -1; volatile float volts = -1; volatile int64_t t_status = 0, t_remote = 0; volatile int ok = 0, bad = 0, other = 0; } st;
inline bool fresh(int64_t t, int ms) { return t != 0 && (esp_timer_get_time() - t) < (int64_t) ms * 1000; }
inline int build_chips(int chan, int id, int code, uint8_t *out, int p1 = 0, int p2 = 0) {  // remote-style type A frame -> Manchester chips + trailing zero byte
  uint8_t fr[14] = {11, (uint8_t) chan, (uint8_t) id, (uint8_t) code, (uint8_t) p1, (uint8_t) p2, 0, 0, 0, 0, 0, 0, 0, 0};
  uint16_t c = crc16h(fr, 12); fr[12] = c >> 8; fr[13] = c & 0xFF;
  int n = 0;
  for (int i = 0; i < 14; i++) { uint16_t ch = 0; for (int k = 7; k >= 0; k--) ch = (uint16_t) ((ch << 2) | (((fr[i] >> k) & 1) ? 1 : 2)); out[n++] = ch >> 8; out[n++] = ch & 0xFF; }
  out[n++] = 0; return n;
}
inline void rx_setup() {
  const uint32_t w = (uint32_t) (hfreq * 1048576.0f);
  cmd({0x80, 0x01}); cmd({0x8A, 0x00});
  cmd({0x8B, 0x00, 0x50, 0x00, 0x09, 0x0A, 0x00, 0xD9, 0x17});
  cmd({0x8C, 0x00, 0x10, 0x00, 0x10, 0x00, 0x00, 0x26, 0x01, 0x00});
  cmd({0x0D, 0x06, 0xC0, 0x2D, 0xD4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
  cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
  cmd({0x08, 0x00, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
  cmd({0x8F, 0x00, 0x00}); cmd({0x02, 0xFF, 0xFF}); cmd({0x82, 0xFF, 0xFF, 0xFF});
}
inline void tx_chips(const uint8_t *chips, int n) {
  const uint32_t w = (uint32_t) (hfreq * 1048576.0f);
  cmd({0x80, 0x01});
  cmd({0x8B, 0x00, 0x50, 0x00, 0x09, 0x09, 0x00, 0xD9, 0x17});
  cmd({0x8C, 0x00, 0x40, 0x04, 0x10, 0x00, 0x00, (uint8_t) n, 0x01, 0x00});
  cmd({0x0D, 0x06, 0xC0, 0x2D, 0xD4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
  cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
  cmd({0x95, 0x02, 0x02, 0x00, 0x01});
  cmd({0x8E, (uint8_t) (int8_t) (hdbm < -9 ? -9 : (hdbm > 10 ? 10 : hdbm)), 0x04});
  cmd({0x8F, 0x00, 0x00});
  busy(); gpio_set_level(CS, 0); xfer(0x0E); xfer(0x00); for (int i = 0; i < n; i++) xfer(chips[i]); gpio_set_level(CS, 1);
  cmd({0x02, 0xFF, 0xFF}); cmd({0x83, 0x00, 0x00, 0x00});
  vTaskDelay(pdMS_TO_TICKS(30));
}
inline void do_heater() {
  ESP_LOGI("sx", "HEATER mode: %.3f MHz channel %d id %d tx %d dBm", hfreq, hchan, hid, hdbm);
  rx_setup();
  int64_t lastpoll = 0, tlog = esp_timer_get_time();
  while (heater_on) {
    const int64_t now = esp_timer_get_time();
    uint8_t chips[40];
    if (gear_cmd > 0) {
      const int g = gear_cmd; gear_cmd = 0;
      const int n = build_chips(hchan, hid, g, chips);
      for (int r = 0; r < 2; r++) { tx_chips(chips, n); vTaskDelay(pdMS_TO_TICKS(60)); }
      ESP_LOGI("sx", "TX gear command %d (channel %d)", g, hchan);
      rx_setup();
    } else if (wtr_cmd > 0) {
      wtr_cmd = 0;
      const int ph = wtr_phase; wtr_phase = 1 - wtr_phase;
      const int n = build_chips(hchan, hid, 0, chips, ph == 0 ? 1 : 0, ph == 0 ? 1 : 2);
      for (int r = 0; r < 6; r++) { tx_chips(chips, n); vTaskDelay(pdMS_TO_TICKS(300)); }
      ESP_LOGI("sx", "TX water toggle frame %d (channel %d)", ph, hchan);
      rx_setup();
    } else if (pwr_cmd > 0) {
      const int c = pwr_cmd; pwr_cmd = 0;
      const int n = build_chips(hchan, hid, 0, chips, c == 1 ? 1 : 2, c == 1 ? 0 : 2);
      for (int r = 0; r < 6; r++) { tx_chips(chips, n); vTaskDelay(pdMS_TO_TICKS(300)); }
      ESP_LOGI("sx", "TX power %s command (channel %d)", c == 1 ? "ON" : "OFF", hchan);
      rx_setup();
    } else if (poll_on && now - lastpoll > 3000000) {
      const int n = build_chips(hchan, hid, 0, chips);
      tx_chips(chips, n); lastpoll = esp_timer_get_time(); rx_setup();
    }
    busy(); gpio_set_level(CS, 0); xfer(0x12); xfer(0); uint8_t ih = xfer(0), il = xfer(0); gpio_set_level(CS, 1);
    const uint16_t irq = (ih << 8) | il;
    if (irq & 0x0002) {
      uint8_t raw[38]; busy(); gpio_set_level(CS, 0); xfer(0x1E); xfer(0x00); xfer(0); for (int i = 0; i < 38; i++) raw[i] = xfer(0); gpio_set_level(CS, 1);
      uint8_t b[24]; const int nb = manch(raw, 38, b, 24);
      const bool good = nb >= 5 && b[0] >= 2 && b[0] + 3 <= nb && crc16h(b, b[0] + 1) == (uint16_t) ((b[b[0] + 1] << 8) | b[b[0] + 2]);
      if (!good) st.bad = st.bad + 1;
      else if (b[1] != hchan || b[2] != hid) st.other = st.other + 1;
      else if (b[0] == 0x10 && nb >= 19) {
        const uint8_t *p = b + 3;
        st.rpm = (p[0] << 8) | p[1]; st.pa = p[5]; st.temp = p[7]; st.volts = ((p[10] << 8) | p[11]) / 100.0f;
        st.t_status = esp_timer_get_time(); st.ok = st.ok + 1;
      } else if (b[0] == 0x0B) { st.rgear = b[3]; st.t_remote = esp_timer_get_time(); st.ok = st.ok + 1; }
    }
    if (irq) cmd({0x02, 0xFF, 0xFF});
    if (esp_timer_get_time() - tlog > 30000000) { tlog = esp_timer_get_time(); ESP_LOGI("sx", "heater: ok=%d bad=%d other=%d rpm=%d temp=%d V=%.2f", (int) st.ok, (int) st.bad, (int) st.other, (int) st.rpm, (int) st.temp, (double) st.volts); }
    vTaskDelay(1);
  }
  cmd({0x80, 0x01}); cmd({0x8B, 0x00, 0x34, 0x15, 0x00, 0x09, 0x00, 0x66, 0x66});
}
inline void range(float lo, float hi, float step) {
  if (lo < 150 || hi > 960 || hi <= lo || step < 0.01f) return;
  int n = (int) ((hi - lo) / step + 1.5f); if (n > MAXN) n = MAXN;
  LO = lo; STEP = step; N = n;
}
inline void task(void *) {
  for (auto p : {PWR, SCK, MOSI, MISO, CS, BUSY, RST, TFT_CS, SD_CS}) gpio_reset_pin(p);
  for (auto p : {PWR, SCK, MOSI, CS, RST, TFT_CS, SD_CS}) gpio_set_direction(p, GPIO_MODE_OUTPUT);
  gpio_set_direction(MISO, GPIO_MODE_INPUT); gpio_set_direction(BUSY, GPIO_MODE_INPUT);
  gpio_set_level(PWR, 1); gpio_set_level(CS, 1); gpio_set_level(TFT_CS, 1); gpio_set_level(SD_CS, 1); gpio_set_level(SCK, 0);
  vTaskDelay(100);
  gpio_set_level(RST, 0); vTaskDelay(5); gpio_set_level(RST, 1); vTaskDelay(20);
  cmd({0x80, 0x00});                          // standby RC
  cmd({0x97, 0x02, 0x00, 0x01, 0x40});        // TCXO 1.8 V, 5 ms
  cmd({0x89, 0x7F}); vTaskDelay(20);          // calibrate
  cmd({0x07, 0x00, 0x00});                    // clear errors
  cmd({0x9D, 0x01});                          // DIO2 = RF switch
  cmd({0x80, 0x01});                          // standby XOSC
  cmd({0x8A, 0x00});                          // GFSK
  cmd({0x8B, 0x00, 0x34, 0x15, 0x00, 0x09, 0x00, 0x66, 0x66});  // ~9.6k, rx bw 467 kHz, dev 25 kHz
  while (true) {
    if (pendbw >= 0) { const uint8_t bwc = (uint8_t) pendbw; pendbw = -1; cmd({0x80, 0x01}); cmd({0x8B, 0x00, 0x34, 0x15, 0x00, bwc, 0x00, 0x66, 0x66}); ESP_LOGI("sx", "RXBW set %02X", bwc); }
    if (pings > 0) do_pings();
    if (txrep > 0) do_tx();
    if (listen_s > 0) do_listen();
    if (heater_on) do_heater();
    if (envf > 0) {
      const float pf = envf; const int thr = envthr;
      uint32_t w = (uint32_t) (pf * 1048576.0 * 32.0 / 32.0);
      cmd({0x80, 0x01}); cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
      cmd({0x82, 0xFF, 0xFF, 0xFF}); busy(); esp_rom_delay_us(300);
      int64_t t0 = esp_timer_get_time(), on = 0; bool high = false; int n = 0, peak = -200;
      static int32_t st[64], du[64], pk[64];
      int k = 0;
      while (esp_timer_get_time() - t0 < 4000000 && n < 64) {
        if (++k % 1500 == 0) vTaskDelay(1);
        int64_t now = esp_timer_get_time(); int v = rssi();
        if (!high && v > thr) { high = true; on = now; peak = v; }
        else if (high && v > peak) peak = v;
        else if (high && v <= thr - 3) { high = false; st[n] = (int32_t) ((on - t0) / 100); du[n] = (int32_t) ((now - on) / 10); pk[n] = peak; n++; }
      }
      ESP_LOGI("sx", "E begin f=%.2f thr=%d pulses=%d", pf, thr, n);
      for (int i = 0; i < n; i++) { ESP_LOGI("sx", "E %d %d %d", st[i], du[i], pk[i]); vTaskDelay(2); }
      ESP_LOGI("sx", "E end");
      continue;
    }
    if (parkf > 0) {
      const float pf = parkf;
      uint32_t w = (uint32_t) (pf * 1048576.0 * 32.0 / 32.0);
      cmd({0x80, 0x01}); cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
      cmd({0x82, 0xFF, 0xFF, 0xFF}); busy(); esp_rom_delay_us(300);
      static int8_t ts[2000];
      int64_t t0 = esp_timer_get_time();
      for (int i = 0; i < 2000; i++) { ts[i] = rssi(); esp_rom_delay_us(1000); }
      ESP_LOGI("sx", "P begin f=%.2f ms=%d", pf, (int) ((esp_timer_get_time() - t0) / 1000));
      for (int i = 0; i < 2000; i += 100) {
        int mn = 0, mx = -200; for (int j = i; j < i + 100; j++) { if (ts[j] > mx) mx = ts[j]; if (ts[j] < mn) mn = ts[j]; }
        ESP_LOGI("sx", "P %d %d %d", i / 100, mn, mx); vTaskDelay(3);
      }
      if (rawdump > 0) {
        rawdump = rawdump - 1;
        for (int i = 0; i < 2000; i += 40) {
          char buf[260]; int p = 0;
          for (int j = i; j < i + 40; j++) p += snprintf(buf + p, sizeof(buf) - p, "%d,", (int) ts[j]);
          ESP_LOGI("sx", "R %d %s", i, buf); vTaskDelay(3);
        }
        ESP_LOGI("sx", "R end");
      }
      continue;
    }
    const float lo = LO, step = STEP; const int n = N;
    for (int i = 0; i < n; i++) peak[i] = -128;
    TickType_t start = xTaskGetTickCount(); int sweeps = 0;
    while (xTaskGetTickCount() - start < pdMS_TO_TICKS(4000)) {
      for (int i = 0; i < n; i++) {
        uint32_t w = (uint32_t) ((lo + step * i) * 1048576.0 * 32.0 / 32.0);  // f[MHz] * 2^25 / 32
        cmd({0x80, 0x01});
        cmd({0x86, (uint8_t) (w >> 24), (uint8_t) (w >> 16), (uint8_t) (w >> 8), (uint8_t) w});
        cmd({0x82, 0xFF, 0xFF, 0xFF});
        busy(); esp_rom_delay_us(150);
        int v = rssi(); if (v > peak[i]) peak[i] = v;
        if (i % 400 == 399) vTaskDelay(1);
      }
      sweeps++; if (n < 400) vTaskDelay(1);
    }
    busy(); gpio_set_level(CS, 0); xfer(0x17); xfer(0); uint8_t e1 = xfer(0), e2 = xfer(0); gpio_set_level(CS, 1);
    ESP_LOGI("sx", "W begin lo=%.2f step=%.3f n=%d sweeps=%d err=%02X%02X", lo, step, n, sweeps, e1, e2);
    for (int i = 0; i < n; i += 60) {
      std::string s; for (int j = i; j < n && j < i + 60; j++) { s += std::to_string(peak[j]); s += ','; }
      ESP_LOGI("sx", "W %d %s", i, s.c_str()); vTaskDelay(5);
    }
    ESP_LOGI("sx", "W end");
  }
}
inline void start() { xTaskCreatePinnedToCore(task, "sx", 6144, nullptr, 1, nullptr, 1); }
}  // namespace sx
