#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "v851_protocol.c"
#include "rtc.c"
#include "crc_impl.h"
#include "time_calendar_cases.h"

UART_TYPE Uart4;
static uint8_t vp[0x10000U * 2U], rtc_registers[256];
static unsigned writes, tx_count, applied, events;
static unsigned time_writes, display_writes, rtc_write_event, rtc_read_event;
static unsigned command_event, clear_event, display_event;
static uint32_t mock_tick;

uint32_t GetSysTick(void) { return mock_tick; }
void write_dgus_vp(uint32_t addr, const uint8_t *bytes, uint16_t words)
{
    assert(addr + words <= 0x10000U);
    memcpy(vp + addr * 2, bytes, words * 2); ++writes; ++events;
    if(addr == 0x009C && words == 4) command_event = events;
    if(addr == 0x009C && words == 1) clear_event = events;
    if(addr == 0x0010) {
        assert(words == 4); ++display_writes; display_event = events;
    }
}
void read_dgus_vp(uint32_t addr, uint8_t *bytes, uint16_t words)
{ assert(addr + words <= 0x10000U); memcpy(bytes, vp + addr * 2, words * 2); }
void I2cWriteSingleByte(uint8_t reg, uint8_t value)
{ rtc_registers[reg] = value; ++events; }
void I2cWriteMultipleBytes(uint8_t reg, uint8_t *bytes, uint8_t length)
{
    assert((unsigned)reg + length <= sizeof(rtc_registers));
    memcpy(rtc_registers + reg, bytes, length); ++events;
    if(reg == 0x10 && length == 7) { ++time_writes; rtc_write_event = events; }
}
uint8_t I2cReadSingleByte(uint8_t reg) { ++events; return rtc_registers[reg]; }
void I2cReadMultipleBytes(uint8_t reg, uint8_t *bytes, uint8_t length)
{
    assert((unsigned)reg + length <= sizeof(rtc_registers));
    memcpy(bytes, rtc_registers + reg, length); ++events;
    if(reg == 0x10 && length == 7) rtc_read_event = events;
}
void UartSendData(UART_TYPE *uart, const uint8_t *bytes, uint16_t length)
{ (void)uart; (void)bytes; (void)length; ++tx_count; }
void V851FactoryInit(void) {}
uint8_t V851FactoryReady(void) { return 0; }
uint16_t V851FactoryBuildFields(uint8_t *p, uint16_t n) { (void)p; (void)n; return 0; }
void V851WifiClearCredentials(void) {}
void V851TlvApplicationFactoryReset(void) {}
void V851NetworkStatusReset(void) {}
void V851NetworkStatusTask(uint32_t tick) { (void)tick; }
void V851TlvApplicationSegment(uint8_t cmd, const V851TlvSegment *segment)
{ (void)cmd; (void)segment; }
uint8_t Set_Sys_Password(uint8_t *a, uint8_t *b, uint8_t *c)
{ (void)a; (void)b; (void)c; assert(0); return 2; }
/* Model one valid/invalid light control to exercise protocol transaction order. */
uint8_t V851ControlInfoValidateSegment(uint8_t type, const uint8_t *p, uint16_t n)
{ return type == V851_TLV_STRUCT_LIGHT && n == 4 && p[0] == 1 &&
         p[1] == 0 && p[2] == 1 && p[3] <= 1; }
uint8_t V851ControlInfoApplySegment(uint8_t type, const uint8_t *p, uint16_t n)
{ assert(V851ControlInfoValidateSegment(type, p, n)); ++applied; return 1; }
uint8_t V851ControlInfoReportStructType(uint8_t index) { return index; }
uint16_t V851ControlInfoBuildFields(uint8_t type, uint8_t *p, uint16_t n)
{ (void)type; (void)p; (void)n; return 0; }
uint16_t V851ControlInfoScanChanged(void) { return 0; }

static void start(void)
{
    memset(vp, 0, sizeof(vp)); memset(rtc_registers, 0, sizeof(rtc_registers));
    memset(&Uart4, 0, sizeof(Uart4)); mock_tick = 0;
    V851ProtocolInit(); V851ProtocolTask();
    memset(vp + 0x009C * 2, 0xCC, 8);
    memset(vp + 0x0010 * 2, 0xDD, 8);
    writes = tx_count = applied = events = time_writes = display_writes = 0;
    command_event = clear_event = display_event = rtc_write_event = rtc_read_event = 0;
    assert(!V851ProtocolPeerBootReceived());
    assert(!vp[0x5201 * 2] && !vp[0x5202 * 2]);
}

static void set_length(uint8_t *frame, uint16_t length)
{ frame[2] = (uint8_t)((length - 4) >> 8); frame[3] = (uint8_t)(length - 4); }
static uint16_t make_frame(uint8_t *frame, const uint8_t *fields, uint16_t length)
{
    frame[0] = 0xAA; frame[1] = 0x55; set_length(frame, length + 8);
    frame[4] = 0x35; frame[5] = 0x0D;
    frame[6] = (uint8_t)(length >> 8); frame[7] = (uint8_t)length;
    memcpy(frame + 8, fields, length); return length + 8;
}
static uint16_t time_frame(uint8_t *frame, const char *value)
{
    uint8_t fields[22] = {1,0,19};
    memcpy(fields + 3, value, 19); return make_frame(frame, fields, sizeof(fields));
}
static void receive_time(const char *value)
{ uint8_t frame[30]; time_frame(frame, value); V851ProtocolReceiveFrame(frame, sizeof(frame)); }
static uint8_t bcd(unsigned value) { return (uint8_t)((value / 10) * 16 + value % 10); }

static void assert_updated(unsigned year, unsigned month, unsigned day, unsigned week,
                           unsigned hour, unsigned minute, unsigned second)
{
    uint8_t command[8] = {0x5A,0xA5,0,0,0,0,0,0};
    uint8_t display[8], registers[7];
    command[2] = (uint8_t)(year - 2000); command[3] = (uint8_t)month;
    command[4] = (uint8_t)day; command[5] = (uint8_t)hour;
    command[6] = (uint8_t)minute; command[7] = (uint8_t)second;
    assert(writes == 1 && command_event == 1 && !time_writes && !display_writes);
    assert(!memcmp(vp + 0x009C * 2, command, sizeof(command)));
    assert(vp[0x0010 * 2] == 0xDD && !tx_count);
    display[0] = command[2]; display[1] = command[3]; display[2] = command[4];
    display[3] = (uint8_t)week; display[4] = command[5];
    display[5] = command[6]; display[6] = command[7]; display[7] = 0;
    registers[0] = bcd(second); registers[1] = bcd(minute); registers[2] = bcd(hour);
    registers[3] = (uint8_t)(1U << week); registers[4] = bcd(day);
    registers[5] = bcd(month); registers[6] = bcd(year - 2000);
    RtcTask();
    assert(time_writes == 1 && display_writes == 1);
    assert(!memcmp(rtc_registers + 0x10, registers, sizeof(registers)));
    assert(!memcmp(vp + 0x0010 * 2, display, sizeof(display)));
    assert(!vp[0x009C * 2] && !vp[0x009C * 2 + 1]);
    assert(command_event < rtc_write_event && rtc_write_event < clear_event);
    assert(clear_event < rtc_read_event && rtc_read_event < display_event);
    RtcTask(); assert(time_writes == 1 && display_writes == 2);
    mock_tick = 500; V851ProtocolTask(); assert(!tx_count);
}

static void assert_ignored(void)
{
    unsigned i;
    assert(!writes && !time_writes && !applied);
    for(i = 0; i < 8; ++i) {
        assert(vp[0x009C * 2 + i] == 0xCC);
        assert(vp[0x0010 * 2 + i] == 0xDD);
    }
    V851ProtocolTask(); assert(!tx_count);
}
static void invalid_time(const char *value)
{ start(); receive_time(value); assert_ignored(); }

static void test_sample(void)
{
    static const uint8_t sample[] = {0xAA,0x55,0,0x1A,0x35,0x0D,0,0x16,1,0,0x13,
        '2','0','2','6','-','1','2','-','0','9',' ','1','4',':','3','5',':','5','9'};
    start(); V851ProtocolReceiveFrame(sample, sizeof(sample));
    assert_updated(2026,12,9,3,14,35,59);
    start(); receive_time("2000-01-01 00:00:00"); assert_updated(2000,1,1,6,0,0,0);
    start(); receive_time("2099-12-31 23:59:59"); assert_updated(2099,12,31,4,23,59,59);
}

static void test_calendar(void)
{
    char value[32]; unsigned i;
    for(i = 0; i < sizeof(calendar_cases) / sizeof(calendar_cases[0]); ++i) {
        const unsigned *c = calendar_cases[i];
        snprintf(value, sizeof(value), "%04u-%02u-%02u 23:59:59", c[0],c[1],c[2]);
        start(); receive_time(value); assert_updated(c[0],c[1],c[2],c[3],23,59,59);
        snprintf(value, sizeof(value), "%04u-%02u-%02u 23:59:59", c[0],c[1],c[2] + 1);
        invalid_time(value);
    }
}

static void test_ranges(void)
{
    static const char *bad[] = {
        "1999-12-31 23:59:59", "2100-01-01 00:00:00", "0000-01-01 00:00:00",
        "9999-01-01 00:00:00", "2026-00-01 00:00:00", "2026-13-01 00:00:00",
        "2026-01-00 00:00:00", "2026-01-32 00:00:00", "2026-02-29 00:00:00",
        "2026-12-09 24:00:00", "2026-12-09 00:60:00", "2026-12-09 00:00:60",
        "2026-12-09 99:99:99"
    };
    unsigned i; for(i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) invalid_time(bad[i]);
    start(); receive_time("2000-02-29 00:00:00"); assert_updated(2000,2,29,2,0,0,0);
    start(); receive_time("2024-02-29 12:34:56"); assert_updated(2024,2,29,4,12,34,56);
}

static void test_fields(void)
{
    const char good[] = "2026-12-09 14:35:59";
    uint8_t fields[64] = {1,0,19}, frame[80]; char bad[20]; unsigned i, n;
    for(i = 0; i < 19; ++i) {
        memcpy(bad, good, sizeof(bad)); bad[i] = 'X'; invalid_time(bad);
        memcpy(bad, good, sizeof(bad)); bad[i] = 0; invalid_time(bad);
        memcpy(bad, good, sizeof(bad)); bad[i] = (char)0xFF; invalid_time(bad);
    }
    memcpy(fields + 3, good, 19);
    for(n = 0; n <= 23; ++n) {
        if(n == 22) continue;
        start(); V851ProtocolReceiveFrame(frame, make_frame(frame, fields, (uint16_t)n));
        assert_ignored();
    }
    for(i = 0; i < 3; ++i) {
        fields[i] = (uint8_t)(i == 2 ? 18 : 2);
        start(); V851ProtocolReceiveFrame(frame, make_frame(frame, fields, 22)); assert_ignored();
        fields[0] = 1; fields[1] = 0; fields[2] = 19;
    }
    fields[2] = 20; fields[22] = 0; /* terminating NUL is not part of the timestamp */
    start(); V851ProtocolReceiveFrame(frame, make_frame(frame, fields, 23)); assert_ignored();
    fields[2] = 19; memcpy(fields + 22, fields, 22);
    start(); V851ProtocolReceiveFrame(frame, make_frame(frame, fields, 44)); assert_ignored();
    fields[22] = 2; fields[23] = fields[24] = 0;
    start(); V851ProtocolReceiveFrame(frame, make_frame(frame, fields, 25)); assert_ignored();
}

static void test_frames(void)
{
    uint8_t good[30], frame[64]; unsigned i;
    const uint8_t commands[] = {0x36,0x37,0x38,0x39,0x40,0xC0};
    const unsigned lengths[] = {2,3,6,7};
    time_frame(good, "2026-12-09 14:35:59");
    for(i = 0; i < sizeof(commands); ++i) {
        memcpy(frame, good, sizeof(good)); frame[4] = commands[i]; start();
        V851ProtocolReceiveFrame(frame, sizeof(good)); assert_ignored();
    }
    for(i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        memcpy(frame, good, sizeof(good)); ++frame[lengths[i]]; start();
        V851ProtocolReceiveFrame(frame, sizeof(good)); assert_ignored();
    }
    for(i = 0; i < sizeof(good); ++i) {
        start(); V851ProtocolReceiveFrame(good, (uint16_t)i); assert_ignored();
    }
    memcpy(frame, good, sizeof(good)); frame[0] = 0; start();
    V851ProtocolReceiveFrame(frame, sizeof(good)); assert_ignored();
}

static void test_atomic(void)
{
    uint8_t good[30], frame[64];
    const uint8_t invalid[] = {V851_TLV_STRUCT_LIGHT,0,4,1,0,1,2};
    const uint8_t valid[] = {V851_TLV_STRUCT_LIGHT,0,4,1,0,1,1};
    time_frame(good, "2026-12-09 14:35:59");
    memcpy(frame, good, 30); memcpy(frame + 30, invalid, 7); set_length(frame, 37);
    start(); V851ProtocolReceiveFrame(frame, 37); assert_ignored();
    memcpy(frame, good, 5); memcpy(frame + 5, invalid, 7); memcpy(frame + 12, good + 5, 25);
    set_length(frame, 37); start(); V851ProtocolReceiveFrame(frame, 37); assert_ignored();
    /* A valid control preceding an invalid date must also remain unapplied. */
    memcpy(frame + 5, valid, 7); frame[22] = 'X';
    start(); V851ProtocolReceiveFrame(frame, 37); assert_ignored();
    memcpy(frame, good, 30); frame[30] = V851_TLV_STRUCT_LIGHT; frame[31] = 0; frame[32] = 4;
    set_length(frame, 33); start(); V851ProtocolReceiveFrame(frame, 33); assert_ignored();
    /* A well-formed mixed frame still applies both transactions. */
    memcpy(frame, good, 30); memcpy(frame + 30, valid, 7); set_length(frame, 37);
    start(); V851ProtocolReceiveFrame(frame, 37); assert(applied == 1);
    assert_updated(2026,12,9,3,14,35,59);
}

static void test_multiple_times(void)
{
    uint8_t first[30], second[30], frame[55];
    const uint8_t command[] = {0x5A,0xA5,26,12,10,0,1,2};
    const uint8_t display[] = {26,12,10,4,0,1,2,0};
    time_frame(first, "2026-12-09 14:35:59");
    time_frame(second, "2026-12-10 00:01:02");
    memcpy(frame, first, 30); memcpy(frame + 30, second + 5, 25); set_length(frame, 55);
    start(); V851ProtocolReceiveFrame(frame, sizeof(frame));
    assert(writes == 2 && !time_writes && !tx_count);
    assert(!memcmp(vp + 0x009C * 2, command, sizeof(command)));
    RtcTask(); assert(time_writes == 1 && display_writes == 1);
    assert(!memcmp(vp + 0x0010 * 2, display, sizeof(display)));
    /* A bad later time must not leave the first date partially applied. */
    frame[36] = 'X'; start(); V851ProtocolReceiveFrame(frame, sizeof(frame)); assert_ignored();
    memcpy(frame + 30, second + 5, 25); frame[11] = 'X';
    start(); V851ProtocolReceiveFrame(frame, sizeof(frame)); assert_ignored();
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if(!strcmp(argv[1], "sample")) test_sample();
    else if(!strcmp(argv[1], "calendar")) test_calendar();
    else if(!strcmp(argv[1], "ranges")) test_ranges();
    else if(!strcmp(argv[1], "fields")) test_fields();
    else if(!strcmp(argv[1], "frames")) test_frames();
    else if(!strcmp(argv[1], "atomic")) test_atomic();
    else if(!strcmp(argv[1], "multiple")) test_multiple_times();
    else assert(0);
    puts("Time TLV and RTC behavior passed"); return 0;
}
