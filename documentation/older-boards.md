# Older IQ2020 boards (2011 / 2012)

Most IQ2020 boards from before 2014 do not work with the normal configuration: jets and locks may react, but every sensor stays unknown. At least one of these older boards does have all the important data on the RS485 port. It just does not answer the big status request (`0x0256` or `0x0255`) that this integration normally uses. Instead, it answers small read requests, one value at a time.

The *direct mode* on this page uses those small requests. It gives you water temperature, set point, heater state, locks, jets, lights and runtime counters, with feedback when somebody uses the panel on the tub itself.

## Is this your board?

Tested on a **2012 Hot Spring Sovereign (European model, 230V)**:

- Main board 1315101 Rev A, copyright 2011, with connectors marked CTRL HEAD, AUX INPUTS and JTAG
- No USB port on the board
- Control panel with butterfly keys, connected with an RJ45 style plug
- Version reply `0109070000`, firmware v1.97

There are more of these. The owner of another 2012 Sovereign posted a full scan in [issue #13](https://github.com/Ylianst/ESP-IQ2020/issues/13): same version reply, the same registers answer, and the temperatures have the same format. The direct mode will very likely work there too, but nobody has tried it yet.

You very likely have the same kind of board if you see this:

1. With the normal configuration the jets, spa lock or clean cycle react, but temperature and power stay unknown.
2. The board answers the status request with `1F 01 80 0001`. In the raw traffic that is `1C 1F 01 02 80 00 01 5C`. This is a refusal, `legacy_polling: true` does not help.

To be sure, set `port: 1234` in your configuration and run [Tools/older_board_check.py](../Tools/older_board_check.py) from a computer on the same network:

```
python older_board_check.py 192.168.x.x
```

The script only sends read requests without an argument, it cannot switch anything. If it reports a set point and a water temperature, the configuration below should work. If your board is a different one, please open an issue with the output, so this page can cover more models.

## What works

| Function | Read | Control | Notes |
|---|---|---|---|
| Set point | yes | yes | In confirmed steps of 0.5 °C, about one second per step. Limited to 26.5 to 40 °C, used between 30 and 38.5 °C so far |
| Water temperature | yes | | In steps of 0.5 °C, same value as the panel |
| Heater outlet temperature | yes | | |
| Heater on/off | yes | | |
| Ready light | yes | | |
| Jets 1 | yes | yes | This tub has one pump with one speed |
| Clean cycle | yes | yes | |
| Summer timer | yes | yes | |
| Spa lock, temperature lock | yes | yes | |
| Lights, 4 zones: level 0 to 5 and color | yes | yes | Through the lights module on address `0x20` |
| Speed of the color cycle: off, slow, normal, fast | yes | yes | Same module, one setting for all zones with a running cycle |
| Heater, jets 1, circulation pump and lifetime runtime | yes | | In seconds, one of them is refreshed every minute |

## Not tested, but may be available

The tub used for the tests has one pump with one speed, uses Celsius and has no optional modules besides the lights. The parts below are supported by the code, because the board answers the registers or because newer boards do it this way, but nobody has tried them on an older board. If you have one of them, please open an issue with the result, also if it works. The output of [older_board_check.py](../Tools/older_board_check.py) while that part is running helps a lot.

| Function | Configuration | What is known |
|---|---|---|
| Jets 1 with two speeds | `fan`, `datapoint: 0`, `speeds: 2` | Register `0B02` answers 0, 1 and 2 on the second tub |
| Jets 2 and jets 3 | `fan`, `datapoint: 1` and `2` | Registers `0B03` and `0B04` answer in the same way as jets 1. They always say off here |
| Blower | `fan`, `datapoint: 3` | Register `0B07` answers, always off here. The command is assumed to work like the one for the jets |
| Fahrenheit | `celsius: false` and the `_f_` sensors | Newer boards send `101F102F`, the code expects the same. Steps of 1 °F between 80 and 104 °F |
| Runtime of jets 2, jets 3, the lights and the low speeds | `jets2_total_runtime`, `jets3_total_runtime`, `lights_total_runtime`, `jet1_low_total_runtime`, `jet2_low_total_runtime` | The registers answer and are in the same order as in newer boards. The one for the lights has a value here, but does not move with lights on the external module |
| ACE and Freshwater salt system | [ace.md](ace.md), [configuration.md](configuration.md) | The integration listens to the traffic between the board and the module, that does not depend on the status request. Commands for the Freshwater module go straight to the module. Those for the ACE go through the board, and this board refuses them |
| Audio module, and emulation of the audio or ACE module | [audio.md](audio.md), [ace.md](ace.md) | The code does not depend on the status request, but this board refuses the audio commands of newer boards |

## Not available on this board

Voltage, current, power, controller temperature, clock, filter cycle and economy settings, and Coolzone. The register list of this board ends at `0B2F`, right before the place where these values follow in the status of newer boards, and it refuses the commands that would read or set them.

Water, set point and heater outlet are the only temperatures. Use a metering plug or an energy meter if you want to know the consumption.

**Restart of the controller** (`button`, `datapoint: 3`, command `0273 3487E5`). Tested twice: the board answers `0001` and does not restart, so leave this button out of your configuration. Switching the power off for 15 seconds does restart the tub, and on the test tub this is done with a smart plug. The set point is kept, the colors of the lights are lost, and the runtime counters went back by almost two hours. Only do this if your tub runs on a normal socket and the plug is rated for the full load, and switch off the jets first.

**Power on counter** (`power_on_counter`, register `0B1B`). The board answers, but the value stayed at 1 after a power cycle. The second tub reads 1 as well.

## Wiring

The wiring is the same as for the other boards. Follow the pictures in the [README](../README.md), that pinout is correct for this board too. Switch off the breaker of the tub before you open the cabinet.

## Configuration

Two options turn on the direct mode. Leave them out, or set them to `false`, for all other boards.

```yaml
iq2020:
  id: spa
  uart_id: SpaConnection
  polling_rate: 10
  status_reads: true     # Read the state value by value, the board refuses 0x0255 and 0x0256
  module_lights: true    # Drive the lights module (0x20) directly
  # port: 1234           # Only while testing, the port is not secured
```

`module_lights` can be used without `status_reads`, but was only tested together with it.

<details>
<summary>Full example, based on the configuration that runs on the 2012 Sovereign</summary>

```yaml
esphome:
  name: hot-tub
  friendly_name: Hot Tub

esp32:
  board: m5stack-atom
  framework:
    type: esp-idf

logger:
  baud_rate: 0
  level: INFO

api:
  encryption:
    key: !secret api_key

ota:
  - platform: esphome
    password: !secret ota_password

wifi:
  ssid: !secret wifi_ssid
  password: !secret wifi_password

external_components:
  - source: github://ylianst/esp-iq2020

# M5Stack ATOM Lite + Tail485. Other modules: check the pins, and add flow_control_pin
# to the iq2020 section if your RS485 module needs a direction pin. See devices.md.
uart:
  id: SpaConnection
  tx_pin: GPIO26
  rx_pin: GPIO32
  baud_rate: 38400

iq2020:
  id: spa
  uart_id: SpaConnection
  polling_rate: 10
  status_reads: true
  module_lights: true

climate:
  - platform: iq2020
    name: Temperature
    celsius: true
    visual:
      min_temperature: 26.5
      max_temperature: 40
      temperature_step: 0.5

sensor:
  - platform: iq2020
    current_c_temperature:
      name: Water Temperature
    target_c_temperature:
      name: Set Point
    outlet_c_temperature:
      name: Heater Outlet
    heater_total_runtime:
      name: Heater Runtime
    jets1_total_runtime:
      name: Jets Runtime
    circulation_pump_total_runtime:
      name: Circulation Pump Runtime
    lifetime_runtime:
      name: Lifetime Runtime

binary_sensor:
  - platform: template
    name: Heating
    icon: "mdi:fire"
    lambda: |-
      if (id(spa).direct_heat_raw < 0) return {};
      return id(spa).direct_heat_raw != 0;
  - platform: template
    name: Ready
    icon: "mdi:check-circle"
    lambda: |-
      if (id(spa).direct_ready < 0) return {};
      return id(spa).direct_ready == 1;

switch:
  - platform: iq2020
    name: Lights
    datapoint: 0
  - platform: iq2020
    name: Spa Lock
    datapoint: 1
  - platform: iq2020
    name: Temperature Lock
    datapoint: 2
  - platform: iq2020
    name: Clean Cycle
    datapoint: 3
  - platform: iq2020
    name: Summer Timer
    datapoint: 4

fan:
  - platform: iq2020
    name: Jets
    datapoint: 0
    speeds: 1

# One select and one number per light zone. Repeat for zones 2 to 4:
# datapoints 2, 3, 4 for the color and 8, 9, 10 for the level.
select:
  - platform: iq2020
    name: Color Underwater
    datapoint: 1
    options:
      - Blue
      - Cyan
      - Green
      - White
      - Yellow
      - Red
      - Magenta
      - Cycle
      - Cycle Off
  - platform: iq2020
    name: Color Cycle Speed
    datapoint: 5

number:
  - platform: iq2020
    name: Level Underwater
    datapoint: 7
    maximum: 5
```

</details>

On this tub the zones are 0 = underwater, 1 = water feature, 2 = bar top and 3 = pillows. That can be different on yours: switch them on one by one and rename them. The first color was blue here and not violet, so check the color order as well.

## Good to know

- **The set point moves step by step.** The integration sends one step of 0.5 °C, waits until the board itself reports the new value, and only then sends the next one. If the value does not move after three attempts, it stops.
- **Let a slider settle.** If you connect a dashboard slider to the set point, wait a few seconds after the last change before you send it. A jump of 5.5 °C takes about 11 to 15 seconds.
- **Colors take the shortest way.** The module can only go to the next or the previous color, so you see the colors in between for a moment. Selecting the speed `Off` stops a cycle and holds the color that is showing.
- **Do not flood the bus.** The direct mode sends about two requests per second. During testing with about six requests per second, the panel restarted once. The cause was not proven, but there is no need to go faster.
- **The tub overshoots the set point.** With the set point at 37.5 °C the heater only stopped after the board had been reporting 38.5 °C for 24 minutes. That is how the board regulates, not a reading error.

## How the values were confirmed

- **Switches, locks and lights:** the owner pressed every button on the panel while the replies were logged. After that, every function was switched from Home Assistant and confirmed by the reply of the board. The cycle speed was checked with the replies of the lights module only.
- **Temperatures:** the set point was moved between 30 and 38.5 °C, from the panel and from Home Assistant, and checked against the panel at several values.
- **What is not there:** all requests in `0x01xx`, `0x02xx` and `0x0Bxx` were tried, and the first two of every other group. The restart command `0273` was sent separately, with the owner next to the tub. The values that did not change while the tub was heating, cooling and idle are listed as unknown in the protocol document.
- **Second tub:** the scan from issue #13 gives sensible values with the same code: set point 36.0 °C, water 36.5 °C, both locks on, and 18,487 hours of heating in 11.8 years.
- **Runtime counters:** read twice, 14.5 hours apart, and compared with a metering plug on the tub.

| | Counter | Metering plug |
|---|---|---|
| Heater | 13,957 s | 13,954 s |
| Jets and clean cycle | 418 s | 426 s |
| Lifetime | 52,281 s | 52,280 s (clock) |
| Circulation pump | 52,285 s | 52,280 s (clock) |

The full list of requests and replies is in the [protocol document](protocol.md#older-boards-reading-value-by-value).
