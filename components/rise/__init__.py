"""Rise: the ESPHome side. The alarms live in the template text entities of plugin.yaml (one per slot), the
popup's switch and the status sensor beside them; this component reads and writes them and registers the tile, the
card and the top bar item (rise.cpp). register_plugin() takes the id, version, tile memory and the screen's
texts from the manifest and translations/ beside this folder (docs/FIRMWARE_API.md).

With the part parts/sound.yaml (a screen with a speaker) it also gets the speaker and the alarm tones of sounds/,
built into the firmware by smart_display.sound(); tools/make_tones.py makes them."""
from pathlib import Path

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import sensor, smart_display, speaker, switch, text, text_sensor
from esphome.const import CONF_ID

# The core component every Tessera screen has; the plugin API lives in it.
DEPENDENCIES = ["smart_display"]

CONF_SLOTS = "slots"
CONF_POPUP = "popup"
CONF_STATUS = "status"
CONF_SNOOZES = "snoozes"
CONF_SPEAKER = "speaker"

# The tones, in the order the C++ numbers them (1, 2, 3; 0 is no tone).
SOUNDS = Path(__file__).parent / "sounds"
TONES = [SOUNDS / "beeps.wav", SOUNDS / "chime.wav", SOUNDS / "gentle.wav"]

rise_ns = cg.esphome_ns.namespace("rise")
Rise = rise_ns.class_("Rise", cg.Component)


def check_tones(config):
    if CONF_SPEAKER in config:
        for tone in TONES:
            smart_display.read_sound(tone)
    return config


CONFIG_SCHEMA = cv.All(cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Rise),
        cv.Required(CONF_SLOTS): cv.All(cv.ensure_list(cv.use_id(text.Text)), cv.Length(min=1, max=6)),
        cv.Required(CONF_POPUP): cv.use_id(switch.Switch),
        cv.Required(CONF_STATUS): cv.use_id(text_sensor.TextSensor),
        cv.Optional(CONF_SNOOZES): cv.use_id(sensor.Sensor),
        cv.Optional(CONF_SPEAKER): cv.use_id(speaker.Speaker),
    }
).extend(cv.COMPONENT_SCHEMA), check_tones)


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
    if CONF_SPEAKER in config:
        cg.add(var.set_speaker(await cg.get_variable(config[CONF_SPEAKER])))
        for number, tone in enumerate(TONES, start=1):
            cg.add(var.set_tone(number, smart_display.sound(config[CONF_ID], tone.stem, tone)))
