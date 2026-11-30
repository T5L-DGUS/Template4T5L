"""Exercise the cloud reference filter codec, JSON mapping, and command handler."""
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


class CloudFilterTests(unittest.TestCase):
    def test_cloud_filter_behavior(self):
        compiler = os.environ.get('HOST_CC') or shutil.which('clang') or shutil.which('gcc')
        local_cc = Path('D:/youngwork/tools/llvm-mingw-20250709-ucrt-x86_64/bin/clang.exe')
        if not compiler and local_cc.exists():
            compiler = str(local_cc)
        if not compiler:
            self.skipTest('Set HOST_CC to a native clang/gcc compiler')
        cjson = Path(os.environ.get(
            'CJSON_SOURCE',
            'D:/youngwork/tools/esp-idf-v5.4.2/components/json/cJSON/cJSON.c'))
        if not cjson.exists():
            self.skipTest('Set CJSON_SOURCE to cJSON.c to execute cloud JSON tests')

        source = (ROOT / 'docs/mqttssl_worker.c').read_text(encoding='utf-8')
        enums = source[source.index('#define MATCH_STR'):source.index('void device_full_state_from_mqtt_config')]
        json_macro = source[source.index('#define ADD_BOOL_IF_NOT_ZERO'):source.index('\n', source.index('#define ADD_BOOL_IF_NOT_ZERO'))]
        implementation = '\n'.join([
            c_function(source, 'int actuator_command_send_uart('),
            c_function(source, 'static double params_get_double('),
            c_function(source, 'void handle_filter_set('),
            source[source.index('static pthread_mutex_t mqtt_network_status_mutex'):source.index('/* Callback called when the client receives a CONNACK')],
            c_function(source, 'void on_connect('),
            c_function(source, 'void on_disconnect('),
            enums,
            json_macro,
            c_function(source, 'char *device_full_state_to_json('),
            c_function(source, 'int device_full_state_parse_from_json('),
        ])
        self.assertIn('strcmp(cmd.cmd, "filter.set")', source)
        self.assertIn('handle_filter_set(mosq, &cmd);', source)
        with tempfile.TemporaryDirectory(prefix='t5l-cloud-filter-') as directory:
            folder = Path(directory)
            # EventAlarmTlv belongs to the omitted cloud config dependency.
            (folder / 'config.h').write_text('''#pragma once
#include <stddef.h>
typedef struct { int is_alarm; char code[64]; char level[32];
    int recovered; char payload[512]; } EventAlarmTlv;
''', encoding='utf-8')
            (folder / 'mosquitto.h').write_text('struct mosquitto;\n', encoding='utf-8')
            (folder / 'cloud_filter_impl.h').write_text(implementation, encoding='utf-8')
            (folder / 'harness.c').write_text(HARNESS, encoding='utf-8')
            executable = folder / 'cloud_filter.exe'
            result = subprocess.run([
                compiler, '-std=c99', '-Wall', '-Wextra', '-pthread',
                '-Wno-unused-parameter', '-Wno-unused-function',
                '-I', str(folder), '-I', str(ROOT / 'docs'), '-I', str(cjson.parent),
                str(folder / 'harness.c'), str(ROOT / 'docs/tlv_codec.c'), str(cjson),
                '-o', str(executable),
            ], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            runtime_env = os.environ.copy()
            runtime_env['PATH'] = str(Path(compiler).parent) + os.pathsep + runtime_env.get('PATH', '')
            result = subprocess.run([str(executable)], capture_output=True, text=True, env=runtime_env)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include "cJSON.h"
#include "tlv_codec.h"

#define printf_info(...) ((void)0)
#define DEVICE_SN "TEST"
#define MOSQ_ERR_SUCCESS 0
DeviceFullState g_device_state;
MqttConfig g_mqtt_config;
static int queue_token, queue_failure, sends;
static void *queue_2_uart = &queue_token;
static uint8_t sent_frame[128];
static int sent_length;
static char ack_status[24], ack_error[32];
static int network_count, network_states[32];

static int _get_ip(char *ip)
{
    strcpy(ip, "192.0.2.10");
    return 1;
}

static int mosquitto_disconnect(struct mosquitto *mosq) { return 0; }
static int mosquitto_subscribe(struct mosquitto *mosq, int *mid, const char *topic, int qos) { return 0; }

static int tiny_queue_push(void *queue, void *message)
{
    assert(queue == queue_2_uart);
    if (queue_failure) return -1;
    uint8_t *p = message;
    sent_length = 4 + ((int)p[2] << 8) + p[3];
    assert(sent_length <= (int)sizeof(sent_frame));
    memcpy(sent_frame, p, sent_length);
    if (p[5] == TLV_STRUCT_NETWORK) {
        NetworkState network;
        assert(network_state_tlv_unpack(&network, p + 8, sent_length - 8) == sent_length - 8);
        assert(strcmp(network.ip, "192.0.2.10") == 0);
        assert(network_count < 32);
        network_states[network_count++] = network.mqtt_connected;
    }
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

#include "cloud_filter_impl.h"

int main(void)
{
    uint8_t fields[12];
    ActuatorFilter input = {0}, output = {0};
    input.life_percent = 80;
    input.need_replace = 0;
    for (int period = 1; period <= 3; ++period) {
        const uint8_t expected[] = {1, 0, 1, 80, 2, 0, 1, 0, 3, 0, 1, (uint8_t)period};
        input.period_months = period;
        assert(actuator_filter_tlv_pack(&input, fields, sizeof(fields)) == 12);
        assert(memcmp(fields, expected, sizeof(fields)) == 0);
        assert(actuator_filter_tlv_unpack(&output, fields, sizeof(fields)) == 12);
        assert(output.life_percent == 80 && output.need_replace == 0);
        assert(output.period_months == period);
    }
    assert(actuator_filter_tlv_pack(&input, fields, 11) < 0);
    assert(actuator_filter_tlv_unpack(&output, fields, 11) < 0);
    const uint8_t malformed[] = {3, 0, 2, 0, 3};
    assert(actuator_filter_tlv_unpack(&output, malformed, sizeof(malformed)) < 0);
    assert(actuator_filter_tlv_unpack(&output, fields, 8) == 8);
    assert(output.life_percent == 80 && output.need_replace == 0);
    const uint8_t unknown[] = {0xFE, 0, 1, 99, 3, 0, 1, 2};
    assert(actuator_filter_tlv_unpack(&output, unknown, sizeof(unknown)) == 8);
    assert(output.period_months == 2);

    ActuatorState actuators = {0}, decoded = {0};
    uint8_t aggregate[512];
    actuators.filter = input;
    int n = actuator_state_tlv_pack(&actuators, aggregate, sizeof(aggregate));
    assert(n > 0 && actuator_state_tlv_unpack(&decoded, aggregate, n) == n);
    assert(decoded.filter.period_months == 3 && decoded.filter.life_percent == 80);

    DeviceFullState state = {0}, parsed = {0};
    state.actuators.filter = input;
    char *json = device_full_state_to_json(&state);
    assert(json && strstr(json, "\"period_months\":3"));
    assert(device_full_state_parse_from_json(json, &parsed) == 0);
    free(json);
    assert(parsed.actuators.filter.life_percent == 80);
    assert(parsed.actuators.filter.need_replace == 0);
    assert(parsed.actuators.filter.period_months == 3);
    assert(device_full_state_parse_from_json(
        "{\"actuators\":{\"filter\":{\"life_percent\":0,\"need_replace\":true,\"period_months\":1}}}", &parsed) == 0);
    assert(parsed.actuators.filter.life_percent == 0);
    assert(parsed.actuators.filter.need_replace == 1 && parsed.actuators.filter.period_months == 1);

    ServerCommand command = {0};
    g_device_state.actuators.filter.life_percent = 17;
    g_device_state.actuators.filter.need_replace = 1;
    for (int period = 1; period <= 3; ++period) {
        snprintf(command.params_json, sizeof(command.params_json), "{\"period_months\":%d}", period);
        handle_filter_set(NULL, &command);
        assert(strcmp(ack_status, "SUCCESS") == 0);
        const uint8_t expected[] = {0xAA, 0x55, 0, 8, 0x35, 0x69, 0, 4, 3, 0, 1, (uint8_t)period};
        assert(sent_length == sizeof(expected) && memcmp(sent_frame, expected, sizeof(expected)) == 0);
        assert(g_device_state.actuators.filter.period_months == period);
        assert(g_device_state.actuators.filter.life_percent == 17);
        assert(g_device_state.actuators.filter.need_replace == 1);
    }
    int before = sends;
    handle_filter_set(NULL, &command);
    assert(sends == before + 1);
    before = sends;
    const char *invalid[] = {"{}", "{", "{\"period_months\":0}", "{\"period_months\":4}",
        "{\"period_months\":-1}", "{\"period_months\":1.5}", "{\"period_months\":true}",
        "{\"period_months\":\"2\"}", "{\"period_months\":null}"};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        strcpy(command.params_json, invalid[i]);
        handle_filter_set(NULL, &command);
        assert(sends == before && strcmp(ack_error, CMD_ACK_ERROR_INVALID_PARAM) == 0);
    }
    strcpy(command.params_json, "{\"period_months\":2}");
    command.data_expire_at = (int64_t)time(NULL) - 1;
    handle_filter_set(NULL, &command);
    assert(sends == before && strcmp(ack_error, CMD_ACK_ERROR_EXPIRED) == 0);
    command.data_expire_at = 0;
    queue_failure = 1;
    handle_filter_set(NULL, &command);
    assert(sends == before && strcmp(ack_error, CMD_ACK_ERROR_BUSY) == 0);
    assert(g_device_state.actuators.filter.period_months == 3);
    assert(g_device_state.actuators.filter.life_percent == 17);
    assert(g_device_state.actuators.filter.need_replace == 1);

    queue_failure = 0;
    on_connect(NULL, NULL, 0);
    assert(network_count == 1 && network_states[0] == 1);
    assert(g_mqtt_config.mqtt_connected == 1);
    assert(g_device_state.network.mqtt_connected == 1);
    assert(g_device_state.device.online_status == ONLINE_STATUS_ONLINE);
    mqtt_network_status_retry();
    assert(network_count == 1);
    on_disconnect(NULL, NULL, 0);
    assert(network_count == 2 && network_states[1] == 0);
    assert(g_device_state.device.online_status == ONLINE_STATUS_OFFLINE);

    queue_failure = 1;
    on_connect(NULL, NULL, 0);
    assert(network_count == 2);
    queue_failure = 0;
    mqtt_network_status_retry();
    assert(network_count == 3 && network_states[2] == 1);

    /* Failed disconnect followed by a fast reconnect must retain both edges. */
    queue_failure = 1;
    on_disconnect(NULL, NULL, 0);
    on_connect(NULL, NULL, 0);
    assert(network_count == 3);
    queue_failure = 0;
    mqtt_network_status_retry();
    assert(network_count == 5 && network_states[3] == 0 && network_states[4] == 1);
    mqtt_network_status_retry();
    assert(network_count == 5);
    /* Repeated failures stay bounded and discard obsolete connection attempts. */
    queue_failure = 1;
    for (int i = 0; i < 10; ++i) {
        on_disconnect(NULL, NULL, 0);
        on_connect(NULL, NULL, 0);
    }
    on_disconnect(NULL, NULL, 0);
    queue_failure = 0;
    mqtt_network_status_retry();
    assert(network_count == 6 && network_states[5] == 0);
    on_connect(NULL, NULL, 5);
    assert(network_count == 7 && network_states[6] == 0);
    assert(g_mqtt_config.mqtt_connected == 0);
    /* Neither event handling nor retry resets the actuator cache. */
    assert(g_device_state.actuators.filter.period_months == 3);
    assert(g_device_state.actuators.filter.life_percent == 17);
    assert(g_device_state.actuators.filter.need_replace == 1);
    return 0;
}
'''


if __name__ == '__main__':
    unittest.main()
