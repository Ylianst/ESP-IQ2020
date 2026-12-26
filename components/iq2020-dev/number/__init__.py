import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import number
from esphome.const import CONF_ID

from .. import ns, IQ2020Component

CONF_IQ2020_ID = "IQ2020Component"
CONF_IQ2020_SERVER = "iq2020_server"
CONF_NUMBER_DATAPOINT = "datapoint"
CONF_MAXIMUM = "maximum"

iq2020_number_ns = cg.esphome_ns.namespace('iq2020_number')
IQ2020Number = iq2020_number_ns.class_('IQ2020Number', number.Number, cg.Component)

# In NUMBER_* order: audio, salt, light intensities, filter cycle lengths.
NATIVE_MAXIMUM = (100, 5, 5, 5, 11, 10, 7, 5, 5, 5, 5, 360, 360)


def validate_maximum(config):
    datapoint = config[CONF_NUMBER_DATAPOINT]
    maximum = config.get(CONF_MAXIMUM, 0)  # Zero keeps the native maximum.
    if isinstance(maximum, bool) or maximum > NATIVE_MAXIMUM[datapoint]:
        raise cv.Invalid(
            f"maximum must be an integer from 0 to {NATIVE_MAXIMUM[datapoint]} for datapoint {datapoint}",
            path=[CONF_MAXIMUM],
        )
    if datapoint in (11, 12) and maximum % 30:
        raise cv.Invalid("Filter maximum must be a multiple of 30 minutes", path=[CONF_MAXIMUM])
    return config


CONFIG_SCHEMA = cv.All(
    number.number_schema(IQ2020Number).extend({
        cv.GenerateID(): cv.declare_id(IQ2020Number),
        cv.Required(CONF_NUMBER_DATAPOINT): cv.int_range(min=0, max=len(NATIVE_MAXIMUM) - 1),
        cv.Optional(CONF_MAXIMUM): cv.positive_int,
    }).extend(cv.COMPONENT_SCHEMA),
    validate_maximum,
)

async def to_code(config):
    cg.add_define("USE_IQ2020_NUMBER")
    server = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(server, config)
    await number.register_number(server, config, min_value=0, max_value=3, step=1)

    if CONF_MAXIMUM in config:
        cg.add(server.set_maximum(config[CONF_MAXIMUM]))

    cg.add(server.set_number_id(config[CONF_NUMBER_DATAPOINT]))
