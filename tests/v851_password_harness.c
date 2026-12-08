#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "t5l_stc.h"
#include "v851_protocol.c"
#include "crc_impl.h"

UART_TYPE Uart4;
DeviceCtrl G_Device_Ctrl;
static uint8_t vp[0x10000U * 2U];
static uint8_t sent[32][V851_TLV_FRAME_MAX];
static uint16_t sent_length[32];
static unsigned sent_count, password_calls, applied, application_calls;
static uint32_t mock_tick;

uint32_t GetSysTick(void) { return mock_tick; }
void write_dgus_vp(uint32_t addr, const uint8_t *bytes, uint16_t words)
{ assert(addr + words <= 0x10000U); memcpy(vp + addr * 2, bytes, words * 2); }
void read_dgus_vp(uint32_t addr, uint8_t *bytes, uint16_t words)
{ assert(addr + words <= 0x10000U); memcpy(bytes, vp + addr * 2, words * 2); }
void UartSendData(UART_TYPE *uart, const uint8_t *bytes, uint16_t length)
{
    (void)uart;
    assert(sent_count < 32 && length <= sizeof(sent[0]));
    memcpy(sent[sent_count], bytes, length);
    sent_length[sent_count++] = length;
}
void V851FactoryInit(void) {}
uint8_t V851FactoryReady(void) { return 0; }
uint16_t V851FactoryBuildFields(uint8_t *bytes, uint16_t capacity)
{ (void)bytes; (void)capacity; return 0; }
void V851WifiClearCredentials(void) {}
void V851TlvApplicationFactoryReset(void) {}
void V851NetworkStatusReset(void) {}
void V851NetworkStatusTask(uint32_t tick) { (void)tick; }
void V851TlvApplicationSegment(uint8_t command, const V851TlvSegment *segment)
{ (void)command; (void)segment; ++application_calls; }
uint8_t V851ControlInfoValidateSegment(uint8_t type, const uint8_t *bytes, uint16_t length)
{ (void)type; (void)bytes; (void)length; return 1; }
uint8_t V851ControlInfoApplySegment(uint8_t type, const uint8_t *bytes, uint16_t length)
{ (void)type; (void)bytes; (void)length; ++applied; return 1; }
uint8_t V851ControlInfoReportStructType(uint8_t index)
{ return index == V851_CONTROL_SETTINGS_INDEX ? 8 : (index ? (uint8_t)(0x60 + index) : 5); }
uint16_t V851ControlInfoBuildFields(uint8_t type, uint8_t *bytes, uint16_t capacity)
{ (void)type; (void)bytes; (void)capacity; return 0; }
uint16_t V851ControlInfoScanChanged(void) { return 0; }

/* The production setter and persistence scheduler run unchanged. Count calls
 * at their boundary to prove that busy/duplicate requests never reapply. */
#define Set_Sys_Password RealSetSysPassword
#include "password_stc_impl.h"
#undef Set_Sys_Password
uint8_t Set_Sys_Password(uint8_t *old_value, uint8_t *new_value, uint8_t *confirm)
{ ++password_calls; return RealSetSysPassword(old_value, new_value, confirm); }

static void start(void)
{
    memset(&G_Device_Ctrl, 0, sizeof(G_Device_Ctrl));
    memset(&Uart4, 0, sizeof(Uart4));
    memset(vp, 0, sizeof(vp));
    memcpy(G_Device_Ctrl.Cfg.passwd, "1234", 4);
    G_Device_Ctrl.Cfg.local_password_enabled = 1;
    mock_tick = 0;
    sent_count = password_calls = applied = application_calls = 0;
    V851ProtocolInit(); V851ProtocolTask();
    assert(sent_count == 1 && sent[0][4] == 0x35 && sent[0][5] == 0x0A);
    sent_count = 0;
}

static void id_bytes(uint8_t *id, uint8_t value) { memset(id, value, 32); }
static void append(uint8_t *fields, uint16_t *length, uint8_t tag,
                   const uint8_t *value, uint16_t size)
{
    assert(*length + 3U + size <= 512U);
    fields[(*length)++] = tag;
    fields[(*length)++] = (uint8_t)(size >> 8);
    fields[(*length)++] = (uint8_t)size;
    if(size) memcpy(fields + *length, value, size);
    *length = (uint16_t)(*length + size);
}

static uint16_t make_frame(uint8_t *frame, const uint8_t *fields, uint16_t length)
{
    frame[0] = 0xAA; frame[1] = 0x55;
    frame[2] = (uint8_t)((length + 4U) >> 8); frame[3] = (uint8_t)(length + 4U);
    frame[4] = 0x35; frame[5] = 0x0B;
    frame[6] = (uint8_t)(length >> 8); frame[7] = (uint8_t)length;
    if(length) memcpy(frame + 8, fields, length);
    return (uint16_t)(length + 8U);
}

static void receive_fields(const uint8_t *fields, uint16_t length)
{
    uint8_t frame[528];
    uint16_t size = make_frame(frame, fields, length);
    V851ProtocolReceiveFrame(frame, size);
}

static uint16_t make_fields_length(uint8_t *fields, const uint8_t *id, uint16_t id_length,
                            const char *old_value, const char *new_value,
                            const uint8_t *order)
{
    uint16_t length = 0;
    unsigned i;
    for(i = 0; i < 3; ++i) {
        uint8_t tag = order ? order[i] : (uint8_t)(i + 1);
        append(fields, &length, tag,
               tag == 1 ? (const uint8_t *)old_value :
               tag == 2 ? (const uint8_t *)new_value : id, tag == 3 ? id_length : 4);
    }
    return length;
}

static uint16_t make_fields(uint8_t *fields, const uint8_t *id,
                            const char *old_value, const char *new_value,
                            const uint8_t *order)
{ return make_fields_length(fields, id, 32, old_value, new_value, order); }

static void request_length(const uint8_t *id, uint16_t id_length,
                           const char *old_value, const char *new_value)
{
    uint8_t fields[512];
    uint16_t length = make_fields_length(fields, id, id_length, old_value, new_value, NULL);
    receive_fields(fields, length);
}

static void request(const uint8_t *id, const char *old_value, const char *new_value)
{
    uint8_t fields[256];
    uint16_t length = make_fields(fields, id, old_value, new_value, NULL);
    receive_fields(fields, length);
}

static void task_turns(unsigned count) { while(count--) V851ProtocolTask(); }
static void assert_reply(unsigned index, const uint8_t *id, uint8_t result)
{
    uint8_t expected[47] = {0xAA,0x55,0,0x2B,0x35,0x0C,0,39,1,0,32};
    memcpy(expected + 11, id, 32);
    expected[43] = 2; expected[44] = 0; expected[45] = 1; expected[46] = result;
    assert(index < sent_count && sent_length[index] == sizeof(expected));
    assert(!memcmp(sent[index], expected, sizeof(expected)));
}

static void assert_reply_length(unsigned index, const uint8_t *id,
                                uint16_t id_length, uint8_t result)
{
    uint8_t expected[79] = {0xAA,0x55,0,0,0x35,0x0C,0,0,1,0,0};
    assert(id_length >= 1 && id_length <= 64);
    expected[3] = (uint8_t)(11 + id_length);
    expected[7] = (uint8_t)(7 + id_length);
    expected[10] = (uint8_t)id_length;
    memcpy(expected + 11, id, id_length);
    expected[11 + id_length] = 2;
    expected[12 + id_length] = 0;
    expected[13 + id_length] = 1;
    expected[14 + id_length] = result;
    assert(index < sent_count && sent_length[index] == 15 + id_length);
    assert(!memcmp(sent[index], expected, 15 + id_length));
}

static void test_valid(void)
{
    const uint8_t orders[6][3] = {{1,2,3},{1,3,2},{2,1,3},{2,3,1},{3,1,2},{3,2,1}};
    uint8_t id[32], fields[256];
    unsigned i;
    for(i = 0; i < 6; ++i) {
        uint16_t length;
        start(); id_bytes(id, (uint8_t)('A' + i));
        id[0] = 0x20; id[31] = 0x7E; /* printable limits, no terminator */
        G_Device_Ctrl.Cfg.local_password_enabled = (uint8_t)(i % 2);
        length = make_fields(fields, id, "1234", "0078", orders[i]);
        receive_fields(fields, length);
        assert(password_calls == 1 && !memcmp(G_Device_Ctrl.Cfg.passwd, "0078", 4));
        assert(G_Device_Ctrl.Cfg.save_flag == 1 && G_Device_Ctrl.Cfg.save_interval_times == 2);
        assert(G_Device_Ctrl.Cfg.local_password_enabled == i % 2);
        task_turns(1); assert(sent_count == 1); assert_reply(0, id, 0);
        task_turns(4); assert(sent_count == 1);
        assert(!applied && !application_calls);
    }
    start(); id_bytes(id, 'W'); request(id, "0000", "5678"); task_turns(1);
    assert_reply(0, id, 1);
    assert(password_calls == 1 && !memcmp(G_Device_Ctrl.Cfg.passwd, "1234", 4));
    assert(!G_Device_Ctrl.Cfg.save_flag);
}

static void expect_format(const uint8_t *fields, uint16_t length, const uint8_t *id)
{
    start(); receive_fields(fields, length); task_turns(2);
    assert(sent_count == 1); assert_reply(0, id, 2);
    assert(!password_calls && !G_Device_Ctrl.Cfg.save_flag);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "1234", 4));
    assert(!applied && !application_calls);
}

static void test_format(void)
{
    uint8_t id[32], fields[256], password[5] = {'1','2','3','4','5'};
    uint16_t length;
    unsigned tag, size, i;
    const uint8_t non_digits[] = {0, '/', ':', 'a', 0xFF};
    id_bytes(id, 'F');
    for(tag = 1; tag <= 2; ++tag) {
        length = 0;
        append(fields, &length, 3, id, 32);
        append(fields, &length, (uint8_t)(3 - tag), password, 4); /* missing tag */
        expect_format(fields, length, id);
        for(size = 0; size <= 5; ++size) {
            if(size == 4) continue;
            length = 0;
            append(fields, &length, (uint8_t)tag, password, (uint16_t)size);
            append(fields, &length, (uint8_t)(3 - tag), password, 4);
            append(fields, &length, 3, id, 32);
            expect_format(fields, length, id);
        }
        for(i = 0; i < sizeof(non_digits); ++i) {
            length = make_fields(fields, id, "1234", "5678", NULL);
            fields[(tag - 1) * 7 + 3] = non_digits[i];
            expect_format(fields, length, id);
        }
        length = make_fields(fields, id, "1234", "5678", NULL);
        append(fields, &length, (uint8_t)tag, password, 4);
        expect_format(fields, length, id);
    }
    for(tag = 0; tag <= 0xFF; tag += 0xFF) {
        length = make_fields(fields, id, "1234", "5678", NULL);
        append(fields, &length, (uint8_t)tag, NULL, 0);
        expect_format(fields, length, id);
    }
    /* An ID already parsed permits a format reply for a truncated TLV. */
    length = 0; append(fields, &length, 3, id, 32);
    fields[length++] = 1; fields[length++] = 0; fields[length++] = 4; fields[length++] = '1';
    expect_format(fields, length, id);
    length = 0; append(fields, &length, 3, id, 32); fields[length++] = 1;
    expect_format(fields, length, id);
}

static void expect_ignored(const uint8_t *fields, uint16_t length)
{
    start(); receive_fields(fields, length); task_turns(4);
    assert(!sent_count && !password_calls && !G_Device_Ctrl.Cfg.save_flag);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "1234", 4));
}

static void test_id(void)
{
    uint8_t id[256], fields[512];
    uint16_t length;
    unsigned size, i;
    const uint16_t invalid_lengths[] = {0,65,256};
    const uint8_t invalid[] = {0,0x1F,0x7F,0x80,0xFF};
    memset(id, 'I', sizeof(id));
    length = 0; append(fields, &length, 1, (const uint8_t *)"1234", 4);
    append(fields, &length, 2, (const uint8_t *)"5678", 4);
    expect_ignored(fields, length);
    for(i = 0; i < sizeof(invalid_lengths) / sizeof(invalid_lengths[0]); ++i) {
        size = invalid_lengths[i];
        length = 0; append(fields, &length, 1, (const uint8_t *)"1234", 4);
        append(fields, &length, 2, (const uint8_t *)"5678", 4);
        append(fields, &length, 3, id, (uint16_t)size);
        expect_ignored(fields, length);
    }
    for(i = 0; i < sizeof(invalid); ++i) {
        id[15] = invalid[i];
        length = make_fields(fields, id, "1234", "5678", NULL);
        expect_ignored(fields, length);
    }
    id[15] = 'I';
    for(i = 0; i < sizeof(invalid); ++i) {
        id[63] = invalid[i];
        length = make_fields_length(fields, id, 64, "1234", "5678", NULL);
        expect_ignored(fields, length);
    }
    id[63] = 'I';
    length = make_fields(fields, id, "1234", "5678", NULL);
    append(fields, &length, 3, id, 32); expect_ignored(fields, length);
    fields[length - 1] = 'J'; expect_ignored(fields, length);
    fields[length - 1] = 0; expect_ignored(fields, length);
    fields[0] = 1; fields[1] = 0; fields[2] = 4; fields[3] = '1';
    expect_ignored(fields, 4); /* truncated before any complete ID */
}

static void test_id_lengths(void)
{
    const uint16_t sizes[] = {1,31,32,33,64};
    uint8_t id[64];
    unsigned i;
    for(i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        start(); memset(id, (uint8_t)('A' + i), sizeof(id));
        id[0] = ' '; id[sizes[i] - 1] = '~';
        request_length(id, sizes[i], "1234", "0078");
        request_length(id, sizes[i], "1234", "0078");
        assert(password_calls == 1 && !memcmp(G_Device_Ctrl.Cfg.passwd, "0078", 4));
        assert(G_Device_Ctrl.Cfg.save_flag == 1 && G_Device_Ctrl.Cfg.save_interval_times == 2);
        task_turns(4); assert(sent_count == 2);
        assert_reply_length(0, id, sizes[i], 0);
        assert_reply_length(1, id, sizes[i], 0);
        G_Device_Ctrl.Cfg.save_flag = 0; G_Device_Ctrl.Cfg.save_interval_times = 7;
        request_length(id, sizes[i], "1234", "0078"); task_turns(1);
        assert_reply_length(2, id, sizes[i], 0);
        assert(password_calls == 1 && !G_Device_Ctrl.Cfg.save_flag);
        assert(G_Device_Ctrl.Cfg.save_interval_times == 7);
        task_turns(4); assert(sent_count == 3);
    }
}

static void test_logged_id(void)
{
    /* Exact user log: the ID occupies 33 bytes, without a trailing NUL. */
    static const uint8_t frame[] =
        "\xAA\x55\x00\x36\x35\x0B\x00\x32"
        "\x01\x00\x04" "0000"
        "\x02\x00\x04" "1234"
        "\x03\x00\x21" "CMD20261208112822D638FDEFA66229A4";
    static const uint8_t expected[] =
        "\xAA\x55\x00\x2C\x35\x0C\x00\x28"
        "\x01\x00\x21" "CMD20261208112822D638FDEFA66229A4"
        "\x02\x00\x01\x00";
    start(); memcpy(G_Device_Ctrl.Cfg.passwd, "0000", 4);
    assert(sizeof(frame) - 1 == 58 && sizeof(expected) - 1 == 48);
    V851ProtocolReceiveFrame(frame, sizeof(frame) - 1);
    assert(password_calls == 1 && !memcmp(G_Device_Ctrl.Cfg.passwd, "1234", 4));
    assert(G_Device_Ctrl.Cfg.save_flag == 1 && G_Device_Ctrl.Cfg.save_interval_times == 2);
    task_turns(1);
    assert(sent_count == 1 && sent_length[0] == 48);
    assert(!memcmp(sent[0], expected, sizeof(expected) - 1));
}

static void test_variable_queue(void)
{
    const uint16_t sizes[2][4] = {{64,33,31,32},{1,31,32,33}};
    uint8_t ids[4][64];
    unsigned round, i, before;
    start();
    for(round = 0; round < 2; ++round) {
        before = sent_count; Uart4.TxBusy = 1;
        for(i = 0; i < 4; ++i) {
            memset(ids[i], (uint8_t)('A' + round * 4 + i), sizeof(ids[i]));
            request_length(ids[i], sizes[round][i],
                           round ? "5678" : "1234", round ? "9000" : "5678");
        }
        task_turns(4); assert(sent_count == before && password_calls == round + 1);
        Uart4.TxBusy = 0; task_turns(8);
        assert(sent_count == before + 4);
        for(i = 0; i < 4; ++i)
            assert_reply_length(before + i, ids[i], sizes[round][i], i ? 3 : 0);
    }
    /* Slot zero was reused from 64 bytes to one byte: no stale ID tail sent. */
    assert(sent_length[0] == 79 && sent_length[4] == 16);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "9000", 4));
}

static void test_variable_replay(void)
{
    uint8_t id[64], other[64];
    start(); memset(id, 'A', sizeof(id));
    request_length(id, 31, "1234", "5678"); task_turns(1);
    request_length(id, 32, "5678", "9012"); task_turns(1);
    request_length(id, 31, "9012", "3456"); task_turns(1);
    assert(password_calls == 3 && !memcmp(G_Device_Ctrl.Cfg.passwd, "3456", 4));
    assert_reply_length(0, id, 31, 0);
    assert_reply_length(1, id, 32, 0);
    assert_reply_length(2, id, 31, 0);
    G_Device_Ctrl.Cfg.save_flag = 0;
    request_length(id, 31, "9012", "3456"); task_turns(1);
    assert_reply_length(3, id, 31, 0);
    assert(password_calls == 3 && !G_Device_Ctrl.Cfg.save_flag);

    start(); memset(id, 'Z', sizeof(id)); memcpy(other, id, sizeof(other));
    id[63] = 'X'; other[63] = 'Y';
    request_length(id, 64, "1234", "5678"); task_turns(1);
    request_length(other, 64, "5678", "9012"); task_turns(1);
    assert(password_calls == 2 && !memcmp(G_Device_Ctrl.Cfg.passwd, "9012", 4));
    assert_reply_length(0, id, 64, 0); assert_reply_length(1, other, 64, 0);
    G_Device_Ctrl.Cfg.save_flag = 0;
    request_length(other, 64, "5678", "9012");
    request_length(other, 64, "9012", "3456"); task_turns(2);
    assert_reply_length(2, other, 64, 0); assert_reply_length(3, other, 64, 2);
    assert(password_calls == 2 && !G_Device_Ctrl.Cfg.save_flag);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "9012", 4));
}

static void assert_frame_ignored(uint8_t *frame, uint16_t length)
{
    start(); V851ProtocolReceiveFrame(frame, length); task_turns(4);
    assert(!sent_count && !password_calls && !applied && !application_calls);
    assert(!G_Device_Ctrl.Cfg.save_flag && !memcmp(G_Device_Ctrl.Cfg.passwd, "1234", 4));
}

static void test_frame(void)
{
    uint8_t id[32], fields[256], frame[272], valid[272], mixed[272];
    uint16_t length, size;
    id_bytes(id, 'O'); length = make_fields(fields, id, "1234", "5678", NULL);
    size = make_frame(valid, fields, length);
    memcpy(frame, valid, size); frame[0] = 0; assert_frame_ignored(frame, size);
    memcpy(frame, valid, size); frame[3]--; assert_frame_ignored(frame, size);
    memcpy(frame, valid, size); frame[7]--; assert_frame_ignored(frame, size);
    memcpy(frame, valid, size); frame[7]++; assert_frame_ignored(frame, size);
    memcpy(frame, valid, size); assert_frame_ignored(frame, size - 1);
    memcpy(frame, valid, size); frame[4] = 0x36; assert_frame_ignored(frame, size);
    memcpy(frame, valid, size); frame[4] = 0x37; assert_frame_ignored(frame, size);
    /* Password segment followed by an otherwise valid light control. */
    memcpy(mixed, valid, size);
    memcpy(mixed + size, "\x62\x00\x04\x01\x00\x01\x01", 7);
    mixed[3] = (uint8_t)(size + 7 - 4); assert_frame_ignored(mixed, size + 7);
    /* Light control before password must not execute during a second pass. */
    memcpy(mixed, valid, 5); memcpy(mixed + 5, "\x62\x00\x04\x01\x00\x01\x01", 7);
    memcpy(mixed + 12, valid + 5, size - 5); mixed[3] = (uint8_t)(size + 7 - 4);
    assert_frame_ignored(mixed, size + 7);
}

static void test_queue(void)
{
    uint8_t ids[6][32];
    unsigned i;
    start(); Uart4.TxBusy = 1;
    for(i = 0; i < 6; ++i) id_bytes(ids[i], (uint8_t)('A' + i));
    request(ids[0], "1234", "5678");
    assert(password_calls == 1 && !memcmp(G_Device_Ctrl.Cfg.passwd, "5678", 4));
    G_Device_Ctrl.Cfg.save_flag = 0;
    G_Device_Ctrl.Cfg.save_interval_times = 7;
    for(i = 1; i < 6; ++i) request(ids[i], "5678", "9000");
    task_turns(6);
    assert(!sent_count && password_calls == 1 && !G_Device_Ctrl.Cfg.save_flag);
    assert(G_Device_Ctrl.Cfg.save_interval_times == 7);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "5678", 4));
    Uart4.TxBusy = 0; task_turns(8);
    assert(sent_count == 4); assert_reply(0, ids[0], 0);
    for(i = 1; i < 4; ++i) assert_reply(i, ids[i], 3);
    /* Busy results must not be cached as final command execution results. */
    request(ids[1], "5678", "9000"); task_turns(1);
    assert(sent_count == 5); assert_reply(4, ids[1], 0);
    assert(password_calls == 2 && !memcmp(G_Device_Ctrl.Cfg.passwd, "9000", 4));
}

static void test_priority(void)
{
    uint8_t id[32], fields[] = {1,0,1,1};
    V851TlvSegment segment = {V851_TLV_STRUCT_LIGHT, fields, sizeof(fields)};
    start(); id_bytes(id, 'P'); Uart4.TxBusy = 1;
    assert(V851ProtocolSendSegments(0x35, &segment, 1));
    assert(V851ProtocolSendSegments(0x35, &segment, 1));
    request(id, "1234", "5678");
    assert(password_calls == 1 && !memcmp(G_Device_Ctrl.Cfg.passwd, "5678", 4));
    task_turns(3); assert(!sent_count);
    Uart4.TxBusy = 0; task_turns(1);
    assert(sent_count == 1); assert_reply(0, id, 0);
    task_turns(2); assert(sent_count == 3);
    assert(sent[1][5] == V851_TLV_STRUCT_LIGHT && sent[2][5] == V851_TLV_STRUCT_LIGHT);
}

static void test_replay(void)
{
    uint8_t id[32], other[32];
    start(); id_bytes(id, 'R'); id_bytes(other, 'S');
    request(id, "1234", "5678");
    request(id, "1234", "5678"); /* own queued reply does not prevent replay */
    request(id, "5678", "9000"); /* same ID, different request */
    assert(password_calls == 1);
    task_turns(3); assert(sent_count == 3);
    assert_reply(0, id, 0); assert_reply(1, id, 0); assert_reply(2, id, 2);
    G_Device_Ctrl.Cfg.save_flag = 0; G_Device_Ctrl.Cfg.save_interval_times = 7;
    request(id, "1234", "5678"); task_turns(1);
    assert_reply(3, id, 0);
    assert(password_calls == 1 && !G_Device_Ctrl.Cfg.save_flag);
    assert(G_Device_Ctrl.Cfg.save_interval_times == 7);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "5678", 4));
    /* Wrong-old result is cached too, even if local state later changes. */
    request(other, "0000", "2468"); task_turns(1); assert_reply(4, other, 1);
    assert(password_calls == 2);
    memcpy(G_Device_Ctrl.Cfg.passwd, "0000", 4);
    request(other, "0000", "2468"); task_turns(1); assert_reply(5, other, 1);
    assert(password_calls == 2 && !memcmp(G_Device_Ctrl.Cfg.passwd, "0000", 4));
    assert(!G_Device_Ctrl.Cfg.save_flag);
}

static void test_reset(void)
{
    uint8_t id[32], blocked_ids[8][32];
    const uint8_t scan[] = {0xAA,0x55,0,3,0xC0,0,5};
    uint8_t fields[] = {1,0,1,1};
    V851TlvSegment segment = {V851_TLV_STRUCT_LIGHT, fields, sizeof(fields)};
    unsigned i, replies, resets, before;
    start(); id_bytes(id, 'Z');
    request(id, "1234", "5678"); task_turns(1); assert_reply(0, id, 0);
    G_Device_Ctrl.Cfg.save_flag = 0;
    V851ProtocolRequestFactoryReset();
    for(i = 0; i < 8; ++i) {
        id_bytes(blocked_ids[i], i ? (uint8_t)('A' + i) : 'Z');
        request(blocked_ids[i], "1234", "5678"); /* busy overrides cached replay */
        task_turns(1); /* incoming requests cannot starve the reset notification */
        assert(password_calls == 1 && !G_Device_Ctrl.Cfg.save_flag);
    }
    assert(!V851ProtocolFactoryResetBusy());
    replies = resets = 0;
    for(i = 1; i < sent_count; ++i) {
        if(sent[i][4] == 0x35 && sent[i][5] == 0x0C) ++replies;
        if(sent[i][4] == 0x39) ++resets;
    }
    assert(!replies && resets == 1);
    /* UART reset notification drained, but local flash restore is not complete. */
    before = sent_count;
    assert(V851ProtocolSendWifiFrame(scan, sizeof(scan)));
    assert(V851ProtocolSendSegments(0x35, &segment, 1));
    task_turns(8);
    assert(sent_count == before && !memcmp(G_Device_Ctrl.Cfg.passwd, "5678", 4));
    V851ProtocolFactoryResetComplete();
    task_turns(8);
    assert(sent_count == before + 6);
    for(i = 0; i < 4; ++i) assert_reply(before + i, blocked_ids[i], 3);
    assert(sent_length[before + 4] == sizeof(scan));
    assert(!memcmp(sent[before + 4], scan, sizeof(scan)));
    assert(sent[before + 5][4] == 0x35 &&
           sent[before + 5][5] == V851_TLV_STRUCT_LIGHT);
    i = sent_count;
    request(id, "1234", "5678"); task_turns(1);
    assert_reply(i, id, 1); /* cached success was cleared by reset */
    assert(password_calls == 2 && !G_Device_Ctrl.Cfg.save_flag);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if(!strcmp(argv[1], "valid")) test_valid();
    else if(!strcmp(argv[1], "format")) test_format();
    else if(!strcmp(argv[1], "id")) test_id();
    else if(!strcmp(argv[1], "id-lengths")) test_id_lengths();
    else if(!strcmp(argv[1], "logged-id")) test_logged_id();
    else if(!strcmp(argv[1], "variable-queue")) test_variable_queue();
    else if(!strcmp(argv[1], "variable-replay")) test_variable_replay();
    else if(!strcmp(argv[1], "frame")) test_frame();
    else if(!strcmp(argv[1], "queue")) test_queue();
    else if(!strcmp(argv[1], "priority")) test_priority();
    else if(!strcmp(argv[1], "replay")) test_replay();
    else if(!strcmp(argv[1], "reset")) test_reset();
    else assert(0);
    puts("Password TLV protocol behavior passed");
    return 0;
}
