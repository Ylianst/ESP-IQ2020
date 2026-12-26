"""Compile control methods directly from the driver with stubbed ESPHome interfaces."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
COMPONENT = ROOT / 'components' / 'iq2020'


def block(text, marker):
    start = text.index(marker)
    opening = text.index('{', start)
    depth = 0
    tokens = re.finditer(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|[{}]', text[opening:])
    for token in tokens:
        if token.group() == '{':
            depth += 1
        elif token.group() == '}':
            depth -= 1
            if depth == 0:
                return text[start:opening + token.end()]
    raise ValueError(f'Unbalanced source block: {marker}')


def generate(kind):
    source = (COMPONENT / 'iq2020.cpp').read_text()
    template = (Path(__file__).parent / f'{kind}.cpp.in').read_text()
    constants = '\n'.join(line for line in (COMPONENT / 'iq2020.h').read_text().splitlines() if line.startswith('#define '))
    if kind == 'controls':
        methods = [block(source, 'bool validNumberValue(')]
        methods += [block(source, f'void IQ2020Component::{name}(') for name in
                   ['set_active', 'buttonAction', 'numberAction', 'setNumberState', 'loop', 'sendIQ2020Command', 'switchAction', 'setSwitchState',
                    'selectAction', 'setSelectState', 'setTempAction', 'sendPendingTemperature', 'reconcileTemperature']]
        methods += [block((COMPONENT / 'number/iq2020_number.cpp').read_text(), 'void IQ2020Number::control('),
                    block((COMPONENT / 'fan/iq2020_fan.cpp').read_text(), 'void IQ2020Fan::control(')]
        start = source.index('// IQ2020 -> Salt System Request')
        end = source.index('// IQ2020 -> SPA connection kit Response', start)
        methods.append('void IQ2020Component::saltFrame(unsigned char *processingBuffer, int cmdlen) {\n'
                       + source[start:end] + '\n}')
        audio_ack = block(source, 'if ((cmdlen == 9) && (processingBuffer[5] == 0x19)')
        audio_status = block(source, 'if ((cmdlen == 19) && (processingBuffer[5] == 0x19)')
        methods.append('void IQ2020Component::audioFrame(unsigned char *processingBuffer, int cmdlen) {\n'
                       + audio_ack + '\n' + audio_status + '\n}')
        ack = block(source, 'if ((pending_temp != NOT_SET) && (cmdlen == 9)')
        methods.append('void IQ2020Component::acknowledgeTemperature() { int cmdlen=9; unsigned char processingBuffer[9]={0,0,0,0,0,1,9,6,0};\n' + ack + '\n}')
    elif kind == 'select':
        select = (COMPONENT / 'select/iq2020_select.cpp').read_text()
        methods = [block(select, f'void IQ2020Select::{name}(')
                   for name in ('setup', 'control', 'publish_state_ex')]
    elif kind == 'poll':
        methods = [block(source, 'void IQ2020Component::pollState(')]
    else:
        raise ValueError(kind)
    return constants + '\n' + template.replace('// PRODUCTION_METHODS', '\n'.join(methods))


class NativeHarness(unittest.TestCase):
    kinds = ()

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(prefix='iq2020-host-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        compiler = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++')
        if not compiler:
            raise RuntimeError('Install clang++ or g++; tests may not silently skip')
        cls.executables = {}
        for kind in cls.kinds:
            cpp = cls.folder / f'{kind}.cpp'
            cpp.write_text(generate(kind))
            exe = cls.folder / kind
            result = subprocess.run([compiler, '-std=c++17', '-g', '-O0', '-fsanitize=address,undefined', '-fno-omit-frame-pointer', str(cpp), '-o', str(exe)], capture_output=True, text=True)
            if result.returncode:
                raise RuntimeError(result.stderr)
            cls.executables[kind] = exe
        cls.results = {mode: cls.success('controls', mode) for mode in
                       ('zero', 'normal', 'retry', 'pending', 'inactive', 'fan_alias', 'fan_speed', 'fan_on', 'temperature')}

    @classmethod
    def run_native(cls, kind, *args):
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', UBSAN_OPTIONS='halt_on_error=1')
        return subprocess.run([str(cls.executables[kind]), *args], capture_output=True, text=True, env=env, timeout=10)

    @classmethod
    def success(cls, kind, *args):
        result = cls.run_native(kind, *args)
        if result.returncode:
            raise RuntimeError(result.stderr)
        return json.loads(result.stdout)
