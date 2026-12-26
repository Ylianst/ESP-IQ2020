"""Run extracted production control logic with framework and transport stubs."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


def method(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def harness(component):
    source = (component / "iq2020.cpp").read_text(encoding="utf-8-sig")
    header = (component / "iq2020.h").read_text(encoding="utf-8-sig")
    selects = (component / "select" / "iq2020_select.cpp").read_text(encoding="utf-8-sig")
    lights_start = source.index("\t\t\t// Record the color cycle state")
    lights_end = source.index("#endif", lights_start)
    filters_start = source.index('ESP_LOGD(TAG, "Changed Current Temp:')
    filters_start = source.index("\n\t\t\t}", filters_start) + len("\n\t\t\t}")
    filters_end = source.index("\n\t\t\treconcileTemperature();", filters_start)
    defines = "\n".join(re.findall(r"^#define .+$", header, flags=re.M))
    code = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>
#define USE_IQ2020_SELECT
#ifndef TEST_NO_NUMBER
#define USE_IQ2020_NUMBER
#endif
#define ESP_LOGD(...)
#define ESP_LOGE(...)
uint32_t clock_ms = 1000;
unsigned long millis() { return clock_ms; }
namespace esphome { float celsius_to_fahrenheit(float c) { return c * 9 / 5 + 32; } }
struct Traits {
    std::vector<std::string> options = {"Violet","Blue","Cyan","Green","White","Yellow","Red","Cycle","Cycle Off"};
    const std::vector<std::string>& get_options() { return options; }
};
class IQ2020Select {
public:
    int select_id = 1;
    Traits traits;
    std::string reported;
    void publish_state(const std::string& value) { reported = value; }
    void publish_state_ex(int);
};
struct Number { void publish_state(int) {} };
'''
    code += defines + r'''
IQ2020Select *g_iq2020_select[SELECTCOUNT] = {};
Number *g_iq2020_number[NUMBERCOUNT] = {};
struct Switch { void publish_state(bool) {} };
struct Fan { void updateState(int) {} };
Switch *g_iq2020_switch[SWITCHCOUNT] = {};
Fan *g_iq2020_fan[FANCOUNT] = {};
bool ace_emulation_ = false;
unsigned char ace_flags = 1;
class IQ2020Component {
public:
    int select_state[SELECTCOUNT], select_pending[SELECTCOUNT];
    int number_state[NUMBERCOUNT], number_pending[NUMBERCOUNT];
    int switch_state[SWITCHCOUNT] = {}, switch_pending[SWITCHCOUNT];
    uint8_t switch_retry[SWITCHCOUNT] = {}, select_retry[SELECTCOUNT] = {}, number_retry[NUMBERCOUNT] = {};
    uint32_t switch_deadline[SWITCHCOUNT] = {}, select_deadline[SELECTCOUNT] = {}, number_deadline[NUMBERCOUNT] = {};
    uint32_t activate_at_ = 0, temp_command_deadline_ = 0;
    bool temp_celsius = true, coolzone_enabled_ = false;
    float target_temp = 37, pending_temp = NOT_SET, pending_temp_cmd = NOT_SET;
    int pending_temp_retry = 0;
    int lights_cycle_on[4] = {}, lights_cycle_speed[4] = {}, lights_color_raw[4] = {1,1,1,1};
    int lights_cycle_request[4] = {}, lights_cycle_frozen[4] = {};
    unsigned char processingBuffer[256] = {};
    unsigned long next_poll = 0, next_retry = 0;
    int cmdlen = 140, ace_status = 0;
    unsigned char audio_module_address = 0x33, salt_module_address = 0x29;
    std::vector<std::vector<unsigned char>> sent;
    size_t processed = 0;
    bool active_ = true;
    bool honors_cycle = false;
    IQ2020Component() {
        std::fill_n(switch_pending, SWITCHCOUNT, NOT_SET);
        for (int i=0;i<SELECTCOUNT;i++) select_state[i]=select_pending[i]=NOT_SET;
        for (int i=0;i<NUMBERCOUNT;i++) number_state[i]=number_pending[i]=NOT_SET;
        for (int i=0;i<4;i++) processingBuffer[20+i]=1;
    }
    void sendIQ2020Command(unsigned char,unsigned char,unsigned char,unsigned char *data,int len) {
        sent.emplace_back(data,data+len);
    }
    void set_active(bool);
    void retryPending(uint32_t);
    void setTempAction(float);
    void sendPendingTemperature();
    void reconcileTemperature();
    void temperatureAck();
    void switchAction(unsigned int,int,bool=false);
    void setSwitchState(unsigned int,int);
    void selectAction_(unsigned int,int,bool);
    void selectAction(unsigned int,int);
    void setSelectState(unsigned int,int);
#ifdef USE_IQ2020_NUMBER
    void numberAction(unsigned int,int,bool=false);
    void setNumberState(unsigned int,int);
#endif
    void status();
    void filterStatus();
    void apply() {
        while (processed < sent.size()) {
            const auto& cmd = sent[processed++];
            if (cmd.size()!=4 || cmd[0]!=0x17 || cmd[1]!=2) continue;
            int zone = cmd[2], action = cmd[3];
            auto& speed = processingBuffer[16+zone];
            auto& color = processingBuffer[20+zone];
            if (action==7) speed=std::min<int>(3,speed+1);
            if (action==6) speed=std::max<int>(0,speed-1);
            if (action==8 && honors_cycle) { speed=2; color=8; }
            if (action==4 || action==5) {
                color = action==5 ? (color>=7 ? 1 : color+1) : (color<=1 ? 7 : color-1);
                speed=0;
            }
            processingBuffer[12+zone] = speed!=0;
        }
    }
    void settle() {
        apply();
        for (int i=0;i<12;i++) { status(); apply(); }
        status();
        if (sent.size()!=processed) throw std::runtime_error("Control did not converge within 12 status updates");
    }
};
'''
    for name in ("selectAction", "setSelectState"):
        code += method(source, "void IQ2020Component::" + name + "(") + "\n"
    for name in ("selectAction_", "set_active", "retryPending", "switchAction", "setSwitchState",
                 "setTempAction", "sendPendingTemperature", "reconcileTemperature"):
        code += method(source, "void IQ2020Component::" + name + "(") + "\n"
    code += "void IQ2020Component::temperatureAck() {\n"
    code += method(source, "if ((pending_temp != NOT_SET) && (cmdlen == 9)") + "\n}\n"
    code += "#ifdef USE_IQ2020_NUMBER\n"
    code += method(source, "bool validNumberValue(") + "\n"
    for name in ("numberAction", "setNumberState"):
        code += method(source, "void IQ2020Component::" + name + "(") + "\n"
    code += "#endif\n"
    code += method(selects, "void IQ2020Select::publish_state_ex(") + "\n"
    code += "void IQ2020Component::status() {\n" + source[lights_start:lights_end] + "\n}\n"
    code += "void IQ2020Component::filterStatus() {\n" + source[filters_start:filters_end] + "\n}\n"
    code += r'''
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
void cycleOff() {
    for (bool supported : {false,true}) {
        IQ2020Select color;
        g_iq2020_select[1]=&color;
        IQ2020Component c;
        c.honors_cycle=supported;
        c.status();
        c.selectAction(1,8);
        c.apply();
        c.selectAction(SELECT_LIGHTS_CYCLE_SPEED,0);
        size_t off = c.sent.size();
        c.settle();
        require(c.processingBuffer[16]==0,"Off must stop a pending Cycle");
        require(c.select_pending[1]==NOT_SET,"Off must cancel pending Cycle color");
        for (size_t i=off;i<c.sent.size();i++)
            require(c.sent[i][3]!=7 && c.sent[i][3]!=8,"Off must not send a cycle-start command");
        c.selectAction(1,8);
        c.settle();
        require(c.processingBuffer[16]==2,"Cycle after Off must restart at Normal");
        c.selectAction(SELECT_LIGHTS_CYCLE_SPEED,0);
        c.selectAction(1,8);
        c.settle();
        require(c.processingBuffer[16]==2,"Later Cycle must supersede pending speed Off");
        require(c.select_pending[1]==NOT_SET,"Confirmed Cycle must clear its pending selection even if already reported");
        g_iq2020_select[1]=nullptr;
    }
}
void speedOnly() {
    IQ2020Select speed;
    speed.select_id=SELECT_LIGHTS_CYCLE_SPEED;
    speed.traits.options={"Off","Slow","Normal","Fast"};
    g_iq2020_select[SELECT_LIGHTS_CYCLE_SPEED]=&speed;
    IQ2020Component c;
    for (int i=0;i<3;i++) {
        c.processingBuffer[12+i]=1;
        c.processingBuffer[16+i]=i+1;
        c.processingBuffer[20+i]=8;
    }
    c.status();
    c.selectAction(SELECT_LIGHTS_CYCLE_SPEED,1);
    c.settle();
    for (int i=0;i<3;i++) require(c.processingBuffer[16+i]==1,"Speed must reach every running zone");
    require(c.processingBuffer[16+3]==0,"Speed must not start an unconfigured stopped zone");
    c.selectAction(SELECT_LIGHTS_CYCLE_SPEED,0);
    c.settle();
    for (int i=0;i<4;i++) require(c.processingBuffer[16+i]==0,"Off must stop zones without color selects");
    require(speed.reported=="Off","Speed select must confirm Off");
}
void layouts() {
    IQ2020Select solid, cycle;
    solid.traits.options.resize(7);
    g_iq2020_select[1]=&solid;
    for (int options : {8,9}) {
        cycle.select_id=2;
        cycle.traits.options.resize(options);
        g_iq2020_select[2]=&cycle;
        IQ2020Component c;
        c.status();
        c.selectAction(SELECT_LIGHTS_CYCLE_SPEED,3);
        c.settle();
        require(c.processingBuffer[16]==0,"Seven-option select must stay solid");
        require(c.processingBuffer[17]==3,"Speed must start the first cycle-capable select");
    }
    g_iq2020_select[2]=nullptr;
    IQ2020Component c;
    c.status();
    c.selectAction(SELECT_LIGHTS_CYCLE_SPEED,2);
    c.settle();
    require(c.sent.empty(),"Solid-only configuration must not start a cycle");
}
void frozenPanel() {
    for (int options : {8,9}) {
        IQ2020Select color;
        color.traits.options.resize(options);
        g_iq2020_select[1]=&color;
        IQ2020Component c;
        c.processingBuffer[12]=1;
        c.processingBuffer[16]=2;
        c.status();
        c.processingBuffer[12]=c.processingBuffer[16]=0;
        c.status();
        c.status();
        require(c.lights_cycle_frozen[0]==1,"Unchanged stopped color must remain frozen");
        require(color.reported==(options==8 ? "Cycle" : "Cycle Off"),"Existing option layouts must be preserved");
        c.processingBuffer[20]=2;
        c.status();
        require(c.lights_cycle_frozen[0]==0 && color.reported=="Blue","Panel solid-color change must clear frozen state");
        c.processingBuffer[12]=1;
        c.processingBuffer[16]=2;
        c.status();
        c.processingBuffer[12]=c.processingBuffer[16]=0;
        c.status();
        c.selectAction(1,2);
        c.settle();
        require(c.processingBuffer[20]==2 && color.reported=="Blue","Reselecting the frozen base color must step away and back");
        c.processingBuffer[12]=1;
        c.processingBuffer[16]=2;
        c.status();
        c.selectAction(1,2);
        c.settle();
        require(c.processingBuffer[16]==0 && c.processingBuffer[20]==2 && color.reported=="Blue",
                "Selecting a solid color must stop a running cycle before restoring its base color");
    }
}
void filters() {
    IQ2020Component c;
    c.processingBuffer[123]=44;
    c.processingBuffer[124]=1;
    c.processingBuffer[125]=30;
    c.processingBuffer[127]=1;
    c.cmdlen=123;
    c.filterStatus();
    require(c.switch_state[SWITCH_ECON]==0,"Short status must not read economy extension");
    c.cmdlen=140;
    c.filterStatus();
    require(c.switch_state[SWITCH_ECON]==1,"Economy status must not require numeric sensors");
#ifdef USE_IQ2020_NUMBER
    require(c.number_state[NUMBER_FILTER1_LENGTH]==300 && c.number_state[NUMBER_FILTER2_LENGTH]==30,
            "Filter status must decode little-endian minutes without numeric sensors");
    c.numberAction(NUMBER_FILTER1_LENGTH,60);
    require(c.sent.back()==std::vector<unsigned char>({2,0x41,60,0,30,0,0x80}),
            "Updating F1 must preserve the known F2 length");
    IQ2020Component unknown;
    unknown.numberAction(NUMBER_FILTER1_LENGTH,60);
    require(unknown.sent.empty(),"Unknown companion length must not be overwritten");
#endif
}
#ifdef USE_IQ2020_NUMBER
void independentRetries() {
    IQ2020Component c;
    clock_ms = UINT32_MAX - 100;
    c.switchAction(SWITCH_SPALOCK, 1);
    c.switchAction(SWITCH_TEMPLOCK, 1);
    c.numberAction(NUMBER_AUDIO_TREBLE, 2);
    c.setSwitchState(SWITCH_TEMPLOCK, NOT_SET);
    c.setSwitchState(SWITCH_SPALOCK, 0);
    c.setNumberState(NUMBER_AUDIO_TREBLE, -1);
    c.retryPending(clock_ms += SWITCH_RETRY_TIME - 1);
    require(c.sent.size() == 3, "No early retry across timer rollover");
    c.retryPending(++clock_ms);
    require(c.sent.size() == 6 && c.number_state[NUMBER_AUDIO_TREBLE] == -1 &&
            c.number_pending[NUMBER_AUDIO_TREBLE] == 2, "Empty ACK and mismatched reports must preserve pending targets");
    c.setSwitchState(SWITCH_SPALOCK, 1);
    c.setNumberState(NUMBER_AUDIO_TREBLE, 2);
    require(c.switch_pending[SWITCH_SPALOCK] == NOT_SET && c.number_pending[NUMBER_AUDIO_TREBLE] == NOT_SET,
            "Matching feedback must clear just the corresponding controls");
    for (int i = 0; i < 6; i++) c.retryPending(clock_ms += SWITCH_RETRY_TIME);
    require(c.sent.size() == 8 && c.sent[6] == c.sent[1] && c.sent[7] == c.sent[1] &&
            c.switch_pending[SWITCH_TEMPLOCK] == NOT_SET, "Only the unconfirmed switch may exhaust its three retries");
}
void expiredSaltWrite() {
    IQ2020Component c;
    c.setNumberState(NUMBER_SALT_POWER, 1);
    c.numberAction(NUMBER_SALT_POWER, 2);
    for (int i = 0; i <= SWITCH_RETRY_COUNT; i++) {
        c.setNumberState(NUMBER_SALT_POWER, 1);
        c.retryPending(clock_ms += SWITCH_RETRY_TIME);
    }
    require(c.sent.size() == 4 && c.number_state[NUMBER_SALT_POWER] == 1 &&
            c.number_pending[NUMBER_SALT_POWER] == NOT_SET, "Exhausted retries must retain the actual salt output");
    c.switchAction(SWITCH_SPALOCK, 1);
    c.retryPending(clock_ms += SWITCH_RETRY_TIME);
    require(c.sent.size() == 6 && c.sent[4] == c.sent[5] && c.sent[4] != c.sent[0],
            "An unrelated write must not revive an expired salt request");
}
#endif
void passiveAndTimeout() {
    IQ2020Component c;
    c.status();
    const auto started = clock_ms;
    c.selectAction(1, 2);
    c.setTempAction(38);
    c.retryPending(clock_ms += SWITCH_RETRY_TIME);
    require(c.sent.size() == 2, "Relative changes must wait for actual status");
    c.retryPending(clock_ms = started + CONTROL_READBACK_TIMEOUT);
    require(c.select_pending[1] == NOT_SET && c.pending_temp == 38, "Each control has its own deadline");
    c.retryPending(clock_ms = started + TEMP_READBACK_TIMEOUT);
    require(c.pending_temp == NOT_SET && c.pending_temp_cmd == NOT_SET && c.sent.size() == 2,
            "Temperature timeout must release the pending delta without replaying it");
    c.switchAction(SWITCH_TEMPLOCK, 1);
    c.selectAction(1, 2);
    c.setTempAction(38);
    auto before = c.sent.size();
    c.set_active(false);
    c.switchAction(SWITCH_SPALOCK, 1);
    c.setTempAction(39);
    c.set_active(true);
    c.retryPending(clock_ms += SWITCH_RETRY_TIME);
    require(c.sent.size() == before && c.switch_pending[SWITCH_TEMPLOCK] == NOT_SET &&
            c.select_pending[1] == NOT_SET && c.pending_temp == NOT_SET, "Passive mode must discard all queued writes");
}
void temperatureReadback() {
    IQ2020Component c;
    c.setTempAction(37.5f);
    c.setTempAction(36.5f);
    c.cmdlen = 9;
    c.processingBuffer[5] = 1; c.processingBuffer[6] = 9; c.processingBuffer[7] = 6;
    c.temperatureAck();
    require(c.sent.size() == 1 && c.sent[0].back() == 1 && c.pending_temp_cmd == 37.5f &&
            c.pending_temp == 36.5f, "An ACK cannot confirm a newer temperature request");
    c.target_temp = 37.5f;
    c.reconcileTemperature();
    require(c.sent.size() == 2 && c.sent[1].back() == 0xfe, "Recalculate the delta from the reported target");
    c.target_temp = 36.5f;
    c.reconcileTemperature();
    require(c.sent.size() == 2 && c.pending_temp == NOT_SET, "Matching readback must finish the request");
}
int main(int argc,char** argv) {
    try {
        require(argc==2,"Expected test case");
        std::string name=argv[1];
        if (name=="cycle-off") cycleOff();
        else if (name=="speed-only") speedOnly();
        else if (name=="layouts") layouts();
        else if (name=="frozen-panel") frozenPanel();
        else if (name=="filters") filters();
#ifdef USE_IQ2020_NUMBER
        else if (name=="independent-retries") independentRetries();
        else if (name=="expired-salt") expiredSaltWrite();
#endif
        else if (name=="passive-timeout") passiveAndTimeout();
        else if (name=="temperature-readback") temperatureReadback();
        else throw std::runtime_error("Unknown test case");
    } catch (const std::exception& error) {
        std::fprintf(stderr,"%s\n",error.what());
        return 1;
    }
}
'''
    return code


class ControlTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(prefix="iq2020-controls-")
        cls.addClassCleanup(cls.work.cleanup)
        compiler = next((shutil.which(name) for name in ("clang++", "g++", "cl") if shutil.which(name)), None)
        if compiler is None:
            raise RuntimeError("Native control tests require Clang, GCC, or an initialized MSVC developer shell.")
        cls.executables = []
        cls.economy_executables = []
        for component in ("iq2020", "iq2020-dev"):
            path = Path(cls.work.name) / (component + ".cpp")
            path.write_text(harness(ROOT / "components" / component), encoding="utf-8")
            for numbers in (True, False):
                exe = path.with_name(component + ("-numbers" if numbers else "-economy") + ".exe")
                if Path(compiler).stem.lower() == "cl":
                    command = [compiler, "/nologo", "/EHsc", "/std:c++17", str(path), "/Fe:" + str(exe)]
                    if not numbers:
                        command.append("/DTEST_NO_NUMBER")
                else:
                    command = [compiler, "-std=c++17", "-fsanitize=address,undefined", "-fno-omit-frame-pointer", str(path), "-o", str(exe)]
                    if not numbers:
                        command.append("-DTEST_NO_NUMBER")
                result = subprocess.run(command, cwd=cls.work.name, capture_output=True, text=True)
                if result.returncode:
                    raise RuntimeError(result.stdout + result.stderr)
                (cls.executables if numbers else cls.economy_executables).append(exe)

    def run_case(self, name, economy=False):
        for executable in self.executables + (self.economy_executables if economy else []):
            with self.subTest(component=executable.name):
                result = subprocess.run([str(executable), name], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_off_cancels_cycle_and_later_cycle_restarts(self):
        self.run_case("cycle-off")

    def test_speed_controls_running_zones_without_color_selects(self):
        self.run_case("speed-only")

    def test_seven_eight_and_nine_option_compatibility(self):
        self.run_case("layouts")

    def test_panel_colors_clear_frozen_state(self):
        self.run_case("frozen-panel")

    def test_filter_and_economy_status_without_sensors(self):
        self.run_case("filters", economy=True)

    def test_independent_retries_and_matching_feedback(self):
        self.run_case("independent-retries")

    def test_unrelated_write_cannot_revive_expired_salt_request(self):
        self.run_case("expired-salt")

    def test_passive_mode_and_readback_timeout(self):
        self.run_case("passive-timeout", economy=True)

    def test_temperature_delta_waits_for_controller_readback(self):
        self.run_case("temperature-readback", economy=True)


def polling_harness(component):
    source = (component / "iq2020.cpp").read_text(encoding="utf-8-sig")
    header = (component / "iq2020.h").read_text(encoding="utf-8-sig")
    code = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#define ESP_LOGD(...)
#define ESP_LOGW(...)
#define ESP_LOGE(...)
#define USE_TEXT_SENSOR
unsigned long clock_ms = 1000;
unsigned long millis() { return clock_ms; }
void require(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
void *checked_memcpy(void *dst, const void *src, size_t size) {
    auto d = reinterpret_cast<uintptr_t>(dst), s = reinterpret_cast<uintptr_t>(src);
    require(size == 0 || (d < s ? s - d >= size : d - s >= size), "Overlapping memcpy");
    return std::memcpy(dst, src, size);
}
#define memcpy checked_memcpy
struct Sensor {};
struct GPIO {
    void digital_write(bool) {}
    bool digital_read() { return false; }
};
struct Stream {
    std::vector<std::vector<unsigned char>> sent;
    void write_array(const unsigned char *data, int len) { sent.emplace_back(data, data + len); }
    void flush() {}
    int iq_count() const {
        return std::count_if(sent.begin(), sent.end(), [](const auto &packet) { return packet[1] == 0x37; });
    }
};
'''
    code += "\n".join(re.findall(r"^#define .+$", header, flags=re.M)) + r'''
class IQ2020Component {
public:
    Stream *stream_;
    GPIO *flow_control_pin_ = nullptr, *trigger_poll_pin_ = nullptr;
    Sensor *version_sensor_ = nullptr;
#ifdef USE_SENSOR
    Sensor *iq_va_sensor_ = nullptr, *iq_vb_sensor_ = nullptr, *iq_vc_sensor_ = nullptr;
    Sensor *iq_orp_sensor_ = nullptr, *iq_chlorine_sensor_ = nullptr, *iq_ph_sensor_ = nullptr;
    Sensor *iq_hoursleft_sensor_ = nullptr;
#endif
    bool active_ = true, legacy_polling_ = false, version_polling_done = false;
    int delay_start_ = 30, version_poll_count = 0, got_iq_data = 0, polling_rate_ = 65;
    unsigned long activate_at_ = 0, next_poll = 0, next_retry = 0, last_iq_poll = 0;
    unsigned long connectionKit = 1, last_pin_check_time = 0;
    int next_retry_count = 0, switch_pending[SWITCHCOUNT];
    std::string versionstr;
    unsigned char outboundBuffer[IQ2020OUTBUFLEN] = {}, processingBuffer[IQ202BUFLEN] = {};
    int processingBufferLen = 0;
    std::vector<std::vector<unsigned char>> received;
    IQ2020Component(Stream *stream) : stream_(stream) {
        std::fill_n(switch_pending, SWITCHCOUNT, NOT_SET);
    }
    void accept() {}
    void read() {}
    void flush() {}
    void write() {}
    void cleanup() {}
    void setSwitchState(int, bool) {}
    void set_active(bool value) { active_ = value; }
    void retryPending(uint32_t) {}
    void loop();
    void pollState();
    void sendIQ2020Command(unsigned char, unsigned char, unsigned char, unsigned char*, int);
    void processRawIQ2020Data(unsigned char*, int);
    int processIQ2020Command() {
        if (processingBufferLen == 0 || processingBufferLen < processingBuffer[0]) return 0;
        int length = processingBuffer[0];
        received.emplace_back(processingBuffer, processingBuffer + length);
        return length;
    }
    void begin() {
'''
    start = source.index("\t// If configured active, hold off")
    end = source.index("\n}\n", start)
    code += source[start:end] + "\n}\n};\n"
    for name in ("loop", "pollState", "sendIQ2020Command", "processRawIQ2020Data"):
        code += method(source, "void IQ2020Component::" + name + "(") + "\n"
    code += r'''
void startup() {
    Stream stream;
    Sensor sensor;
    IQ2020Component c(&stream);
#ifdef USE_SENSOR
    c.iq_ph_sensor_ = &sensor;
#endif
    clock_ms = 1000;
    c.begin();
    for (clock_ms = 1001; clock_ms < 31000; ++clock_ms) c.loop();
    require(stream.sent.empty(), "Startup delay must prevent transmission");
    require(c.got_iq_data == 0 && !c.version_polling_done, "Inactive polls must not consume attempts");
    clock_ms = 31006;
    c.loop();
    require(c.active_, "Startup delay must automatically enable transmission");
#ifdef USE_SENSOR
    require(stream.iq_count() == 1, "pH-only config must poll after activation");
#else
    require(stream.sent.size() == 1 && stream.sent[0][5] == 2, "No-sensor config must still poll spa");
#endif
    IQ2020Component version(&stream);
    version.version_sensor_ = &sensor;
    version.active_ = false;
    version.pollState();
    require(version.version_poll_count == 0, "Inactive version polls must not consume attempts");
}
void retry() {
#ifdef USE_SENSOR
    Stream stream;
    Sensor sensor;
    IQ2020Component c(&stream);
    c.iq_orp_sensor_ = &sensor;
    clock_ms = 1000; c.pollState();
    clock_ms = 6000; c.pollState();
    clock_ms = 11000; c.pollState();
    require(stream.iq_count() == 3, "ORP-only config must make initial attempts");
    clock_ms = 12000; c.pollState();
    require(stream.sent.back()[5] == 2, "General polling must continue between IQ retries");
    c.next_poll = 200000;
    clock_ms = 75999; c.loop();
    require(stream.iq_count() == 3, "Retry must respect the 65-second interval");
    clock_ms = 76000; c.loop();
    require(stream.iq_count() == 4, "IQ retry must not be postponed by other spa traffic");
    c.next_poll = 300000;
    clock_ms = 141000; c.loop();
    require(stream.iq_count() == 5, "Unanswered IQ polls must continue retrying");
    c.got_iq_data = 5;
    clock_ms = 206000; c.pollState();
    require(stream.iq_count() == 5 && stream.sent.back()[5] == 2, "A received IQ response must stop retries");
    c.got_iq_data = 3;
    c.polling_rate_ = 5;
    c.last_iq_poll = std::numeric_limits<unsigned long>::max() - 1000;
    c.next_poll = std::numeric_limits<unsigned long>::max();
    clock_ms = c.last_iq_poll + 4999; c.loop();
    require(stream.iq_count() == 5, "Wrapped retry must not fire early");
    clock_ms = c.last_iq_poll + 5000; c.loop();
    require(stream.iq_count() == 6, "Retry interval must support custom rates and clock wraparound");
#endif
}
void receive() {
    Stream stream;
    IQ2020Component c(&stream);
    unsigned char batch[] = {2, 11, 6, 21, 22, 23, 24, 25, 4, 31};
    c.processRawIQ2020Data(batch, sizeof(batch));
    require(c.received == std::vector<std::vector<unsigned char>>{{2, 11}, {6, 21, 22, 23, 24, 25}},
            "Batched packets must survive overlapping compaction");
    require(c.processingBufferLen == 2, "Incomplete packet must remain buffered");
    unsigned char tail[] = {32, 33};
    c.processRawIQ2020Data(tail, sizeof(tail));
    require(c.received.back() == std::vector<unsigned char>{4, 31, 32, 33} && c.processingBufferLen == 0,
            "Fragmented packet must finish without corruption");
}
int main(int argc, char **argv) {
    try {
        require(argc == 2, "Expected test case");
        std::string name = argv[1];
        if (name == "startup") startup();
        else if (name == "retry") retry();
        else if (name == "receive") receive();
        else throw std::runtime_error("Unknown test case");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
'''
    return code


class PollingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(prefix="iq2020-polling-")
        cls.addClassCleanup(cls.work.cleanup)
        compiler = next((shutil.which(name) for name in ("clang++", "g++", "cl") if shutil.which(name)), None)
        if compiler is None:
            raise RuntimeError("Native polling tests require Clang, GCC, or an initialized MSVC developer shell.")
        cls.executables = []
        for component in ("iq2020", "iq2020-dev"):
            path = Path(cls.work.name) / (component + ".cpp")
            path.write_text(polling_harness(ROOT / "components" / component), encoding="utf-8")
            for sensors in (True, False):
                exe = path.with_name(component + ("-sensors" if sensors else "-no-sensors") + ".exe")
                if Path(compiler).stem.lower() == "cl":
                    command = [compiler, "/nologo", "/EHsc", "/std:c++17", str(path), "/Fe:" + str(exe)]
                    if sensors:
                        command.append("/DUSE_SENSOR")
                else:
                    command = [compiler, "-std=c++17", "-fsanitize=address,undefined", "-fno-omit-frame-pointer", str(path), "-o", str(exe)]
                    if sensors:
                        command.append("-DUSE_SENSOR")
                result = subprocess.run(command, cwd=cls.work.name, capture_output=True, text=True)
                if result.returncode:
                    raise RuntimeError(result.stdout + result.stderr)
                cls.executables.append(exe)

    def run_case(self, name):
        for executable in self.executables:
            with self.subTest(configuration=executable.name):
                result = subprocess.run([str(executable), name], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_startup_preserves_attempts_and_polls_without_chlorine(self):
        self.run_case("startup")

    def test_unanswered_iq_retries_without_starving_general_polling(self):
        self.run_case("retry")

    def test_batched_and_fragmented_receive_compaction(self):
        self.run_case("receive")


if __name__ == "__main__":
    unittest.main()
