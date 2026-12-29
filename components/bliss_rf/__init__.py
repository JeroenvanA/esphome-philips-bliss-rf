"""Control Philips Bliss 2.4 GHz ceiling fans (with light) through an nRF24L01+.

The stock remote speaks a PL1167/LT8900-style packet format at 1 Mbit/s. This component builds the
same packets on an nRF24L01+, uses the reply of the fan as confirmation, and listens to the original
remote so Home Assistant stays in sync. See docs/PROTOCOL.md for the packet format.
"""

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome import pins
from esphome.components import spi
from esphome.const import CONF_ID

DEPENDENCIES = ["spi"]
AUTO_LOAD = ["binary_sensor", "button", "fan", "light"]
MULTI_CONF = True

CONF_BLISS_RF_ID = "bliss_rf_id"
CONF_CE_PIN = "ce_pin"
CONF_CHANNELS = "channels"
CONF_REMOTE_ID = "remote_id"
CONF_TX_POWER = "tx_power"

bliss_rf_ns = cg.esphome_ns.namespace("bliss_rf")
BlissRF = bliss_rf_ns.class_("BlissRF", cg.Component, spi.SPIDevice)

# nRF24 RF_SETUP values for 1 Mbit/s. PA/LNA modules amplify this by roughly another 20 dB.
TX_POWERS = {"min": 0x01, "low": 0x03, "medium": 0x05, "high": 0x07}

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(BlissRF),
            cv.Required(CONF_CE_PIN): pins.gpio_output_pin_schema,
            # The 5 bytes that identify your remote. Leave out to discover them in the log.
            cv.Optional(CONF_REMOTE_ID): cv.All(
                [cv.hex_uint8_t], cv.Length(min=5, max=5)
            ),
            # RF channels the remote uses; the frequency is 2400 + channel MHz
            cv.Optional(CONF_CHANNELS, default=[2, 26, 50, 74]): cv.All(
                [cv.int_range(0, 83)], cv.Length(min=1, max=8)
            ),
            cv.Optional(CONF_TX_POWER, default="medium"): cv.enum(TX_POWERS, lower=True),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(spi.spi_device_schema(cs_pin_required=True))
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await spi.register_spi_device(var, config)
    cg.add(var.set_ce_pin(await cg.gpio_pin_expression(config[CONF_CE_PIN])))
    cg.add(var.set_channels(config[CONF_CHANNELS]))
    cg.add(var.set_tx_power(config[CONF_TX_POWER]))
    if CONF_REMOTE_ID in config:
        cg.add(var.set_remote_id(config[CONF_REMOTE_ID]))
