// nRF24L01+ register access. The radio imitates a PL1167/LT8900: 1 Mbit/s, no Enhanced ShockBurst,
// no hardware CRC. The first three sync word bytes serve as the address; the rest is payload.
#include "bliss_rf.h"

#include <cstring>

#include "esphome/core/hal.h"

namespace esphome {
namespace bliss_rf {

static const uint8_t REG_CONFIG = 0x00;
static const uint8_t REG_EN_AA = 0x01;
static const uint8_t REG_EN_RXADDR = 0x02;
static const uint8_t REG_SETUP_AW = 0x03;
static const uint8_t REG_SETUP_RETR = 0x04;
static const uint8_t REG_RF_CH = 0x05;
static const uint8_t REG_RF_SETUP = 0x06;
static const uint8_t REG_STATUS = 0x07;
static const uint8_t REG_RX_ADDR_P0 = 0x0A;
static const uint8_t REG_TX_ADDR = 0x10;
static const uint8_t REG_RX_PW_P0 = 0x11;
static const uint8_t REG_FIFO_STATUS = 0x17;
static const uint8_t REG_DYNPD = 0x1C;
static const uint8_t REG_FEATURE = 0x1D;
static const uint8_t W_REGISTER = 0x20;
static const uint8_t R_RX_PAYLOAD = 0x61;
static const uint8_t W_TX_PAYLOAD = 0xA0;
static const uint8_t FLUSH_TX = 0xE1;
static const uint8_t FLUSH_RX = 0xE2;

// Sync word 8C 42 F3 on air, least significant byte first; AA AA is extra preamble when sending
static const uint8_t ADDRESS[5] = {0xF3, 0x42, 0x8C, 0xAA, 0xAA};
static const uint8_t BURST_ROUNDS = 16;
// The fan replies once, shortly after it accepts a packet. A longer burst would drown out that reply.
static const uint32_t MAX_BURST_TIME = 35;  // ms

// Every SPI call has a fixed overhead that is much longer than one byte, so send whole buffers at once
uint8_t BlissRF::read_register_(uint8_t reg) {
  uint8_t buffer[2] = {reg, 0xFF};
  this->enable();
  this->transfer_array(buffer, sizeof(buffer));
  this->disable();
  return buffer[1];
}

void BlissRF::write_register_(uint8_t reg, uint8_t value) { this->write_buffer_(W_REGISTER | reg, &value, 1); }

void BlissRF::write_buffer_(uint8_t command, const uint8_t *data, size_t len) {
  uint8_t buffer[1 + PAYLOAD];
  len = len > PAYLOAD ? PAYLOAD : len;
  buffer[0] = command;
  if (len > 0)
    memcpy(buffer + 1, data, len);
  this->enable();
  this->write_array(buffer, 1 + len);
  this->disable();
}

void BlissRF::radio_command_(uint8_t command) { this->write_buffer_(command, nullptr, 0); }

void BlissRF::radio_setup_() {
  this->spi_setup();
  this->ce_pin_->setup();
  this->ce_pin_->digital_write(false);
}

bool BlissRF::radio_probe_() {
  // Without a working module everything reads as 0x00 or 0xFF
  this->write_register_(REG_RF_CH, 0x2A);
  uint8_t a = this->read_register_(REG_RF_CH);
  this->write_register_(REG_RF_CH, 0x15);
  uint8_t b = this->read_register_(REG_RF_CH);
  if (a != 0x2A || b != 0x15)
    return false;
  this->write_register_(REG_CONFIG, 0x03);  // power up
  delay(5);
  return true;
}

void BlissRF::radio_listen_() {
  this->ce_pin_->digital_write(false);
  this->write_register_(REG_CONFIG, 0x03);  // receive, no CRC
  this->write_register_(REG_EN_AA, 0x00);
  this->write_register_(REG_EN_RXADDR, 0x01);
  this->write_register_(REG_SETUP_AW, 0x01);  // 3-byte address
  this->write_register_(REG_SETUP_RETR, 0x00);
  // Every key press is sent on all channels, so listening to one of them is enough
  this->write_register_(REG_RF_CH, this->channels_[this->channels_.size() / 2]);
  this->write_register_(REG_RF_SETUP, this->rf_setup_);
  this->write_register_(REG_DYNPD, 0x00);
  this->write_register_(REG_FEATURE, 0x00);
  this->write_register_(REG_RX_PW_P0, PAYLOAD);
  this->write_buffer_(W_REGISTER | REG_RX_ADDR_P0, ADDRESS, 3);
  this->radio_command_(FLUSH_RX);
  this->write_register_(REG_STATUS, 0x70);
  this->ce_pin_->digital_write(true);
}

bool BlissRF::radio_read_(uint8_t *payload) {
  if (this->read_register_(REG_FIFO_STATUS) & 0x01)
    return false;
  uint8_t buffer[1 + PAYLOAD];
  memset(buffer, 0xFF, sizeof(buffer));
  buffer[0] = R_RX_PAYLOAD;
  this->enable();
  this->transfer_array(buffer, sizeof(buffer));
  this->disable();
  memcpy(payload, buffer + 1, PAYLOAD);
  this->write_register_(REG_STATUS, 0x40);
  return true;
}

void BlissRF::radio_send_(const uint8_t *payload, size_t len) {
  this->ce_pin_->digital_write(false);
  this->write_register_(REG_CONFIG, 0x02);    // transmit, no CRC
  this->write_register_(REG_SETUP_AW, 0x03);  // 5-byte address
  this->write_buffer_(W_REGISTER | REG_TX_ADDR, ADDRESS, 5);
  this->radio_command_(FLUSH_TX);
  const uint32_t start = millis();
  for (uint8_t round = 0; round < BURST_ROUNDS && millis() - start < MAX_BURST_TIME; round++) {
    for (uint8_t channel : this->channels_) {
      this->write_register_(REG_RF_CH, channel);
      this->write_register_(REG_STATUS, 0x70);
      this->write_buffer_(W_TX_PAYLOAD, payload, len);
      this->ce_pin_->digital_write(true);
      delayMicroseconds(15);
      this->ce_pin_->digital_write(false);
      bool sent = false;
      for (uint8_t i = 0; i < 40 && !sent; i++) {
        delayMicroseconds(25);
        sent = this->read_register_(REG_STATUS) & 0x20;
      }
      if (!sent)
        this->radio_command_(FLUSH_TX);
    }
  }
  this->radio_listen_();
}

}  // namespace bliss_rf
}  // namespace esphome
