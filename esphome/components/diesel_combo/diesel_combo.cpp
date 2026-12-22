#include "diesel_combo.h"
#include "esphome/core/log.h"
#include "esphome/core/hal.h"
#include <cstdio>

namespace esphome {
namespace diesel_combo {

static const char *const TAG = "diesel_combo";

static const size_t RAW_LEN = 38;  // 19 Manchester-coded bytes = 38 raw bytes; keep in step with PKTLEN

// CC1101 strobes and registers (datasheet table 42 / 43).
static const uint8_t SRES = 0x30, STX = 0x35, SRX = 0x34, SIDLE = 0x36, SFRX = 0x3A, SFTX = 0x3B;
static const uint8_t REG_PARTNUM = 0x30, REG_VERSION = 0x31, REG_RSSI = 0x34, REG_MARCSTATE = 0x35,
                     REG_RXBYTES = 0x3B, REG_TXBYTES = 0x3A;

struct RegVal {
  uint8_t reg;
  uint8_t val;
};

// 409.97 MHz, GFSK 50 kBd, deviation ~51 kHz, RX BW 203 kHz, sync 2D D4 (16/16), fixed 38 bytes,
// no Manchester in the chip, no CRC/address filtering. Values 1-12 come from
// `python -m diesel_combo_rf cc1101`; the rest are SmartRF-style defaults for this class of link.
// Untested on hardware -- see docs/PROTOCOL.md.
static const RegVal CONFIG[] = {
    {0x00, 0x2E},  // IOCFG2 high impedance
    {0x02, 0x2E},  // IOCFG0 high impedance (GDO pins unused)
    {0x03, 0x47},  // FIFOTHR
    {0x04, 0x2D},  // SYNC1
    {0x05, 0xD4},  // SYNC0
    {0x06, RAW_LEN},  // PKTLEN
    {0x07, 0x00},  // PKTCTRL1: no status append, no address check
    {0x08, 0x00},  // PKTCTRL0: fixed length, no CRC, no whitening
    {0x0B, 0x06},  // FSCTRL1
    {0x0D, 0x0F},  // FREQ2
    {0x0E, 0xC4},  // FREQ1
    {0x0F, 0xA1},  // FREQ0
    {0x10, 0x8A},  // MDMCFG4
    {0x11, 0xF8},  // MDMCFG3
    {0x12, 0x12},  // MDMCFG2: GFSK, no Manchester, sync 16/16
    {0x13, 0x42},  // MDMCFG1: 8 preamble bytes when transmitting, like the remote
    {0x14, 0xF8},  // MDMCFG0
    {0x15, 0x50},  // DEVIATN
    {0x17, 0x3C},  // MCSM1: stay in RX after a packet
    {0x18, 0x18},  // MCSM0: calibrate when going idle -> RX
    {0x19, 0x1D},  // FOCCFG
    {0x1A, 0x1C},  // BSCFG
    {0x1B, 0xC7},  // AGCCTRL2
    {0x1C, 0x00},  // AGCCTRL1
    {0x1D, 0xB2},  // AGCCTRL0
    {0x21, 0xB6},  // FREND1
    {0x22, 0x10},  // FREND0
    {0x23, 0xEA},  // FSCAL3
    {0x24, 0x2A},  // FSCAL2
    {0x25, 0x00},  // FSCAL1
    {0x26, 0x1F},  // FSCAL0
    {0x2C, 0x81},  // TEST2
    {0x2D, 0x35},  // TEST1
    {0x2E, 0x09},  // TEST0
};

// CC1101 output power -> PATABLE byte for the 387-464 MHz band (TI DN013, 433 MHz row; the
// 410 MHz difference is small). Ordered from the weakest to the strongest setting; the weakest
// (0x12, -28.9 dBm = about 1 uW) is the default. Nothing above 0 dBm is offered on purpose.
struct PaStep {
  float dbm;
  uint8_t value;
};
static const PaStep PA_STEPS[] = {
    {-28.9f, 0x12}, {-27.7f, 0x05}, {-26.5f, 0x13}, {-24.8f, 0x21}, {-23.8f, 0x09}, {-22.3f, 0x0B},
    {-21.1f, 0x0D}, {-19.6f, 0x22}, {-18.6f, 0x19}, {-17.0f, 0x1B}, {-15.7f, 0x1D}, {-14.3f, 0x24},
    {-12.5f, 0x25}, {-11.0f, 0x26}, {-9.0f, 0x28},  {-7.4f, 0x2A},  {-6.0f, 0x8F},  {-4.8f, 0x57},
    {-3.6f, 0x55},  {-2.6f, 0x3F},  {-1.5f, 0x40},  {-0.3f, 0x50},
};

void DieselCombo::set_tx_power(float dbm) {
  // the weakest step that is at least as strong as requested; clamp to the table
  const PaStep *pick = &PA_STEPS[sizeof(PA_STEPS) / sizeof(PA_STEPS[0]) - 1];
  for (const PaStep &st : PA_STEPS) {
    if (st.dbm >= dbm) {
      pick = &st;
      break;
    }
  }
  this->tx_dbm_ = pick->dbm;
  this->pa_byte_ = pick->value;
  if (this->chip_ok_)
    this->apply_tx_power_();
}

void DieselCombo::apply_tx_power_() {
  this->enable();
  this->transfer_byte(0x7E);  // PATABLE, burst write
  this->transfer_byte(this->pa_byte_);
  for (int i = 0; i < 7; i++)
    this->transfer_byte(0);
  this->disable();
}

bool DieselCombo::send_command(uint8_t code) {
  if (!this->chip_ok_)
    return false;
  uint8_t payload[9] = {code, 0, 0, 0, 0, 0, 0, 0, 0};
  uint8_t frame[16];
  size_t fn = build_frame(this->channel_, this->heater_id_, payload, sizeof(payload), frame);
  uint8_t chips[40];
  size_t cn = manchester_encode(frame, fn, chips);
  chips[cn++] = 0x00;  // the trailing 0000 the remote sends
  bool ok = this->transmit_raw_(chips, cn);
  ESP_LOGI(TAG, "sent command %u at %.1f dBm (PATABLE 0x%02X): %s", code, this->tx_dbm_, this->pa_byte_,
           ok ? "ok" : "FAILED");
  return ok;
}

bool DieselCombo::transmit_raw_(const uint8_t *chips, size_t n) {
  if (n == 0 || n > 60)
    return false;
  this->strobe_(SIDLE);
  this->strobe_(SFTX);
  this->write_reg_(0x06, static_cast<uint8_t>(n));  // PKTLEN for this packet
  this->enable();
  this->transfer_byte(0x7F);  // TX FIFO, burst write
  for (size_t i = 0; i < n; i++)
    this->transfer_byte(chips[i]);
  this->disable();
  this->strobe_(STX);
  uint32_t t0 = millis();
  bool done = false;
  while (millis() - t0 < 100) {
    uint8_t st = this->read_status_(REG_MARCSTATE) & 0x1F;
    if (st == 0x01) {  // back to IDLE: packet fully sent
      done = true;
      break;
    }
    delayMicroseconds(500);
  }
  bool underflow = (this->read_status_(REG_TXBYTES) & 0x80) != 0;
  this->strobe_(SIDLE);
  this->strobe_(SFTX);
  this->write_reg_(0x06, RAW_LEN);  // back to the receive packet length
  this->strobe_(SFRX);
  this->strobe_(SRX);
  return done && !underflow;
}

void DieselCombo::strobe_(uint8_t cmd) {
  this->enable();
  this->transfer_byte(cmd);
  this->disable();
}

void DieselCombo::write_reg_(uint8_t reg, uint8_t value) {
  this->enable();
  this->transfer_byte(reg);
  this->transfer_byte(value);
  this->disable();
}

uint8_t DieselCombo::read_status_(uint8_t reg) {
  this->enable();
  this->transfer_byte(reg | 0xC0);  // read + burst bit selects the status registers
  uint8_t v = this->transfer_byte(0);
  this->disable();
  return v;
}

void DieselCombo::read_fifo_(uint8_t *buf, size_t n) {
  this->enable();
  this->transfer_byte(0xFF);  // FIFO, read, burst
  for (size_t i = 0; i < n; i++)
    buf[i] = this->transfer_byte(0);
  this->disable();
}

void DieselCombo::setup() {
  this->spi_setup();
  this->strobe_(SRES);
  delay(5);
  uint8_t part = this->read_status_(REG_PARTNUM);
  uint8_t ver = this->read_status_(REG_VERSION);
  // A CC1101 reports PARTNUM 0x00 and VERSION 0x04 (0x14 on some clones).
  this->chip_ok_ = part == 0x00 && ver != 0x00 && ver != 0xFF;
  if (!this->chip_ok_) {
    ESP_LOGE(TAG, "no CC1101 answering (partnum 0x%02X version 0x%02X)", part, ver);
    this->mark_failed();
    return;
  }
  for (const RegVal &r : CONFIG)
    this->write_reg_(r.reg, r.val);
  // FREQ = f * 2^16 / 26 MHz (overrides the 409.97 MHz default in CONFIG)
  uint32_t word = static_cast<uint32_t>(this->frequency_hz_ / 26.0e6 * 65536.0 + 0.5);
  this->write_reg_(0x0D, (word >> 16) & 0xFF);
  this->write_reg_(0x0E, (word >> 8) & 0xFF);
  this->write_reg_(0x0F, word & 0xFF);
  this->apply_tx_power_();
  this->strobe_(SIDLE);
  this->strobe_(SFRX);
  this->strobe_(SRX);
  this->fast_loop_.start();
  ESP_LOGI(TAG, "CC1101 version 0x%02X listening at %.3f MHz, channel %u id %u", ver, this->frequency_hz_ / 1e6f, this->channel_, this->heater_id_);
}

void DieselCombo::loop() {
  uint8_t rx = this->read_status_(REG_RXBYTES);
  {  // the heater is on air for ~8 ms every 1.5 s: sample RSSI as fast as the loop runs
    int8_t r = static_cast<int8_t>(this->read_status_(REG_RSSI));
    int dbm = static_cast<int>((r >= 128 ? (r - 256) / 2.0f : r / 2.0f) - 74.0f);
    if (dbm > this->rssi_peak_)
      this->rssi_peak_ = dbm;
  }
  if (millis() - this->last_debug_ms_ > 5000) {  // chip health, to tune against the SDR
    this->last_debug_ms_ = millis();
    ESP_LOGD(TAG, "chip: marcstate 0x%02X rxbytes %u rssi_peak %d dBm pktstatus 0x%02X | frames ok %u bad %u",
             this->read_status_(REG_MARCSTATE) & 0x1F, rx & 0x7F, this->rssi_peak_, this->read_status_(0x38),
             (unsigned) this->frames_ok_, (unsigned) this->frames_bad_);
    this->rssi_peak_ = -200;
  }
  if (rx & 0x80) {  // overflow
    this->strobe_(SIDLE);
    this->strobe_(SFRX);
    this->strobe_(SRX);
  } else if ((rx & 0x7F) >= RAW_LEN) {
    uint8_t raw[RAW_LEN];
    int8_t rssi_raw = static_cast<int8_t>(this->read_status_(REG_RSSI));
    this->read_fifo_(raw, RAW_LEN);
    uint8_t left = this->read_status_(REG_RXBYTES) & 0x7F;
    if (left)  // a second packet queued behind this one: drop it rather than mis-align
      this->strobe_(SFRX);
    if (this->rssi_ != nullptr) {
      float dbm = (rssi_raw >= 128 ? (rssi_raw - 256) / 2.0f : rssi_raw / 2.0f) - 74.0f;
      this->rssi_->publish_state(dbm);
    }
    this->handle_raw_(raw, RAW_LEN);
    if ((this->read_status_(REG_MARCSTATE) & 0x1F) != 0x0D)  // not RX
      this->strobe_(SRX);
  }

  bool awake = this->last_frame_ms_ != 0 && millis() - this->last_frame_ms_ < this->awake_timeout_ms_;
  if (awake != this->awake_state_ || !this->awake_known_) {
    this->awake_state_ = awake;
    this->awake_known_ = true;
    if (this->awake_ != nullptr)
      this->awake_->publish_state(awake);
  }
}

void DieselCombo::debug_write_reg(uint8_t reg, uint8_t value) {
  this->strobe_(SIDLE);
  this->write_reg_(reg, value);
  this->strobe_(SFRX);
  this->strobe_(SRX);
  ESP_LOGI(TAG, "reg 0x%02X <- 0x%02X", reg, value);
}

uint8_t DieselCombo::debug_read_reg(uint8_t reg) {
  this->enable();
  this->transfer_byte(reg | 0x80);  // single read of a config register
  uint8_t v = this->transfer_byte(0);
  this->disable();
  ESP_LOGI(TAG, "reg 0x%02X = 0x%02X", reg, v);
  return v;
}

void DieselCombo::handle_raw_(const uint8_t *raw, size_t n) {
  if (this->raw_ != nullptr && millis() - this->last_raw_ms_ > 1000) {
    this->last_raw_ms_ = millis();
    char hex[3 * RAW_LEN + 1];
    for (size_t i = 0; i < n && i < RAW_LEN; i++)
      snprintf(hex + 3 * i, 4, "%02x ", raw[i]);
    this->raw_->publish_state(hex);
  }
  uint8_t bytes[MAX_FRAME + 8];
  size_t got = manchester_decode(raw, n, bytes, sizeof(bytes));
  Frame f;
  if (!parse_frame(bytes, got, &f)) {
    this->frames_bad_++;
    ESP_LOGD(TAG, "bad frame (%u bytes), %u ok / %u bad so far", (unsigned) got, (unsigned) this->frames_ok_,
             (unsigned) this->frames_bad_);
    return;
  }
  this->frames_ok_++;
  if (f.channel != this->channel_ || f.id != this->heater_id_) {
    ESP_LOGV(TAG, "frame for channel %u id %u ignored", f.channel, f.id);
    return;
  }
  this->last_frame_ms_ = millis() ? millis() : 1;
  this->handle_frame_(f);
}

void DieselCombo::handle_frame_(const Frame &f) {
  if (this->frame_ != nullptr) {
    char hex[3 * (MAX_FRAME + 4) + 1];
    size_t pos = 0;
    pos += snprintf(hex + pos, sizeof(hex) - pos, "%02x %02x %02x", f.length, f.channel, f.id);
    for (size_t i = 0; i < f.payload_len && pos + 4 < sizeof(hex); i++)
      pos += snprintf(hex + pos, sizeof(hex) - pos, " %02x", f.payload[i]);
    this->frame_->publish_state(hex);
  }
  if (f.length == 0x10 && f.payload_len >= 14) {  // status frame, every 1.5 s
    const uint8_t *p = f.payload;
    if (this->fan_rpm_ != nullptr)
      this->fan_rpm_->publish_state((p[0] << 8) | p[1]);
    if (this->pa_ != nullptr)
      this->pa_->publish_state(p[5]);
    if (this->temperature_ != nullptr)
      this->temperature_->publish_state(p[7]);
    if (this->voltage_ != nullptr)
      this->voltage_->publish_state(((p[10] << 8) | p[11]) / 100.0f);
  } else if (f.length == 0x0B && f.payload_len >= 1) {  // remote: target gear (0 = idle poll)
    if (f.payload[0] != 0 && this->gear_ != nullptr)
      this->gear_->publish_state(f.payload[0]);
  }
}

void DieselCombo::dump_config() {
  ESP_LOGCONFIG(TAG, "Diesel combo heater receiver:");
  ESP_LOGCONFIG(TAG, "  channel %u, id %u, awake timeout %u ms, tx power %.1f dBm", this->channel_, this->heater_id_,
                (unsigned) this->awake_timeout_ms_, this->tx_dbm_);
  LOG_PIN("  CS Pin: ", this->cs_);
  LOG_SENSOR("  ", "Fan rpm", this->fan_rpm_);
  LOG_SENSOR("  ", "Temperature", this->temperature_);
  LOG_SENSOR("  ", "Voltage", this->voltage_);
  LOG_SENSOR("  ", "Gear", this->gear_);
  if (this->is_failed())
    ESP_LOGE(TAG, "  CC1101 not found");
}

}  // namespace diesel_combo
}  // namespace esphome
