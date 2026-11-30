#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "v851_protocol.c"
#include "v851_control_info.c"
#include "crc_impl.h"

UART_TYPE Uart4;
DeviceCtrl G_Device_Ctrl;
static uint8_t vp[0x10000 * 2];
static uint8_t sent[V851_TLV_FRAME_MAX];
static uint16_t sent_length, display_minutes, display_mode, display_brightness;
static unsigned calls[5], other_controls, writes, sent_count;
static uint32_t mock_tick;

uint32_t GetSysTick(void) { return mock_tick; }
void read_dgus_vp(uint32_t addr, uint8_t *bytes, uint16_t words)
{ assert(addr + words <= 0x10000); memcpy(bytes, vp + addr * 2, words * 2); }
void write_dgus_vp(uint32_t addr, const uint8_t *bytes, uint16_t words)
{ assert(addr + words <= 0x10000); memcpy(vp + addr * 2, bytes, words * 2); ++writes; }
void UartSendData(UART_TYPE *uart, const uint8_t *bytes, uint16_t length)
{ (void)uart; assert(length <= sizeof(sent)); memcpy(sent, bytes, length); sent_length = length; ++sent_count; }
void V851FactoryInit(void) {}
uint8_t V851FactoryReady(void) { return 0; }
uint16_t V851FactoryBuildFields(uint8_t *bytes, uint16_t capacity)
{ (void)bytes; (void)capacity; return 0; }
void V851WifiClearCredentials(void) {}
void V851TlvApplicationFactoryReset(void) {}
void V851NetworkStatusReset(void) {}
void V851NetworkStatusTask(uint32_t tick) { (void)tick; }
void V851TlvApplicationSegment(uint8_t command, const V851TlvSegment *segment)
{ (void)command; (void)segment; }
uint8_t T5lStcSyncMappedControl(T5lStcMappedControl control, uint8_t mask,
                               uint16_t enabled, uint16_t secondary, uint16_t tertiary)
{ (void)control; (void)mask; (void)enabled; (void)secondary; (void)tertiary; return 1; }
void Exhaust_On(void) { ++other_controls; }
void Exhaust_Off(uint8_t automatic) { (void)automatic; ++other_controls; }
void Light_On(uint16_t value) { (void)value; ++other_controls; }
void Light_Off(void) { ++other_controls; }
void UVB_On(uint16_t value) { (void)value; ++other_controls; }
void UVB_Off(uint8_t automatic) { (void)automatic; ++other_controls; }
void Heater_On(int16_t value) { (void)value; ++other_controls; }
void Heater_Off(void) { ++other_controls; }
void Humidifier_On(void) { ++other_controls; }
void Humidifier_Off(uint8_t automatic) { (void)automatic; ++other_controls; }
void InWind_On(uint16_t value) { (void)value; ++other_controls; }
void InWind_Off(void) { ++other_controls; }
void Dev_Switch_Ctrl(uint16_t *enabled, uint16_t address, uint8_t value)
{ (void)enabled; (void)address; (void)value; ++other_controls; }
void Reset_Filter(uint8_t month) { (void)month; ++other_controls; }
void Set_Sys_Temperature_Unit(uint16_t unit)
{ ++calls[0]; G_Device_Ctrl.Cfg.temp_uint = unit; }
void Set_Sys_Display(uint8_t brightness, uint8_t minutes, uint8_t mode)
{
    ++calls[1]; display_brightness = brightness; display_minutes = minutes; display_mode = mode;
    G_Device_Ctrl.Cfg.ligth_value = brightness;
    G_Device_Ctrl.Cfg.off_display_time_min = minutes / 5;
    G_Device_Ctrl.Cfg.screen_mode = mode;
}
void Set_Sys_Volume(uint8_t volume) { ++calls[2]; G_Device_Ctrl.Cfg.volume = volume; }
void Set_Sys_Language(uint16_t language) { ++calls[3]; G_Device_Ctrl.Cfg.language = language; }
void Set_Sys_Local_Password_Enabled(uint8_t enabled)
{ ++calls[4]; G_Device_Ctrl.Cfg.local_password_enabled = enabled; }

/* 43-byte complete frame; settings payload is exactly 35 bytes. */
static const uint8_t example[] = {
    0xAA,0x55,0,0x27,0x35,8,0,0x23,
    1,0,1,'C',
    2,0,12, 1,0,1,80, 2,0,1,10, 3,0,1,0,
    3,0,1,60,
    4,0,5,'z','h','-','C','N',
    5,0,1,1
};

static unsigned settings_calls(void)
{ return calls[0] + calls[1] + calls[2] + calls[3] + calls[4]; }

static void seed_config(void)
{
    memset(&G_Device_Ctrl, 0, sizeof(G_Device_Ctrl));
    G_Device_Ctrl.Cfg.temp_uint = 2;
    G_Device_Ctrl.Cfg.ligth_value = 37;
    G_Device_Ctrl.Cfg.off_display_time_min = 3;
    G_Device_Ctrl.Cfg.screen_mode = 3;
    G_Device_Ctrl.Cfg.volume = 24;
    G_Device_Ctrl.Cfg.language = 4;
    G_Device_Ctrl.Cfg.local_password_enabled = 1;
    memcpy(G_Device_Ctrl.Cfg.passwd, "7836", 4);
}

static void receive(const uint8_t *fields, uint16_t length)
{
    uint8_t frame[160] = {0xAA,0x55,0,0,0x35,8,0,0};
    assert(length <= sizeof(frame) - 8);
    frame[3] = (uint8_t)(length + 4);
    frame[7] = (uint8_t)length;
    if(length) memcpy(frame + 8, fields, length);
    V851ProtocolReceiveFrame(frame, length + 8);
}

static void receive_nested(uint8_t tag, uint8_t value)
{
    uint8_t fields[] = {2,0,4,0,0,1,0};
    fields[3] = tag; fields[6] = value;
    receive(fields, sizeof(fields));
}

static void put_word(uint16_t addr, uint16_t value)
{ vp[addr * 2] = (uint8_t)(value >> 8); vp[addr * 2 + 1] = (uint8_t)value; }

static void seed_settings_report(void)
{
    const uint16_t values[] = {1,80,2,1,60,1,1};
    unsigned i;
    for(i = 0; i < 7; ++i) put_word((uint16_t)(0x3000 + i), values[i]);
}

static void test_controls(void)
{
    uint8_t scalar[] = {1,0,1,'F'};
    const uint8_t languages[4][5] = {{'z','h','-','C','N'}, {'j','a','-','J','P'},
                                  {'k','o','-','K','R'}, {'e','n','-','U','S'}};
    uint8_t language[] = {4,0,5,0,0,0,0,0};
    unsigned i, before;
    seed_config();
    assert(sizeof(example) == 43);
    V851ProtocolReceiveFrame(example, sizeof(example));
    for(i = 0; i < 5; ++i) assert(calls[i] == 1);
    assert(G_Device_Ctrl.Cfg.temp_uint == 1 && G_Device_Ctrl.Cfg.language == 1);
    assert(display_brightness == 80 && display_minutes == 10 && display_mode == 1);
    assert(G_Device_Ctrl.Cfg.volume == 60 && G_Device_Ctrl.Cfg.local_password_enabled == 1);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "7836", 4));
    assert(!other_controls && !writes);

    receive(scalar, sizeof(scalar));
    assert(G_Device_Ctrl.Cfg.temp_uint == 2 && calls[0] == 2 && calls[1] == 1);
    for(i = 0; i < 4; ++i) {
        memcpy(language + 3, languages[i], 5);
        receive(language, sizeof(language));
        assert(G_Device_Ctrl.Cfg.language == i + 1);
    }
    scalar[0] = 5; scalar[3] = 0; receive(scalar, sizeof(scalar));
    assert(!G_Device_Ctrl.Cfg.local_password_enabled);
    scalar[3] = 1; receive(scalar, sizeof(scalar));
    assert(G_Device_Ctrl.Cfg.local_password_enabled && calls[4] == 3);
    assert(!memcmp(G_Device_Ctrl.Cfg.passwd, "7836", 4));
    scalar[0] = 3; scalar[3] = 0; receive(scalar, sizeof(scalar));
    assert(G_Device_Ctrl.Cfg.volume == 0);
    scalar[3] = 100; receive(scalar, sizeof(scalar));
    assert(G_Device_Ctrl.Cfg.volume == 100);

    seed_config();
    before = settings_calls();
    receive_nested(1, 0);
    assert(settings_calls() == before + 1);
    assert(display_brightness == 0 && display_minutes == 15 && display_mode == 3);
    receive_nested(1, 100);
    assert(display_brightness == 100 && display_minutes == 15 && display_mode == 3);
    for(i = 5; i <= 15; i += 5) {
        receive_nested(2, (uint8_t)i);
        assert(display_brightness == 100 && display_minutes == i && display_mode == 3);
        assert(G_Device_Ctrl.Cfg.off_display_time_min == i / 5);
    }
    receive_nested(3, 0); assert(display_mode == 1);
    receive_nested(3, 1); assert(display_mode == 2);
    {
        const uint8_t unknown[] = {99,0,2,1,2, 2,0,4,99,0,1,5};
        const uint8_t empty[] = {2,0,0};
        const uint8_t mixed[] = {99,0,2,1,2, 3,0,1,12};
        before = settings_calls();
        receive(unknown, sizeof(unknown)); receive(empty, sizeof(empty)); receive(NULL, 0);
        assert(settings_calls() == before);
        receive(mixed, sizeof(mixed));
        assert(settings_calls() == before + 1 && G_Device_Ctrl.Cfg.volume == 12);
    }
}

static void reject(const uint8_t *fields, uint16_t length)
{
    DeviceCtrl before = G_Device_Ctrl;
    unsigned count = settings_calls(), old_writes = writes, controls = other_controls;
    assert(!V851ControlInfoValidateSegment(8, fields, length));
    assert(!V851ControlInfoApplySegment(8, fields, length));
    if(fields) receive(fields, length);
    assert(!memcmp(&before, &G_Device_Ctrl, sizeof(before)));
    assert(settings_calls() == count && writes == old_writes && other_controls == controls);
}

static void test_invalid(void)
{
    uint8_t field[] = {1,0,1,0};
    uint8_t nested[] = {2,0,4,1,0,1,0};
    const uint8_t units[] = {0,1,2,'K','c','f'};
    const uint8_t bad_timeout[] = {0,1,2,3,4,6,9,11,14,16,255};
    const uint8_t bad_language[] = {4,0,5,'e','n','-','u','s'};
    const uint8_t short_language[] = {4,0,4,'z','h','-','C'};
    const uint8_t long_language[] = {4,0,6,'z','h','-','C','N',0};
    const uint8_t empty_scalar[] = {3,0,0};
    const uint8_t long_scalar[] = {3,0,2,0,80};
    const uint8_t duplicate[] = {3,0,1,5,3,0,1,6};
    const uint8_t duplicate_lang[] = {4,0,5,'z','h','-','C','N',4,0,5,'e','n','-','U','S'};
    const uint8_t duplicate_display[] = {2,0,4,1,0,1,5,2,0,4,2,0,1,10};
    const uint8_t duplicate_child[] = {2,0,8,1,0,1,5,1,0,1,6};
    const uint8_t truncated_child[] = {3,0,1,20,2,0,4,1,0,2,80};
    const uint8_t short_header[] = {3,0,1,20,2,0,2,1,0};
    const uint8_t child_empty[] = {2,0,3,1,0,0};
    const uint8_t child_long[] = {2,0,5,1,0,2,0,80};
    const uint8_t top_truncated[] = {3,0,1,20,99,0,2,1};
    const uint8_t nested_unknown_truncated[] = {2,0,4,99,0,2,1};
    unsigned i;
    seed_config();
    for(i = 0; i < sizeof(units); ++i) { field[3] = units[i]; reject(field, sizeof(field)); }
    field[0] = 3; field[3] = 101; reject(field, sizeof(field));
    field[3] = 255; reject(field, sizeof(field));
    field[0] = 5; field[3] = 2; reject(field, sizeof(field));
    nested[6] = 101; reject(nested, sizeof(nested));
    nested[3] = 2;
    for(i = 0; i < sizeof(bad_timeout); ++i) { nested[6] = bad_timeout[i]; reject(nested, sizeof(nested)); }
    nested[3] = 3; nested[6] = 2; reject(nested, sizeof(nested));
    nested[6] = 3; reject(nested, sizeof(nested));
    reject(bad_language, sizeof(bad_language)); reject(short_language, sizeof(short_language));
    reject(long_language, sizeof(long_language)); reject(empty_scalar, sizeof(empty_scalar));
    reject(long_scalar, sizeof(long_scalar)); reject(duplicate, sizeof(duplicate));
    reject(duplicate_lang, sizeof(duplicate_lang)); reject(duplicate_display, sizeof(duplicate_display));
    reject(duplicate_child, sizeof(duplicate_child)); reject(truncated_child, sizeof(truncated_child));
    reject(short_header, sizeof(short_header)); reject(child_empty, sizeof(child_empty));
    reject(child_long, sizeof(child_long)); reject(top_truncated, sizeof(top_truncated));
    reject(nested_unknown_truncated, sizeof(nested_unknown_truncated)); reject(NULL, 4);
    /* A valid early field must not apply before a semantically invalid later one. */
    { const uint8_t mixed[] = {1,0,1,'C',3,0,1,101}; reject(mixed, sizeof(mixed)); }
}

static void test_frame(void)
{
    const uint8_t settings_then_bad_actuator[] = {0xAA,0x55,0,15,0x35,8,0,4,3,0,1,50,0x62,0,4,1,0,1,2};
    const uint8_t actuator_then_bad_settings[] = {0xAA,0x55,0,15,0x35,0x62,0,4,1,0,1,1,8,0,4,3,0,1,101};
    const uint8_t settings_then_bad_settings[] = {0xAA,0x55,0,15,0x35,8,0,4,3,0,1,50,8,0,4,1,0,1,'X'};
    uint8_t frame[sizeof(example)];
    DeviceCtrl before;
    seed_config(); before = G_Device_Ctrl;
    V851ProtocolReceiveFrame(settings_then_bad_actuator, sizeof(settings_then_bad_actuator));
    V851ProtocolReceiveFrame(actuator_then_bad_settings, sizeof(actuator_then_bad_settings));
    V851ProtocolReceiveFrame(settings_then_bad_settings, sizeof(settings_then_bad_settings));
    memcpy(frame, example, sizeof(frame));
    frame[3]--; V851ProtocolReceiveFrame(frame, sizeof(frame));
    frame[3]++; frame[7]++; V851ProtocolReceiveFrame(frame, sizeof(frame));
    frame[7]--; frame[4] = 0x36; V851ProtocolReceiveFrame(frame, sizeof(frame));
    frame[4] = 0x37; V851ProtocolReceiveFrame(frame, sizeof(frame));
    assert(!settings_calls() && !other_controls && !writes);
    assert(!memcmp(&before, &G_Device_Ctrl, sizeof(before)));
}

static void test_report(void)
{
    uint8_t fields[37];
    uint16_t length, cap;
    unsigned i;
    const uint8_t languages[4][5] = {{'z','h','-','C','N'}, {'j','a','-','J','P'},
                                  {'k','o','-','K','R'}, {'e','n','-','U','S'}};
    const uint16_t invalid[7] = {0,101,0,4,101,0,2};
    seed_settings_report();
    memset(&G_Device_Ctrl, 0, sizeof(G_Device_Ctrl)); /* Build must read report VPs. */
    assert(V851_CONTROL_FIELD_MAX_BYTES >= 35 && V851_CONTROL_REPORT_MAX_WORDS >= 7);
    length = V851ControlInfoBuildFields(8, fields, 35);
    assert(length == 35 && !memcmp(fields, example + 8, 35));
    for(cap = 0; cap < 35; ++cap) {
        memset(fields, 0xA5, sizeof(fields));
        assert(!V851ControlInfoBuildFields(8, fields + 1, cap));
        assert(fields[0] == 0xA5 && fields[cap + 1] == 0xA5 && fields[36] == 0xA5);
    }
    for(i = 0; i < 4; ++i) {
        put_word(0x3005, (uint16_t)(i + 1));
        assert(V851ControlInfoBuildFields(8, fields, 35) == 35);
        assert(!memcmp(fields + 26, languages[i], 5));
    }
    put_word(0x3000, 2); put_word(0x3003, 2); put_word(0x3006, 0);
    assert(V851ControlInfoBuildFields(8, fields, 35) == 35);
    assert(fields[3] == 'F' && fields[18] == 1 && fields[34] == 0);
    put_word(0x3003, 3);
    assert(V851ControlInfoBuildFields(8, fields, 31) == 31);
    assert(fields[6] == 8); /* Only display.mode is omitted. */
    assert(fields[15] == 3 && fields[18] == 60); /* volume follows display */
    assert(fields[19] == 4 && !memcmp(fields + 22, languages[3], 5));
    assert(fields[27] == 5 && fields[30] == 0);
    for(i = 0; i < 7; ++i) {
        seed_settings_report(); put_word((uint16_t)(0x3000 + i), invalid[i]);
        assert(!V851ControlInfoBuildFields(8, fields, 35));
    }
}

static void seed_all_reports(void)
{
    memset(vp, 0, sizeof(vp));
    seed_settings_report();
    put_word(0x301B, 1); put_word(0x301C, 1); /* exhaust speed, interval */
    put_word(0x3020, 1); /* light */
    put_word(0x3025, 1); put_word(0x3026, 1); /* UVB level, hours */
    put_word(0x3034, 20); /* temperature */
    put_word(0x3039, 1); put_word(0x303A, 1); /* humidifier hours */
    put_word(0x303E, 1); /* inlet */
    put_word(0x3042, 100); put_word(0x3044, 2); /* filter life, period */
}

static void test_snapshot(void)
{
    const uint8_t types[] = {5,0x61,0x62,0x63,0x64,0x65,0x66,0x67,0x68,0x69,8};
    unsigned i;
    uint16_t offset, length;
    seed_all_reports();
    assert(V851_CONTROL_COUNT == 11 && V851_CONTROL_FULL_MASK == 0x07FF);
    for(i = 0; i < sizeof(types); ++i) assert(V851ControlInfoReportStructType((uint8_t)i) == types[i]);
    assert(V851ControlInfoReportStructType(11) == 0);
    assert(!V851ControlInfoScanChanged());
    for(i = 0; i < 7; ++i) {
        uint16_t addr = (uint16_t)(0x3000 + i);
        uint16_t old = (uint16_t)(vp[addr * 2] * 256U + vp[addr * 2 + 1]);
        put_word(addr, (uint16_t)(old + 1));
        assert(V851ControlInfoScanChanged() == 0x0400);
        assert(!V851ControlInfoScanChanged());
        put_word(addr, old);
        assert(V851ControlInfoScanChanged() == 0x0400);
    }
    V851ProtocolInit(); V851ProtocolTask(); /* consume startup notice */
    sent_count = 0;
    V851ProtocolRequestFullReport(); V851ProtocolTask();
    assert(sent_count == 1 && sent[4] == 0x37);
    assert(((uint16_t)sent[2] << 8 | sent[3]) == sent_length - 4);
    offset = 5;
    for(i = 0; i < sizeof(types); ++i) {
        assert(offset + 3 <= sent_length && sent[offset] == types[i]);
        length = (uint16_t)((uint16_t)sent[offset + 1] << 8 | sent[offset + 2]);
        if(types[i] == 8) assert(length == 35 && !memcmp(sent + offset + 3, example + 8, 35));
        offset = (uint16_t)(offset + 3 + length);
    }
    assert(offset == sent_length);
    put_word(0x3004, 61); mock_tick = 500;
    V851ProtocolTask();
    assert(sent_count == 2 && sent[4] == 0x35 && sent[5] == 8 && sent_length == 43);
    assert(sent[8 + 22] == 61);
}

static void test_pending_snapshot(void)
{
    seed_all_reports();
    assert(!V851ControlInfoScanChanged());
    V851ProtocolInit(); V851ProtocolTask(); /* consume startup notice */
    sent_count = 0;

    /* A missing exhaust speed must not prevent a valid settings report. */
    put_word(0x301B, 0);
    V851ProtocolRequestFullReport(); V851ProtocolTask();
    assert(!sent_count && v851_state_full_pending);
    put_word(0x3000, 2); mock_tick = 500;
    V851ProtocolTask();
    assert(sent_count == 1 && sent[4] == 0x35 && sent[5] == 8);
    assert(sent_length == 43 && sent[11] == 'F');
    assert(v851_state_full_pending && v851_state_dirty_mask == 0x0002);

    /* Subsequent settings changes still flow while the full report retries. */
    put_word(0x3004, 61); mock_tick = 1000;
    V851ProtocolTask();
    assert(sent_count == 2 && sent[4] == 0x35 && sent[5] == 8);
    assert(sent[30] == 61 && v851_state_full_pending);
    assert(v851_state_dirty_mask == 0x0002);

    /* Once the unrelated state is valid, the original snapshot completes. */
    put_word(0x301B, 1); ++mock_tick;
    V851ProtocolTask();
    assert(sent_count == 3 && sent[4] == 0x37);
    assert(!v851_state_full_pending && !v851_state_dirty_mask);
}

static void start_explicit_report(uint8_t password_enabled)
{
    seed_config(); seed_all_reports();
    G_Device_Ctrl.Cfg.local_password_enabled = password_enabled;
    put_word(0x3006, password_enabled);
    /* Establish the current baseline before making an explicit request. */
    (void)V851ControlInfoScanChanged();
    assert(!V851ControlInfoScanChanged());
    mock_tick = 0;
    memset(&Uart4, 0, sizeof(Uart4));
    V851ProtocolInit(); V851ProtocolTask(); /* consume startup notice */
    sent_count = 0;
    assert(!v851_state_dirty_mask);
}

static void assert_explicit_settings_frame(uint8_t password_enabled)
{
    uint8_t expected[sizeof(example)];
    memcpy(expected, example, sizeof(expected));
    expected[sizeof(expected) - 1] = password_enabled;
    assert(sent_length == sizeof(expected));
    assert(!memcmp(sent, expected, sizeof(expected)));
    assert(sent[39] == V851_TLV_TAG_LOCAL_PASSWORD);
    assert(sent[40] == 0 && sent[41] == 1 && sent[42] == password_enabled);
    assert(G_Device_Ctrl.Cfg.local_password_enabled == password_enabled);
    assert(vp[0x3006 * 2] == 0 && vp[0x3006 * 2 + 1] == password_enabled);
}

static void test_explicit_report(void)
{
    uint8_t enabled, before_vp[14];
    DeviceCtrl before;
    unsigned i;
    for(enabled = 0; enabled <= 1; ++enabled) {
        start_explicit_report(enabled);
        before = G_Device_Ctrl;
        memcpy(before_vp, vp + 0x3000 * 2, sizeof(before_vp));
        V851ProtocolRequestSettingsReport();
        assert(v851_state_dirty_mask == 0x0400);
        V851ProtocolTask(); /* no 500ms scan or VP change is required */
        assert(sent_count == 1 && !v851_state_dirty_mask);
        assert_explicit_settings_frame(enabled);
        assert(!memcmp(&before, &G_Device_Ctrl, sizeof(before)));
        assert(!memcmp(before_vp, vp + 0x3000 * 2, sizeof(before_vp)));
        assert(!settings_calls() && !writes && !other_controls);
        for(i = 0; i < 10; ++i) V851ProtocolTask();
        mock_tick = 500; V851ProtocolTask();
        assert(sent_count == 1); /* success consumes only this request */
    }
}

static void test_explicit_report_retry(void)
{
    uint8_t fields[] = {1,0,1,1};
    V851TlvSegment segment = {V851_TLV_STRUCT_LIGHT, fields, sizeof(fields)};
    unsigned i;
    start_explicit_report(0);
    assert(V851ProtocolSendSegments(V851_TLV_CMD_PROPERTY, &segment, 1));
    assert(V851ProtocolSendSegments(V851_TLV_CMD_PROPERTY, &segment, 1));
    Uart4.TxBusy = 1;
    V851ProtocolRequestSettingsReport();
    for(i = 0; i < 5; ++i) V851ProtocolTask();
    assert(!sent_count && v851_state_dirty_mask == 0x0400);
    assert(!G_Device_Ctrl.Cfg.local_password_enabled);
    Uart4.TxBusy = 0;
    V851ProtocolTask(); /* first old frame drains, pending request survives */
    assert(sent_count == 1 && v851_state_dirty_mask == 0x0400);
    V851ProtocolTask(); /* settings enqueued, second old frame drains */
    assert(sent_count == 2 && !v851_state_dirty_mask);
    V851ProtocolTask();
    assert(sent_count == 3);
    assert_explicit_settings_frame(0);
    for(i = 0; i < 10; ++i) V851ProtocolTask();
    mock_tick = 500; V851ProtocolTask();
    assert(sent_count == 3 && !settings_calls());
}

static void test_explicit_report_pending_full(void)
{
    start_explicit_report(1);
    put_word(0x301B, 0); /* unrelated invalid actuator keeps snapshot pending */
    V851ProtocolRequestFullReport(); V851ProtocolTask();
    assert(!sent_count && v851_state_full_pending);
    assert(!v851_state_dirty_mask);
    V851ProtocolRequestSettingsReport(); V851ProtocolTask();
    assert(sent_count == 1 && v851_state_full_pending && !v851_state_dirty_mask);
    assert_explicit_settings_frame(1);
    V851ProtocolTask();
    assert(sent_count == 1);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if(!strcmp(argv[1], "controls")) test_controls();
    else if(!strcmp(argv[1], "invalid")) test_invalid();
    else if(!strcmp(argv[1], "frame")) test_frame();
    else if(!strcmp(argv[1], "report")) test_report();
    else if(!strcmp(argv[1], "snapshot")) test_snapshot();
    else if(!strcmp(argv[1], "pending-snapshot")) test_pending_snapshot();
    else if(!strcmp(argv[1], "explicit-report")) test_explicit_report();
    else if(!strcmp(argv[1], "explicit-report-retry")) test_explicit_report_retry();
    else if(!strcmp(argv[1], "explicit-report-pending-full")) test_explicit_report_pending_full();
    else assert(0);
    puts("Production settings TLV behavior passed");
    return 0;
}
