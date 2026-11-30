"""Execute screen settings APIs, password policy, and flash persistence in C."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class SettingsApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = os.environ.get('HOST_CC') or shutil.which('clang') or shutil.which('gcc')
        local = Path('D:/youngwork/tools/llvm-mingw-20250709-ucrt-x86_64/bin/clang.exe')
        if not compiler and local.exists():
            compiler = str(local)
        if not compiler:
            raise unittest.SkipTest('Set HOST_CC to a native clang/gcc compiler')
        temporary = tempfile.TemporaryDirectory(prefix='t5l-settings-api-')
        cls.addClassCleanup(temporary.cleanup)
        folder = Path(temporary.name)
        (folder / 'sys.h').write_text('''#pragma once
#include <stdint.h>
#define xdata
#define code
#define v851PROTOCOL_ENABLED 1
void V851ProtocolRequestSettingsReport(void);
''')
        source = (ROOT / 'modules/t5l_stc.c').read_text(encoding='utf-8')
        implementations = []
        names = ('Dev_Init', 'check_passwd_format', 'compare_passwd',
                 'Start_Once_SaveData', 'Set_Screen_Param', 'Set_Sys_Display',
                 'Set_Sys_Volume', 'Set_Sys_Local_Password_Enabled', 'Set_Sys_Password',
                 'Set_Sys_Temperature_Unit', 'Set_Sys_Language', 'Calculate_CRC16_Flash',
                 'Flash_DataInit', 'Flash_SaveData', 'Updata_Vpdata_To_Report')
        for name in names:
            match = re.search(r'^(?:void|uint8_t|uint16_t) ' + name + r'\(', source, re.M)
            assert match is not None, name
            start = match.start()
            implementations.append(source[start:source.index('\n}', start) + 2])
        (folder / 'settings_impl.h').write_text('\n'.join(implementations), encoding='utf-8')
        cls.executable = folder / ('test.exe' if os.name == 'nt' else 'test')
        command = [compiler, '-std=c99', '-I', str(folder), '-I', str(ROOT / 'modules'),
                   str(ROOT / 'tests/v851_settings_api_harness.c'), '-o', str(cls.executable)]
        built = subprocess.run(command, capture_output=True, text=True, encoding='utf-8', errors='replace')
        if built.returncode:
            raise AssertionError(built.stdout + built.stderr)

    def run_case(self, case):
        result = subprocess.run([str(self.executable), case], capture_output=True, text=True,
                                encoding='utf-8', errors='replace')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_display_brightness_timeout_and_mode_boundaries(self):
        self.run_case('display')

    def test_temperature_language_volume_and_report_values(self):
        self.run_case('settings')

    def test_password_switch_does_not_bypass_password_change(self):
        self.run_case('password')

    def test_successful_password_changes_request_settings_report_without_changing_switch(self):
        self.run_case('password-report')

    def test_flash_default_legacy_enabled_disabled_and_invalid_records(self):
        self.run_case('flash')

    def test_valid_crc_legacy_settings_fall_back_to_factory_defaults(self):
        self.run_case('flash-invalid-settings')

    def test_flash_settings_preserve_all_legal_boundary_values(self):
        self.run_case('flash-valid-settings')


if __name__ == '__main__':
    unittest.main()
