#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "v851_protocol.c"
#include "v851_tlv_app.c"
#include "crc_impl.h"

UART_TYPE Uart4;
static uint8_t vp[0x10000U * 2U];
static uint8_t sent[16][2048];
static uint16_t sent_len[16];
static unsigned sent_count;
static uint32_t mock_tick;
static uint8_t mock_value, fail_fields;

uint32_t GetSysTick(void) { return mock_tick; }
void write_dgus_vp(uint32_t addr, const uint8_t *bytes, uint16_t words)
{ assert(addr + words <= 0x10000U); memcpy(vp + addr * 2, bytes, words * 2); }
void read_dgus_vp(uint32_t addr, uint8_t *bytes, uint16_t words)
{ assert(addr + words <= 0x10000U); memcpy(bytes, vp + addr * 2, words * 2); }
void UartSendData(UART_TYPE *uart, const uint8_t *bytes, uint16_t length)
{
    (void)uart;
    assert(sent_count < 16 && length <= sizeof(sent[0]));
    memcpy(sent[sent_count], bytes, length);
    sent_len[sent_count++] = length;
}
void V851FactoryInit(void) {}
uint8_t V851FactoryReady(void) { return 0U; }
uint16_t V851FactoryBuildFields(uint8_t *bytes, uint16_t capacity)
{ (void)bytes; (void)capacity; return 0U; }
void V851WifiClearCredentials(void) {}
uint8_t V851ControlInfoValidateSegment(uint8_t type, const uint8_t *bytes, uint16_t length)
{ (void)type; (void)bytes; (void)length; return 1U; }
uint8_t V851ControlInfoApplySegment(uint8_t type, const uint8_t *bytes, uint16_t length)
{ (void)type; (void)bytes; (void)length; return 1U; }
uint8_t V851ControlInfoReportStructType(uint8_t index)
{ return index == V851_CONTROL_SETTINGS_INDEX ? V851_TLV_STRUCT_SETTINGS :
         (index ? (uint8_t)(0x60U + index) : 0x05U); }
uint16_t V851ControlInfoBuildFields(uint8_t type, uint8_t *bytes, uint16_t capacity)
{
    uint16_t length = 0;
    if(fail_fields && type == V851_TLV_STRUCT_FILTER) return 0U;
    assert(V851TlvWriteU8(bytes, capacity, &length, 1U, mock_value));
    return length;
}
uint16_t V851ControlInfoScanChanged(void) { return 0U; }

static void start(void)
{
    memset(vp, 0, sizeof(vp));
    memset(&Uart4, 0, sizeof(Uart4));
    mock_tick = 0;
    mock_value = 42U;
    fail_fields = 0U;
    sent_count = 0;
    V851ProtocolInit();
    V851ProtocolTask();
    assert(sent_count == 1 && sent[0][4] == 0x35 && sent[0][5] == 0x0A);
    sent_count = 0;
}

static void network(const uint8_t *fields, uint16_t length)
{
    uint8_t frame[64] = {0xAA, 0x55, 0, 0, 0x35, 2, 0, 0};
    assert(length <= sizeof(frame) - 8);
    frame[3] = (uint8_t)(length + 4);
    frame[7] = (uint8_t)length;
    memcpy(frame + 8, fields, length);
    V851ProtocolReceiveFrame(frame, length + 8);
}

static void mqtt(uint8_t connected)
{
    uint8_t fields[] = {5, 0, 1, 0};
    fields[3] = connected;
    network(fields, sizeof(fields));
}

static void assert_snapshot(unsigned index, uint8_t value)
{
    unsigned i, offset = 5;
    assert(index < sent_count && sent[index][4] == 0x37);
    assert(sent_len[index] == 5 + V851_CONTROL_COUNT * 7);
    assert(sent[index][2] == 0 && sent[index][3] == sent_len[index] - 4);
    for(i = 0; i < V851_CONTROL_COUNT; ++i, offset += 7)
    {
        assert(sent[index][offset] == V851ControlInfoReportStructType((uint8_t)i));
        assert(sent[index][offset + 1] == 0 && sent[index][offset + 2] == 4);
        assert(sent[index][offset + 3] == 1 && sent[index][offset + 4] == 0);
        assert(sent[index][offset + 5] == 1 && sent[index][offset + 6] == value);
    }
}

static void test_connection_edges(void)
{
    const uint8_t unrelated[] = {2,0,4,'w','l','a','n'};
    const uint8_t invalid_length[] = {5,0,2,0,0};
    const uint8_t invalid_value[] = {5,0,1,2};
    const uint8_t malformed[] = {5,0,1,0,9,0,2,1};
    start();
    V851ProtocolTask();
    assert(sent_count == 0);
    mock_tick = 1U;
    mqtt(1U);
    V851ProtocolTask();
    assert(sent_count == 1);
    assert_snapshot(0, 42U);
    mqtt(1U);
    network(unrelated, sizeof(unrelated));
    network(invalid_length, sizeof(invalid_length));
    network(invalid_value, sizeof(invalid_value));
    network(malformed, sizeof(malformed));
    mqtt(1U);
    V851ProtocolTask();
    assert(sent_count == 1);
    mqtt(0U);
    V851ProtocolTask();
    assert(sent_count == 1);
    mqtt(1U);
    V851ProtocolTask();
    assert(sent_count == 2);
    assert_snapshot(1, 42U);

    mock_tick += 30000UL;
    V851ProtocolTask();
    assert(v851_network_mqtt_connected == 0U);
    mqtt(1U);
    V851ProtocolTask();
    assert(sent_count == 3);
    assert_snapshot(2, 42U);
    V851ProtocolInit();
    V851ProtocolTask(); /* startup notice */
    mqtt(1U);
    V851ProtocolTask();
    assert(sent_count == 5);
    assert_snapshot(4, 42U);
}

static void test_queue_retry_and_current_state(void)
{
    uint8_t fields[] = {1,0,1,1};
    V851TlvSegment segment = {V851_TLV_STRUCT_LIGHT, fields, sizeof(fields)};
    unsigned i;
    start();
    assert(V851ProtocolSendSegments(V851_TLV_CMD_PROPERTY, &segment, 1));
    assert(V851ProtocolSendSegments(V851_TLV_CMD_PROPERTY, &segment, 1));
    Uart4.TxBusy = 1;
    mqtt(1U);
    for(i = 0; i < 4; ++i) V851ProtocolTask();
    assert(sent_count == 0 && v851_state_full_pending);
    Uart4.TxBusy = 0;
    V851ProtocolTask(); /* free the first slot */
    mock_value = 77U;
    v851_state_dirty_mask = V851_CONTROL_FULL_MASK;
    mock_tick = 10U;
    V851ProtocolTask(); /* enqueue full state, drain the second old frame */
    assert(!v851_state_full_pending && !v851_state_dirty_mask);
    assert(v851_state_full_tick == mock_tick);
    V851ProtocolTask();
    assert(sent_count == 3);
    assert_snapshot(2, 77U);
    mqtt(1U);
    V851ProtocolTask();
    assert(sent_count == 3);
}

static void test_incomplete_snapshot_and_factory_reset(void)
{
    start();
    fail_fields = 1;
    mqtt(1U);
    V851ProtocolTask();
    assert(sent_count == 0 && v851_state_full_pending);
    fail_fields = 0;
    V851ProtocolTask();
    assert(sent_count == 1 && !v851_state_full_pending);
    assert_snapshot(0, 42U);
    mqtt(0U);
    mqtt(1U);
    assert(v851_state_full_pending);
    V851ProtocolRequestFactoryReset();
    assert(!v851_state_full_pending && !v851_network_mqtt_connected);
}

static void test_connected_with_incomplete_state_still_sends_updates(void)
{
    start();
    fail_fields = 1;
    mqtt(1U);
    v851_state_dirty_mask = (uint16_t)1U << V851_CONTROL_SETTINGS_INDEX;
    V851ProtocolTask();
    assert(sent_count == 1 && sent[0][4] == V851_TLV_CMD_PROPERTY);
    assert(sent[0][5] == V851_TLV_STRUCT_SETTINGS);
    assert(v851_state_full_pending && !v851_state_dirty_mask);
    fail_fields = 0;
    V851ProtocolTask();
    assert(sent_count == 2 && !v851_state_full_pending);
    assert_snapshot(1, 42U);
}

int main(void)
{
    test_connection_edges();
    test_queue_retry_and_current_state();
    test_incomplete_snapshot_and_factory_reset();
    test_connected_with_incomplete_state_still_sends_updates();
    puts("MQTT connection snapshots passed");
    return 0;
}
