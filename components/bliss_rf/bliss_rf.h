#pragma once

#include <deque>
#include <vector>

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/button/button.h"
#include "esphome/components/fan/fan.h"
#include "esphome/components/light/light_output.h"
#include "esphome/components/light/light_state.h"
#include "esphome/components/spi/spi.h"
#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/preferences.h"

namespace esphome {
namespace bliss_rf {

// Key codes of the remote
enum Command : uint8_t {
  CMD_BRIGHTER = 0x65,
  CMD_DARKER = 0x66,
  CMD_TIMER = 0x68,  // value 1, 2, 3 = 1, 2, 4 hours
  CMD_COOLER = 0x69,
  CMD_WARMER = 0x6A,
  CMD_NIGHT_LIGHT = 0x6E,
  CMD_LIGHT_TOGGLE = 0x6F,
  CMD_FAN_SPEED = 0x82,  // value = speed 1..6
  CMD_DIRECTION_TOGGLE = 0x8D,
  CMD_NATURAL_WIND = 0x8E,
  CMD_FAN_OFF = 0x8F,
};

enum class ButtonType : uint8_t {
  NIGHT_LIGHT,
  TIMER_1H,
  TIMER_2H,
  TIMER_4H,
  CALIBRATE_LIGHT,
  FLIP_LIGHT_STATE,
  FLIP_DIRECTION_STATE,
};

static const uint8_t FAN_SPEEDS = 6;
static const uint8_t FAN_NATURAL_WIND = 7;  // value of State::fan_mode next to 0 = off and 1..6

class BlissLight : public light::LightOutput {
 public:
  void set_mireds(float cold, float warm) {
    this->cold_mireds_ = cold;
    this->warm_mireds_ = warm;
  }
  void set_levels(uint8_t brightness, uint8_t color) {
    this->brightness_levels_ = brightness;
    this->color_levels_ = color;
  }
  light::LightTraits get_traits() override;
  void setup_state(light::LightState *state) override { this->state_ = state; }
  void write_state(light::LightState *state) override {}  // the hub compares and sends

  light::LightState *state() const { return this->state_; }
  int max_brightness() const { return this->brightness_levels_ - 1; }
  int max_color() const { return this->color_levels_ - 1; }
  // Levels count from 0 = darkest / warmest
  int wanted_brightness() const;
  int wanted_color(int fallback) const;
  float brightness_of(int level) const { return (level + 1) / (float) this->brightness_levels_; }
  float mireds_of(int level) const;

 protected:
  light::LightState *state_{nullptr};
  float cold_mireds_{153.8f}, warm_mireds_{370.4f};
  uint8_t brightness_levels_{10}, color_levels_{13};
};

class BlissFan : public fan::Fan {
 public:
  void set_natural_wind_name(const char *name) { this->natural_wind_name_ = name; }
  fan::FanTraits get_traits() override;
  uint8_t wanted_mode() const;
  void show(uint8_t mode, bool reverse);

 protected:
  void control(const fan::FanCall &call) override;
  const char *natural_wind_name_{""};
};

class BlissRF : public Component,
                public spi::SPIDevice<spi::BIT_ORDER_MSB_FIRST, spi::CLOCK_POLARITY_LOW, spi::CLOCK_PHASE_LEADING,
                                      spi::DATA_RATE_2MHZ> {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_ce_pin(GPIOPin *pin) { this->ce_pin_ = pin; }
  void set_channels(const std::vector<uint8_t> &channels) { this->channels_ = channels; }
  void set_tx_power(uint8_t rf_setup) { this->rf_setup_ = rf_setup; }
  void set_remote_id(const std::vector<uint8_t> &id);
  void set_light(BlissLight *light) { this->light_ = light; }
  void set_fan(BlissFan *fan) { this->fan_ = fan; }
  void set_reachable_sensor(binary_sensor::BinarySensor *sensor) { this->reachable_ = sensor; }

  void press(ButtonType type);

 protected:
  static const uint8_t FRAME = 13;    // length byte + 10 data bytes + CRC-16
  static const uint8_t PAYLOAD = 32;  // what the nRF24 receives after the address

  // What the fan and light are doing, as far as we know. Saved in flash.
  struct State {
    bool light_on;
    uint8_t brightness;  // 0 = darkest
    uint8_t color;       // 0 = warmest
    uint8_t fan_mode;    // 0 = off, 1..6 = speed, 7 = natural wind
    bool reverse;
    uint8_t counter;
  } __attribute__((packed));

  enum class Origin : uint8_t { ENTITY, BUTTON, CALIBRATION };
  struct Request {
    uint8_t command, value;
  };

  // Logic (bliss_rf.cpp)
  void receive_();
  void handle_frame_(const uint8_t *frame);
  void confirmed_();
  void give_up_();
  bool next_request_();
  void apply_(uint8_t command, uint8_t value);
  void show_state_();
  void save_state_();
  void build_frame_(uint8_t *frame) const;

  // nRF24 access (nrf24.cpp)
  uint8_t read_register_(uint8_t reg);
  void write_register_(uint8_t reg, uint8_t value);
  void write_buffer_(uint8_t command, const uint8_t *data, size_t len);
  void radio_command_(uint8_t command);
  void radio_setup_();
  bool radio_probe_();
  void radio_listen_();
  bool radio_read_(uint8_t *payload);
  void radio_send_(const uint8_t *payload, size_t len);

  GPIOPin *ce_pin_{nullptr};
  std::vector<uint8_t> channels_;
  uint8_t rf_setup_{0x05};
  bool has_remote_id_{false};
  uint8_t remote_id_[5]{};
  BlissLight *light_{nullptr};
  BlissFan *fan_{nullptr};
  binary_sensor::BinarySensor *reachable_{nullptr};

  State state_{false, 9, 12, 0, false, 0};
  ESPPreferenceObject pref_;

  bool found_{false};
  uint32_t last_probe_{0};

  // The request being sent; it is repeated with the same counter until the fan replies
  bool busy_{false};
  Request current_{};
  Origin origin_{Origin::ENTITY};
  uint32_t started_{0}, last_burst_{0}, last_done_{0}, burst_time_{0};
  uint16_t bursts_{0};
  std::deque<Request> buttons_;
  uint8_t calibrate_brightness_{0}, calibrate_color_{0};
  uint32_t own_counter_time_[256]{};  // when we used each counter value ourselves
  int last_remote_counter_{-1};
  uint32_t timer_start_{0}, timer_length_{0};
};

class BlissButton : public button::Button {
 public:
  void set_hub(BlissRF *hub) { this->hub_ = hub; }
  void set_type(ButtonType type) { this->type_ = type; }

 protected:
  void press_action() override { this->hub_->press(this->type_); }
  BlissRF *hub_{nullptr};
  ButtonType type_{ButtonType::NIGHT_LIGHT};
};

}  // namespace bliss_rf
}  // namespace esphome
