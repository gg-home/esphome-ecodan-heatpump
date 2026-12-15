import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import binary_sensor

from . import CONF_ECODAN_ID, ECODAN

AUTO_LOAD = ["ecodan"]

CONF_THREE_WAY_VALVE = "three_way_valve"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_ECODAN_ID): cv.use_id(ECODAN),
        cv.Required(CONF_THREE_WAY_VALVE): binary_sensor.binary_sensor_schema(
            icon="mdi:valve",
        ),
    }
)


async def to_code(config):
    heatpump = await cg.get_variable(config[CONF_ECODAN_ID])
    valve = await binary_sensor.new_binary_sensor(config[CONF_THREE_WAY_VALVE])
    cg.add_define("ECODAN_THREE_WAY_VALVE")
    cg.add(heatpump.set_three_way_valve_binary_sensor(valve))
