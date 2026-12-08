"""Run the production screen filter protocol against mocked DGUS and hardware."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class FilterProtocolTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = os.environ.get('HOST_CC') or shutil.which('clang') or shutil.which('gcc')
        local = Path('D:/youngwork/tools/llvm-mingw-20250709-ucrt-x86_64/bin/clang.exe')
        if not compiler and local.exists():
            compiler = str(local)
        if not compiler:
            raise unittest.SkipTest('Set HOST_CC to a native clang/gcc compiler to execute C tests')
        temporary = tempfile.TemporaryDirectory(prefix='t5l-filter-test-')
        cls.addClassCleanup(temporary.cleanup)
        folder = Path(temporary.name)
        (folder / 'sys.h').write_text('''#pragma once
#include <stdint.h>
#define xdata
#define code
#define v851PROTOCOL_ENABLED 1
#define v851STATE_FULL_REPORT_ENABLED 0
#include "T5LOSFactoryDefaults.h"
#define flashREAD_FLAG 0x5A
#define flashWRITE_FLAG 0xA5
#define sysDGUS_FLASH_RW_CMD 0x0008
void T5lNorFlashRW(uint8_t, uint8_t, uint16_t, uint16_t, uint8_t *, uint16_t);
void write_dgus_vp(uint32_t, const uint8_t *, uint16_t);
void read_dgus_vp(uint32_t, uint8_t *, uint16_t);
uint16_t crc_16(uint8_t *, uint16_t);
''', encoding='utf-8')
        config = (ROOT / 'include/T5L/T5LOSConfig.h').read_text(encoding='utf-8')
        (folder / 'T5LOSFactoryDefaults.h').write_text('\n'.join(
            re.findall(r'^#define v851FACTORY_.*$', config, re.M)), encoding='utf-8')
        (folder / 'timer.h').write_text('#include "sys.h"\nuint32_t GetSysTick(void);\n')
        (folder / 'uart.h').write_text('''#include "sys.h"
typedef struct { uint16_t TxHead, TxTail; uint8_t TxBusy; } UART_TYPE;
extern UART_TYPE Uart4;
void UartSendData(UART_TYPE *, const uint8_t *, uint16_t);
''')
        core = (ROOT / 'include/sys.c').read_text(encoding='utf-8')
        crc = core[core.index('uint16_t crc_16 ('):]
        (folder / 'crc_impl.h').write_text(crc[:crc.index('\n}') + 2], encoding='utf-8')
        stc = (ROOT / 'modules/t5l_stc.c').read_text(encoding='utf-8')
        implementations = []
        for name in ('Reset_Filter', 'Updata_Vpdata_To_Report'):
            start = stc.index(f'void {name}(')
            implementations.append(stc[start:stc.index('\n}', start) + 2])
        (folder / 'filter_stc_impl.h').write_text('\n'.join(implementations), encoding='utf-8')
        cls.executable = folder / ('test.exe' if os.name == 'nt' else 'test')
        command = [compiler, '-std=c99', '-Wno-unknown-pragmas', '-I', str(folder),
                   '-I', str(ROOT / 'modules'), str(ROOT / 'tests/v851_filter_harness.c'),
                   '-o', str(cls.executable)]
        from test_v851_reset_firmware import write_protocol_dependency_stubs
        command.append(str(write_protocol_dependency_stubs(folder)))
        built = subprocess.run(command, capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stdout + built.stderr)

    def run_case(self, case):
        result = subprocess.run([str(self.executable), case], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_period_updates_use_filter_api_and_preserve_read_only_fields(self):
        self.run_case('controls')

    def test_invalid_frames_are_rejected_before_any_control(self):
        self.run_case('invalid')

    def test_three_field_report_wire_bytes_and_period_change_detection(self):
        self.run_case('report')

    def test_real_reset_and_periodic_report_update_lifetime_and_vps(self):
        self.run_case('state')


if __name__ == '__main__':
    unittest.main()
