#include "hisense_ac.h"
#include <cstring>
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome::hisense_ac {

static const char *const TAG = "hisense_ac";

// request header bytes [5..12] (module -> AC)
static const uint8_t HDR[] = {0x00, 0x00, 0x01, 0x01, 0xFE, 0x01, 0x00, 0x00};

// Fan speeds. Auto/Low/Medium/High are ESPHome built-in modes (HA: auto/low/medium/high);
// only the two in-between speeds are custom. Custom names that equal a built-in name
// ("Low", "High", ...) don't work: HA sends them as the built-in mode.
struct FanSpeed {
  uint8_t code;
  climate::ClimateFanMode mode;
  const char *custom;  // nullptr = built-in `mode`
};
static const FanSpeed FAN_SPEEDS[] = {
    {0, climate::CLIMATE_FAN_AUTO, nullptr},   {5, climate::CLIMATE_FAN_LOW, nullptr},
    {6, climate::CLIMATE_FAN_AUTO, "Medium-low"}, {7, climate::CLIMATE_FAN_MEDIUM, nullptr},
    {8, climate::CLIMATE_FAN_AUTO, "Medium-high"}, {9, climate::CLIMATE_FAN_HIGH, nullptr},
};
static const char *const CUSTOM_FAN_NAMES[] = {"Medium-low", "Medium-high"};
static const char *const SLEEP_NAMES[] = {"Off", "General", "Old", "Young", "Kids"};

static const uint32_t POLL_INTERVAL_MS = 1750;  // stock module: 0x66 / 0x1E alternating
static const uint32_t REPLY_TIMEOUT_MS = 400;    // poll replies start after ~50-60 ms (150 B take ~160 ms)
static const uint32_t WRITE_TIMEOUT_MS = 1500;  // 0x65 replies may be slower while the AC is running
static const uint32_t MIN_GAP_MS = 100;

HisenseAC::HisenseAC() { this->set_supported_custom_fan_modes(CUSTOM_FAN_NAMES); }

void HisenseAC::setup() {
  this->mode = climate::CLIMATE_MODE_OFF;
  this->target_temperature = NAN;
  this->current_temperature = NAN;
}

climate::ClimateTraits HisenseAC::traits() {
  climate::ClimateTraits t;
  t.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
  t.set_supported_modes({climate::CLIMATE_MODE_OFF, climate::CLIMATE_MODE_HEAT, climate::CLIMATE_MODE_COOL,
                         climate::CLIMATE_MODE_DRY, climate::CLIMATE_MODE_FAN_ONLY, climate::CLIMATE_MODE_AUTO});
  t.set_supported_fan_modes({climate::CLIMATE_FAN_AUTO, climate::CLIMATE_FAN_LOW, climate::CLIMATE_FAN_MEDIUM,
                             climate::CLIMATE_FAN_HIGH});
  t.set_supported_swing_modes({climate::CLIMATE_SWING_OFF, climate::CLIMATE_SWING_VERTICAL});
  t.set_visual_min_temperature(16);
  t.set_visual_max_temperature(32);
  t.set_visual_target_temperature_step(1);
  t.set_visual_current_temperature_step(1);
  return t;
}

void HisenseAC::dump_config() {
  ESP_LOGCONFIG(TAG, "Hisense AC (F4 F5 bus)");
  this->dump_traits_(TAG);
  this->check_uart_settings(9600);
  ESP_LOGCONFIG(TAG, "  TX on separate UART: %s", YESNO(this->tx_uart_ != nullptr));
}

// ---------- TX ----------
void HisenseAC::send_(const std::vector<uint8_t> &f_in, const char *what) {
  std::vector<uint8_t> f = f_in;
  uint16_t sum = 0;
  for (size_t i = 2; i < f.size(); i++)
    sum += f[i];
  f.push_back(sum >> 8);
  f.push_back(sum & 0xFF);
  // byte stuffing: a literal 0xF4 between header and trailer goes out as F4 F4
  // (seen in captures: a checksum 0x06F4 was sent as "06 F4 F4 F4 FB")
  std::vector<uint8_t> wire = {0xF4, 0xF5};
  for (size_t i = 2; i < f.size(); i++) {
    wire.push_back(f[i]);
    if (f[i] == 0xF4)
      wire.push_back(0xF4);
  }
  wire.push_back(0xF4);
  wire.push_back(0xFB);
  if (this->tx_uart_ != nullptr)
    this->tx_uart_->write_array(wire);
  else
    this->write_array(wire);
  this->awaiting_ = true;
  this->awaiting_write_ = f[13] == 0x65;
  this->tx_ms_ = millis();
  ESP_LOGV(TAG, "TX %s %s", what, format_hex_pretty(wire).c_str());
}

static std::vector<uint8_t> make_request(uint8_t len, uint8_t cmd) {
  std::vector<uint8_t> f = {0xF4, 0xF5, 0x00, 0x40, len};
  f.insert(f.end(), HDR, HDR + sizeof(HDR));
  f.push_back(cmd);
  f.resize(5 + len, 0x00);
  return f;
}

void HisenseAC::write_field(uint8_t offset, uint8_t value) {
  if (offset < 16 || offset >= 5 + 0x29) {
    ESP_LOGW(TAG, "write_field: bad offset %u", offset);
    return;
  }
  ESP_LOGI(TAG, "queue write [%u] = 0x%02X", offset, value);
  this->writes_.emplace_back(offset, value);
}

void HisenseAC::loop() {
  this->read_bus_();
  uint32_t now = millis();
  uint32_t timeout = this->awaiting_write_ ? WRITE_TIMEOUT_MS : REPLY_TIMEOUT_MS;
  if (this->awaiting_ && now - this->tx_ms_ < timeout)
    return;
  if (this->awaiting_) {
    ESP_LOGW(TAG, "no reply within %u ms (%s)", timeout, this->awaiting_write_ ? "write" : "poll");
    this->awaiting_ = false;
  }
  // a frame still arriving: don't talk over it
  if (!this->rx_.empty() && now - this->rx_ms_ < 50)
    return;
  if (now - this->tx_ms_ < MIN_GAP_MS)
    return;

  if (!this->writes_.empty()) {
    auto w = this->writes_.front();
    this->writes_.pop_front();
    auto f = make_request(0x29, 0x65);
    f[w.first] = w.second;
    ESP_LOGI(TAG, "TX write [%u] = 0x%02X", w.first, w.second);
    this->send_(f, "write 0x65");
    return;
  }
  if (!this->polling_ || now - this->last_poll_ms_ < POLL_INTERVAL_MS)
    return;
  this->last_poll_ms_ = now;
  if (this->next_heartbeat_) {
    auto f = make_request(0x13, 0x1E);
    f[16] = 0x84;
    f[17] = 0x80;
    f[18] = 0x02;
    this->send_(f, "heartbeat 0x1E");
  } else {
    auto f = make_request(0x0C, 0x66);
    this->send_(f, "poll 0x66");
  }
  this->next_heartbeat_ = !this->next_heartbeat_;
}

// ---------- RX ----------
void HisenseAC::read_bus_() {
  uint8_t b;
  while (this->available() && this->read_byte(&b)) {
    this->rx_ms_ = millis();
    if (this->rx_.empty()) {
      if (b == 0xF4)
        this->rx_.push_back(b);
      else
        this->junk_bytes_++;  // bytes outside any frame: noise on a floating RX line?
      continue;
    }
    if (this->rx_.size() == 1) {
      this->rx_.clear();
      if (b == 0xF5)
        this->rx_ = {0xF4, 0xF5};
      else if (b == 0xF4)
        this->rx_.push_back(b);
      this->esc_ = false;
      continue;
    }
    // un-stuff F4 F4 -> F4 inside the frame (everything before the F4 FB trailer)
    size_t want = this->rx_.size() >= 5 ? size_t(this->rx_[4]) + 9 : 0;
    bool in_body = want == 0 || this->rx_.size() < want - 2;
    if (in_body) {
      if (this->esc_) {
        this->esc_ = false;
        if (b == 0xF5) {  // F4 F5 = new frame start: the previous one was cut short
          this->frames_bad_++;
          ESP_LOGW(TAG, "truncated frame (%u ms after TX) [%u] %s", (unsigned) (millis() - this->tx_ms_),
                   (unsigned) this->rx_.size(), format_hex_pretty(this->rx_).c_str());
          this->rx_ = {0xF4, 0xF5};
          continue;
        }
        if (b != 0xF4) {
          this->frames_bad_++;
          ESP_LOGW(TAG, "unstuffed F4 %02X in frame (%u ms after TX) [%u] %s", b,
                   (unsigned) (millis() - this->tx_ms_), (unsigned) this->rx_.size(),
                   format_hex_pretty(this->rx_).c_str());
          this->rx_.clear();
          continue;
        }
        // F4 F4: literal F4, fall through
      } else if (b == 0xF4) {
        this->esc_ = true;
        continue;
      }
    }
    this->rx_.push_back(b);
    if (this->rx_.size() < 5)
      continue;
    size_t total = size_t(this->rx_[4]) + 9;
    if (this->rx_.size() < total)
      continue;
    uint16_t sum = 0;
    for (size_t i = 2; i < total - 4; i++)
      sum += this->rx_[i];
    uint16_t csum = (uint16_t(this->rx_[total - 4]) << 8) | this->rx_[total - 3];
    bool ok = this->rx_[total - 2] == 0xF4 && this->rx_[total - 1] == 0xFB && sum == csum;
    if (!ok) {
      this->frames_bad_++;
      ESP_LOGW(TAG, "bad frame (%u ms after TX) [%u] %s", (unsigned) (millis() - this->tx_ms_), (unsigned) total,
               format_hex_pretty(this->rx_).c_str());
    } else {
      this->handle_frame_(this->rx_);
    }
    this->rx_.clear();
  }
}

void HisenseAC::handle_frame_(const std::vector<uint8_t> &f) {
  ESP_LOGV(TAG, "RX [%u] %s", (unsigned) f.size(), format_hex_pretty(f).c_str());
  if (f[2] != 0x01)
    return;  // not a reply (own echo)
  this->frames_ok_++;
  if (this->awaiting_write_)
    ESP_LOGD(TAG, "write reply 0x%02X [%u] after %u ms", f[13], (unsigned) f.size(),
             (unsigned) (millis() - this->tx_ms_));
  this->awaiting_ = false;
  this->awaiting_write_ = false;
  this->last_reply_ms_ = millis();
  uint8_t cmd = f[13];
  if ((cmd == 0x66 || cmd == 0x65) && f[14] == 0x00 && f.size() >= 64)
    this->parse_status_(f);
}

void HisenseAC::parse_status_(const std::vector<uint8_t> &f) {
  bool first = !this->has_status_;
  if (!first && f.size() == this->status_.size()) {
    // log changed bytes (handy for decoding the unknowns)
    std::string diff;
    for (size_t i = 16; i < f.size() - 4; i++)
      if (f[i] != this->status_[i])
        diff += str_sprintf(" [%u]%02x>%02x", (unsigned) i, this->status_[i], f[i]);
    if (!diff.empty())
      ESP_LOGD(TAG, "status change:%s", diff.c_str());
  }
  this->status_ = f;
  this->has_status_ = true;

  uint8_t s18 = f[18];
  climate::ClimateMode m;
  uint8_t mc = (s18 >> 4) & 0x07;
  if (!(s18 & 0x08))
    m = climate::CLIMATE_MODE_OFF;
  else if (mc == 0)
    m = climate::CLIMATE_MODE_FAN_ONLY;
  else if (mc == 1)
    m = climate::CLIMATE_MODE_HEAT;
  else if (mc == 2)
    m = climate::CLIMATE_MODE_COOL;
  else if (mc == 3)
    m = climate::CLIMATE_MODE_DRY;
  else
    m = climate::CLIMATE_MODE_AUTO;

  float target = f[19];
  float current = f[20];
  auto swing = (f[35] & 0x80) ? climate::CLIMATE_SWING_VERTICAL : climate::CLIMATE_SWING_OFF;

  // fan: status [16] = code<<1, but not reported in heat mode
  int fan_code = f[16] >> 1;
  if (mc == 1 && this->last_fan_code_ >= 0)
    fan_code = this->last_fan_code_;
  const FanSpeed *fan = &FAN_SPEEDS[0];
  for (const auto &fs : FAN_SPEEDS)
    if (fs.code == fan_code)
      fan = &fs;

  bool changed = first || m != this->mode || target != this->target_temperature ||
                 current != this->current_temperature || swing != this->swing_mode;
  changed |= fan->custom != nullptr ? this->set_custom_fan_mode_(fan->custom) : this->set_fan_mode_(fan->mode);
  if (!changed)
    return;
  this->mode = m;
  this->target_temperature = target;
  this->current_temperature = current;
  this->swing_mode = swing;
  this->publish_state();
}

// ---------- control ----------
void HisenseAC::control(const climate::ClimateCall &call) {
  if (call.get_mode().has_value()) {
    auto m = *call.get_mode();
    if (m == climate::CLIMATE_MODE_OFF) {
      this->write_field(18, 0x04);
    } else {
      uint8_t code = 0;
      switch (m) {
        case climate::CLIMATE_MODE_FAN_ONLY: code = 0; break;
        case climate::CLIMATE_MODE_HEAT: code = 1; break;
        case climate::CLIMATE_MODE_COOL: code = 2; break;
        case climate::CLIMATE_MODE_DRY: code = 3; break;
        default: code = 4; break;  // auto
      }
      if (this->mode == climate::CLIMATE_MODE_OFF)
        this->write_field(18, 0x0C);  // power on first, as the app does
      this->write_field(18, uint8_t(((code << 1) | 1) << 4));
    }
    this->mode = m;
  }
  if (call.get_target_temperature().has_value()) {
    int t = (int) lroundf(*call.get_target_temperature());
    t = std::max(16, std::min(32, t));
    this->write_field(19, uint8_t((t << 1) | 1));
    this->target_temperature = t;
  }
  for (const auto &fs : FAN_SPEEDS) {
    bool hit = fs.custom != nullptr
                   ? call.has_custom_fan_mode() && strcmp(call.get_custom_fan_mode().c_str(), fs.custom) == 0
                   : !call.has_custom_fan_mode() && call.get_fan_mode().has_value() && *call.get_fan_mode() == fs.mode;
    if (!hit)
      continue;
    this->write_field(16, uint8_t((fs.code << 1) | 1));
    this->last_fan_code_ = fs.code;
    if (fs.custom != nullptr)
      this->set_custom_fan_mode_(fs.custom);
    else
      this->set_fan_mode_(fs.mode);
    break;
  }
  if (call.get_swing_mode().has_value()) {
    auto s = *call.get_swing_mode();
    this->write_field(32, s == climate::CLIMATE_SWING_VERTICAL ? 0xC0 : 0x40);
    this->swing_mode = s;
  }
  this->publish_state();  // optimistic; the next status reply corrects it
}

void HisenseAC::set_turbo(bool on) {
  if (on) {
    this->pre_turbo_temp_ = this->st(19);
    this->pre_turbo_fan_ = this->last_fan_code_ >= 0 ? this->last_fan_code_ : (this->st(16) >> 1);
    this->write_field(33, 0x0C);
  } else {
    this->write_field(33, 0x04);
    // the AC forced 16 °C + high fan; put back what the user had (the app does the same)
    if (this->pre_turbo_temp_ >= 16 && this->pre_turbo_temp_ <= 32)
      this->write_field(19, uint8_t((this->pre_turbo_temp_ << 1) | 1));
    if (this->pre_turbo_fan_ >= 0) {
      this->write_field(16, uint8_t((this->pre_turbo_fan_ << 1) | 1));
      this->last_fan_code_ = this->pre_turbo_fan_;
    }
  }
}

void HisenseAC::set_sleep(const char *name) {
  for (uint8_t i = 0; i < 5; i++)
    if (strcmp(name, SLEEP_NAMES[i]) == 0)
      this->write_field(17, uint8_t((i << 1) | 1));
}

const char *HisenseAC::sleep_name() const {
  uint8_t c = this->st(17) >> 1;
  return c < 5 ? SLEEP_NAMES[c] : "Off";
}

}  // namespace esphome::hisense_ac
