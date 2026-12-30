# IQ2020 RS485 Serial Protocol

The IQ2020 expansion communication port has both I2C and RS485 pins on the connector, but the RS485 pins are the most often used for various devices. The port is set to the 38400 baud N,8,1 serial configuration. The encoding of each frame is as follows:

- 1 byte, always 0x1C
- 1 byte, destination address
- 1 byte, source address
- 1 byte, data length
- 1 byte, operation flags (0x40 = request, 0x80 = response)
- n byte, data.
- 1 byte, checksum that is the sum of previous bytes starting at the destination address and XOR with 0xFF.

Here are some example frames send over RS485:

```
1C:33:01:03:40:19:01:00:6E
1C:21:01:03:40:21:01:00:78
1C:29:01:0F:40:1E:01:00:00:FF:FF:FF:00:FF:04:FF:FF:FF:FF:FF:6C    <-- Request
1C:01:29:0F:80:1E:01:00:00:03:35:00:00:00:00:B3:10:00:68:41:83    <-- Response
```

If you look at the last two frames in the previous example, the source and destination numbers are switched. This is because one is a request to 0x29 from 0x01 and the last frame is the response from 0x29 to 0x01.

When decoding these frames, we can simplify and show only the important information. Here, I show only the destination, source, operation flags and data for the same packets as above. This is how the IQ2020 DataViewer tool will show the packets.

```
33 01 40 190100
21 01 40 210100
29 01 40 1E010000FFFFFF00FF04FFFFFFFFFF    <-- Request
01 29 80 1E010000033500000000B310006841    <-- Response
```

From now on, I will just use the simplified decoded frames. Next, we can look at what packets are sent over RS485 when the hot tub is first turned on and no devices are attached to the serial bus. We see these packets repeated:

```
24 01 40 1E01FF00FFFFFF00FF01FFFFFFFF00
29 01 40 1E01FF00FFFFFF00FFFFFFFFFFFFFF
33 01 40 190100
21 01 40 210100
```

The source address is 0x01 which is the address of the IQ2020 controller on the bus. I happen to know that 0x29 is the Salt System. When the Salt System responds on 0x29, the IQ2020 controller will stop sending periodic packets to 0x24. So, the theory is that 0x29 and 0x24 are two different versions of the salt water system with only one of the two expected to be present. 0x21 and 0x33 could be the same, for example it could be a music module or something else. So far, we know of the following addresses:

```
0x01 - IQ2020 controller
0x20 - External lights module
0x21 - Coolzone
0x24 - ACE Salt System
0x29 - Freshwater Salt System
0x32 - Unknown module
0x33 - Audio/Music
0x37 - Freshwater IQ
0x38 - Water Clarity Sensor (optical/turbidity)
0x1D - Audio/Music
0x1F - Spa Connection Kit
```

# Freshwater Salt System

The Freshwater system will run current thru the salt water to generate chlorene. Note that there is also a Freshwater IQ module that is completely different. This module uses address `0x29` on the RS485 bus and seems to have a single `0x1E01` command that the IQ2020 controller polls regurarly with data. The communication between the IQ2020 and Freshwater system is super weird. I can't figure it out. As a result, there is currently no emulation for the Freshwater module in this integration.

Here is an example of a request from IQ2020 to the Freshwater module and the response:

```
29 01 40 1E010000FFFFFF00FF04FFFFFFFFFF    <-- Request
01 29 80 1E010000033500000000B310006841    <-- Response
```

When looking at the request, this is some data I have observed.

```
29 01 40 1E010000FFFFFF00FF04FFFFFFFFFF
             AABB        CCCCCCCC
AA = State, FF = No Module, 00 = Active?, 01 = Active?
BB = Power, 00 to 04 for salt power level.
CC = Indicates what buttons have been pressed on the user interface
       0x0101FFFF = Go to mode 1
       0xFF01FFFF = Read State, Mode 1
       0xFF0402FF = Go to mode 4
       0xFF04FFFF = Read State, Mode 4
       0x020102FF = Reset Cartridge Age
       0xFF01FF01 = Wheel press in mode 1
       0xFF04FF01 = Wheel press in mode 4
       0xFF0101FF = Goto boost mode (5 minutes)
```

Looking at the response, here is some things I have noticed:

```
01 29 80 1E010000073500030000B310006841
                   AABBCCDD
AA = Cartridge age, 00 is new.
BB = Unknown value 0x00, 0x06, 0x07, 0x08
CC = Boost Mode, 01 or 03 is normal, 23 is boost.
DD = Error code
```

I don't personally use the Freshwater module, but if someone uses it and can capture it's usage over time and figure out the protocol, please let me know.

# Freshwater IQ

Freshwater Salt System and Freshwater IQ modules are different. The Freshwater Salt System module will send current thru the water to create chlorine, the IQ module will monitors Ph and Chlorine levels in the hot tub. The IQ module uses addresses `0x37` on the RS485 bus. The list of commands that have been seen in logs are:

```
23A1 - Unknown
23A3 - Unknown
23D1 - Chlorine, Ph and more
23D5 - Unknown
23DC - Unknown
```

The most common command is the IQ2020 controller polling for data using command `0x23D5`. The first command polls the data and the second is the data returned from the Freshwater IQ module. This happens frequently, not sure what this contains.

```
<-- 37 01 40 23D500
<-- 01 37 80 23D5000000003234313130304E30A76EBD3915FF7E9C30303744000000040000000400000004000031500000271000002710000007E2000007E2
                                                                                                                 AAAAAAAABBBBBBBB

AAAAAAAA - Cartridge use in hours (Small-Endian)
BBBBBBBB - Cartridge use in hours (Small-Endian)
```

This next command we know nothing about. It seems to set a value.

```
<-- 37 01 40 23A1016E
<-- 01 37 80 23A100
```

This next command we know nothing about.

```
<-- 37 01 40 23A300
<-- 01 37 80 23A300
```

The `0x23D1` response contains seven 32-bit big-endian fields. The IQ sensor measures hourly, but a polled or repeated response is not proof of a new measurement. Its remaining-life field describes the IQ measuring sensor, not the salt-generating cartridge.

```
<-- 37 01 40 23D100
<-- 01 37 80 23D100000000000000000000087A000003090000000F0000004B00001F2C
                 AAAAAAAABBBBBBBBCCCCCCCCDDDDDDDDEEEEEEEEFFFFFFFFGGGGGGGG

AA = Unknown raw field; nonzero values have been reported with sensor faults.
BB = Unknown raw field; zero in this example.
CC = Unknown, 32-bit big-endian.
DD = ORP (Oxidation-Reduction Potential) in millivolts, 32-bit big-endian. Field identification is community-inferred; it is not a water-safety verdict.
EE = Chlorine in 10ths of PPM, 32-bit big-endian, Convert to decimal and divide by 10.
FF = Ph in 10ths, 32-bit big-endian, Convert to decimal and divide by 10.
GG = Hours remaining count-down, 32-bit big-endian.
```

In the example, G=`00001F2C` is **7980 hours**, E=`0000000F` is **1.5 ppm**,
and F=`0000004B` is **7.5 pH**. A=4/G=0 was reported with an IQ sensor error in
[issue #85](https://github.com/Ylianst/ESP-IQ2020/issues/85); this is one observation,
not a complete error enumeration. Two owners report replacement at 508 remaining
hours in [issue #42](https://github.com/Ylianst/ESP-IQ2020/issues/42). Preserve the raw
countdown; a reserve is an optional estimate, not a controller-wide specification.
The salt cartridge reset command does not reset IQ sensor life.

This next command is completely unknown. It seems to contain 9 x 32 bit integers.

```
<-- 37 01 40 23DC00
<-- 01 37 80 23DC000000000000003B0000004C0000044C0000059B0000022F000002770000022700000272
                 AAAAAAAABBBBBBBBCCCCCCCCDDDDDDDDEEEEEEEEFFFFFFFFGGGGGGGGHHHHHHHHIIIIIIII

All values are unknown.
```

# Water Clarity Sensor

The module on address `0x38` appears to be an optical water clarity / turbidity
sensor. In every capture the IQ2020 controller (`0x01`) polls it about every 5
seconds with two commands. Only the first ever gets a reply:

```
<-- 38 01 40 2401      <-- Request (read sensor)
<-- 01 38 80 2401...   <-- Response (data below)
<-- 38 01 40 24050F    <-- Set command (param 0x0F), never answered
```

Command `0x2405` is never acknowledged in any capture, so it looks like a
write/set command (possibly sensor gain, LED drive or sample configuration)
rather than a query.

The `0x2401` response is 50 bytes and decodes as follows:

```
01 38 80 2401 3234303130354631 0106 3C80 03C803C8...(x16) 008000D0

2401              - Command echo.
3234303130354631  - "240105F1" ASCII, the module model/part string (constant).
0106              - Status / type header (constant).
3C80              - 16-bit Big-Endian sum of the 16 samples below.
03C8 x16          - 16 rolling sensor samples (16-bit Big-Endian, ~10-bit ADC).
008000D0          - Trailer / flags (constant across all captures).
```

The leading 16-bit value is always exactly the sum of the 16 samples that follow
(sum = 16 x sample), so it is a running accumulator used for averaging. The 16
samples are individual noisy readings of a single sensor value (they jitter by
1 LSB between each other in some captures).

The measured value behaves like a ~10-bit ADC (full scale 1023) reading of an
optical clarity / turbidity sensor:

```
Still standby water         ~968  (0x03C8)  - clear, undisturbed water
Temperature / spa lock      ~938  (0x03AA)
Scheduled clean cycle       ~960  (0x03C0)
Jets / cleaning / heater on  ~84  (0x0054)  - aerated, bubbly water
```

The reading sits near full scale when the tub is in still standby and collapses
by roughly 10x whenever the water is being circulated or aerated (jets, cleaning
cycle, or heater/circulation pump running), consistent with bubbles and flow
scattering the sensor's light path. Turning the tub lights on does not change
the reading, so it is not an ambient/visible-light sensor.

The exact physical unit and the meaning of the `0106` and `008000D0` constants
are not yet confirmed; a capture where the reading sweeps through intermediate
values (e.g. water gradually clearing after the jets stop) would help verify the
scaling.

# Spa Connection Kit

The Spa Connection Kit sends all it's commands from address 0x1F. Sending the commands from a different address will not work. Each request command from 0x1F to the IQ2020 on address 0x01 starts with two bytes. I sent all possible commands (64k of them) and recorded any responses. I found the following commands this way

```
0100 - Get version string
0109 - Change temperature
0241 - Get/Set filter settings: filter cycle 1 and 2 length and economy mode (02413C001E0000), see below
024C - Unknown (024C1B0C110300E80701)
0255 - Get status short
0256 - Get status long
0273 - System reset
0B02 - Set Jets 1 speed - (0B028F)
0B03 - Set Jets 2 speed - (0B038E)
0B04 - Set Jets 3 speed - (0B0400)
0B07 - Set Blower
0B1C - Summer Timer
0B1D - Spa Lock
0B1E - Temperature Lock
0B1F - Clean Cycle
0B20 - Unknown (0B2001)
0B27 - Change interior light level
1702 - Set Lights on/off
1705 - Get Lights status
1900 - Audio Module Command (190015)
1901 - Get Audio Module Data (190100190000000B0004010000)
1D07 - Get/Set Heat Pump Mode (1D07FFFF)
1E02 - Freshwater Salt System - Set Power / Start Test
1E03 - Get FreshWater Salt Module Data
```

Here are the known commands:

Jet 1 ON
```
<-- 01 1F 40 0B0203
<-- 1F 01 80 0B0202
```

Jet 1 OFF
```
<-- 01 1F 40 0B0201
<-- 1F 01 80 0B0200
```

Jet 2 MEDIUM
```
<-- 01 1F 40 0B0302
<-- 1F 01 80 0B0301
```

Jet 2 FULL
```
<-- 01 1F 40 0B0303
<-- 1F 01 80 0B0302
```

Jet 2 OFF
```
<-- 01 1F 40 0B0301
<-- 1F 01 80 0B0300
```

Lights ON
```
<-- 01 1F 40 1702041100
<-- 1F 01 80 170206
```

Lights OFF
```
<-- 01 1F 40 1702041000
<-- 1F 01 80 170206
```

Decreases Interior lights Dim level
```
<-- 01 1F 40 0B2702
<-- 1F 01 80 0B2700
```

Increase Interior lights Dim level
```
<-- 01 1F 40 0B2703
<-- 1F 01 80 0B2700
```

Spa Lock ON
```
<-- 01 1F 40 0B1D02
<-- 1F 01 80 0B1D01
```

Spa Lock OFF
```
<-- 01 1F 40 0B1D01
<-- 1F 01 80 0B1D00
```

Temperature Lock ON
```
<-- 01 1F 40 0B1E02
<-- 1F 01 80 0B1E01
```

Temperature Lock OFF
```
<-- 01 1F 40 0B1E01
<-- 1F 01 80 0B1E00
```

Summer Timer ON
```
<-- 01 1F 40 0B1C02
<-- 1F 01 80 0B1C00
```

Summer Timer OFF
```
<-- 01 1F 40 0B1C01
<-- 1F 01 80 0B1C01
```

Clean Cycle ON
```
<-- 01 1F 40 0B1F02
<-- 1F 01 80 0B1F01
```

Clean Cycle Off
```
<-- 01 1F 40 0B1F01
<-- 1F 01 80 0B1F00
```

Read light status (Polled)
```
<-- 01 1F 40 1705
<-- 1F 01 80 17050005020202000000000000000005010101010000
<-- 1F 01 80 17050003000000010000000300000003010101010000
                 FFAABBCCDD        LLMMNNOOWWXXYYZZOO

FF = Flags (0x01 = Lights Timer On)
AA = Underwater light intensity (0x05 = High ... 0x01 = Low, 0x00 = Off)
BB = Bartop light intensity
CC = Pillow light intensity
DD = Exterior light intensity
LL = Underwater light cycle speed - Main loop speed
MM = Bartop light cycle speed
NN = Pillow light cycle speed
OO = Exterior light cycle speed
WW = Underwater light color     (0x01 = Violet, 0x02 = Blue, 0x03 = Cyan, 0x04 = Green, 0x05 = White, 0x06 = Yellow, 0x07 = Red, 0x08 = Color Cycle)
XX = Bartop light color
YY = Pillow light color
ZZ = Exterior light color
OO = 00 for lights are off, 01 for lights are on.
```

Change light status
```
--> 01 1F 40 17020102
<-- 1F 01 80 170206

--> 01 1F 40 17020102
                 NNAA
NN = Light Number 0x00 to 0x03 for individual light, 0x04 for all lights. 0x05 to 0x08 seem to also work?
AA = Action
  02 = Lower Brightness (0 to 3/5 depending on model)
  03 = Increase Brightness (0 to 3/5 depending on model)
  04 = Previous color (1 to 7 and cycles back)
  05 = Next color (1 to 7 and cycles back)
  06 = Decrease cycle speed (0 to 3)
  07 = Increase cycle speed (0 to 3)
  08 = Enable lights cycling
  09 = Disable lights cycling
  10 = Turn off
  11 = Turn on
```

Change Temperature 1 step up or down
Temp limits are 80 to 104 Fahrenheit, 26.5 to 40 Celsius
Steps are 1 fahrenheit or 0.5 celsius
XX = 0x01 for +1, 0x02 for +2, 0xFF for -1, 0xFE for -2...
```
<-- 01 1F 40 0109FFXX
<-- 1F 01 80 010906
```

Read main status (Polling)
```
<-- 01 1F 40 0256
<-- 1F 01 80 02560008000400000604000A0622F21100201C201C201C840360540000000031303346C87D740048C70A007944DB054500000000000000B2CB0C0000000000000000005C870F0002005F0BDB050000000052720A0031303146313032467B00FC00FC000000000000000000000000004D0000000000013C001E00005F7900331F061200D40701
                                                                                                                                                                                       XXXXXXXXXXXXXXXX
```

Main status decoding
```
1F                - Destination Spa Connection Kit (0x1F).
01                - Source IQ2020 (0x01).
80                - Response (0x40 = Request, 0x80 = Response).
0256              - Main Status Data Command.
0008              - ?
00                - Flags: 0x01 = Temp Lock, 0x02 = Spa Lock, 0x04 = Jet1 Full, 0x08 = Jet2 Full, 0x10 = Clean Cycle, 0x20 = Summer Timer, 0x40 = Salt Level Confirmed
04                - Flags: 0x01 = Jet1 Medium, 0x02 = Jet2 Medium, 0x04 = AlwaysSet?. 4 upper bits are spa lights: 0x0 = Off, 0x1 = Min Bright, 0x5 = Max Bright
0000              - ?
06                - Model type.
0400              - ?
0A                - Logo status light. 0x0A both blue & green on, 0x02 only blue is on... see below for all states.
0622F2            - ?
11                - Flags: 0x40 is Celsius
00                - ?
201C201C201C      - Pump1, Pump2, Pump3 timeouts (3 x 16bit Big-Endian)
8403              - Blower timeout
6054              - Lights timeout
00000000          - Pump1 speed, pump2 speed, pump3 speed, blower speed
31303346          - "103F" ASCII string, the heater outlet temperature.
02937400          - Heater total runtime in seconds (Little-Endian)
ABC90A00          - Jets 1 total runtime in seconds (Little-Endian)
033CDC05          - Lifetime 1 runtime in seconds (Little-Endian)
45000000          - Power on / Boot counter (Little-Endian)
00000000          - Flags: stm_state, spa_lock_state, temp_lock_state, clean_lock_state
7BD30C00          - Jets 2 total runtime in seconds (Little-Endian)
00000000          - Jets 3 total runtime in seconds (Little-Endian)
00000000          - Blower total runtime in seconds (Big-Endian)
B8AF0F00          - Lights total runtime in seconds (Little-Endian)
02                - SPA state
00                - SPA light state
E902DC05          - Circulation pump runtime in seconds (Little-Endian)
00000000          - Jets 1 low operation in seconds (Little-Endian)
C2790A00          - Jets 2 low operation in seconds (Little-Endian)
3130314631303246  - "101F102F" ASCII String, the target temp and current temp.
7800              - Voltage L1 (Little-Endian)
F700              - Voltage Heater (Little-Endian)
F700              - Voltage L2 (Little-Endian)
0000              - Voltage Jet 3 (Big-Endian)
0000              - Current L1 (Amps)
0000              - Current Heater (Amps)
0F00              - Current L2 (Heater power: 0x0000 = Off, 0x0F00 = 15 Amps)
0000              - Current Jet 3 (Amps)
0000              - Power L1 wattage (Little-Endian)
5C00              - Power Heater wattage (Little-Endian)
F30E              - Power L2 wattage - Water heater wattage (Little-Endian)
0000              - Power Jet 3 (Big-Endian)
01                - Daily Clear Cycle
3C00              - Filter Time 1 in minutes (Little-Endian)
1E00              - Filter Time 2 in minutes (Little-Endian)
00                - Flags: 0x01 = Hawk status econ (economy / sleep mode), 0x02 = Hawk status circ
6A                - PCB temperature
6F                - Peripheral Current
00080800          - Real-Time-Clock SS:MM:HH Seconds (0 to 59), Minutes (0 to 59), Hours (0 to 24).
1300D407          - Real-Time-Clock DD:MM:YYYY Days (1 to 31), Month (0 to 11 with old_clock, otherwise 1 to 12), Year (2 byte Little-Endian).
01                - Real-Time-Clock Status
```

Logo lights state
```
Ready flash                =   xx == 0x06
Power and ready flash      =   xx == 0x05
Power flash                =   xx == 0x09
Power & ready on           =   xx == 0x0A
Power on                   =   xx == 0x02
Power & ready alternate    =   xx & 35 == 32
Power & ready salt error   =   xx & 28 == 16
Salt system reminder       =   xx == 0x16
```

Temperature string. The value encode the temperature set point and current temprature in ASCII encoding. The F indicates fahrenheit. For example:
```
" 92F102F" = 2039324631303246 (fahrenheit)
" 99F102F" = 2039394631303246 (fahrenheit)
"101F102F" = 3130314631303246 (fahrenheit)
"38.539.0" = 33382E3533392E30 (celsius)
"38.039.0" = 33382E3033392E30 (celsius)
```

Read FreshWater/ACE Salt Module Data (Polled)
```
<-- 01 1F 40 1E03
<-- 1F 01 80 1E030003FFFF00FF006800FF07FF0000B3100040
```

FreshWater/ACE Salt Module Data Decoding
```
1E03
00 - spa_usage (0 to 10)
03 - spa_size
FF - g3_sensor_data
FF - g3_sensor_status
00 - dosing_state
FF - ?
00 - g3_level2_errors
6800FF - ?
07 - salline_test (salinity test)
FF - g3_chlor_test_data (chlorine test)
00 - g3_ph_test_data (Ph)
00 - g3_clrmtr_test_data (colorimeter test)
B3100040 - ?
```

Freshwater Salt System - Set Power
```
 <-- 01 1F 40 1E0201XX00                                - XX is 0x00 (0) to 0x0A (10) power level
 <-- 1F 01 80 1E0206
 <-- 1F 01 40 1E03XX03FFFF00FF006800FF07FF0000B3100040  - XX is 0x00 (0) to 0x0A (10) power level
```

Freshwater Salt System - Test Start
```
 <-- 01 1F 40 1E02030400
 <-- 1F 01 80 1E0206
 <-- 1F 01 40 1E030003FFFF00FF006800FF07FF0000B3100040
```

Freshwater Salt System - Test Stop
```
 <-- 01 1F 40 1E02030000
 <-- 1F 01 80 1E0206
 <-- 1F 01 40 1E030003FFFF00FF006800FF07FF0000B3100040
```

Freshwater Salt System - Boost Start
```
 <-- 01 1F 40 1E02030800
 <-- 1F 01 80 1E0206
 <-- 1F 01 40 1E030003FFFF00FF006800FF07FF0000B3100040
```

Freshwater Salt System - Boost Stop
```
 <-- 01 1F 40 1E02030000
 <-- 1F 01 80 1E0206
 <-- 1F 01 40 1E030003FFFF00FF006800FF07FF0000B3100040
```

Get Versions
```
--> 01 1F 40 0100
<-- 1F 01 80 01005752342E30346465316345303032444B342E303006
```

Get Filter Settings
```
--> 01 1F 40 0241000000000000
<-- 1F 01 80 02413C001E0000
                 F1  F2  FL
Encoded as:
F1: Filter cycle 1 length in minutes (2 byte Little-Endian).
F2: Filter cycle 2 length in minutes (2 byte Little-Endian).
FL: Flags. 0x01 = Economy mode on (moon and star on Hot Spot panels), 0x02 = circulation flag.
The same values are in the 0256 long status response (Filter Time 1, Filter Time 2 and the flags byte that follows), which is where the component reads them. A read with flags 0x00 has not been tested on hardware.
Tested on a 2018 Hot Spot (1303401-2 REV.H, software 1.12T). The panel sets the lengths in steps of 30 minutes, 0 to 360.
```

Set Filter Cycle Lengths
```
--> 01 1F 40 02411E0000000080
<-- 1F 01 80 02411E00000000

Flags byte 0x80 writes F1 and F2, the economy flag is not changed. Both lengths are always written, so send the current value for the one you don't want to change.
```

Set Economy Mode
```
--> 01 1F 40 0241000000000041
<-- 1F 01 80 02410000000001

Flags byte 0x40 writes the economy flag from bit 0 (0x41 = on, 0x40 = off), the filter lengths are not changed.
Leave bit 1 (0x02) cleared when writing, its effect is not known.
```

Get Current Time
```
--> 01 1F 40 024C
<-- 1F 01 80 024C3431011400D40701
                 SSMMHHDDMMYYYY
Encoded as:
SS:MM:HH Seconds (0 to 59), Minutes (0 to 59), Hours (0 to 24).
DD:MM:YYYY Days (1 to 31), Month (0 to 11 with old_clock, otherwise 1 to 12), Year (2 byte Little-Endian).
```

Set Current Time
```
--> 01 1F 40 024C2C2B140405E807
<-- 1F 01 80 024C2C2B140405E80701

Same encoding as Get Current Time.
```

Command 0x0255 is just like command 0x0256 but shorter. Some information at the end is missing.
```
--> 01 1F 40 0255
<-- 1F 01 80 0255000800040000060400020622F21100201C201C201C84036054000000003130334617A3740006CC0A0061A5DD054500000000000000BBD30C0000000000000000005FB30F000200476CDD0500000000C2790A0020393546313032467800F800F800000000000000000000000000510000000000
```

Poll for audio module status
```
<-- 01 1F 40 1901
<-- 1F 01 80 190100190000000B0004010000
```

Audio module data is as follows
```
1F       - Destination Spa Connection Kit (0x1F).
01       - Source IQ2020 (0x01).
80       - Response (0x40 = Request, 0x80 = Response).
1901     - Command 0x1D07 Audio Module Status
00       - Power (0 = Off, 1 = On)
19       - Volume
00       - Treble
00       - Bass
00       - Balance
0B       - Subwoofer volume
00       - Play/pause status
04       - Source selection (2 = Wireless, 3 = Aux, 4 = Bluetooth)
01       - Wireless channel
00       - Radio signal strength
00       - Bluetooth pairing
```

Audio commands from and to the internet kit
```
01 1F 40 1900 030400        - Audio source Bluetooth
01 1F 40 1900 030300        - Audio source aux
01 1F 40 1900 030200        - Audio source wireless
01 1F 40 1900 040100        - Audio on
01 1F 40 1900 040000        - Audio off
01 1F 40 1900 01xx          - Set Volume
01 1F 40 1900 02xx          - Set Play/Pause/Next/Back
01 1F 40 1900 03xx          - Set Source
01 1F 40 1900 05xx          - Set Treble
01 1F 40 1900 06xx          - Set Base
01 1F 40 1900 07xx          - Set Balance
01 1F 40 1900 08xx          - Set Subwoofer
01 1F 40 1900 09xx          - Set Unknown ?
1F 01 80 1900 06            - Confirmation
```

Audio commands to the audio module
```
33 01 40 190001130B000800
               VVTTCCBBSS

VV = Volume (0x0F to 0x18)
TT = Treble (0xFB to 0x05)
CC = Bass (0xFB to 0x05)
BB = Balance (0xFB to 0x05)
SS = Subwoofer (0x00 to 0x0B)

33 01 40 1901 00            - Poll state
33 01 40 1901 01            - Audio Play
33 01 40 1901 02            - Audio Pause
33 01 40 1901 03            - Audio Next
33 01 40 1901 04            - Audio Previous
33 01 40 1903 02            - Audio source wireless (TV)
33 01 40 1903 03            - Audio source aux
33 01 40 1903 04            - Audio source Bluetooth
33 01 40 1906 00            - Poll song name
33 01 40 1907 00            - Poll artist name
01 33 80 1901 00190000000B0004010000 - Confirm with state
```

Return song/artist name
```
01 33 80 1906 xxxx          - ASCII song title, 20 chars max
01 33 80 1907 xxxx          - ASCII artist name, 20 chars max
```

Poll for heat pump status
```
01 1F 40 1D07 FF
1F 01 80 1D07 0101
```

Heat pump data is as follows
```
1F        - Destination Spa Connection Kit (0x1F).
01        - Source IQ2020 (0x01).
80        - Response (0x40 = Request, 0x80 = Response).
1D07      - Command 0x1D07 Heat Pump Status
01        - Heat pump current mode setting
01        - Heat pump current compressor state
```

See the [Coolzone](#coolzone) section below for the full list of modes and
compressor states.

IQ2020 Reboot Command
```
01 1F 40 0273 3487E5
```
Older boards that refuse `0256` may refuse this command too. Board 1315101 Rev A answers `0001` and does not restart.

# Older boards: reading value by value

The IQ2020 board of a 2012 Hot Spring Sovereign (main board 1315101 Rev A, version reply `0109070000`) refuses both status requests:

```
01 1F 40 0256
1F 01 80 0001         <-- Refused, same for 0255, for every other request in 0x02xx and for the reboot command 0273 3487E5
```

It does answer requests in `0x01xx` and `0x0Bxx` that carry no argument. A request without an argument only reads. All 512 were sent to a running tub, 43 of them got an answer and none changed anything. The first two requests of every other group, `XX00` and `XX01`, were refused as well, and so were `1901`, `1D07` and `1E03`. The owner of the second tub (see below) sent all 65,536 and only got answers from the same two groups.

```
01 1F 40 0B2F         <-- Request, only the two command bytes
1F 01 80 0B2F 3337354333373043
```

Status, `0101`
```
1F 01 80 0101 0000FFLLHH

FF = Flags: 0x01 = Temp Lock, 0x02 = Spa Lock, 0x04 = Jets 1 full, 0x10 = Clean Cycle, 0x20 = Summer Timer
LL = Upper 4 bits are the main light level (0 to 5), lower 4 bits were always 4
HH = Heater: 0x00 = Off, 0x05 = On, 0x02 and 0x04 are seen for a second or so while it switches
```
`FF` and `LL` look like the two flag bytes at the start of the `0256` status. There, `FF` also has 0x08 for Jets 2 full. That was not seen here, the tub has one pump with one speed.

Temperatures, in ASCII and in tenths of a degree
```
1F 01 80 0B2F 3337354333373043    "375C370C" = set point 37.5, water 37.0
1F 01 80 0B11 33383543            "385C"     = heater outlet 38.5
```
Both tubs were set to Celsius. In Fahrenheit the text is probably the same as in newer boards, like "101F102F". Not tested.

Set point, one step of 0.5 up (`0109FF01`) or down (`0109FFFF`). The reply `0109` has no data, so read `0B2F` again to see if it moved.

All replies that were seen. The numbers from `0B11` to `0B2F` are in the same order as the fields of the `0256` status, which is how most of them were identified. A scan of another 2012 Sovereign, posted in [issue #13](https://github.com/Ylianst/ESP-IQ2020/issues/13), shows the same registers. Where the unknown values differ, the ones from that tub are in brackets.
```
0100 - Version in digits, 0109070000 is v1.97
0101 - Status, see above
0104 - Unknown, always 0020
0105 - Ready light, 00 = off, 01 = on
0109 - Change temperature, empty reply
0110 - Unknown, 04
0111 - Unknown, 0D [2D]
0112 - Unknown, 0D [2D]
0113 - Unknown, 6F
0114 - Unknown, FF
0115 - Timeouts in seconds, 5 x 16 bit Little-Endian: 7200, 7200, 7200, 3600, 21600. Probably jets 1 to 3, blower and lights.
0117 - Unknown, 000000
0180 - Unknown, 8 x FF
0B01 - 27 bytes and a checksum (0xFF minus the sum), looks like stored settings: 08000401000202000300...EB [00000100000001000100...FC]
0B02 - Jets 1, 00 = off, 01 = medium (only seen on the other tub), 02 = full
0B03 - Jets 2, always 00 on both tubs
0B04 - Jets 3, always 00 on both tubs
0B07 - Blower, always 00 on both tubs
0B0B - Unknown, 01
0B0C - Unknown, 01
0B11 - Heater outlet temperature, ASCII
0B18 - Heater total runtime (*)
0B19 - Jets 1 total runtime (*)
0B1A - Lifetime runtime (*)
0B1B - Position of the power on counter, but it reads 1 on both tubs and stayed at 1 after a power cycle
0B1C - Summer timer
0B1D - Spa lock
0B1E - Temperature lock
0B1F - Clean cycle
0B20 - 01 after the memory button recalled the lights, 00 after everything was switched off
0B21 - Position of jets 2 total runtime, 0 on this tub
0B22 - Position of jets 3 total runtime, 0 on this tub
0B23 - Position of blower total runtime, 0 on this tub
0B24 - Position of lights total runtime. Did not move while the lights on the external module were used.
0B25 - 01 = normal, 03 = clean cycle running
0B27 - Unknown, 00
0B29 - 32 bit value and a checksum (0xFF minus the sum), 220 on this tub: DC0000000023 [DF0000000020]
0B2A - Circulation pump runtime (*)
0B2B - Position of jets 1 low runtime, 0 on this tub
0B2C - Position of jets 2 low runtime, 0 on this tub
0B2D - Unknown, counts seconds together with the circulation pump
0B2E - Unknown, 0B000000 [00000000]
0B2F - Set point and water temperature, ASCII. The list ends here. In the `0256` status, voltage, current, power, filter times, PCB temperature and clock come next.

(*) 32 bit Little-Endian, in seconds. Compared with a metering plug over 14.5 hours.
```

The lights on this tub are on a separate module at address `0x20`. The usual `1702` light command to the IQ2020 has no effect, but the module can be addressed directly, the same way the IQ2020 does it:
```
20 01 40 1701NNAA       <-- Level
01 20 80 1701AABBCCDD   <-- Level of the 4 zones, 0 to 5
20 01 40 17020400       <-- Is a cycle running?
01 20 80 1702AABBCCDD   <-- 1 for every zone with a running cycle
20 01 40 1703NNAA       <-- Speed of the cycle
01 20 80 1703AABBCCDD   <-- Speed of the 4 zones, 0 = no cycle running, 1 = slow, 2 = normal, 3 = fast
20 01 40 1705NNAA       <-- Color
01 20 80 1705AABBCCDD   <-- Color of the 4 zones, 0 = cycle off, 1 to 7 = colors, 8 = cycle

NN = Zone 0 to 3, 4 for all zones
AA = Action, 00 = only read
     Level: 02 = lower, 03 = higher, 12 = off, 13 = on
     Speed: 06 = slower, 07 = faster
     Color: 04 = previous, 05 = next, the 9 positions form a ring
```
Slower at speed 1 stops the cycle, the color stays 8. Faster on a zone without a cycle sets its color to 8 and starts the cycle at speed 2. A request without zone and action, like `20 1F 40 1703`, reads all zones as well.

When somebody uses the panel, the IQ2020 also sends `170400` (reply `170401`), `2001` (reply `2001301208`) and `200204` (reply `200204`) to the module. Their meaning is not known.

See [Older IQ2020 boards](older-boards.md) for the configuration that uses all of this.

# Coolzone

The Coolzone is an optional heat pump that can be attached to the hot tub. In
addition to heating the water, it can also actively cool it, which makes it
useful in warm climates. On the RS485 bus the Coolzone module uses address
`0x21`, but the mode is read and controlled by the IQ2020 controller through the
Spa Connection Kit (`0x1F`) using command `0x1D07`.

All Coolzone commands and responses use the `0x1D07` command. Requests are sent
from the Spa Connection Kit (`0x1F`) to the IQ2020 controller (`0x01`) and the
controller replies back to `0x1F`.

Every response is two data bytes following the command:

```
1F 01 80 1D07 aabb

aa = Current heat pump mode
bb = Current compressor state
```

The `aa` mode byte can be one of the following five values:

```
0x00 - Heat w/Boost
0x01 - Heat Saver
0x02 - Chill
0x03 - Auto w/Boost
0x04 - Auto Saver
```

The `/Boost` modes (Heat w/Boost and Auto w/Boost) are modes where the
controller is allowed to use the hot tub's induction heating in addition to the
heat pump. This heats the water faster at the cost of using more power. The
non-boost modes (Heat Saver, Chill and Auto Saver) rely on the heat pump alone.


The `bb` compressor state byte indicates what the compressor is currently doing.
The compressor can be idle, or run in either direction to heat or cool the
water:

```
0x00 - Off (assumed, not yet observed in captures)
0x01 - Standby
0x02 - Heating
0x04 - Cooling
```

If the response is `1F 01 80 1D07 FFFF` (both bytes `0xFF`), the Coolzone heat
pump is not installed.

To poll the current mode and compressor state, send the mode byte `0xFF`:

```
01 1F 40 1D07 FF      <-- Request current state
1F 01 80 1D07 0101    <-- Response: mode 0x01 (Heat Saver), compressor 0x01 (Standby)
```

To set a mode, send the desired mode byte followed by `0x00`. The controller
responds with the new mode and the current compressor state.

Heat w/Boost
```
01 1F 40 1D07 0000    <-- Set mode 0x00 (Heat w/Boost)
1F 01 80 1D07 0001    <-- Response: mode 0x00, compressor 0x01 (Standby)
```

Heat Saver
```
01 1F 40 1D07 0100    <-- Set mode 0x01 (Heat Saver)
1F 01 80 1D07 0104    <-- Response: mode 0x01, compressor 0x04 (Cooling)
```

Chill
```
01 1F 40 1D07 0200    <-- Set mode 0x02 (Chill)
1F 01 80 1D07 0204    <-- Response: mode 0x02, compressor 0x04 (Cooling)
```

Auto w/Boost
```
01 1F 40 1D07 0300    <-- Set mode 0x03 (Auto w/Boost)
1F 01 80 1D07 0304    <-- Response: mode 0x03, compressor 0x04 (Cooling)
```

Auto Saver
```
01 1F 40 1D07 0400    <-- Set mode 0x04 (Auto Saver)
1F 01 80 1D07 0404    <-- Response: mode 0x04, compressor 0x04 (Cooling)
```

## Runtime units and RTC precision

The existing runtime entities retain their historical seconds metadata and raw
values. Some older controllers increment about every 0.3 seconds per raw count;
see [#93](https://github.com/Ylianst/ESP-IQ2020/issues/93) and
[#116](https://github.com/Ylianst/ESP-IQ2020/issues/116). Confirm a controller's rate
with timed raw deltas before configuring a conversion. Do not scale IQ hours using
an equipment-runtime factor.

`old_clock: false` uses months 1–12; `true` uses 0–11. Verify the actual controller
instead of inferring it from spa year alone. `rtc_datetime` is local wall-clock
text without an offset. `rtc_timestamp` uses the ESP's local timezone conversion,
but ESPHome numeric sensors store float32: present-day Unix epochs have 128-second
spacing. Casting to double before publishing cannot restore this precision. Use
RTC text/raw bytes and an independently recorded timezone for second-level clock
comparisons. No clock convention or runtime scale is changed by these fixes.
