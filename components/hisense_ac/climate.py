import esphome.codegen as cg
from esphome.components import climate, uart
import esphome.config_validation as cv

DEPENDENCIES = ["uart"]

CONF_TX_UART_ID = "tx_uart_id"

hisense_ac_ns = cg.esphome_ns.namespace("hisense_ac")
HisenseAC = hisense_ac_ns.class_(
    "HisenseAC", climate.Climate, uart.UARTDevice, cg.Component
)

# uart_id = the bus we read from. Optional tx_uart_id = a separate bus we write to
# (0.3.5: RX on hardware UART0 swapped (GPIO13), TX on a software UART (GPIO5),
# because the module's RXD pull-up blocks the GPIO15 boot strap).
CONFIG_SCHEMA = (
    climate.climate_schema(HisenseAC)
    .extend(uart.UART_DEVICE_SCHEMA)
    .extend({cv.Optional(CONF_TX_UART_ID): cv.use_id(uart.UARTComponent)})
    .extend(cv.COMPONENT_SCHEMA)
)


def _final_validate(config):
    uart.final_validate_device_schema(
        "hisense_ac",
        baud_rate=9600,
        require_tx=CONF_TX_UART_ID not in config,
        require_rx=True,
    )(config)
    if CONF_TX_UART_ID in config:
        uart.final_validate_device_schema(
            "hisense_ac (tx)", uart_bus=CONF_TX_UART_ID, baud_rate=9600, require_tx=True
        )(config)
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


async def to_code(config):
    var = await climate.new_climate(config)
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    if CONF_TX_UART_ID in config:
        tx = await cg.get_variable(config[CONF_TX_UART_ID])
        cg.add(var.set_tx_uart(tx))
