#pragma once
#include "esphome/core/component.h"
#include "esphome/core/automation.h"
#include "esphome/core/helpers.h"
#include "esphome/components/spi/spi.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "frame.h"

namespace esphome {
namespace diesel_combo {

// Receive-only listener for the 410 MHz diesel combo heater remote/controller link.
// Drives a CC1101 over SPI and polls its FIFO (GDO pins are not needed).
class DieselCombo : public Component,
                    public spi::SPIDevice<spi::BIT_ORDER_MSB_FIRST, spi::CLOCK_POLARITY_LOW, spi::CLOCK_PHASE_LEADING,
                                          spi::DATA_RATE_1MHZ> {
 public:
  void set_channel(uint8_t v) { this->channel_ = v; }
  void set_heater_id(uint8_t v) { this->heater_id_ = v; }
  void set_frequency(float hz) { this->frequency_hz_ = hz; }
  void set_tx_power(float dbm);
  float get_tx_power() const { return this->tx_dbm_; }
  // Remote-style command frame (type A, 9 payload bytes): code 0 = idle poll, 1..7 = target gear.
  bool send_command(uint8_t code);
  bool send_gear(uint8_t gear) { return gear >= 1 && gear <= 7 && this->send_command(gear); }
  void set_raw_text_sensor(text_sensor::TextSensor *s) { this->raw_ = s; }
  // debugging: poke any CC1101 register (idles the radio, writes, goes back to receive)
  void debug_write_reg(uint8_t reg, uint8_t value);
  uint8_t debug_read_reg(uint8_t reg);
  void set_awake_timeout(uint32_t ms) { this->awake_timeout_ms_ = ms; }
  void set_fan_rpm_sensor(sensor::Sensor *s) { this->fan_rpm_ = s; }
  void set_temperature_sensor(sensor::Sensor *s) { this->temperature_ = s; }
  void set_voltage_sensor(sensor::Sensor *s) { this->voltage_ = s; }
  void set_pa_sensor(sensor::Sensor *s) { this->pa_ = s; }
  void set_gear_sensor(sensor::Sensor *s) { this->gear_ = s; }
  void set_rssi_sensor(sensor::Sensor *s) { this->rssi_ = s; }
  void set_awake_binary_sensor(binary_sensor::BinarySensor *s) { this->awake_ = s; }
  void set_frame_text_sensor(text_sensor::TextSensor *s) { this->frame_ = s; }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

 protected:
  void strobe_(uint8_t cmd);
  void write_reg_(uint8_t reg, uint8_t value);
  uint8_t read_status_(uint8_t reg);
  void read_fifo_(uint8_t *buf, size_t n);
  void handle_raw_(const uint8_t *raw, size_t n);
  void handle_frame_(const Frame &f);

  void apply_tx_power_();
  bool transmit_raw_(const uint8_t *chips, size_t n);

  float frequency_hz_{409.97e6f};
  float tx_dbm_{-28.9f};
  uint8_t pa_byte_{0x12};
  uint8_t channel_{81};
  uint8_t heater_id_{58};
  uint32_t awake_timeout_ms_{20000};
  uint32_t last_frame_ms_{0};
  uint32_t last_debug_ms_{0};
  int rssi_peak_{-200};  // dBm, since the last debug line
  HighFrequencyLoopRequester fast_loop_;
  bool chip_ok_{false};
  bool awake_state_{false};
  bool awake_known_{false};
  uint32_t frames_ok_{0}, frames_bad_{0};

  sensor::Sensor *fan_rpm_{nullptr}, *temperature_{nullptr}, *voltage_{nullptr}, *pa_{nullptr}, *gear_{nullptr},
      *rssi_{nullptr};
  binary_sensor::BinarySensor *awake_{nullptr};
  text_sensor::TextSensor *frame_{nullptr};
  text_sensor::TextSensor *raw_{nullptr};
  uint32_t last_raw_ms_{0};
};

template<typename... Ts> class SendGearAction : public Action<Ts...>, public Parented<DieselCombo> {
 public:
  TEMPLATABLE_VALUE(uint8_t, gear)
  void play(const Ts &...x) override { this->parent_->send_gear(this->gear_.value(x...)); }
};

template<typename... Ts> class SendCommandAction : public Action<Ts...>, public Parented<DieselCombo> {
 public:
  TEMPLATABLE_VALUE(uint8_t, code)
  void play(const Ts &...x) override { this->parent_->send_command(this->code_.value(x...)); }
};

template<typename... Ts> class SetTxPowerAction : public Action<Ts...>, public Parented<DieselCombo> {
 public:
  TEMPLATABLE_VALUE(float, dbm)
  void play(const Ts &...x) override { this->parent_->set_tx_power(this->dbm_.value(x...)); }
};

}  // namespace diesel_combo
}  // namespace esphome
