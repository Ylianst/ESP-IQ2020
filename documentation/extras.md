# Extras

In this file, I keep extra sensors, tips and tricks for the Home Assistant pro's.

## Controlling Lights Color, Intensity and Cycle Speed

You can control the color, intensite and cycle speed of the lights in your hot tub from Home Assistant. The controls will look like this:

![image](https://github.com/Ylianst/ESP-IQ2020/assets/1319013/65da5635-d19f-42cb-a938-febb1737da7e)

To do this, add the following entries under the `select` and `number` sections. You may need to change the `options` and `maximum` values to match your specific hot tub. These are the values for a Hotspring Grandee.

```yaml
select:
  - platform: iq2020
    name: Color Underwater
    id: lights1_color
    datapoint: 1
    options:
      - Violet
      - Blue
      - Cyan
      - Green
      - White
      - Yellow
      - Red
      - Cycle
  - platform: iq2020
    name: Color Bartop
    id: lights2_color
    datapoint: 2
    options:
      - Violet
      - Blue
      - Cyan
      - Green
      - White
      - Yellow
      - Red
      - Cycle
  - platform: iq2020
    name: Color Pillow
    id: lights3_color
    datapoint: 3
    options:
      - Violet
      - Blue
      - Cyan
      - Green
      - White
      - Yellow
      - Red
      - Cycle
  - platform: iq2020
    name: Color Exterior
    id: lights4_color
    datapoint: 4
    options:
      - Violet
      - Blue
      - Cyan
      - Green
      - White
      - Yellow
      - Red
      - Cycle
  - platform: iq2020
    name: Color Cycle Speed
    id: lights_cycle_speed
    datapoint: 5
```

Selecting `Cycle` starts the color cycle and `Color Cycle Speed` sets its speed; `Off` stops the cycle and holds the current color. Some controllers ignore the cycle color command, so the cycle is also started with the "faster" light command when needed. Stopping the cycle freezes whatever color is showing. Any color select may list a 9th option, shown while the cycle is stopped mid-way or on the panel's wheel slot (for example a panel "Wheel off" setting). Selecting it stops the cycle:

```
    options:
      - Violet
      - Blue
      - Cyan
      - Green
      - White
      - Yellow
      - Red
      - Cycle
      - Cycle Off
```

An explicit speed `Off` cancels an earlier pending `Cycle` selection. Selecting
`Cycle` again afterwards restarts it, using Normal speed if the reported speed is
Off. Speed changes apply to all running zones, including zones without a color
select. With no cycle running, a non-Off speed starts the first configured color
select that includes Cycle; seven-option solid-color-only selects are not started.
Existing seven/eight-option lists and the optional ninth option keep their order.
Panel changes to a different solid color clear the frozen-cycle display. A panel
change that leaves the reported color unchanged cannot be distinguished from a
frozen cycle.

```
number:
  - platform: iq2020
    id: lights1_intensity
    name: Intensity Underwater
    datapoint: 7
    maximum: 5
  - platform: iq2020
    id: lights2_intensity
    name: Intensity Bartop
    datapoint: 8
    maximum: 5
  - platform: iq2020
    id: lights3_intensity
    name: Intensity Pillow
    datapoint: 9
    maximum: 5
  - platform: iq2020
    id: lights4_intensity
    name: Intensity Exterior
    datapoint: 10
    maximum: 5
```

## Lights Intensity and Color (Read only)

These sensors may be removed in the future as new sensors that can monitor and change the lights have been added. You can add sensors to look at the current light color and intensity of each color zones. Add the following in the `sensor` section if needed:

```yaml
sensor:
    lights_intensity:
      name: Light Intensity
    lights_underwater_intensity:
      name: Underwater Light Intensity
    lights_bartop_intensity:
      name: Bartop Light Intensity
    lights_pillow_intensity:
      name: Pillow Light Intensity
    lights_exterior_intensity:
      name: Exterior Light Intensity
    lights_underwater_color:
      name: Underwater Light Color
    lights_bartop_color:
      name: Bartop Light Color
    lights_pillow_color:
      name: Pillow Light Color
    lights_exterior_color:
      name: Exterior Light Color
```

Intensity values are from 0 for off to 5 for maximum brightness. For colors, here are the possible values for the color sensors:

```
1 = Violet
2 = Blue
3 = Cyan
4 = Green
5 = White
6 = Yellow
7 = Red
8 = Cycle
```

## ACE / Freshwater salt systems

If you have a ACE or Freshwater module attached to your hot tub, this integration will allow you to see the salt sensor and control the power level (0 to 10) of the salt system. To do this, add the following under the `binary_sensor`, `number`, `sensor` and `switch` sections:

```yaml
binary_sensor:    
  - platform: iq2020
    salt_level_confirmed:
      name: Salt Level Confirmed
    status_state1:
      name: Status State 1
    status_state2:
      name: Status State 2

number:
  - platform: iq2020
    id: salt_power
    name: Salt Power
    datapoint: 5

sensor:
    salt_content:
      name: Salt Content

switch:
  - platform: iq2020
    name: Salt Boost
    id: salt_system_boost
    datapoint: 8
```

Salt content is a value from 0 to 7 where values 3 or 4 are ideal. I am not sure what `status_state1` and `status_state2` indicate. If someone has a good idea what they are and a good name for them, that would be great. You can see the [discussion on these here](https://github.com/Ylianst/ESP-IQ2020/issues/42#issuecomment-3141760070).


## Freshwater IQ (Experimental)

The Freshwater IQ module mesures the Chlorine and PH level of the water and reports it back. It seems to be an available option starting in 2014 and the user interface looks like this:

![image](https://github.com/user-attachments/assets/7c2b4de3-5e62-49e2-8c40-40a70ab0c0ef)

I don't personally have this module, so, others have to give me information on how it works so I can add support for it. I have received log files and decoded some of the [protocol here](https://github.com/Ylianst/ESP-IQ2020/blob/main/documentation/protocol.md#freshwater-iq). We have some values we know what they are and some others we do not. Currently the integration allows you to see 7 values, 4 of which we likely know the signification. In the `sensor:` section, add the following `iq_` values:

```yaml
sensor:
  - platform: iq2020-dev
(...)
    iq_va:
      name: IQ Unknown A
    iq_vb:
      name: IQ Unknown B
    iq_vc:
      name: IQ Salt
    iq_orp:
      name: IQ ORP
    iq_chlorine:
      name: IQ Chlorine
    iq_ph:
      name: IQ Ph
    iq_hoursleft:
      name: IQ Hours Left
```

Chlorine level is in parts per million (PPM). ORP (Oxidation-Reduction Potential) is reported in millivolts (mV) and reflects the actual sanitizing power of the water; a typical healthy target is roughly 650-750 mV. Values A and B seem to always be 0 and so, you may want to just remove these sensors. For C, if you can find what it is, that would be great.

## Delayed ESP32 start

It's been reported by one user with a Freshwater IQ modules that when the ESP32 was connected at the start of the hot tub, the Freshwater IQ module would not show up on the display or not act correctly. However, if the ESP32 waits a few minutes before starting to be involved in polling the hot tub for data, things work well. So, there is a way to tell the ESP32 to not be active and be in "listen-only" mode. To start the ESP32 non-active mode, add `active: false` in the `iq2020` section like this:

```yaml
iq2020:
   uart_id: SpaConnection
   active: false
```

If you don't specify `active`, it's true by default and the ESP32 will run normally, polling data right at the start. Now, if you start the ESP32 in non-active mode, you want to activate it later, you can do this by adding the following 4 lines in the `switch:` section.

```yaml
switch:
  - platform: iq2020
    name: Active
    id: active_switch
    datapoint: 10
```

So now, you can switch the ESP32 to active mode or back anytime you like. You can then create an automation to wait 2 minutes when active is off to auto-enable it. Here is an example:

```yaml
alias: Turn on hot tub 2 minutes after restart
description: ""
triggers:
  - type: turned_off
    device_id: fa625a7f308a1d5e37e03d2b09d95eef
    entity_id: dda71f8af67abc4b9b70218baa24ab55
    domain: switch
    trigger: device
    for:
      hours: 0
      minutes: 2
      seconds: 0
conditions: []
actions:
  - type: turn_on
    device_id: fa625a7f308a1d5e37e03d2b09d95eef
    entity_id: dda71f8af67abc4b9b70218baa24ab55
    domain: switch
mode: single
```

Again, this should solve cases where the ESP32 is causing issues when active during hot tub startup.

### Automatic start delay (`delaystart`)

Instead of building an automation, you can use the built-in `delaystart` option. It makes the integration behave exactly as if `active` were off for the delay and then switched on automatically, so no `switch:` entry or Home Assistant automation is needed. Set the delay (in seconds) in the `iq2020` section:

```yaml
iq2020:
   uart_id: SpaConnection
   delaystart: 30
```

`delaystart` defaults to **30 seconds**, so you get this behavior even if you don't specify it. Newer hot tubs from 2025 onwards do not work right unless there is a delay at the start, so this default keeps them working out of the box.

The delay only applies when the integration starts active. If you set `active: false`, the `delaystart` value is ignored and the ESP32 stays in listen-only mode until you switch it on yourself. To disable the delay entirely on an older tub that doesn't need it, set `delaystart: 0`.


## Logo Lights

The green and blue light at the front of the hot tub can also be reported by this integration. You can, for example, have a picture your hot tub in Home Assistant and make the lights on the image match the light on the actual hot tub. In the `sensor` section of the configuration file, add the `logo_lights` sensor and in the `text_sensor` section add `logo_lights_text` link this:

```yaml
sensor:
    logo_lights:
      internal: true
      name: Logo Lights Number
      on_value:
        then:
          - text_sensor.template.publish:
              id: logo_lights_text
              state: !lambda 'return (to_string(int(x)).c_str());'

text_sensor:
  - platform: template
    id: logo_lights_text
    name: Logo Lights
    filters:
      - map:
        - 0 -> Unknown
        - 1 -> Power on
        - 2 -> Power on & ready on
        - 3 -> Ready flash
        - 4 -> Power flash
        - 5 -> Power and ready flash
        - 6 -> Power and ready alternate
        - 7 -> Power and ready salt error
        - 8 -> Salt system reminder
```

You can remove the `internal: true` line if you want the numeric value to be available in Home Assistant, otherwise you will have the "Logo Lights" shown with a text value.

## Logo Lights Raw Value

In addition to the logo light status sensor, there is another "raw" sensor that will get the value directly from the IQ2020. This is useful if you get unknown values from the normal logo light sensor and need get access to the internal value.

```yaml
sensor:
    logo_lights_raw:
      name: Logo Lights Raw
```

## Adding WIFI signal strength sensor

You can setup two additional sensors in the ESP Home integration to get a report of the WIFI signal strength of the ESP32 device to your WIFI access point. It's easy, just add the follow lines in the `sensor:` section of the ESP home configuration:

```yaml
sensor:
  - platform: wifi_signal # Reports the WiFi signal strength/RSSI in dB
    name: "WiFi Signal dB"
    id: wifi_signal_db
    update_interval: 60s
    entity_category: "diagnostic"
  - platform: copy # Reports the WiFi signal strength in %
    source_id: wifi_signal_db
    name: "WiFi Signal Percent"
    filters:
      - lambda: return min(max(2 * (x + 100.0), 0.0), 100.0);
    unit_of_measurement: "Signal %"
    entity_category: "diagnostic"
    device_class: ""
```
Note that you can't have two `sensor:` sections, so just add all of these lines except `sensor:` to your existing section. You can add them at the top or bottom, order is not important. Once re-flashed, you should see two added values in the diagnostic section of Home Assistant.

![image](https://github.com/Ylianst/ESP-IQ2020/assets/1319013/cff708ec-8ba3-48f8-b337-1d83b5bb00e0)

You can also add [these sensors](https://esphome.io/components/text_sensor/wifi_info) if you have multiple WIFI access points and want to know which one the hot tub has selected.

## Adding Current and Voltage sensors

You can add additional voltage and current sensors. In general you don't need them since the power sensor in watts are a more accurate value of (voltage * current).

```yaml
sensor:
    voltage_l1:
      name: Voltage L1
    voltage_heater:
      name: Voltage Heater
    voltage_l2:
      name: Voltage L2
    current_l1:
      name: Current L1
    current_heater:
      name: Current Heater
    current_l2:
      name: Current L2
```
Note that you can't have two `sensor:` sections, so just add all of these lines except `sensor:` to your existing section. You can add them at the top or bottom, order is not important. Once re-flashed, you should see new values in the diagnostic section of Home Assistant.

![image](https://github.com/Ylianst/ESP-IQ2020/assets/1319013/14deafa5-322c-42ff-8983-7fd3f1e8e878)


## Runtime Sensors

The IQ2020 controller keeps a running count of the usage of the jets, heater, lights and more. You can add the following sensors if you would like to see these values:

```yaml
sensors:
    heater_total_runtime:
      name: Heater Runtime
    jets1_total_runtime:
      name: Jets 1 Runtime
    lifetime_runtime:
      name: Lifetime Runtime
    jets2_total_runtime:
      name: Jets 2 Runtime
    lights_total_runtime:
      name: Lights Runtime
    circulation_pump_total_runtime:
      name: Circulation Pump Runtime
    jet1_low_total_runtime:
      name: Jets 1 Low Runtime
    jet2_low_total_runtime:
      name: Jets 2 Low Runtime
    power_on_counter:
      name: Power On Counter
```

## Templates for seconds sensors

A lot of the sensor values returned by this integration are large numbers of seconds like the lifetime of the hot tub, jets or lights. On this page, we have Home Assistant template sensors you can add to change the seconds value into anything you like. Below in the templates that will make the seconds show up as days and hours like this:

![image](https://github.com/Ylianst/ESP-IQ2020/assets/1319013/04f2112f-6d3e-407e-ab42-3bf2d6b780c5)

To do this, edit your Home Assistant configuration.yaml file and add the following `sensor:` template. Note that you may need to change `hot_tub_` to the name of your own device.

```yaml
sensor:
  - platform: template
    sensors:
      hot_tub_heater_runtime_str:
        friendly_name: "Hot Tub Heater Runtime"
        icon_template: mdi:clock-outline
        value_template: >
          {% set seconds = states('sensor.hot_tub_heater_runtime') | int %}
          {% set days = seconds // 86400 %}
          {% set hours = (seconds % 86400) // 3600 %}
          {% set s1 = 's' if days > 1 else '' %}
          {% if days > 0 %}
            {% set s2 = 's' if hours > 1 else '' %}
            {{ '%d day%s, %d hour%s' | format(days, s1, hours, s2) }}
          {% else %}
            {{ '%d hour%s' | format(hours, s2) }}
          {% endif %}
      hot_tub_jets_1_runtime_str:
        friendly_name: "Hot Tub Jets 1 Runtime"
        icon_template: mdi:clock-outline
        value_template: >
          {% set seconds = states('sensor.hot_tub_jets_1_runtime') | int %}
          {% set days = seconds // 86400 %}
          {% set hours = (seconds % 86400) // 3600 %}
          {% set s1 = 's' if days > 1 else '' %}
          {% if days > 0 %}
            {% set s2 = 's' if hours > 1 else '' %}
            {{ '%d day%s, %d hour%s' | format(days, s1, hours, s2) }}
          {% else %}
            {{ '%d hour%s' | format(hours, s2) }}
          {% endif %}
      hot_tub_jets_2_runtime_str:
        friendly_name: "Hot Tub Jets 2 Runtime"
        icon_template: mdi:clock-outline
        value_template: >
          {% set seconds = states('sensor.hot_tub_jets_2_runtime') | int %}
          {% set days = seconds // 86400 %}
          {% set hours = (seconds % 86400) // 3600 %}
          {% set s1 = 's' if days > 1 else '' %}
          {% if days > 0 %}
            {% set s2 = 's' if hours > 1 else '' %}
            {{ '%d day%s, %d hour%s' | format(days, s1, hours, s2) }}
          {% else %}
            {{ '%d hour%s' | format(hours, s2) }}
          {% endif %}
      hot_tub_lifetime_runtime_str:
        friendly_name: "Hot Tub Lifetime"
        icon_template: mdi:clock-outline
        value_template: >
          {% set seconds = states('sensor.hot_tub_lifetime_runtime') | int %}
          {% set days = seconds // 86400 %}
          {% set hours = (seconds % 86400) // 3600 %}
          {% set s1 = 's' if days > 1 else '' %}
          {% if days > 0 %}
            {% set s2 = 's' if hours > 1 else '' %}
            {{ '%d day%s, %d hour%s' | format(days, s1, hours, s2) }}
          {% else %}
            {{ '%d hour%s' | format(hours, s2) }}
          {% endif %}
      hot_tub_lights_runtime_str:
        friendly_name: "Hot Tub Lights Runtime"
        icon_template: mdi:clock-outline
        value_template: >
          {% set seconds = states('sensor.hot_tub_lights_runtime') | int %}
          {% set days = seconds // 86400 %}
          {% set hours = (seconds % 86400) // 3600 %}
          {% set s1 = 's' if days > 1 else '' %}
          {% if days > 0 %}
            {% set s2 = 's' if hours > 1 else '' %}
            {{ '%d day%s, %d hour%s' | format(days, s1, hours, s2) }}
          {% else %}
            {{ '%d hour%s' | format(hours, s2) }}
          {% endif %}
```

Once added, you can restart Home Assistant and you will have new sensors you can then display on the dashboard. If you run into any issues or want to make changes, go to the Home Assistant "Developer Tools", select the "Template" tab and paste the `value_template` above. You can see the result on the right and make changes as you wish.

![image](https://github.com/Ylianst/ESP-IQ2020/assets/1319013/ffa2b8ac-4193-411d-b864-b04e8ea1b068)


## Energy Consumption Sensors

Some IQ2020 boards will have electricity power usage sensors. In my case, I have 3 of them but not sure what to name them. I think there is one of the heater, one of the jets and one for the circulation pump but not sure. You can create energy consumption sensors using them with the YAML below by adding power ids to the existing power sensors, adding the "total_daily_energy" platforms to the `sensor:` section and adding a new `time:` section. Once done, you can add these new sensors to the Home Assistant energy dashboard.

<img width="2356" height="937" alt="482692679-de07c188-5e93-44ea-b19f-ac1e9d4396d2" src="https://github.com/user-attachments/assets/88109fb7-5da3-44b9-b6fc-6ace97968e76" />

Here is the YAML to replace the existing sensors in the basic configuration to add power ids for the total daily energy platform:

```yaml
sensor:
  - platform: iq2020
    # Power
    power_l1:
      name: Pumps Power
      id: power_l1
    power_heater:
      name: Controller Power
      id: power_heater
    power_l2:
      name: Heater Power
      id: power_l2
```

Here is the YAML to add:

```yaml
# Enable time component to reset energy at midnight
time:
  - platform: homeassistant
    id: homeassistant_time

sensor:
  - platform: total_daily_energy
    name: 'Pump Energy'
    power_id: power_l1
    unit_of_measurement: 'kWh'
    state_class: total_increasing
    device_class: energy
    accuracy_decimals: 3
    filters:
      # Multiplication factor from W to kW is 0.001
      - multiply: 0.001
  - platform: total_daily_energy
    name: 'Controller Energy'
    power_id: power_heater
    unit_of_measurement: 'kWh'
    state_class: total_increasing
    device_class: energy
    accuracy_decimals: 3
    filters:
      # Multiplication factor from W to kW is 0.001
      - multiply: 0.001
  - platform: total_daily_energy
    name: 'Heater Energy'
    power_id: power_l2
    unit_of_measurement: 'kWh'
    state_class: total_increasing
    device_class: energy
    accuracy_decimals: 3
    filters:
      # Multiplication factor from W to kW is 0.001
      - multiply: 0.001
```

## ESP32 Changing Temperature

In this section, we look at having the ESP32 computer change the temperature of the hottub at various times on it's own, without help from Home Assistant. This is interesting since your tub tub would be truly intependent. It does required the ESP32 to have access to the internet to get the correct time. Also, in the code below, the `target_temperature` is always in celsius, no matter what your hot tub or Home Assistant settings are. Thanks to user [mmcshea for this](https://github.com/Ylianst/ESP-IQ2020/issues/75#issuecomment-3667937767). One future alternative to this would be to use the clock in the IQ2020.

```yaml
time:
  - platform: sntp
    id: sntp_time
    timezone: America/Los_Angeles
    on_time: 
      - seconds: 0
        minutes: 00
        hours: 16
        then:
          - climate.control:
              id: hottub_climate
              target_temperature: 27
          - logger.log: 
              level: INFO
              format: "4:00 PM, set temp to 27C or 80F"
              tag: heartbeat
      - seconds: 0
        minutes: 0
        hours: 21
        then:
          - climate.control:
              id: hottub_climate
              mode: HEAT
              target_temperature: 39
          - logger.log:
              level: INFO
              format: "9:00 PM, set temp t0 39C or 103F"
              tag: heartbeat
```

## Real Time Clock

Except for the very early IQ2020 boards, most of them have a battery backed real-time clock. So, you can set and read the time on these boards. Except for more recent models, the IQ2020 clock is not used much and so, never set to the right time. The ESP32 can set and read the IQ2020 clock and this can be useful is you want to perform time-based operations without the need for internet or Home Assistant to be a time source.

To read the clock from the IQ2020 board, there are two sensors. One is text and the other is numeric. You probably want to add `internal: true` at some point since you don't really need to have Home Assistant track these values, it would just waste space in the Home Assistant database. First is a text sensor:

```yaml
text_sensor:
  - platform: iq2020
    rtc_datetime:
      name: "Real Time Clock"
```

<img width="378" height="49" alt="image" src="https://github.com/user-attachments/assets/6d180a33-bb1b-4abd-85ad-ff6cdd8b514e" />

The second sensor is UNIX time:

```yaml
sensor:
  - platform: iq2020
    rtc_timestamp:
      name: "RTC Unix Timestamp"
```

<img width="386" height="49" alt="image" src="https://github.com/user-attachments/assets/70f23bd4-df5d-4429-8d64-060d886422c7" />

To set the IQ2020 clock from Home Assistant you first need to add the following "service" in the "api:" section of the ESPHome configuration. This is what is looks like:

```yaml
api:
  encryption:
    key: "xxxxxxxxxxxxxxxxxxxx"
  services:
    - service: set_hot_tub_time
      variables:
        hour: int
        minute: int
        second: int
        year: int
        month: int
        day: int
      then:
        - lambda: |-
            if (g_iq2020_main != nullptr) {
              g_iq2020_main->setTime(hour, minute, second, year, month, day);
            }
```

This will expose a new "set_hot_tub_time" method to Home Assistant. When called, the ESP32 will call the integration to send the clock set command to the IQ2020 board. Once your ESP32 is flashed, you can call the "set_hot_tub_time" method in Hoem Assistant. Here is a sample automation that when activated, will set the hottub to a specific date and time.

```yaml
alias: Hot Tub Time Test
description: ""
triggers: []
conditions: []
actions:
  - action: esphome.hot_tub_set_hot_tub_time
    metadata: {}
    data:
      hour: 1
      minute: 2
      second: 3
      year: 2025
      month: 5
      day: 31
mode: single
```

The "metadata" does nothing and can be removed. To set the current time, you can do this:

```yaml
alias: Hot Tub Time Test
description: Syncs the hot tub clock
triggers: []
conditions: []
actions:
  - variables:
      t: "{{ now().isoformat() }}"
  - action: esphome.hot_tub_set_hot_tub_time
    data:
      hour: "{{ (t | as_datetime).hour | int }}"
      minute: "{{ (t | as_datetime).minute | int }}"
      second: "{{ (t | as_datetime).second | int }}"
      year: "{{ (t | as_datetime).year | int }}"
      month: "{{ (t | as_datetime).month | int }}"
      day: "{{ (t | as_datetime).day | int }}"
mode: single
```
