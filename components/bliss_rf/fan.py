import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import fan

from . import CONF_BLISS_RF_ID, BlissRF, bliss_rf_ns

DEPENDENCIES = ["bliss_rf"]

CONF_NATURAL_WIND_NAME = "natural_wind_name"

BlissFan = bliss_rf_ns.class_("BlissFan", fan.Fan)

CONFIG_SCHEMA = fan.fan_schema(BlissFan).extend(
    {
        cv.GenerateID(CONF_BLISS_RF_ID): cv.use_id(BlissRF),
        cv.Optional(CONF_NATURAL_WIND_NAME, default="Natural wind"): cv.string_strict,
    }
)


async def to_code(config):
    var = await fan.new_fan(config)
    hub = await cg.get_variable(config[CONF_BLISS_RF_ID])
    fan.set_preset_modes(var, [config[CONF_NATURAL_WIND_NAME]])
    cg.add(var.set_natural_wind_name(config[CONF_NATURAL_WIND_NAME]))
    cg.add(hub.set_fan(var))
