import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor
from esphome.const import DEVICE_CLASS_CONNECTIVITY

from . import CONF_BLISS_RF_ID, BlissRF

DEPENDENCIES = ["bliss_rf"]

# On while the fan answers; off when a command got no reply (usually: no mains power)
CONFIG_SCHEMA = binary_sensor.binary_sensor_schema(
    device_class=DEVICE_CLASS_CONNECTIVITY
).extend({cv.GenerateID(CONF_BLISS_RF_ID): cv.use_id(BlissRF)})


async def to_code(config):
    var = await binary_sensor.new_binary_sensor(config)
    hub = await cg.get_variable(config[CONF_BLISS_RF_ID])
    cg.add(hub.set_reachable_sensor(var))
