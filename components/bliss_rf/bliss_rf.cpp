#include "bliss_rf.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace bliss_rf {

static const char *const TAG = "bliss_rf";

static const uint8_t SYNC_LAST = 0x7B;           // fourth sync word byte, first payload byte
static const uint8_t FRAME_LENGTH = 0x0A;        // value of the length byte
static const uint32_t PROBE_INTERVAL = 5000;     // ms between attempts to find the nRF24
static const uint32_t REPLY_WINDOW = 30;         // ms to listen between two bursts; replies can take about 17 ms
static const uint32_t GIVE_UP_AFTER = 3000;      // ms without a reply
static const uint32_t REQUEST_GAP = 100;         // ms between two key presses
static const uint32_t OWN_ECHO_WINDOW = 3000;    // ms in which our own counters are not a remote
static const uint32_t TIMER_MARGIN = 10000;      // ms

static const char *command_name(uint8_t command) {
  switch (command) {
    case CMD_BRIGHTER: return "brighter";
    case CMD_DARKER: return "darker";
    case CMD_TIMER: return "timer";
    case CMD_COOLER: return "cooler";
    case CMD_WARMER: return "warmer";
    case CMD_NIGHT_LIGHT: return "night light";
    case CMD_LIGHT_TOGGLE: return "light on/off";
    case CMD_FAN_SPEED: return "fan speed";
    case CMD_DIRECTION_TOGGLE: return "fan direction";
    case CMD_NATURAL_WIND: return "natural wind";
    case CMD_FAN_OFF: return "fan off";
    default: return "unknown";
  }
}

// PL1167 hardware CRC: polynomial 0x1021 reflected, initial value 0
static uint16_t crc16_pl1167(const uint8_t *data, size_t len) {
  uint16_t crc = 0;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; bit++)
      crc = (crc & 1) ? (crc >> 1) ^ 0x8408 : crc >> 1;
  }
  return crc;
}

static int clamp_int(int value, int low, int high) { return std::min(high, std::max(low, value)); }

// ------------------------------------------------------------------------------------- entities

light::LightTraits BlissLight::get_traits() {
  auto traits = light::LightTraits();
  traits.set_supported_color_modes({light::ColorMode::COLOR_TEMPERATURE});
  traits.set_min_mireds(this->cold_mireds_);
  traits.set_max_mireds(this->warm_mireds_);
  return traits;
}

int BlissLight::wanted_brightness() const {
  float brightness = this->state_->remote_values.get_brightness();
  return clamp_int((int) lroundf(brightness * this->brightness_levels_) - 1, 0, this->max_brightness());
}

// The levels are evenly spaced in Kelvin
int BlissLight::wanted_color(int fallback) const {
  float mireds = this->state_->remote_values.get_color_temperature();
  if (mireds <= 0)
    return fallback;
  float warm = 1e6f / this->warm_mireds_, cold = 1e6f / this->cold_mireds_;
  return clamp_int((int) lroundf((1e6f / mireds - warm) * this->max_color() / (cold - warm)), 0, this->max_color());
}

float BlissLight::mireds_of(int level) const {
  float warm = 1e6f / this->warm_mireds_, cold = 1e6f / this->cold_mireds_;
  return 1e6f / (warm + (cold - warm) * level / this->max_color());
}

fan::FanTraits BlissFan::get_traits() {
  auto traits = fan::FanTraits(false, true, true, FAN_SPEEDS);
  this->wire_preset_modes_(traits);
  return traits;
}

void BlissFan::control(const fan::FanCall &call) {
  auto state = call.get_state();
  if (state.has_value())
    this->state = *state;
  auto speed = call.get_speed();
  if (speed.has_value())
    this->speed = *speed;
  auto direction = call.get_direction();
  if (direction.has_value())
    this->direction = *direction;
  this->apply_preset_mode_(call);
  this->publish_state();
}

uint8_t BlissFan::wanted_mode() const {
  if (!this->state)
    return 0;
  return this->has_preset_mode() ? FAN_NATURAL_WIND : clamp_int(this->speed, 1, FAN_SPEEDS);
}

void BlissFan::show(uint8_t mode, bool reverse) {
  auto call = this->make_call();
  call.set_state(mode > 0);
  if (mode == FAN_NATURAL_WIND) {
    call.set_preset_mode(this->natural_wind_name_);
  } else if (mode > 0) {
    call.set_speed(mode);
  } else if (this->speed == 0) {
    call.set_speed(1);  // otherwise the first "turn on" would mean full speed
  }
  call.set_direction(reverse ? fan::FanDirection::REVERSE : fan::FanDirection::FORWARD);
  call.perform();
}

// ------------------------------------------------------------------------------------- component

void BlissRF::set_remote_id(const std::vector<uint8_t> &id) {
  std::copy_n(id.begin(), 5, this->remote_id_);
  this->has_remote_id_ = true;
}

void BlissRF::setup() {
  uint32_t key = 0x424C5253;  // saved state belongs to one remote id
  for (uint8_t byte : this->remote_id_)
    key = (key ^ byte) * 16777619UL;
  this->pref_ = global_preferences->make_preference<State>(key);
  State saved;
  if (this->pref_.load(&saved))
    this->state_ = saved;
  if (this->light_ != nullptr) {
    this->state_.brightness = std::min<int>(this->state_.brightness, this->light_->max_brightness());
    this->state_.color = std::min<int>(this->state_.color, this->light_->max_color());
  }
  this->radio_setup_();
}

void BlissRF::dump_config() {
  ESP_LOGCONFIG(TAG, "Philips Bliss RF:");
  LOG_PIN("  CS pin: ", this->cs_);
  LOG_PIN("  CE pin: ", this->ce_pin_);
  ESP_LOGCONFIG(TAG, "  nRF24 found: %s", YESNO(this->found_));
  if (this->has_remote_id_) {
    ESP_LOGCONFIG(TAG, "  Remote id: %02X %02X %02X %02X %02X", this->remote_id_[0], this->remote_id_[1],
                  this->remote_id_[2], this->remote_id_[3], this->remote_id_[4]);
  } else {
    ESP_LOGCONFIG(TAG, "  No remote_id set: press any key on your remote to see it in this log");
  }
}

void BlissRF::loop() {
  uint32_t now = millis();
  if (!this->found_) {
    if (this->last_probe_ != 0 && now - this->last_probe_ < PROBE_INTERVAL)
      return;
    this->last_probe_ = now;
    if (!this->radio_probe_()) {
      ESP_LOGW(TAG, "nRF24 not found, check the wiring");
      return;
    }
    ESP_LOGI(TAG, "nRF24 found");
    this->found_ = true;
    this->radio_listen_();
    this->show_state_();
  }

  this->receive_();
  if (!this->has_remote_id_)
    return;

  now = millis();
  if (this->timer_length_ != 0 && now - this->timer_start_ >= this->timer_length_) {
    this->timer_length_ = 0;  // the fan has switched itself off
    this->state_.fan_mode = 0;
    this->save_state_();
    this->show_state_();
  }

  if (this->last_burst_ != 0 && now - this->last_burst_ < REPLY_WINDOW)
    return;
  if (this->busy_ && now - this->started_ >= GIVE_UP_AFTER)
    this->give_up_();
  if (!this->busy_) {
    if (now - this->last_done_ < REQUEST_GAP || !this->next_request_())
      return;
    this->state_.counter++;
    this->started_ = now;
    this->bursts_ = 0;
    this->busy_ = true;
  }

  uint8_t frame[FRAME];
  this->build_frame_(frame);
  // Last sync word byte, trailer 0101, then every frame byte least significant bit first
  uint8_t payload[16] = {SYNC_LAST, 0x50};
  for (size_t i = 0; i < FRAME * 8; i++) {
    if ((frame[i / 8] >> (i % 8)) & 1)
      payload[(i + 12) / 8] |= 0x80 >> ((i + 12) % 8);
  }
  this->own_counter_time_[this->state_.counter] = now;
  this->radio_send_(payload, sizeof(payload));
  this->last_burst_ = millis();
  this->burst_time_ = this->last_burst_ - now;
  this->bursts_++;
}

void BlissRF::build_frame_(uint8_t *frame) const {
  frame[0] = FRAME_LENGTH;
  frame[1] = this->current_.command;
  memcpy(frame + 2, this->remote_id_, 5);
  frame[7] = this->current_.value;
  frame[8] = this->state_.counter;
  uint16_t sum = 0;
  for (uint8_t i = 1; i <= 8; i++)
    sum += frame[i];
  frame[9] = sum >> 8;
  frame[10] = sum & 0xFF;
  uint16_t crc = crc16_pl1167(frame, 11);
  frame[11] = crc & 0xFF;
  frame[12] = crc >> 8;
}

// ------------------------------------------------------------------------------------- receiving

void BlissRF::receive_() {
  uint8_t payload[PAYLOAD];
  for (uint8_t round = 0; round < 3 && this->radio_read_(payload); round++) {
    if (payload[0] != SYNC_LAST)
      continue;
    uint8_t frame[FRAME] = {};
    for (size_t i = 0; i < FRAME * 8; i++) {
      if ((payload[(i + 12) / 8] >> (7 - (i + 12) % 8)) & 1)
        frame[i / 8] |= 1 << (i % 8);
    }
    uint16_t crc = crc16_pl1167(frame, 11);
    if (frame[0] == FRAME_LENGTH && frame[11] == (crc & 0xFF) && frame[12] == (crc >> 8))
      this->handle_frame_(frame);
  }
}

void BlissRF::handle_frame_(const uint8_t *frame) {
  const uint8_t command = frame[1], value = frame[7], counter = frame[8];
  if (!this->has_remote_id_ || memcmp(frame + 2, this->remote_id_, 5) != 0) {
    if (this->last_remote_counter_ != counter && !this->has_remote_id_) {
      ESP_LOGI(TAG, "Found a remote (key: %s), use  remote_id: [0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X]",
               command_name(command), frame[2], frame[3], frame[4], frame[5], frame[6]);
      this->last_remote_counter_ = counter;
    }
    return;
  }

  // The fan repeats every packet it accepts. Hearing our own counter back means it worked.
  if (this->busy_ && counter == this->state_.counter && command == this->current_.command &&
      value == this->current_.value) {
    this->confirmed_();
    return;
  }
  uint32_t own = this->own_counter_time_[counter];
  if (own != 0 && millis() - own < OWN_ECHO_WINDOW)
    return;  // late reply to an earlier request
  if (this->last_remote_counter_ == counter)
    return;  // another copy of the same key press
  this->last_remote_counter_ = counter;
  this->state_.counter = counter;
  this->busy_ = false;  // anything unfinished is compared again below
  ESP_LOGD(TAG, "Remote: %s %u (counter %u)", command_name(command), value, counter);
  if (this->reachable_ != nullptr)
    this->reachable_->publish_state(true);
  this->apply_(command, value);
  this->save_state_();
  this->show_state_();
}

// ------------------------------------------------------------------------------------- sending

void BlissRF::confirmed_() {
  this->busy_ = false;
  this->last_done_ = millis();
  ESP_LOGD(TAG, "Confirmed: %s %u (counter %u) after %u ms", command_name(this->current_.command),
           this->current_.value, this->state_.counter, (unsigned) (this->last_done_ - this->started_));
  if (this->reachable_ != nullptr)
    this->reachable_->publish_state(true);
  if (this->origin_ == Origin::CALIBRATION) {
    if (this->current_.command == CMD_DARKER && --this->calibrate_brightness_ == 0)
      this->state_.brightness = 0;
    if (this->current_.command == CMD_WARMER && --this->calibrate_color_ == 0)
      this->state_.color = 0;
  } else {
    this->apply_(this->current_.command, this->current_.value);
  }
  this->save_state_();
  if (this->origin_ == Origin::BUTTON)
    this->show_state_();
}

void BlissRF::give_up_() {
  ESP_LOGW(TAG, "No reply to %s %u after %u bursts of %u ms, does the fan have power?",
           command_name(this->current_.command), this->current_.value, this->bursts_, (unsigned) this->burst_time_);
  this->busy_ = false;
  this->calibrate_brightness_ = this->calibrate_color_ = 0;
  this->buttons_.clear();
  this->save_state_();
  if (this->reachable_ != nullptr)
    this->reachable_->publish_state(false);
  this->show_state_();  // put Home Assistant back to the last known state
}

// Compare what Home Assistant wants with what we know and pick the next key to press
bool BlissRF::next_request_() {
  const State &is = this->state_;
  this->origin_ = Origin::ENTITY;
  if (!this->buttons_.empty()) {
    this->current_ = this->buttons_.front();
    this->buttons_.pop_front();
    this->origin_ = Origin::BUTTON;
    return true;
  }
  if (this->fan_ != nullptr) {
    uint8_t mode = this->fan_->wanted_mode();
    if (mode != is.fan_mode) {
      if (mode == 0) {
        this->current_ = {CMD_FAN_OFF, 0};
      } else if (mode == FAN_NATURAL_WIND) {
        this->current_ = {CMD_NATURAL_WIND, 0};
      } else {
        this->current_ = {CMD_FAN_SPEED, mode};
      }
      return true;
    }
    if ((this->fan_->direction == fan::FanDirection::REVERSE) != is.reverse) {
      this->current_ = {CMD_DIRECTION_TOGGLE, 0};
      return true;
    }
  }
  if (this->light_ == nullptr || this->light_->state() == nullptr)
    return false;
  if (this->light_->state()->remote_values.is_on() != is.light_on) {
    this->current_ = {CMD_LIGHT_TOGGLE, 0};
    return true;
  }
  if (!is.light_on)
    return false;
  if (this->calibrate_brightness_ > 0 || this->calibrate_color_ > 0) {
    this->origin_ = Origin::CALIBRATION;
    this->current_ = {this->calibrate_brightness_ > 0 ? CMD_DARKER : CMD_WARMER, 0};
    return true;
  }
  int brightness = this->light_->wanted_brightness();
  if (brightness != is.brightness) {
    this->current_ = {brightness > is.brightness ? CMD_BRIGHTER : CMD_DARKER, 0};
    return true;
  }
  int color = this->light_->wanted_color(is.color);
  if (color != is.color) {
    this->current_ = {color > is.color ? CMD_COOLER : CMD_WARMER, 0};
    return true;
  }
  return false;
}

void BlissRF::press(ButtonType type) {
  switch (type) {
    case ButtonType::NIGHT_LIGHT:
      this->buttons_.push_back({CMD_NIGHT_LIGHT, 0});
      break;
    case ButtonType::TIMER_1H:
      this->buttons_.push_back({CMD_TIMER, 1});
      break;
    case ButtonType::TIMER_2H:
      this->buttons_.push_back({CMD_TIMER, 2});
      break;
    case ButtonType::TIMER_4H:
      this->buttons_.push_back({CMD_TIMER, 3});
      break;
    case ButtonType::CALIBRATE_LIGHT:
      if (this->light_ == nullptr || !this->state_.light_on) {
        ESP_LOGW(TAG, "Turn the light on before calibrating");
        break;
      }
      // One press more than there are steps
      this->calibrate_brightness_ = this->light_->max_brightness() + 1;
      this->calibrate_color_ = this->light_->max_color() + 1;
      break;
    case ButtonType::FLIP_LIGHT_STATE:
      this->state_.light_on = !this->state_.light_on;
      this->save_state_();
      this->show_state_();
      break;
    case ButtonType::FLIP_DIRECTION_STATE:
      this->state_.reverse = !this->state_.reverse;
      this->save_state_();
      this->show_state_();
      break;
  }
  while (this->buttons_.size() > 8)
    this->buttons_.pop_back();
}

// ------------------------------------------------------------------------------------- state

// What a key press does to the fan
void BlissRF::apply_(uint8_t command, uint8_t value) {
  State &is = this->state_;
  const int max_brightness = this->light_ != nullptr ? this->light_->max_brightness() : 9;
  const int max_color = this->light_ != nullptr ? this->light_->max_color() : 12;
  switch (command) {
    case CMD_LIGHT_TOGGLE: is.light_on = !is.light_on; break;
    case CMD_BRIGHTER: is.brightness = clamp_int(is.brightness + 1, 0, max_brightness); break;
    case CMD_DARKER: is.brightness = clamp_int(is.brightness - 1, 0, max_brightness); break;
    case CMD_COOLER: is.color = clamp_int(is.color + 1, 0, max_color); break;
    case CMD_WARMER: is.color = clamp_int(is.color - 1, 0, max_color); break;
    case CMD_NIGHT_LIGHT:
      is.light_on = true;
      is.brightness = 0;
      break;
    case CMD_FAN_SPEED: is.fan_mode = clamp_int(value, 1, FAN_SPEEDS); break;
    case CMD_NATURAL_WIND: is.fan_mode = FAN_NATURAL_WIND; break;
    case CMD_FAN_OFF:
      is.fan_mode = 0;
      this->timer_length_ = 0;
      break;
    case CMD_DIRECTION_TOGGLE: is.reverse = !is.reverse; break;
    case CMD_TIMER:
      this->timer_start_ = millis();
      this->timer_length_ = (value >= 3 ? 4 : value) * 3600000UL + TIMER_MARGIN;
      break;
    default: break;
  }
}

void BlissRF::show_state_() {
  if (this->fan_ != nullptr)
    this->fan_->show(this->state_.fan_mode, this->state_.reverse);
  if (this->light_ == nullptr || this->light_->state() == nullptr)
    return;
  float brightness = this->light_->brightness_of(this->state_.brightness);
  float mireds = this->light_->mireds_of(this->state_.color);
  auto *light = this->light_->state();
  if (!this->state_.light_on) {
    // Also while off, so "turn on" returns to the level the lamp really has
    light->remote_values.set_brightness(brightness);
    light->remote_values.set_color_temperature(mireds);
  }
  auto call = light->make_call();
  call.set_state(this->state_.light_on);
  if (this->state_.light_on) {
    call.set_brightness(brightness);
    call.set_color_temperature(mireds);
  }
  call.set_transition_length(0);
  call.perform();
}

void BlissRF::save_state_() { this->pref_.save(&this->state_); }

}  // namespace bliss_rf
}  // namespace esphome
