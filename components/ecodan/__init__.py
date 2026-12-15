import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import uart
from esphome.const import (
    CONF_FILTERS,
    CONF_ID,
    CONF_ON_RAW_VALUE,
    CONF_ON_VALUE,
    CONF_ON_VALUE_RANGE,
    CONF_UART_ID,
)

CODEOWNERS = ["@tobias-93"]

DEPENDENCIES = ["uart"]
AUTO_LOAD = ["sensor", "text_sensor", "switch", "climate", "select", "number"]

ecodan_ns = cg.esphome_ns.namespace("ecodan_")
ECODAN = ecodan_ns.class_("EcodanHeatpump", cg.PollingComponent, uart.UARTDevice)

CONF_ECODAN_ID = "ecodan_id"
CONF_CLOCK_UPDATE_INTERVAL = "clock_update_interval"
CONF_PRIORITY_POLLING = "priority_polling"
CONF_FAST_INTERVAL = "fast_interval"
CONF_SLOW_INTERVAL = "slow_interval"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(ECODAN),
        cv.Optional(CONF_CLOCK_UPDATE_INTERVAL, default="1h"): cv.update_interval,
        cv.Optional(CONF_PRIORITY_POLLING): cv.Schema(
            {
                cv.Optional(CONF_FAST_INTERVAL, default="5s"): cv.All(
                    cv.positive_time_period_milliseconds,
                    cv.Range(min=cv.TimePeriod(milliseconds=3000)),
                ),
                cv.Optional(CONF_SLOW_INTERVAL, default="5min"): cv.All(
                    cv.positive_time_period_milliseconds,
                    cv.Range(min=cv.TimePeriod(milliseconds=30000)),
                ),
            }
        ),
    }
).extend(uart.UART_DEVICE_SCHEMA).extend(cv.polling_component_schema("30s"))


def needs_all_samples(config):
    """Preserve the input cadence of filters and ESPHome automations."""
    return any(config.get(k) for k in (CONF_FILTERS, CONF_ON_RAW_VALUE, CONF_ON_VALUE, CONF_ON_VALUE_RANGE))


def entity_entry(key, config):
    # Specialize the generated field list without storing runtime flags per entity.
    every_sample = "true" if needs_all_samples(config) else "false"
    return f"F({key}, {every_sample})"


async def to_code(config):
    uart_component = await cg.get_variable(config[CONF_UART_ID])
    var = cg.new_Pvariable(config[CONF_ID], uart_component)
    await cg.register_component(var, config)
    cg.add(var.set_clock_interval(config[CONF_CLOCK_UPDATE_INTERVAL].total_milliseconds))
    if CONF_PRIORITY_POLLING in config:
        polling = config[CONF_PRIORITY_POLLING]
        cg.add(
            var.configure_polling(
                polling[CONF_FAST_INTERVAL].total_milliseconds,
                polling[CONF_SLOW_INTERVAL].total_milliseconds,
            )
        )
