#pragma once
// Hisense AC (ConnectLife module bus, "F4 F5" protocol). Protocol notes:
// docs/protocol.md
#include <deque>
#include <utility>
#include <vector>
#include "esphome/components/climate/climate.h"
#include "esphome/components/uart/uart.h"
#include "esphome/core/component.h"

namespace esphome::hisense_ac {

class HisenseAC : public climate::Climate, public uart::UARTDevice, public Component {
 public:
  HisenseAC();
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // Queue a 0x65 write with one field set (offset counted from frame start, 16..45).
  void write_field(uint8_t offset, uint8_t value);

  void set_turbo(bool on);
  void set_eco(bool on) { this->write_field(33, on ? 0x30 : 0x10); }
  void set_quiet(bool on) { this->write_field(35, on ? 0x30 : 0x10); }
  void set_sleep(const char *name);

  // separate bus for writes (RX bus is the UARTDevice parent); nullptr = write to the parent
  void set_tx_uart(uart::UARTComponent *tx) { this->tx_uart_ = tx; }
  void set_polling(bool on) { this->polling_ = on; }
  bool polling() const { return this->polling_; }

  bool has_status() const { return this->has_status_; }
  bool connected() const { return this->last_reply_ms_ != 0 && millis() - this->last_reply_ms_ < 10000; }
  bool power() const { return this->st(18) & 0x08; }
  bool turbo() const { return this->st(35) & 0x02; }
  bool eco() const { return this->st(35) & 0x04; }
  bool quiet() const { return this->st(36) & 0x04; }
  const char *sleep_name() const;
  uint8_t st(size_t i) const { return i < this->status_.size() ? this->status_[i] : 0; }
  uint16_t st16(size_t i) const { return (uint16_t(this->st(i)) << 8) | this->st(i + 1); }
  uint32_t frames_ok() const { return this->frames_ok_; }
  uint32_t frames_bad() const { return this->frames_bad_; }
  uint32_t junk_bytes() const { return this->junk_bytes_; }

 protected:
  climate::ClimateTraits traits() override;
  void control(const climate::ClimateCall &call) override;

  void read_bus_();
  void handle_frame_(const std::vector<uint8_t> &f);
  void parse_status_(const std::vector<uint8_t> &f);
  void send_(const std::vector<uint8_t> &frame_without_csum, const char *what);

  uart::UARTComponent *tx_uart_{nullptr};
  std::vector<uint8_t> rx_;
  std::vector<uint8_t> status_;
  std::deque<std::pair<uint8_t, uint8_t>> writes_;
  bool polling_{true};
  bool has_status_{false};
  bool awaiting_{false};
  bool awaiting_write_{false};
  bool esc_{false};  // got F4 inside a frame, waiting for the stuffed second F4
  uint32_t rx_ms_{0};
  bool next_heartbeat_{false};
  uint32_t tx_ms_{0};
  uint32_t last_poll_ms_{0};
  uint32_t last_reply_ms_{0};
  uint32_t frames_ok_{0};
  uint32_t frames_bad_{0};
  uint32_t junk_bytes_{0};
  int8_t last_fan_code_{-1};  // status doesn't report fan in heat mode: remember what we sent
  // saved before turbo on, restored after turbo off (the AC forces 16 °C + high fan)
  uint8_t pre_turbo_temp_{0};
  int8_t pre_turbo_fan_{-1};
};

}  // namespace esphome::hisense_ac
