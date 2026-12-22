"""ESPHome receiver for the 410 MHz diesel combo air/water heater remote link (CC1101)."""

from esphome import automation
import esphome.codegen as cg
from esphome.components import binary_sensor, sensor, spi, text_sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_CHANNEL,
    CONF_ID,
    DEVICE_CLASS_CONNECTIVITY,
    DEVICE_CLASS_SIGNAL_STRENGTH,
    DEVICE_CLASS_TEMPERATURE,
    DEVICE_CLASS_VOLTAGE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    UNIT_CELSIUS,
    UNIT_VOLT,
)

CODEOWNERS = []
DEPENDENCIES = ["spi"]
AUTO_LOAD = ["sensor", "binary_sensor", "text_sensor"]

ns = cg.esphome_ns.namespace("diesel_combo")
DieselCombo = ns.class_("DieselCombo", cg.Component, spi.SPIDevice)

CONF_HEATER_ID = "heater_id"
CONF_FREQUENCY = "frequency"
CONF_TX_POWER = "tx_power"
CONF_GEAR_VALUE = "gear"
CONF_CODE = "code"
CONF_AWAKE_TIMEOUT = "awake_timeout"
CONF_FAN_RPM = "fan_rpm"
CONF_TEMPERATURE = "temperature"
CONF_VOLTAGE = "voltage"
CONF_PA = "pa"
CONF_GEAR = "gear"
CONF_RSSI = "rssi"
CONF_AWAKE = "remote_awake"
CONF_FRAME = "last_frame"
CONF_RAW = "raw_packet"

CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(DieselCombo),
            cv.Optional(CONF_CHANNEL, default=81): cv.uint8_t,
            cv.Optional(CONF_HEATER_ID, default=58): cv.uint8_t,
            # Carrier. The only link seen so far (channel 81) sits at 409.97 MHz.
            cv.Optional(CONF_FREQUENCY, default="409.97MHz"): cv.All(cv.frequency, cv.float_range(min=387e6, max=464e6)),
            # Weakest step is the default (-28.9 dBm, about 1 microwatt); nothing above 0 dBm is offered.
            cv.Optional(CONF_TX_POWER, default=-28.9): cv.float_range(min=-30.0, max=0.0),
            cv.Optional(CONF_AWAKE_TIMEOUT, default="20s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_FAN_RPM): sensor.sensor_schema(
                unit_of_measurement="rpm",
                accuracy_decimals=0,
                icon="mdi:fan",
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_TEMPERATURE): sensor.sensor_schema(
                unit_of_measurement=UNIT_CELSIUS,
                accuracy_decimals=0,
                device_class=DEVICE_CLASS_TEMPERATURE,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_VOLTAGE): sensor.sensor_schema(
                unit_of_measurement=UNIT_VOLT,
                accuracy_decimals=2,
                device_class=DEVICE_CLASS_VOLTAGE,
                state_class=STATE_CLASS_MEASUREMENT,
            ),
            cv.Optional(CONF_PA): sensor.sensor_schema(
                accuracy_decimals=0,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_GEAR): sensor.sensor_schema(
                accuracy_decimals=0,
                icon="mdi:numeric",
            ),
            cv.Optional(CONF_RSSI): sensor.sensor_schema(
                unit_of_measurement="dBm",
                accuracy_decimals=0,
                device_class=DEVICE_CLASS_SIGNAL_STRENGTH,
                state_class=STATE_CLASS_MEASUREMENT,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional(CONF_AWAKE): binary_sensor.binary_sensor_schema(
                device_class=DEVICE_CLASS_CONNECTIVITY,
            ),
            cv.Optional(CONF_RAW): text_sensor.text_sensor_schema(entity_category=ENTITY_CATEGORY_DIAGNOSTIC),
            cv.Optional(CONF_FRAME): text_sensor.text_sensor_schema(
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
    .extend(spi.spi_device_schema(cs_pin_required=True))
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await spi.register_spi_device(var, config)
    cg.add(var.set_channel(config[CONF_CHANNEL]))
    cg.add(var.set_heater_id(config[CONF_HEATER_ID]))
    cg.add(var.set_awake_timeout(config[CONF_AWAKE_TIMEOUT]))
    cg.add(var.set_tx_power(config[CONF_TX_POWER]))
    cg.add(var.set_frequency(config[CONF_FREQUENCY]))
    for key, setter in (
        (CONF_FAN_RPM, var.set_fan_rpm_sensor),
        (CONF_TEMPERATURE, var.set_temperature_sensor),
        (CONF_VOLTAGE, var.set_voltage_sensor),
        (CONF_PA, var.set_pa_sensor),
        (CONF_GEAR, var.set_gear_sensor),
        (CONF_RSSI, var.set_rssi_sensor),
    ):
        if key in config:
            cg.add(setter(await sensor.new_sensor(config[key])))
    if CONF_AWAKE in config:
        cg.add(var.set_awake_binary_sensor(await binary_sensor.new_binary_sensor(config[CONF_AWAKE])))
    if CONF_FRAME in config:
        cg.add(var.set_frame_text_sensor(await text_sensor.new_text_sensor(config[CONF_FRAME])))
    if CONF_RAW in config:
        cg.add(var.set_raw_text_sensor(await text_sensor.new_text_sensor(config[CONF_RAW])))


# Actions -- these transmit. They only ever send remote-style command frames.
SendGearAction = ns.class_("SendGearAction", automation.Action, cg.Parented.template(DieselCombo))
SendCommandAction = ns.class_("SendCommandAction", automation.Action, cg.Parented.template(DieselCombo))
SetTxPowerAction = ns.class_("SetTxPowerAction", automation.Action, cg.Parented.template(DieselCombo))

_BASE = {cv.GenerateID(): cv.use_id(DieselCombo)}


@automation.register_action(
    "diesel_combo.send_gear",
    SendGearAction,
    cv.Schema({**_BASE, cv.Required(CONF_GEAR_VALUE): cv.templatable(cv.int_range(min=1, max=7))}),
    synchronous=True,
)
async def send_gear_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_gear(await cg.templatable(config[CONF_GEAR_VALUE], args, cg.uint8)))
    return var


@automation.register_action(
    "diesel_combo.send_command",
    SendCommandAction,
    cv.Schema({**_BASE, cv.Required(CONF_CODE): cv.templatable(cv.int_range(min=0, max=255))}),
    synchronous=True,
)
async def send_command_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_code(await cg.templatable(config[CONF_CODE], args, cg.uint8)))
    return var


@automation.register_action(
    "diesel_combo.set_tx_power",
    SetTxPowerAction,
    cv.Schema({**_BASE, cv.Required(CONF_TX_POWER): cv.templatable(cv.float_range(min=-30.0, max=0.0))}),
    synchronous=True,
)
async def set_tx_power_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    cg.add(var.set_dbm(await cg.templatable(config[CONF_TX_POWER], args, cg.float_)))
    return var
