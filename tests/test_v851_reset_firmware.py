"""Execute the production protocol/Wi-Fi/application C code with mocked hardware."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import unittest

from tools import t5l_serial_simulator as sim
from tools import v851_factory_image as factory_image

ROOT = Path(__file__).resolve().parents[1]


def write_protocol_dependency_stubs(folder):
    """Older protocol harnesses must never unexpectedly execute a password change."""
    stub = folder / 'protocol_dependency_stubs.c'
    stub.write_text('''#include <assert.h>
#include <stdint.h>
uint8_t Set_Sys_Password(uint8_t *old_value, uint8_t *new_value, uint8_t *confirm)
{
    (void)old_value; (void)new_value; (void)confirm;
    assert(0 && "unexpected password change in a non-password harness");
    return 2;
}
void Set_Wifi_Sta(uint16_t status) { (void)status; }
void Set_Bound_Sta(uint16_t status) { (void)status; }
''', encoding='utf-8')
    return stub


class ResetFirmwareTests(unittest.TestCase):
    def test_reset_wire_format(self):
        frame = bytes.fromhex('AA 55 00 0A 39 6E 00 04 01 00 01 01 3C DF')
        self.assertEqual(sim.encode_tlv_frame(0x39, [(0x6E, [sim.TlvField(1, b'\x01')])]), frame)
        self.assertEqual(sim.decode_tlv_frame(frame).command, 0x39)
        self.assertEqual(sim.crc16_modbus(frame[4:]), 0)
        for index in range(4, len(frame)):
            damaged = bytearray(frame)
            damaged[index] ^= 1
            with self.subTest(index=index), self.assertRaises(sim.ProtocolError):
                sim.decode_tlv_frame(bytes(damaged))
        with self.assertRaises(sim.ProtocolError):
            sim.decode_tlv_frame(bytes.fromhex('AA 55 00 08 39 6E 00 04 01 00 01 01'))
        boundary = sim.encode_tlv_frame(0x39, [(0x6E, [sim.TlvField(1, b'x' * 2035)])])
        self.assertEqual(len(boundary), 2048)
        self.assertEqual(len(sim.decode_tlv_frame(boundary).segments[0].fields[0].value), 2035)
        with self.assertRaises(ValueError):
            sim.encode_tlv_frame(0x39, [(0x6E, [sim.TlvField(1, b'x' * 2036)])])

    def test_reset_requires_existing_password_check(self):
        source = (ROOT / 'modules/t5l_stc.c').read_text(encoding='utf-8')
        branch = source.split('case 0x2801:', 1)[1].split('case 0x2802:', 1)[0]
        success, failure = branch.split('else', 1)
        self.assertLess(success.index('if (compare_passwd(u8buf))'), success.index('V851ProtocolRequestFactoryReset();'))
        self.assertIn('t5l_factory_reset_pending = 1U;', success)
        self.assertNotIn('nor_flash_write', branch)
        self.assertNotIn('Flash_DataInit', branch)
        self.assertNotIn('V851ProtocolRequestFactoryReset', failure)
        self.assertIn('key_value = 0;\n        write_dgus_vp(0x5300', source)
        poll = source.split('void T5L_Stc_Poll(void)', 1)[1].split('//系统配置', 1)[0]
        self.assertLess(poll.index('T5lStcServiceFactoryReset()'), poll.index('Flash_SaveData()'))

    def test_production_c_behavior(self):
        self.run_c_harness()

    def test_network_status(self):
        self.run_c_harness('network')

    def test_indicator_leds(self):
        self.run_c_harness(harness='v851_indicator_led_harness.c')

    def test_factory_flash_persistence(self):
        self.run_c_harness('factory')

    def test_factory_image_matches_firmware(self):
        record = factory_image.build_record(factory_image.defaults())
        self.assertEqual(len(record), 256)
        self.assertEqual(factory_image.crc16(record), 0)
        self.assertEqual(record, factory_image.build_record(factory_image.defaults('T5F')))
        with tempfile.TemporaryDirectory(prefix='t5l-factory-image-') as directory:
            image = Path(directory) / 'factory.bin'
            image.write_bytes(record)
            self.run_c_harness('factory-image', str(image))
        for name, _, _, capacity in factory_image.FIELDS:
            for invalid in ('', 'X' * capacity, 'bad\0value', '中文'):
                values = factory_image.defaults()
                values[name] = invalid
                with self.subTest(name=name, value=invalid), self.assertRaises(ValueError):
                    factory_image.build_record(values)

    def run_c_harness(self, *args, harness='v851_reset_firmware_harness.c'):
        compiler = os.environ.get('HOST_CC') or shutil.which('clang') or shutil.which('gcc')
        local = Path('D:/youngwork/tools/llvm-mingw-20250709-ucrt-x86_64/bin/clang.exe')
        if not compiler and local.exists():
            compiler = str(local)
        if not compiler:
            self.skipTest('Set HOST_CC to a native clang/gcc compiler to execute C tests')
        with tempfile.TemporaryDirectory(prefix='t5l-reset-test-') as directory:
            folder = Path(directory)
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
#define sysPOPUP_TOUCH_OVERLAY 0x01U
void T5lNorFlashRW(uint8_t, uint8_t, uint16_t, uint16_t, uint8_t *, uint16_t);
void write_dgus_vp(uint32_t, const uint8_t *, uint16_t);
void read_dgus_vp(uint32_t, uint8_t *, uint16_t);
void SwitchPageById(uint8_t);
void ShowPopupPageById(uint16_t, uint8_t);
void ClosePopupPage(void);
uint16_t ReadPageId(void);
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
            # Compile the actual platform CRC and the actual reset branch/service,
            # with flash/password/UI hardware calls supplied by the harness.
            core = (ROOT / 'include/sys.c').read_text(encoding='utf-8')
            crc = core[core.index('uint16_t crc_16 ('):]
            (folder / 'crc_impl.h').write_text(crc[:crc.index('\n}') + 2], encoding='utf-8')
            stc = (ROOT / 'modules/t5l_stc.c').read_text(encoding='utf-8')
            if harness == 'v851_password_harness.c':
                implementations = []
                for name in ('Start_Once_SaveData', 'Set_Sys_Password'):
                    match = re.search(r'^(?:void|uint8_t) ' + name + r'\(', stc, re.M)
                    self.assertIsNotNone(match, name)
                    start = match.start()
                    implementations.append(stc[start:stc.index('\n}', start) + 2])
                (folder / 'password_stc_impl.h').write_text(
                    '\n'.join(implementations), encoding='utf-8')
            switch = stc[stc.index('void Dev_Switch_Ctrl('):]
            (folder / 'switch_impl.h').write_text(switch[:switch.index('\n}') + 2], encoding='utf-8')
            header = (ROOT / 'modules/t5l_stc.h').read_text(encoding='utf-8')
            constants = '\n'.join(re.findall(r'^#define (?:DATALEN|MAIN_ADDR|BACK_ADDR|MAIN_DATA_ADDR|BACK_DATA_ADDR) .*$', header, re.M))
            service = stc.split('static uint8_t T5lStcServiceFactoryReset(void)', 1)[1].split('\n}', 1)[0] + '\n}\n'
            branch = stc.split('case 0x2801:', 1)[1].split('case 0x2802:', 1)[0]
            (folder / 'factory_reset_stc.h').write_text(constants + '''
static uint8_t t5l_factory_reset_pending;
static uint8_t T5lStcServiceFactoryReset(void)''' + service + '''
static void TestResetKeyScan(void)
{
    uint8_t u8buf[64];
    uint16_t key_value;
    read_dgus_vp(0x5300, (uint8_t *)&key_value, 1);
    switch(key_value) {
    case 0x2801:''' + branch + '''
    default: break;
    }
    key_value = 0;
    write_dgus_vp(0x5300, (uint8_t *)&key_value, 1);
}
''', encoding='utf-8')
            executable = folder / ('test.exe' if os.name == 'nt' else 'test')
            command = [compiler, '-std=c99', '-Wno-unknown-pragmas', '-I', str(folder),
                       '-I', str(ROOT / 'modules'), str(ROOT / 'tests' / harness),
                       '-o', str(executable)]
            if harness != 'v851_password_harness.c':
                command.append(str(write_protocol_dependency_stubs(folder)))
            built = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            result = subprocess.run([str(executable), *args], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
