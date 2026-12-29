import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import button
from esphome.const import CONF_TYPE

from . import CONF_BLISS_RF_ID, BlissRF, bliss_rf_ns

DEPENDENCIES = ["bliss_rf"]

BlissButton = bliss_rf_ns.class_("BlissButton", button.Button)
ButtonType = bliss_rf_ns.enum("ButtonType", is_class=True)

TYPES = {
    "night_light": ButtonType.NIGHT_LIGHT,
    "timer_1h": ButtonType.TIMER_1H,
    "timer_2h": ButtonType.TIMER_2H,
    "timer_4h": ButtonType.TIMER_4H,
    # Drive the light to its darkest and warmest level and back, so both sides agree again
    "calibrate_light": ButtonType.CALIBRATE_LIGHT,
    # Correct only what Home Assistant shows; nothing is sent to the fan
    "flip_light_state": ButtonType.FLIP_LIGHT_STATE,
    "flip_direction_state": ButtonType.FLIP_DIRECTION_STATE,
}

CONFIG_SCHEMA = button.button_schema(BlissButton).extend(
    {
        cv.GenerateID(CONF_BLISS_RF_ID): cv.use_id(BlissRF),
        cv.Required(CONF_TYPE): cv.enum(TYPES, lower=True),
    }
)


async def to_code(config):
    var = await button.new_button(config)
    cg.add(var.set_hub(await cg.get_variable(config[CONF_BLISS_RF_ID])))
    cg.add(var.set_type(config[CONF_TYPE]))
