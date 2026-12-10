"""Rise: the ESPHome side. The alarms live in the template text entities of plugin.yaml (one per slot), the
popup's switch and the status sensor beside them; this component reads and writes them and registers the tile, the
card and the top bar item (rise.cpp). register_plugin() takes the id, version, tile memory and the screen's
texts from the manifest and translations/ beside this folder (docs/FIRMWARE_API.md)."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor, smart_display, switch, text, text_sensor
from esphome.const import CONF_ID

# The core component every Tessera screen has; the plugin API lives in it.
DEPENDENCIES = ["smart_display"]

CONF_SLOTS = "slots"
CONF_POPUP = "popup"
CONF_STATUS = "status"
CONF_SNOOZES = "snoozes"

rise_ns = cg.esphome_ns.namespace("rise")
Rise = rise_ns.class_("Rise", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Rise),
        cv.Required(CONF_SLOTS): cv.All(cv.ensure_list(cv.use_id(text.Text)), cv.Length(min=1, max=6)),
        cv.Required(CONF_POPUP): cv.use_id(switch.Switch),
        cv.Required(CONF_STATUS): cv.use_id(text_sensor.TextSensor),
        cv.Optional(CONF_SNOOZES): cv.use_id(sensor.Sensor),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await smart_display.register_plugin(var, __file__)
    for slot in config[CONF_SLOTS]:
        cg.add(var.add_slot(await cg.get_variable(slot)))
    cg.add(var.set_popup(await cg.get_variable(config[CONF_POPUP])))
    cg.add(var.set_status(await cg.get_variable(config[CONF_STATUS])))
    if CONF_SNOOZES in config:
        cg.add(var.set_snoozes(await cg.get_variable(config[CONF_SNOOZES])))
