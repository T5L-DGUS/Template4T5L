"""Run the cloud SettingsState codec, command, and report handlers with real cJSON."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


def c_function(source, signature):
    start = source.index(signature)
    return source[start:source.index('\n}', start) + 2]


class CloudSettingsTests(unittest.TestCase):
    def test_cloud_settings_behavior(self):
        compiler = os.environ.get('HOST_CC') or shutil.which('clang') or shutil.which('gcc')
        local = Path('D:/youngwork/tools/llvm-mingw-20250709-ucrt-x86_64/bin/clang.exe')
        if not compiler and local.exists():
            compiler = str(local)
        if not compiler:
            self.skipTest('Set HOST_CC to a native clang/gcc compiler')
        cjson = Path(os.environ.get('CJSON_SOURCE',
            'D:/youngwork/tools/esp-idf-v5.4.2/components/json/cJSON/cJSON.c'))
        if not cjson.exists():
            self.skipTest('Set CJSON_SOURCE to cJSON.c to execute cloud JSON tests')
        source = (ROOT / 'docs/mqttssl_worker.c').read_text(encoding='utf-8')
        worker = (ROOT / 'docs/tlv_worker.c').read_text(encoding='utf-8')
        settings_row = next(line for line in worker.splitlines()
                            if '{ TLV_STRUCT_SETTINGS,' in line)
        self.assertIn('handle_settings_state_tlv', settings_row)
        self.assertIn('handle_device_settings_set(mosq, &cmd);', source)
        implementation = '\n'.join([
            c_function(source, 'int actuator_command_send_uart('),
            c_function(source, 'static int settings_json_int('),
            c_function(source, 'static int settings_json_display('),
            c_function(source, 'static int settings_json_patch('),
            c_function(source, 'void handle_device_settings_set('),
            c_function(worker, 'static int handle_settings_state_tlv('),
        ])
        with tempfile.TemporaryDirectory(prefix='t5l-cloud-settings-') as directory:
            folder = Path(directory)
            (folder / 'config.h').write_text('''#pragma once
#include <stddef.h>
typedef struct { int is_alarm; char code[64]; char level[32];
    int recovered; char payload[512]; } EventAlarmTlv;
''', encoding='utf-8')
            (folder / 'mosquitto.h').write_text('struct mosquitto;\n', encoding='utf-8')
            (folder / 'cloud_settings_impl.h').write_text(implementation, encoding='utf-8')
            (folder / 'harness.c').write_text(HARNESS, encoding='utf-8')
            executable = folder / 'settings.exe'
            result = subprocess.run([
                compiler, '-std=c99', '-Wall', '-Wextra',
                '-Wno-unused-parameter', '-Wno-unused-function',
                '-I', str(folder), '-I', str(ROOT / 'docs'), '-I', str(cjson.parent),
                str(folder / 'harness.c'), str(ROOT / 'docs/tlv_codec.c'), str(cjson),
                '-o', str(executable),
            ], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(executable)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "tlv_codec.h"

#define printf_info(...) ((void)0)
DeviceFullState g_device_state;
typedef union { SettingsState settings; } TlvStructUnion;
static int queue_token, queue_failure, sends;
static void *queue_2_uart = &queue_token;
static uint8_t frame[128];
static int frame_length;
static char ack_status[24], ack_error[32];

static int tiny_queue_push(void *queue, void *message)
{
    assert(queue == queue_2_uart);
    if (queue_failure) return -1;
    uint8_t *p = message;
    frame_length = 4 + ((int)p[2] << 8) + p[3];
    assert(frame_length <= (int)sizeof(frame));
    memcpy(frame, p, frame_length);
    assert(p[4] == 0x35 && p[5] == 0x08);
    assert(frame_length == 8 + ((int)p[6] << 8) + p[7]);
    ++sends;
    free(message);
    return 0;
}

int command_ack_publish(struct mosquitto *mosq, const ServerCommand *cmd,
                        const char *status, const char *session_id,
                        const char *provider, const char *camera_status,
                        const char *error_code)
{
    strcpy(ack_status, status);
    strcpy(ack_error, error_code ? error_code : "");
    return 0;
}

#include "cloud_settings_impl.h"

static void send_settings(const char *json)
{
    ServerCommand command = {0};
    strcpy(command.params_json, json);
    handle_device_settings_set(NULL, &command);
}

static void expect_rejected_wire(const uint8_t *wire, int size)
{
    SettingsState output, before;
    memset(&output, 0xA5, sizeof(output));
    before = output;
    assert(settings_state_tlv_unpack(&output, wire, size) < 0);
    assert(memcmp(&output, &before, sizeof(output)) == 0);
}

int main(void)
{
    SettingsState state = {0}, decoded;
    strcpy(state.temperature_unit, "C");
    state.display.brightness_percent = 80;
    state.display.screen_timeout_minutes = 10;
    state.display.screen_mode = SCREEN_MODE_SCREEN_SAVER;
    state.volume_percent = 60;
    strcpy(state.language, "zh-CN");
    state.local_password_enabled = 0;
    const uint8_t expected[] = {
        1,0,1,'C', 2,0,12, 1,0,1,80, 2,0,1,10, 3,0,1,0,
        3,0,1,60, 4,0,5,'z','h','-','C','N', 5,0,1,0};
    uint8_t wire[64];
    assert(settings_state_tlv_pack(&state, wire, sizeof(wire)) == 35);
    assert(memcmp(wire, expected, 35) == 0);
    assert(settings_state_tlv_unpack(&decoded, wire, 35) == 35);
    assert(decoded.fields_present == TLV_SETTINGS_ALL);
    assert(decoded.display_fields_present == TLV_DISPLAY_ALL);
    assert(decoded.display.screen_timeout_minutes == 10);
    assert(strcmp(decoded.language, "zh-CN") == 0);
    assert(settings_state_tlv_pack(&state, wire, 34) < 0);
    assert(display_settings_tlv_pack(&state.display, wire, sizeof(wire)) == 12);

    /* Accept all documented values and no truncation/implicit enum fallback. */
    const char *languages[] = {"zh-CN", "ja-JP", "ko-KR", "en-US"};
    for (int i = 0; i < 4; ++i) {
        strcpy(state.language, languages[i]);
        strcpy(state.temperature_unit, i & 1 ? "F" : "C");
        state.display.screen_timeout_minutes = 5 + (i % 3) * 5;
        state.display.screen_mode = (ScreenMode)(i & 1);
        state.local_password_enabled = i & 1;
        assert(settings_state_tlv_pack(&state, wire, sizeof(wire)) == 35);
        assert(settings_state_tlv_unpack(&decoded, wire, 35) == 35);
        assert(strcmp(decoded.language, languages[i]) == 0);
    }
    state.display.screen_timeout_minutes = 0;
    assert(settings_state_tlv_pack(&state, wire, sizeof(wire)) < 0);
    state.display.screen_timeout_minutes = 10;
    state.volume_percent = 101;
    assert(settings_state_tlv_pack(&state, wire, sizeof(wire)) < 0);
    state.volume_percent = 60;
    strcpy(state.language, "de-DE");
    assert(settings_state_tlv_pack(&state, wire, sizeof(wire)) < 0);

    uint8_t invalid[][12] = {
        {1,0,1,'K'}, {1,0,2,'C','F'}, {3,0,1,101}, {5,0,1,2},
        {2,0,4,1,0,1,101}, {2,0,4,2,0,1,6}, {2,0,4,3,0,1,2},
        {2,0,4,1,0,2,80}, {3,0,1,20,3,0,1,30},
        {2,0,8,1,0,1,20,1,0,1,30}, {4,0,5,'d','e','-','D','E'},
    };
    const int invalid_lengths[] = {4,5,4,4,7,7,7,7,8,11,8};
    for (unsigned i = 0; i < sizeof(invalid_lengths)/sizeof(invalid_lengths[0]); ++i)
        expect_rejected_wire(invalid[i], invalid_lengths[i]);
    expect_rejected_wire(expected, 34);
    const uint8_t unknown[] = {0xEE,0,2,1,2,3,0,1,0};
    assert(settings_state_tlv_unpack(&decoded, unknown, sizeof(unknown)) == sizeof(unknown));
    assert(decoded.fields_present == TLV_SETTINGS_VOLUME && decoded.volume_percent == 0);

    send_settings("{\"settings\":{\"temperature_unit\":\"C\",\"display\":{\"brightness_percent\":80,\"screen_timeout_minutes\":10,\"screen_mode\":\"SCREEN_SAVER\"},\"volume_percent\":60,\"language\":\"zh-CN\",\"local_password_enabled\":false}}");
    assert(strcmp(ack_status, "SUCCESS") == 0 && frame_length == 43);
    assert(frame[2] == 0 && frame[3] == 0x27 && frame[7] == 0x23);
    assert(memcmp(frame + 8, expected, sizeof(expected)) == 0);
    SettingsState saved = g_device_state.settings;
    send_settings("{\"settings\":{\"volume_percent\":0}}");
    const uint8_t volume[] = {3,0,1,0};
    assert(frame_length == 12 && memcmp(frame + 8, volume, 4) == 0);
    assert(g_device_state.settings.volume_percent == 0);
    assert(g_device_state.settings.display.brightness_percent == 80);
    assert(strcmp(g_device_state.settings.language, "zh-CN") == 0);
    send_settings("{\"settings\":{\"display\":{\"brightness_percent\":0}}}");
    const uint8_t brightness[] = {2,0,4,1,0,1,0};
    assert(frame_length == 15 && memcmp(frame + 8, brightness, 7) == 0);
    assert(g_device_state.settings.display.brightness_percent == 0);
    assert(g_device_state.settings.display.screen_timeout_minutes == 10);
    send_settings("{\"settings\":{\"local_password_enabled\":true}}");
    assert(frame_length == 12 && frame[8] == 5 && frame[11] == 1);
    assert(g_device_state.settings.local_password_enabled == 1);

    saved = g_device_state.settings;
    const char *bad_json[] = {
        "{}", "{\"settings\":\"{}\"}", "{\"settings\":{}}", "{\"settings\":{\"display\":{}}}",
        "{\"settings\":{\"temperature_unit\":\"CF\"}}", "{\"settings\":{\"language\":\"de-DE\"}}",
        "{\"settings\":{\"volume_percent\":true}}", "{\"settings\":{\"volume_percent\":50.5}}",
        "{\"settings\":{\"volume_percent\":101}}", "{\"settings\":{\"local_password_enabled\":2}}",
        "{\"settings\":{\"display\":{\"screen_timeout_minutes\":6}}}",
        "{\"settings\":{\"display\":{\"screen_mode\":\"UNKNOWN\"}}}",
        "{\"settings\":{\"display\":{\"brightness_percent\":-1}}}",
        "{\"settings\":{\"volume_percent\":20,\"display\":{\"screen_mode\":2}}}",
        "{\"settings\":{\"volume_percent\":20,\"volume_percent\":30}}",
    };
    int before = sends;
    for (unsigned i = 0; i < sizeof(bad_json)/sizeof(bad_json[0]); ++i) {
        send_settings(bad_json[i]);
        assert(strcmp(ack_error, CMD_ACK_ERROR_INVALID_PARAM) == 0 && sends == before);
        assert(memcmp(&saved, &g_device_state.settings, sizeof(saved)) == 0);
    }
    queue_failure = 1;
    send_settings("{\"settings\":{\"volume_percent\":70}}");
    assert(strcmp(ack_error, CMD_ACK_ERROR_BUSY) == 0 && sends == before);
    assert(memcmp(&saved, &g_device_state.settings, sizeof(saved)) == 0);
    queue_failure = 0;
    ServerCommand expired = {0};
    strcpy(expired.params_json, "{\"settings\":{\"volume_percent\":70}}");
    expired.data_expire_at = (int64_t)time(NULL) - 1;
    handle_device_settings_set(NULL, &expired);
    assert(strcmp(ack_error, CMD_ACK_ERROR_EXPIRED) == 0 && sends == before);

    /* Screen reports merge only fields present, including individual display fields. */
    TlvStructUnion report;
    const uint8_t reported[] = {2,0,4,2,0,1,15,4,0,5,'j','a','-','J','P'};
    assert(settings_state_tlv_unpack(&report.settings, reported, sizeof(reported)) == sizeof(reported));
    assert(handle_settings_state_tlv(&report) == 0);
    assert(g_device_state.settings.display.screen_timeout_minutes == 15);
    assert(g_device_state.settings.display.brightness_percent == saved.display.brightness_percent);
    assert(strcmp(g_device_state.settings.language, "ja-JP") == 0);
    assert(g_device_state.settings.local_password_enabled == saved.local_password_enabled);
    assert(g_device_state.settings.volume_percent == saved.volume_percent);
    return 0;
}
'''


if __name__ == '__main__':
    unittest.main()
