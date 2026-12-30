"""Run the direct mode for older boards against frames captured on a 2012 Hot Spring Sovereign."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from test_controls import ROOT, method

METHODS = ("setTempAction", "directClimate", "directTemps", "directQueue", "directProcessQueue", "directPoll",
           "directStepIntensity", "directStepColor", "directStepSpeed", "directLightsReply")


def harness(component):
    source = (component / "iq2020.cpp").read_text(encoding="utf-8-sig")
    header = (component / "iq2020.h").read_text(encoding="utf-8-sig")
    parse_start = source.index("\t\tif (status_reads_ && (cmdlen == 9)")
    parse_end = source.index("\t\tif ((cmdlen == 9) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x1D))", parse_start)
    version_start = source.index("\t\tif ((cmdlen > 10) && (processingBuffer[5] == 0x01) && (processingBuffer[6] == 0x00))")
    version_end = source.index("\n\t\t}\n", version_start) + 5
    speed_start = source.index("\t\t// Confirmation that a Jets command was received")
    speed_end = source.index("\t\tif ((cmdlen == 28)", speed_start)
    code = r'''
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>
#define ESP_LOGD(...)
#define ESP_LOGW(...)
#define USE_SENSOR
#define USE_IQ2020_SELECT
#define USE_IQ2020_NUMBER
unsigned long clock_ms = 10000;
unsigned long millis() { return clock_ms; }
namespace esphome { float celsius_to_fahrenheit(float c) { return c * 1.8f + 32; } }
namespace esphome { namespace sensor { struct Sensor { float value = -1; int count = 0; void publish_state(float v) { value = v; count++; } }; } }
using esphome::sensor::Sensor;
struct Climate {
    float target = 0, current = 0; int action = -1; char unit = 0;
    void updateTempsC(float t, float c, int a) { target = t; current = c; action = a; unit = 'C'; }
    void updateTempsF(float t, float c, int a) { target = t; current = c; action = a; unit = 'F'; }
};
Climate climate_stub;
Climate *g_iq2020_climate = &climate_stub;
struct Select {};
Select select_stub;
int readCounter(unsigned char* data, int offset) { return (data[offset]) + (data[offset + 1] << 8) + (data[offset + 2] << 16) + (data[offset + 3] << 24); }
void require(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
'''
    code += "\n".join(re.findall(r"^#define .+$", header, flags=re.M)) + r'''
Select *g_iq2020_select[SELECTCOUNT] = { nullptr, &select_stub, &select_stub, &select_stub, &select_stub, &select_stub };
struct Fan {};
Fan fan_stub;
Fan *g_iq2020_fan[FANCOUNT] = { &fan_stub };
class IQ2020Component {
public:
'''
    # The direct mode members come from the real header, so the test cannot drift from it.
    first = header.index("\t// Direct mode (older boards): read")
    code += header[first:header.index("\tIQ2020Component() = default;", first)]
    second = header.index("\t// Direct mode for older boards: the lights module")
    code += header[second:header.index("\n};", second)] + "\n"
    code += r'''
    bool temp_celsius = false;
    int temp_action = NOT_SET, pending_temp_retry = 0, cmdlen = 0;
    float target_temp = NOT_SET, current_temp = NOT_SET, outlet_temp = NOT_SET, pending_temp = NOT_SET, pending_temp_cmd = NOT_SET;
    int switch_state[SWITCHCOUNT] = {}, switch_pending[SWITCHCOUNT] = {};
    int number_state[NUMBERCOUNT] = {}, number_pending[NUMBERCOUNT] = {};
    int select_state[SELECTCOUNT] = {}, select_pending[SELECTCOUNT] = {};
    Sensor target, current, outlet, target_f, current_f, outlet_f, heater, jets, life, pump, unused;
    Sensor *target_f_temp_sensor_ = &target_f, *current_f_temp_sensor_ = &current_f, *outlet_f_temp_sensor_ = &outlet_f;
    Sensor *target_c_temp_sensor_ = &target, *current_c_temp_sensor_ = &current, *outlet_c_temp_sensor_ = &outlet;
    Sensor *heater_total_runtime_sensor_ = &heater, *jets1_total_runtime_sensor_ = &jets;
    Sensor *lifetime_runtime_sensor_ = &life, *circ_pump_total_runtime_sensor_ = &pump;
    Sensor *power_on_counter_sensor_ = nullptr, *jets2_total_runtime_sensor_ = nullptr, *jets3_total_runtime_sensor_ = nullptr, *lights_total_runtime_sensor_ = nullptr;
    Sensor *jet1_low_total_runtime_sensor_ = nullptr, *jet2_low_total_runtime_sensor_ = nullptr;
    Sensor *lights_intensity_underwater_sensor_ = &unused, *lights_intensity_bartop_sensor_ = &unused, *lights_intensity_pillow_sensor_ = &unused, *lights_intensity_exterior_sensor_ = &unused;
    Sensor *lights_color_underwater_sensor_ = &unused, *lights_color_bartop_sensor_ = &unused, *lights_color_pillow_sensor_ = &unused, *lights_color_exterior_sensor_ = &unused;
    Sensor *lights_main_loop_speed_sensor_ = &unused;
    unsigned char processingBuffer[256] = {};
    std::vector<std::vector<unsigned char>> sent;
    // Simulated tub
    float tub_target = 37.5f, tub_water = 37.0f;
    bool tub_locked = false, tub_fahrenheit = false;
    std::vector<std::vector<unsigned char>> replies; // Delivered on the next tick, a reply never arrives inside the send
    unsigned char tub_light[4] = {}, tub_color[4] = {1, 1, 1, 1}, tub_speed[4] = {}; // Lights module, behaves like the real one
    bool tub_lights_stuck = false;
    int climateActionCode() { return temp_action; }
    void setSwitchState(unsigned int id, int value) { switch_state[id] = value; }
    void setNumberState(unsigned int id, int value) { number_state[id] = value; }
    void setSelectState(unsigned int id, int value) { select_state[id] = value; }
    std::string versionstr;
    bool version_polling_done = false;
    void pollState() {}
    void setTempAction(float newtemp);
    void parse();
    void frame(const std::vector<unsigned char>& f) {
        memset(processingBuffer, 0, sizeof(processingBuffer));
        memcpy(processingBuffer, f.data(), f.size());
        cmdlen = (int)f.size();
        if (processingBuffer[2] == 0x20) directLightsReply(processingBuffer[6], processingBuffer + 7); else parse();
    }
    static std::vector<unsigned char> make(unsigned char dst, unsigned char src, const std::vector<unsigned char>& data) {
        std::vector<unsigned char> f = { 0x1C, dst, src, (unsigned char)data.size(), 0x80 };
        f.insert(f.end(), data.begin(), data.end());
        int sum = 0; for (size_t i = 1; i < f.size(); i++) sum += f[i];
        f.push_back((unsigned char)((sum & 0xFF) ^ 0xFF));
        return f;
    }
    void text(std::vector<unsigned char>& d, float v) { char t[8]; if (tub_fahrenheit) snprintf(t, sizeof(t), "%3dF", (int)v); else snprintf(t, sizeof(t), "%03dC", (int)std::lround(v * 10)); d.insert(d.end(), t, t + 4); }
    void sendIQ2020Command(unsigned char dst, unsigned char, unsigned char, unsigned char *data, int len) {
        std::vector<unsigned char> cmd(data, data + len); sent.push_back(cmd);
        std::vector<unsigned char> reply;
        if (dst == 0x01 && cmd[0] == 0x01 && cmd[1] == 0x09) { float step = tub_fahrenheit ? 1.0f : 0.5f; if (!tub_locked) tub_target += (cmd[3] == 0x01) ? step : -step; return; }
        if (dst == 0x01 && cmd[0] == 0x0B && cmd[1] == 0x2F) { reply = { 0x0B, 0x2F }; text(reply, tub_target); text(reply, tub_water); replies.push_back(make(0x1F, 0x01, reply)); }
        if (dst == 0x20) {
            if (cmd[2] < 4 && cmd[1] == 0x01) { auto& l = tub_light[cmd[2]]; if (cmd[3] == 0x03 && l < 5) l++; if (cmd[3] == 0x02 && l > 0) l--; if (cmd[3] == 0x12) l = 0; }
            if (cmd[2] < 4 && cmd[1] == 0x05 && cmd[3] != 0x00 && !tub_lights_stuck) {
                auto& c = tub_color[cmd[2]];
                if (cmd[3] == 0x05) c = (c >= 8) ? 0 : c + 1;
                if (cmd[3] == 0x04) c = (c == 0) ? 8 : c - 1;
                tub_speed[cmd[2]] = (c == 8) ? 2 : 0; // The cycle starts at normal speed
            }
            if (cmd[2] < 4 && cmd[1] == 0x03 && !tub_lights_stuck) {
                auto& v = tub_speed[cmd[2]];
                if (cmd[3] == 0x07) { if (v == 0) { v = 2; tub_color[cmd[2]] = 8; } else if (v < 3) v++; }
                if (cmd[3] == 0x06 && v > 0) v--; // The color stays 8 when the cycle stops
            }
            auto *v = (cmd[1] == 0x01) ? tub_light : (cmd[1] == 0x03) ? tub_speed : tub_color;
            replies.push_back(make(0x01, 0x20, { 0x17, cmd[1], v[0], v[1], v[2], v[3] }));
        }
    }
    void run(int ms) {
        for (int i = 0; i < ms; i += 10) {
            clock_ms += 10;
            auto pending = replies; replies.clear();
            for (auto& f : pending) frame(f);
            directProcessQueue();
        }
    }
    int count(unsigned char a, unsigned char b) const { int n = 0; for (auto& c : sent) if (c[0] == a && c[1] == b) n++; return n; }
};
'''
    for name in METHODS:
        code += method(source, "void IQ2020Component::" + name + "(") + "\n"
    code += method(source, "esphome::sensor::Sensor *IQ2020Component::directCounterSensor(") + "\n"
    code += "void IQ2020Component::parse() {\n" + source[parse_start:parse_end] + source[speed_start:speed_end] + source[version_start:version_end] + "\n}\n"
    code += r'''
typedef std::vector<unsigned char> F;
void status() { // 0101 replies, captured while the owner pressed the panel buttons
    IQ2020Component c; c.status_reads_ = true;
    c.frame({0x1C,0x1F,0x01,0x07,0x80,0x01,0x01,0x00,0x00,0x00,0x04,0x05,0x4D});
    require(c.temp_action == 1, "Heater should be on");
    c.frame({0x1C,0x1F,0x01,0x07,0x80,0x01,0x01,0x00,0x00,0x00,0x54,0x05,0xFD});
    require(!c.switch_state[SWITCH_SPALOCK] && !c.switch_state[SWITCH_JETS1], "Light level must not be read as a flag");
    c.frame(c.make(0x1F, 0x01, {0x01,0x01,0x00,0x00,0x14,0x04,0x00}));
    require(c.switch_state[SWITCH_CLEANCYCLE] && c.switch_state[SWITCH_JETS1] && c.temp_action == 0, "Clean cycle with jets, heater off");
    c.frame(c.make(0x1F, 0x01, {0x01,0x01,0x00,0x00,0x01,0x04,0x05}));
    require(c.switch_state[SWITCH_TEMPLOCK] && !c.switch_state[SWITCH_SPALOCK] && !c.switch_state[SWITCH_CLEANCYCLE], "Temperature lock");
    c.frame(c.make(0x1F, 0x01, {0x01,0x01,0x00,0x00,0x02,0x04,0x05}));
    require(c.switch_state[SWITCH_SPALOCK] && !c.switch_state[SWITCH_TEMPLOCK], "Spa lock");
    c.frame(c.make(0x1F, 0x01, {0x01,0x01,0x00,0x00,0x20,0x04,0x00}));
    require(c.switch_state[SWITCH_SUMMERTIMER] && !c.switch_state[SWITCH_SPALOCK], "Summer timer");
}
void jets() { // 0B02 reported 0 and 2 on the first tub, 0 to 2 on the second one. The other three always reported 0.
    IQ2020Component c; c.status_reads_ = true;
    auto status = [&](unsigned char flags) { c.frame(c.make(0x1F, 0x01, {0x01,0x01,0x00,0x00,flags,0x04,0x00})); };
    auto speed = [&](unsigned char reg, unsigned char value) { c.frame(c.make(0x1F, 0x01, {0x0B,reg,value})); };
    status(0x04); require(c.switch_state[SWITCH_JETS1] == 2, "Full speed comes from the status");
    status(0x00); require(c.switch_state[SWITCH_JETS1] == 0, "Off comes from the status");
    speed(0x02, 1); status(0x00); require(c.switch_state[SWITCH_JETS1] == 1, "Medium speed is not a flag, the status must not clear it");
    speed(0x02, 0); status(0x00); require(c.switch_state[SWITCH_JETS1] == 0, "0B02 ends medium speed");
    speed(0x03, 1); speed(0x04, 2); speed(0x07, 1); status(0x00);
    require(c.switch_state[SWITCH_JETS1] == 0 && c.switch_state[SWITCH_JETS2] == 1 && c.switch_state[SWITCH_JETS3] == 2 && c.switch_state[SWITCH_BLOWER] == 1, "Jets 2, jets 3 and blower have their own register");
    require(!c.switch_state[SWITCH_SALT_BOOST], "The blower is not the salt boost");
}
void fahrenheit() { // Not captured on an older board, the text has the format that newer boards use
    IQ2020Component c; c.status_reads_ = true;
    c.frame(c.make(0x1F, 0x01, {0x0B,0x2F,'1','0','1','F','1','0','2','F'}));
    require(c.target_f.value == 101 && c.current_f.value == 102 && c.target.count == 0 && c.current.count == 0, "Set point 101, water 102");
    require(climate_stub.unit == 'F' && climate_stub.target == 101 && climate_stub.current == 102, "The climate entity gets Fahrenheit");
    c.frame(c.make(0x1F, 0x01, {0x0B,0x11,'1','0','3','F'}));
    require(c.outlet_f.value == 103 && c.outlet.count == 0, "Heater outlet 103");
    c.tub_fahrenheit = true; c.tub_target = 101; c.tub_water = 102;
    c.setTempAction(36.7f); c.run(15000); // The climate entity always asks in Celsius, 36.7 is 98
    require(c.tub_target == 98 && c.count(0x01, 0x09) == 3 && c.target_f.value == 98 && c.direct_goal == NOT_SET, "Three confirmed steps of one degree, also below 100");
    c.setTempAction(20.0f); c.run(60000); require(c.tub_target == 80, "Lowest set point is 80");
    c.setTempAction(45.0f); c.run(60000); require(c.tub_target == 104, "Highest set point is 104");
    c.setTempAction(30.0f); c.run(1500);
    c.frame(c.make(0x1F, 0x01, {0x0B,0x2F,'3','7','5','C','3','7','0','C'}));
    require(c.target.value == 37.5f && c.direct_goal == NOT_SET, "A pending change is dropped when the unit changes");
}
void temperatures() {
    IQ2020Component c; c.status_reads_ = true;
    c.frame(c.make(0x1F, 0x01, {0x0B,0x2F,0x33,0x37,0x35,0x43,0x33,0x37,0x30,0x43}));
    require(c.target.value == 37.5f && c.current.value == 37.0f, "Set point 37.5, water 37.0");
    c.frame(c.make(0x1F, 0x01, {0x0B,0x11,0x33,0x38,0x35,0x43}));
    require(c.outlet.value == 38.5f && c.heater.count == 0, "Heater outlet 38.5, not a counter");
}
void counters() { // Read on the tub, checked against a metering plug
    IQ2020Component c; c.status_reads_ = true;
    c.frame(c.make(0x1F, 0x01, {0x0B,0x18,0x2D,0x1C,0xB3,0x02}));
    c.frame(c.make(0x1F, 0x01, {0x0B,0x19,0xC5,0xC0,0x0C,0x00}));
    c.frame(c.make(0x1F, 0x01, {0x0B,0x1A,0xDB,0x24,0x0C,0x18}));
    c.frame(c.make(0x1F, 0x01, {0x0B,0x2A,0x8B,0xA9,0xDA,0x17}));
    require(c.heater.value == (float)45292589 && c.jets.value == (float)835781, "Heater and jets runtime");
    require(c.life.value == (float)403449051 && c.pump.value == (float)400206219, "Lifetime and circulation pump runtime");
    c.frame(c.make(0x1F, 0x01, {0x0B,0x21,0x10,0x0E,0x00,0x00}));
    require(c.jets.count == 1 && c.heater.count == 1, "Counters without a sensor are ignored");
}
void other_counters() { // Not captured on a tub with these parts, only the place in the list is known
    IQ2020Component c; c.status_reads_ = true;
    Sensor power, jets2, jets3, light, low1, low2;
    c.power_on_counter_sensor_ = &power; c.jets2_total_runtime_sensor_ = &jets2; c.jets3_total_runtime_sensor_ = &jets3;
    c.lights_total_runtime_sensor_ = &light; c.jet1_low_total_runtime_sensor_ = &low1; c.jet2_low_total_runtime_sensor_ = &low2;
    const unsigned char registers[] = { 0x1B, 0x21, 0x22, 0x24, 0x2B, 0x2C };
    for (unsigned char i = 0; i < 6; i++) c.frame(c.make(0x1F, 0x01, {0x0B, registers[i], (unsigned char)(i + 1), 0x01, 0x00, 0x00}));
    require(power.value == 257 && jets2.value == 258 && jets3.value == 259 && light.value == 260 && low1.value == 261 && low2.value == 262, "Every register has its own sensor");
    for (int i = 0; i < 60; i++) { c.directPoll(); c.run(1000); }
    for (unsigned char reg : { 0x18, 0x19, 0x1A, 0x2A, 0x1B, 0x21, 0x22, 0x24, 0x2B, 0x2C }) require(c.count(0x0B, reg) == 1, "All ten are read once right after the start");
}
void second_tub() { // Another 2012 Sovereign, replies posted by its owner in issue #13
    IQ2020Component c; c.status_reads_ = true;
    c.frame(c.make(0x1F, 0x01, {0x01,0x00,0x01,0x09,0x07,0x00,0x00}));
    require(c.versionstr == "1.97", "Version in digits");
    c.frame(c.make(0x1F, 0x01, {0x01,0x01,0x00,0x00,0x03,0x04,0x00}));
    require(c.switch_state[SWITCH_TEMPLOCK] && c.switch_state[SWITCH_SPALOCK] && !c.switch_state[SWITCH_JETS1] && c.temp_action == 0, "Both locks on, 0B1D and 0B1E were 01 as well");
    c.frame(c.make(0x1F, 0x01, {0x0B,0x2F,0x33,0x36,0x30,0x43,0x33,0x36,0x35,0x43}));
    require(c.target.value == 36.0f && c.current.value == 36.5f, "Set point 36.0, water 36.5");
    c.frame(c.make(0x1F, 0x01, {0x0B,0x11,0x33,0x36,0x30,0x43}));
    require(c.outlet.value == 36.0f, "Heater outlet 36.0");
    c.frame(c.make(0x1F, 0x01, {0x0B,0x18,0x62,0x7F,0xF7,0x03}));
    c.frame(c.make(0x1F, 0x01, {0x0B,0x1A,0x80,0xE8,0x43,0x16}));
    require(c.heater.value == (float)66551650 && c.life.value == (float)373549184, "Heater 18487 hours, lifetime 11.8 years");
}
void setpoint() {
    IQ2020Component c; c.status_reads_ = true;
    c.setTempAction(36.0f);
    require(c.sent.empty() && c.direct_goal == NOT_SET, "Ignored while the set point is unknown");
    c.frame(c.make(0x1F, 0x01, {0x0B,0x2F,0x33,0x37,0x35,0x43,0x33,0x37,0x30,0x43}));
    c.setTempAction(36.0f); c.run(15000);
    require(c.tub_target == 36.0f && c.count(0x01, 0x09) == 3 && c.direct_goal == NOT_SET, "Three confirmed steps down");
    c.setTempAction(20.0f); c.run(60000);
    require(c.tub_target == 26.5f, "Lowest set point is 26.5");
    c.setTempAction(45.0f); c.run(60000);
    require(c.tub_target == 40.0f, "Highest set point is 40");
}
void locked() {
    IQ2020Component c; c.status_reads_ = true; c.tub_locked = true;
    c.frame(c.make(0x1F, 0x01, {0x0B,0x2F,0x33,0x37,0x35,0x43,0x33,0x37,0x30,0x43}));
    c.setTempAction(38.5f); c.run(60000);
    require(c.count(0x01, 0x09) == 3 && c.direct_goal == NOT_SET, "Gives up after three steps without effect");
}
void lights() {
    IQ2020Component c; c.module_lights_ = true;
    c.dl_int_target[1] = 3; c.dl_int_steps[1] = 8; c.directQueue(0x20, 0x01, 0x17, 0x01, 0x04, 0x00); c.run(5000);
    require(c.tub_light[1] == 3 && c.tub_light[0] == 0 && c.number_state[NUMBER_LIGHTS2_INTENSITY] == 3, "Zone 1 to level 3");
    c.dl_col_target[2] = 0; c.dl_col_steps[2] = 10; c.directQueue(0x20, 0x01, 0x17, 0x05, 0x04, 0x00); c.run(5000);
    require(c.tub_color[2] == 0 && c.select_state[SELECT_LIGHTS3_COLOR] == 9, "Cycle off is raw 0 and option 9");
}
void color_way() {
    IQ2020Component c; c.module_lights_ = true;
    auto go = [&](int target) { c.sent.clear(); c.dl_col_target[0] = target; c.dl_col_steps[0] = 10; c.directQueue(0x20, 0x01, 0x17, 0x05, 0x04, 0x00); c.run(5000); };
    auto steps = [&](int action) { int n = 0; for (auto& s : c.sent) if (s[1] == 0x05 && s[2] == 0 && s[3] == action) n++; return n; };
    go(7); require(c.tub_color[0] == 7 && steps(0x04) == 3 && steps(0x05) == 0, "Blue to magenta: three steps back, through cycle off and cycle");
    go(2); require(c.tub_color[0] == 2 && steps(0x05) == 4 && steps(0x04) == 0, "Magenta to cyan: four steps ahead");
    c.tub_lights_stuck = true; c.select_state[SELECT_LIGHTS1_COLOR] = 2;
    go(4); require(c.select_state[SELECT_LIGHTS1_COLOR] == 2 && c.dl_col_target[0] == -1 && steps(0x05) == 10, "Gives up and reports the real color");
}
void speed() {
    IQ2020Component c; c.module_lights_ = true;
    auto go = [&](int target) { c.sent.clear(); c.dl_spd_target = target; c.dl_spd_steps = 14; c.directQueue(0x20, 0x01, 0x17, 0x03, 0x04, 0x00); c.run(5000); };
    go(3); require(c.tub_speed[0] == 3 && c.tub_color[0] == 8 && c.tub_speed[1] == 0, "Without a cycle the first zone starts and goes to fast");
    require(c.select_state[SELECT_LIGHTS_CYCLE_SPEED] == 3, "Fast is reported");
    c.tub_color[2] = 8; c.tub_speed[2] = 2;
    go(1); require(c.tub_speed[0] == 1 && c.tub_speed[2] == 1 && c.tub_speed[1] == 0 && c.tub_speed[3] == 0, "All running zones follow, the others stay as they are");
    go(0); require(c.tub_speed[0] == 0 && c.tub_speed[2] == 0 && c.tub_color[0] == 8 && c.select_state[SELECT_LIGHTS_CYCLE_SPEED] == 0, "Off stops the cycles");
    c.sent.clear(); c.dl_spd_target = 0; c.dl_spd_steps = 14; c.directQueue(0x20, 0x01, 0x17, 0x03, 0x04, 0x00); c.run(2000);
    require(c.sent.size() == 1, "Off while nothing runs changes nothing");
}
void polling() {
    IQ2020Component c; c.status_reads_ = true; c.module_lights_ = true;
    for (int i = 0; i < 60; i++) { c.directPoll(); c.run(1000); }
    require(c.count(0x02, 0x55) + c.count(0x02, 0x56) == 0, "Rejected status requests are never sent");
    require(c.count(0x01, 0x01) >= 50, "Status is read about every second");
    require(c.count(0x0B, 0x18) == 1 && c.count(0x0B, 0x19) == 1 && c.count(0x0B, 0x1A) == 1 && c.count(0x0B, 0x2A) == 1, "Every counter once right after the start");
    require(c.count(0x0B, 0x02) >= 10 && c.count(0x0B, 0x03) + c.count(0x0B, 0x04) + c.count(0x0B, 0x07) == 0, "Only fans that are configured are read");
    require(c.sent.size() <= 150, "Not much more than two requests per second");
    for (int i = 0; i < 240; i++) { c.directPoll(); c.run(1000); }
    require(c.count(0x0B, 0x18) + c.count(0x0B, 0x19) + c.count(0x0B, 0x1A) + c.count(0x0B, 0x2A) <= 9, "After that one counter per minute");
    require(c.count(0x0B, 0x18) == 2, "The heater counter is refreshed");
    for (auto& cmd : c.sent) if (cmd[0] == 0x0B) require(cmd.size() == 2, "0x0B reads carry no argument, so they cannot change anything");
    require(c.count(0x0B, 0x1B) + c.count(0x0B, 0x21) + c.count(0x0B, 0x22) + c.count(0x0B, 0x24) + c.count(0x0B, 0x2B) + c.count(0x0B, 0x2C) == 0, "Counters without a sensor are not read");
}
int main(int argc, char **argv) {
    std::string name = argc > 1 ? argv[1] : "";
    try {
        if (name == "status") status(); else if (name == "temperatures") temperatures(); else if (name == "counters") counters();
        else if (name == "setpoint") setpoint(); else if (name == "locked") locked(); else if (name == "lights") lights();
        else if (name == "polling") polling(); else if (name == "second_tub") second_tub();
        else if (name == "color_way") color_way(); else if (name == "speed") speed();
        else if (name == "jets") jets(); else if (name == "other_counters") other_counters(); else if (name == "fahrenheit") fahrenheit(); else return 2;
    } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
    return 0;
}
'''
    return code


class DirectModeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(prefix="iq2020-direct-")
        cls.addClassCleanup(cls.work.cleanup)
        compiler = next((shutil.which(name) for name in ("clang++", "g++", "cl") if shutil.which(name)), None)
        if compiler is None:
            raise RuntimeError("Native direct mode tests require Clang, GCC, or an initialized MSVC developer shell.")
        cls.executables = []
        for component in ("iq2020", "iq2020-dev"):
            path = Path(cls.work.name) / (component + ".cpp")
            path.write_text(harness(ROOT / "components" / component), encoding="utf-8")
            exe = path.with_suffix(".exe")
            if Path(compiler).stem.lower() == "cl":
                command = [compiler, "/nologo", "/EHsc", "/std:c++17", str(path), "/Fe:" + str(exe)]
            else:
                command = [compiler, "-std=c++17", "-fsanitize=address,undefined", "-fno-omit-frame-pointer", str(path), "-o", str(exe)]
            result = subprocess.run(command, cwd=cls.work.name, capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(result.stdout + result.stderr)
            cls.executables.append(exe)

    def run_case(self, name):
        for executable in self.executables:
            with self.subTest(executable=executable.name):
                result = subprocess.run([str(executable), name], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_status_flags_and_heater(self):
        self.run_case("status")

    def test_speed_of_pumps_and_blower(self):
        self.run_case("jets")

    def test_fahrenheit(self):
        self.run_case("fahrenheit")

    def test_temperatures_are_text(self):
        self.run_case("temperatures")

    def test_runtime_counters(self):
        self.run_case("counters")

    def test_counters_of_optional_parts(self):
        self.run_case("other_counters")

    def test_replies_of_a_second_tub(self):
        self.run_case("second_tub")

    def test_set_point_moves_in_confirmed_steps(self):
        self.run_case("setpoint")

    def test_set_point_gives_up_when_locked(self):
        self.run_case("locked")

    def test_lights_module(self):
        self.run_case("lights")

    def test_color_takes_the_shortest_way(self):
        self.run_case("color_way")

    def test_cycle_speed(self):
        self.run_case("speed")

    def test_polling_only_uses_reads_the_board_accepts(self):
        self.run_case("polling")


if __name__ == "__main__":
    unittest.main()
