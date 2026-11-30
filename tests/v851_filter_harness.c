#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "v851_protocol.c"
#include "v851_factory.c"
#include "v851_control_info.c"
#include "crc_impl.h"

UART_TYPE Uart4;
DeviceCtrl G_Device_Ctrl;
static uint8_t vp[0x10000 * 2];
static uint8_t sent[V851_TLV_FRAME_MAX];
static uint16_t sent_length;
static unsigned filter_calls, other_controls, writes;
static uint8_t filter_month;

uint32_t GetSysTick(void) { return 0; }
void read_dgus_vp(uint32_t addr, uint8_t *data, uint16_t words)
{ assert(addr + words <= 0x10000); memcpy(data, vp + addr * 2, words * 2); }
void write_dgus_vp(uint32_t addr, const uint8_t *data, uint16_t words)
{ assert(addr + words <= 0x10000); memcpy(vp + addr * 2, data, words * 2); ++writes; }
#include "v851_factory_mock.h"
void UartSendData(UART_TYPE *uart, const uint8_t *data, uint16_t length)
{ (void)uart; assert(length <= sizeof(sent)); memcpy(sent, data, length); sent_length = length; }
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
void Reset_Filter(uint8_t month) { ++filter_calls; filter_month = month; }
void Set_Sys_Temperature_Unit(uint16_t unit) { (void)unit; ++other_controls; }
void Set_Sys_Display(uint8_t b, uint8_t t, uint8_t m)
{ (void)b; (void)t; (void)m; ++other_controls; }
void Set_Sys_Volume(uint8_t volume) { (void)volume; ++other_controls; }
void Set_Sys_Language(uint16_t language) { (void)language; ++other_controls; }
void Set_Sys_Local_Password_Enabled(uint8_t enabled) { (void)enabled; ++other_controls; }

static uint8_t ET0;
static uint16_t ev_pending;
static unsigned save_requests;
void Start_Once_SaveData(void) { ++save_requests; }

/* These STC functions pass native uint16_t arrays. Model C51 big-endian words
 * explicitly without changing the protocol's byte-oriented DGUS mock. */
static void TestWriteNativeWords(uint32_t address, const uint8_t *data, uint16_t words)
{
    uint16_t i, value;
    assert(address + words <= 0x10000);
    for(i = 0; i < words; ++i)
    {
        memcpy(&value, data + i * 2, sizeof(value));
        vp[(address + i) * 2] = (uint8_t)(value >> 8);
        vp[(address + i) * 2 + 1] = (uint8_t)value;
    }
    ++writes;
}
#define Reset_Filter TestResetFilterReal
#define write_dgus_vp TestWriteNativeWords
#include "filter_stc_impl.h"
#undef write_dgus_vp
#undef Reset_Filter

static void receive(const uint8_t *fields, uint16_t length)
{
    uint8_t frame[128] = {0xAA, 0x55, 0, 0, 0x35, 0x69, 0, 0};
    assert(length <= sizeof(frame) - 8);
    frame[3] = (uint8_t)(length + 4);
    frame[7] = (uint8_t)length;
    memcpy(frame + 8, fields, length);
    V851ProtocolReceiveFrame(frame, length + 8);
}

static void test_controls(void)
{
    uint8_t period[] = {3,0,1,1};
    const uint8_t read_only[] = {1,0,1,80,2,0,1,1};
    const uint8_t all[] = {1,0,1,80,2,0,1,1,3,0,1,2};
    const uint8_t reversed[] = {3,0,1,3,2,0,1,0,1,0,1,100};
    const uint8_t unknown[] = {0x7F,0,2,0xAB,0xCD};
    const uint8_t mixed_unknown[] = {0x7F,0,0,3,0,1,2};
    unsigned month, before;

    G_Device_Ctrl.Humidifier.filter_life_percense = 42;
    G_Device_Ctrl.Humidifier.filter_need_replace = 1;
    for(month = 1; month <= 3; ++month)
    {
        period[3] = (uint8_t)month;
        receive(period, sizeof(period));
        assert(filter_calls == month && filter_month == month);
    }
    /* The same explicit setting is a reset request, not a no-op. */
    receive(period, sizeof(period));
    assert(filter_calls == 4 && filter_month == 3);
    receive(all, sizeof(all));
    assert(filter_calls == 5 && filter_month == 2);
    receive(reversed, sizeof(reversed));
    assert(filter_calls == 6 && filter_month == 3);
    before = filter_calls;
    receive(read_only, sizeof(read_only));
    receive(unknown, sizeof(unknown));
    receive(unknown, 0);
    assert(filter_calls == before);
    assert(!V851ControlInfoApplySegment(0x69, read_only, sizeof(read_only)));
    receive(mixed_unknown, sizeof(mixed_unknown));
    assert(filter_calls == before + 1 && filter_month == 2);
    assert(G_Device_Ctrl.Humidifier.filter_life_percense == 42);
    assert(G_Device_Ctrl.Humidifier.filter_need_replace == 1);
    assert(!other_controls && !writes);
}

static void test_invalid(void)
{
    uint8_t period[] = {3,0,1,0};
    const uint8_t empty[] = {3,0,0};
    const uint8_t long_value[] = {3,0,2,0,1};
    const uint8_t truncated[] = {3,0,1,2,1,0,2,1};
    const uint8_t duplicate[] = {3,0,1,1,3,0,1,2};
    const uint8_t bad_life[] = {3,0,1,1,1,0,1,101};
    const uint8_t bad_replace[] = {3,0,1,1,2,0,1,2};
    const uint8_t bad_life_length[] = {3,0,1,1,1,0,2,0,80};
    const uint8_t bad_replace_length[] = {3,0,1,1,2,0,0};
    const uint8_t valid_then_bad[] = {0xAA,0x55,0,15,0x35,0x69,0,4,3,0,1,2,0x62,0,4,1,0,1,2};
    const uint8_t other_then_bad[] = {0xAA,0x55,0,15,0x35,0x62,0,4,1,0,1,1,0x69,0,4,3,0,1,0};
    uint8_t frame[] = {0xAA,0x55,0,8,0x35,0x69,0,4,3,0,1,1};

    receive(period, sizeof(period));
    period[3] = 4; receive(period, sizeof(period));
    period[3] = 255; receive(period, sizeof(period));
    receive(empty, sizeof(empty));
    receive(long_value, sizeof(long_value));
    receive(truncated, sizeof(truncated));
    receive(duplicate, sizeof(duplicate));
    receive(bad_life, sizeof(bad_life));
    receive(bad_replace, sizeof(bad_replace));
    receive(bad_life_length, sizeof(bad_life_length));
    receive(bad_replace_length, sizeof(bad_replace_length));
    V851ProtocolReceiveFrame(valid_then_bad, sizeof(valid_then_bad));
    V851ProtocolReceiveFrame(other_then_bad, sizeof(other_then_bad));
    frame[3]--; V851ProtocolReceiveFrame(frame, sizeof(frame));
    frame[3]++; frame[7]++; V851ProtocolReceiveFrame(frame, sizeof(frame));
    frame[7]--; frame[4] = 0x36; V851ProtocolReceiveFrame(frame, sizeof(frame));
    frame[4] = 0x37; V851ProtocolReceiveFrame(frame, sizeof(frame));
    assert(!V851ControlInfoApplySegment(0x69, truncated, sizeof(truncated)));
    assert(!V851ControlInfoApplySegment(0x69, duplicate, sizeof(duplicate)));
    assert(!V851ControlInfoApplySegment(0x69, NULL, 0));
    assert(!filter_calls && !other_controls && !writes);
}

static void put_word(uint16_t address, uint16_t value)
{
    vp[address * 2] = (uint8_t)(value >> 8);
    vp[address * 2 + 1] = (uint8_t)value;
}

static void test_report(void)
{
    uint8_t fields[16];
    uint16_t length;
    const uint8_t expected_fields[] = {1,0,1,80,2,0,1,0,3,0,1,2};
    const uint8_t expected_frame[] = {0xAA,0x55,0,16,0x35,0x69,0,12,1,0,1,80,2,0,1,0,3,0,1,2};
    V851TlvSegment segment;

    put_word(0x3042, 80); put_word(0x3043, 0); put_word(0x3044, 2);
    length = V851ControlInfoBuildFields(0x69, fields, sizeof(fields));
    assert(length == sizeof(expected_fields));
    assert(memcmp(fields, expected_fields, length) == 0);
    assert(!V851ControlInfoBuildFields(0x69, fields, 11));
    assert(!V851ControlInfoBuildFields(0x69, NULL, sizeof(fields)));
    length = V851ControlInfoBuildFields(0x69, fields, sizeof(fields));
    segment.struct_type = 0x69; segment.payload = fields; segment.length = length;
    V851ProtocolInit();
    V851ProtocolTask(); /* Consume the independent startup notice. */
    assert(V851ProtocolSendSegments(0x35, &segment, 1));
    V851ProtocolTask();
    assert(sent_length == sizeof(expected_frame));
    assert(memcmp(sent, expected_frame, sizeof(expected_frame)) == 0);

    assert(V851ControlInfoScanChanged() == 0);
    put_word(0x3044, 3);
    assert(V851ControlInfoScanChanged() == 0x0200U);
    assert(V851ControlInfoScanChanged() == 0);
    put_word(0x3042, 0); put_word(0x3043, 1);
    assert(V851ControlInfoScanChanged() == 0x0200U);
    length = V851ControlInfoBuildFields(0x69, fields, sizeof(fields));
    assert(length == 12 && fields[3] == 0 && fields[7] == 1 && fields[11] == 3);
    put_word(0x3044, 0); assert(!V851ControlInfoBuildFields(0x69, fields, sizeof(fields)));
    put_word(0x3044, 4); assert(!V851ControlInfoBuildFields(0x69, fields, sizeof(fields)));
    put_word(0x3044, 1); put_word(0x3042, 100);
    assert(V851ControlInfoBuildFields(0x69, fields, sizeof(fields)) == 12);
    put_word(0x3042, 101); assert(!V851ControlInfoBuildFields(0x69, fields, sizeof(fields)));
    put_word(0x3042, 100); put_word(0x3043, 2);
    assert(!V851ControlInfoBuildFields(0x69, fields, sizeof(fields)));
}

static void expect_filter_state(uint8_t life, uint8_t need, uint8_t period)
{
    uint8_t fields[12];
    assert(G_Device_Ctrl.Humidifier.filter_life_percense == life);
    assert(G_Device_Ctrl.Humidifier.filter_need_replace == need);
    assert(G_Device_Ctrl.Humidifier.filter_remind_month == period);
    assert(V851ControlInfoBuildFields(0x69, fields, sizeof(fields)) == 12);
    assert(fields[3] == life && fields[7] == need && fields[11] == period);
}

static void test_state(void)
{
    uint8_t month;
    unsigned before;
    G_Device_Ctrl.Humidifier.filter_remind_month = 2;
    G_Device_Ctrl.Humidifier.filter_need_replace = 1;
    TestResetFilterReal(0);
    TestResetFilterReal(4);
    TestResetFilterReal(255);
    assert(!writes && !save_requests && !ev_pending);
    assert(G_Device_Ctrl.Humidifier.filter_remind_month == 2);
    assert(G_Device_Ctrl.Humidifier.filter_need_replace == 1);

    for(month = 1; month <= 3; ++month)
    {
        G_Device_Ctrl.Humidifier.hour = 0;
        G_Device_Ctrl.Humidifier.sec = 0;
        G_Device_Ctrl.Humidifier.filter_need_replace = 1;
        ev_pending = 0;
        TestResetFilterReal(month);
        assert(G_Device_Ctrl.Humidifier.hour == month * 720U);
        assert(G_Device_Ctrl.Humidifier.sec == H_F_TIME_S && ET0 == 1);
        assert(save_requests == month && ev_pending == EV_BIT(EV_IDX_FILTER_RESET));
        assert(vp[0x5349 * 2] == 0 && vp[0x5349 * 2 + 1] == month);
        assert(vp[0x5348 * 2] == 0 && vp[0x5348 * 2 + 1] == 0);
        expect_filter_state(100, 0, month);

        G_Device_Ctrl.Humidifier.hour = month * 360U;
        Updata_Vpdata_To_Report(); expect_filter_state(50, 0, month);
        G_Device_Ctrl.Humidifier.hour = 1;
        Updata_Vpdata_To_Report(); expect_filter_state(1, 0, month);
        G_Device_Ctrl.Humidifier.hour = 0;
        Updata_Vpdata_To_Report(); expect_filter_state(0, 0, month);
        G_Device_Ctrl.Humidifier.hour = month * 720U + 1U;
        Updata_Vpdata_To_Report(); expect_filter_state(100, 0, month);
        G_Device_Ctrl.Humidifier.hour = 65535U;
        Updata_Vpdata_To_Report(); expect_filter_state(100, 0, month);
        G_Device_Ctrl.Humidifier.filter_need_replace = 1;
        Updata_Vpdata_To_Report(); expect_filter_state(0, 1, month);
    }
    before = save_requests;
    TestResetFilterReal(3);
    assert(save_requests == before + 1 && G_Device_Ctrl.Humidifier.hour == 2160);
    expect_filter_state(100, 0, 3);
    G_Device_Ctrl.Humidifier.filter_remind_month = 0;
    Updata_Vpdata_To_Report();
    assert(G_Device_Ctrl.Humidifier.filter_life_percense == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if(strcmp(argv[1], "controls") == 0) test_controls();
    else if(strcmp(argv[1], "invalid") == 0) test_invalid();
    else if(strcmp(argv[1], "report") == 0) test_report();
    else if(strcmp(argv[1], "state") == 0) test_state();
    else assert(0);
    puts("filter protocol tests passed");
    return 0;
}
