"""Feed partial fan calls and capped number requests through the real platform methods."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from test_controls import ROOT, method


def harness(component):
    header = (component / 'iq2020.h').read_text()
    fan = (component / 'fan/iq2020_fan.cpp').read_text()
    number = (component / 'number/iq2020_number.cpp').read_text()
    return '\n'.join(re.findall(r'^#define .+$', header, flags=re.M)) + r"""
#include <cassert>
#include <cmath>
#include <optional>
#define ESP_LOGD(...)
namespace esphome::fan {
struct FanCall {
    std::optional<bool> state;
    std::optional<int> speed;
    auto get_state() const { return state; }
    auto get_speed() const { return speed; }
};
}
struct Controller {
    int id = -1, value = NOT_SET;
    void switchAction(int i, int v) { id=i; value=v; }
    void numberAction(int i, int v) { id=i; value=v; }
} controller, *g_iq2020_main = &controller;
struct IQ2020Fan {
    bool state = true;
    int speed = 2, fan_speeds = 2, fan_id = 0;
    void control(const esphome::fan::FanCall&);
};
struct IQ2020Number {
    unsigned number_id = NUMBER_SALT_POWER;
    float maximum = 0;
    struct {
        float low, high;
        void set_min_value(float v) { low=v; }
        void set_max_value(float v) { high=v; }
        void set_step(float) {}
        float get_min_value() const { return low; }
        float get_max_value() const { return high; }
    } traits;
    void setup();
    void control(float);
    void publish_state(float) {}
};
IQ2020Number *g_iq2020_number[NUMBERCOUNT]{};
""" + method(fan, 'void IQ2020Fan::control(') + method(number, 'void IQ2020Number::setup(') + method(number, 'void IQ2020Number::control(') + r"""
int main() {
    IQ2020Fan fan;
    fan.control({true, {}});
    assert(controller.id == SWITCH_JETS1 && controller.value == 2);
    fan.control({{}, 1});
    assert(controller.value == 1 && fan.state);
    fan.control({false, {}});
    fan.control({{}, 2});
    assert(controller.value == 0 && !fan.state);
    fan.fan_speeds = 1;
    fan.control({true, 1});
    assert(controller.value == 2);
    controller.id = -1;
    fan.control({true, 2});
    fan.fan_id = 3;
    fan.control({true, 1});
    assert(controller.id == -1);

    IQ2020Number number;
    auto check = [&](unsigned id, float cap, float request, int expected) {
        number.number_id = id;
        number.maximum = cap;
        number.setup();
        controller.value = NOT_SET;
        number.control(request);
        assert(controller.value == expected);
    };
    check(NUMBER_SALT_POWER, 5, 8, 5);
    check(NUMBER_SALT_POWER, 10, 0, 0);
    check(NUMBER_SALT_POWER, 0, 10, 10);
    check(NUMBER_SALT_POWER, 5, 11, NOT_SET);
    check(NUMBER_SALT_POWER, 5, 7.5, NOT_SET);
    check(NUMBER_SALT_POWER, 5, NAN, NOT_SET);
    check(NUMBER_AUDIO_VOLUME, 75, 92, 75);
    check(NUMBER_AUDIO_TREBLE, 2, -4, -4);
    check(NUMBER_LIGHTS1_INTENSITY, 3, 5, 3);
    check(NUMBER_FILTER1_LENGTH, 120, 300, 120);
    check(NUMBER_FILTER1_LENGTH, 120, 135, NOT_SET);
}
"""


class ControlInputTests(unittest.TestCase):
    def test_partial_fan_calls_and_number_limits(self):
        compiler = shutil.which('clang++') or shutil.which('g++') or shutil.which('cl')
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory() as tmp:
            for name in ('iq2020', 'iq2020-dev'):
                source = Path(tmp) / (name + '.cpp')
                source.write_text(harness(ROOT / 'components' / name))
                exe = source.with_suffix('.exe')
                if Path(compiler).stem.lower() == 'cl':
                    args = ['/std:c++17', '/EHsc', str(source), '/Fe:' + str(exe)]
                else:
                    args = ['-std=c++17', '-fsanitize=address,undefined', str(source), '-o', str(exe)]
                subprocess.run([compiler, *args], cwd=tmp, check=True)
                subprocess.run([str(exe)], cwd=tmp, check=True)
