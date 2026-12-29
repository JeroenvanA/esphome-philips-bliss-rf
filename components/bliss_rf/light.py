import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import light
from esphome.const import (
    CONF_COLD_WHITE_COLOR_TEMPERATURE,
    CONF_OUTPUT_ID,
    CONF_WARM_WHITE_COLOR_TEMPERATURE,
)

from . import CONF_BLISS_RF_ID, BlissRF, bliss_rf_ns

DEPENDENCIES = ["bliss_rf"]

# How many different levels the lamp has (button presses from one end to the other, plus one)
CONF_BRIGHTNESS_LEVELS = "brightness_levels"
CONF_COLOR_LEVELS = "color_levels"

BlissLight = bliss_rf_ns.class_("BlissLight", light.LightOutput)

CONFIG_SCHEMA = light.BRIGHTNESS_ONLY_LIGHT_SCHEMA.extend(
    {
        cv.GenerateID(CONF_OUTPUT_ID): cv.declare_id(BlissLight),
        cv.GenerateID(CONF_BLISS_RF_ID): cv.use_id(BlissRF),
        cv.Optional(CONF_COLD_WHITE_COLOR_TEMPERATURE, default="6500K"): cv.color_temperature,
        cv.Optional(CONF_WARM_WHITE_COLOR_TEMPERATURE, default="2700K"): cv.color_temperature,
        cv.Optional(CONF_BRIGHTNESS_LEVELS, default=10): cv.int_range(2, 50),
        cv.Optional(CONF_COLOR_LEVELS, default=13): cv.int_range(2, 50),
    }
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_OUTPUT_ID])
    await light.register_light(var, config)
    hub = await cg.get_variable(config[CONF_BLISS_RF_ID])
    cg.add(
        var.set_mireds(
            config[CONF_COLD_WHITE_COLOR_TEMPERATURE], config[CONF_WARM_WHITE_COLOR_TEMPERATURE]
        )
    )
    cg.add(var.set_levels(config[CONF_BRIGHTNESS_LEVELS], config[CONF_COLOR_LEVELS]))
    cg.add(hub.set_light(var))
