"""Run time-sync frames through production protocol and RX8130 RTC code."""
from pathlib import Path
import calendar
import datetime
import os
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class TimeProtocolTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = os.environ.get('HOST_CC') or shutil.which('clang') or shutil.which('gcc')
        local = Path('D:/youngwork/tools/llvm-mingw-20250709-ucrt-x86_64/bin/clang.exe')
        if not compiler and local.exists():
            compiler = str(local)
        if not compiler:
            raise unittest.SkipTest('Set HOST_CC to run native protocol/RTC tests')
        cls.temp = tempfile.TemporaryDirectory(prefix='t5l-time-test-')
        cls.addClassCleanup(cls.temp.cleanup)
        folder = Path(cls.temp.name)
        (folder / 'sys.h').write_text('''#pragma once
#include <stdint.h>
#define xdata
#define code
#define v851PROTOCOL_ENABLED 1
#define v851STATE_FULL_REPORT_ENABLED 0
#define i2cI2C_ENABLED 1
#define i2cGPIO_SFR_PORTMDOUT 0
#define i2cSDA_GPIO_PIN 0
#define i2cSCL_GPIO_PIN 1
#define GPIO_BYTE_SET_OUT(port, bits) ((void)0)
void write_dgus_vp(uint32_t, const uint8_t *, uint16_t);
void read_dgus_vp(uint32_t, uint8_t *, uint16_t);
uint16_t crc_16(uint8_t *, uint16_t);
''', encoding='utf-8')
        (folder / 'timer.h').write_text('#include "sys.h"\nuint32_t GetSysTick(void);\n')
        (folder / 'uart.h').write_text('''#include "sys.h"
typedef struct { uint16_t TxHead, TxTail; uint8_t TxBusy; } UART_TYPE;
extern UART_TYPE Uart4;
void UartSendData(UART_TYPE *, const uint8_t *, uint16_t);
''')
        (folder / 'i2c.h').write_text('''#include "sys.h"
void I2cWriteSingleByte(uint8_t, uint8_t);
void I2cWriteMultipleBytes(uint8_t, uint8_t *, uint8_t);
uint8_t I2cReadSingleByte(uint8_t);
void I2cReadMultipleBytes(uint8_t, uint8_t *, uint8_t);
''')
        core = (ROOT / 'include/sys.c').read_text(encoding='utf-8')
        crc = core[core.index('uint16_t crc_16 ('):]
        (folder / 'crc_impl.h').write_text(crc[:crc.index('\n}') + 2], encoding='utf-8')
        # Python's standard calendar is independent of the firmware parser.
        dates = []
        for year in range(2000, 2100):
            for month in range(1, 13):
                day = calendar.monthrange(year, month)[1]
                week = (datetime.date(year, month, day).weekday() + 1) % 7
                dates.append(f'{{{year},{month},{day},{week}}}')
        (folder / 'time_calendar_cases.h').write_text(
            'static const unsigned calendar_cases[][4] = {\n' + ',\n'.join(dates) + '\n};\n')
        cls.executable = folder / ('test.exe' if os.name == 'nt' else 'test')
        built = subprocess.run([
            compiler, '-std=c99', '-Wno-unknown-pragmas', '-I', str(folder),
            '-I', str(ROOT / 'modules'), str(ROOT / 'tests/v851_time_harness.c'),
            '-o', str(cls.executable)], capture_output=True, text=True)
        if built.returncode:
            raise AssertionError(built.stdout + built.stderr)

    def run_case(self, case):
        result = subprocess.run([str(self.executable), case], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_sample_updates_rtc_and_screen_in_one_task_without_network_ready(self):
        self.run_case('sample')

    def test_all_month_ends_and_weekdays_across_2000_to_2099(self):
        self.run_case('calendar')

    def test_year_time_and_calendar_range_limits(self):
        self.run_case('ranges')

    def test_exact_ascii_format_and_field_structure(self):
        self.run_case('fields')

    def test_outer_frame_lengths_and_other_commands_do_not_apply(self):
        self.run_case('frames')

    def test_mixed_segments_are_validated_before_any_write(self):
        self.run_case('atomic')

    def test_multiple_time_segments_use_last_valid_value_and_reject_partial_updates(self):
        self.run_case('multiple')


if __name__ == '__main__':
    unittest.main()
