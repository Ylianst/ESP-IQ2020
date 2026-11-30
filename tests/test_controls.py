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
    filters_end = source.index("\n\t\t\tif (pending_temp != NOT_SET)", filters_start)
    defines = "\n".join(re.findall(r"^#define .+$", header, flags=re.M))
    code = r'''
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>
#define USE_IQ2020_SELECT
#ifndef TEST_NO_NUMBER
#define USE_IQ2020_NUMBER
#endif
#define ESP_LOGD(...)
unsigned long millis() { return 1000; }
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
class IQ2020Component {
public:
    int select_state[SELECTCOUNT], select_pending[SELECTCOUNT];
    int number_state[NUMBERCOUNT], number_pending[NUMBERCOUNT];
    int switch_state[SWITCHCOUNT] = {};
    int lights_cycle_on[4] = {}, lights_cycle_speed[4] = {}, lights_color_raw[4] = {1,1,1,1};
    int lights_cycle_request[4] = {}, lights_cycle_frozen[4] = {};
    unsigned char processingBuffer[256] = {};
    unsigned long next_poll = 0, next_retry = 0;
    int next_retry_count = 0, cmdlen = 140, ace_status = 0;
    unsigned char audio_module_address = 0x33, salt_module_address = 0x29;
    std::vector<std::vector<unsigned char>> sent;
    size_t processed = 0;
    bool honors_cycle = false;
    IQ2020Component() {
        for (int i=0;i<SELECTCOUNT;i++) select_state[i]=select_pending[i]=NOT_SET;
        for (int i=0;i<NUMBERCOUNT;i++) number_state[i]=number_pending[i]=NOT_SET;
        for (int i=0;i<4;i++) processingBuffer[20+i]=1;
    }
    void sendIQ2020Command(unsigned char,unsigned char,unsigned char,unsigned char *data,int len) {
        sent.emplace_back(data,data+len);
    }
    void setSwitchState(unsigned int id, int value) { switch_state[id] = value; }
    void selectAction(unsigned int,int);
    void setSelectState(unsigned int,int);
#ifdef USE_IQ2020_NUMBER
    void numberAction(unsigned int,int);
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
    code += "#ifdef USE_IQ2020_NUMBER\n"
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
int main(int argc,char** argv) {
    try {
        require(argc==2,"Expected test case");
        std::string name=argv[1];
        if (name=="cycle-off") cycleOff();
        else if (name=="speed-only") speedOnly();
        else if (name=="layouts") layouts();
        else if (name=="frozen-panel") frozenPanel();
        else if (name=="filters") filters();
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


if __name__ == "__main__":
    unittest.main()
