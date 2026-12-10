#include "v851_protocol.h"

#if v851PROTOCOL_ENABLED

#include "timer.h"
#include <string.h>
#include "t5l_stc.h"
#include "v851_wifi.h"

#pragma optimize(9, size)

#define V851_BOOTSTRAP_QR_VP_ADDR                0x5500U
#define V851_BOOTSTRAP_QR_VP_WORDS               64U
#define V851_BOOTSTRAP_QR_BYTES                  \
    (V851_BOOTSTRAP_QR_VP_WORDS * 2U)

static V851BootstrapResult xdata v851_bootstrap_result;
static uint8_t v851_bootstrap_result_valid;
static uint8_t xdata
    v851_bootstrap_qr_buffer[V851_BOOTSTRAP_QR_BYTES];

static void V851BootstrapWriteQr(void)
{
    uint16_t length;

    memset(v851_bootstrap_qr_buffer, 0,
           sizeof(v851_bootstrap_qr_buffer));
    length = 0U;
    while((length < sizeof(v851_bootstrap_qr_buffer)) &&
          (v851_bootstrap_result.qr_url[length] != '\0'))
    {
        ++length;
    }
    if((length != 0U) &&
       (length < sizeof(v851_bootstrap_qr_buffer)))
    {
        memcpy(v851_bootstrap_qr_buffer,
               v851_bootstrap_result.qr_url, length);
    }
    write_dgus_vp(V851_BOOTSTRAP_QR_VP_ADDR,
                  v851_bootstrap_qr_buffer,
                  V851_BOOTSTRAP_QR_VP_WORDS);
}

static void V851BootstrapCopyString(char *destination,
                                    uint16_t capacity,
                                    const V851TlvField *field)
{
    uint16_t length;

    length = field->length;
    if(length >= capacity)
    {
        length = (uint16_t)(capacity - 1U);
    }
    if(length != 0U)
    {
        memcpy(destination, field->value, length);
    }
    destination[length] = '\0';
}

static void V851BootstrapApplySegment(const V851TlvSegment *segment)
{
    V851TlvFieldCursor cursor;
    V851TlvField field;
    V851TlvIterResult result;

    /* Validate again locally so this hook remains atomic if called directly. */
    V851TlvFieldCursorInit(&cursor, segment->payload, segment->length);
    for(;;)
    {
        result = V851TlvFieldNext(&cursor, &field);
        if(result == V851_TLV_ITER_END)
        {
            break;
        }
        if(result != V851_TLV_ITER_FIELD)
        {
            return;
        }
    }

    memset(&v851_bootstrap_result, 0, sizeof(v851_bootstrap_result));
    v851_bootstrap_result.struct_type = V851_TLV_STRUCT_BOOTSTRAP_RESULT;
    V851TlvFieldCursorInit(&cursor, segment->payload, segment->length);
    for(;;)
    {
        result = V851TlvFieldNext(&cursor, &field);
        if(result == V851_TLV_ITER_END)
        {
            V851BootstrapWriteQr();
            v851_bootstrap_result_valid = 1U;
            return;
        }
        if(result != V851_TLV_ITER_FIELD)
        {
            return;
        }
        switch(field.tag)
        {
            case V851_TLV_TAG_BOOT_DEVICE_SN:
                V851BootstrapCopyString(v851_bootstrap_result.device_sn,
                                        V851_BOOTSTRAP_DEVICE_SN_SIZE, &field);
                break;
            case V851_TLV_TAG_BOOT_BLE_ID:
                V851BootstrapCopyString(v851_bootstrap_result.ble_id,
                                        V851_BOOTSTRAP_BLE_ID_SIZE, &field);
                break;
            case V851_TLV_TAG_BOOT_API_ENDPOINT:
                V851BootstrapCopyString(v851_bootstrap_result.api_endpoint,
                                        V851_BOOTSTRAP_API_ENDPOINT_SIZE, &field);
                break;
            case V851_TLV_TAG_BOOT_BIND_STATUS:
                V851BootstrapCopyString(v851_bootstrap_result.bind_status,
                                        V851_BOOTSTRAP_BIND_STATUS_SIZE, &field);
                break;
            case V851_TLV_TAG_BOOT_QR_URL:
                V851BootstrapCopyString(v851_bootstrap_result.qr_url,
                                        V851_BOOTSTRAP_QR_URL_SIZE, &field);
                break;
            default:
                break;
        }
    }
}

const V851BootstrapResult *V851BootstrapResultGet(void)
{
    if(v851_bootstrap_result_valid == 0U)
    {
        return NULL;
    }
    return &v851_bootstrap_result;
}

#define V851_FIRMWARE_CURRENT_VP                 0x5390U
#define V851_FIRMWARE_LATEST_VP                  0x53A0U
#define V851_FIRMWARE_VP_WORDS                   16U

static uint8_t v851_firmware_version_received;

void V851FirmwareVersionReset(void)
{
    v851_firmware_version_received = 0U;
}

void V851FirmwareApplyVersion(const uint8_t *version, uint8_t length)
{
    uint8_t text[V851_FIRMWARE_VP_WORDS * 2U];

    if((version == NULL) && (length != 0U))
    {
        return;
    }
    memset(text, 0, sizeof(text));
    if(length >= sizeof(text))
    {
        length = sizeof(text) - 1U;
    }
    if(length != 0U)
    {
        memcpy(text, version, length);
    }
    write_dgus_vp(V851_FIRMWARE_LATEST_VP, text, V851_FIRMWARE_VP_WORDS);
    v851_firmware_version_received = 1U;
}

static void V851FirmwareApplySegment(const V851TlvSegment *segment)
{
    V851TlvFieldCursor cursor;
    V851TlvField field;
    V851TlvIterResult result;
    uint16_t length;
    uint8_t text[V851_FIRMWARE_VP_WORDS * 2U];

    /* Validate before writing, including when the application hook is called directly. */
    V851TlvFieldCursorInit(&cursor, segment->payload, segment->length);
    do
    {
        result = V851TlvFieldNext(&cursor, &field);
    } while(result == V851_TLV_ITER_FIELD);
    if(result != V851_TLV_ITER_END)
    {
        return;
    }

    V851TlvFieldCursorInit(&cursor, segment->payload, segment->length);
    while(V851TlvFieldNext(&cursor, &field) == V851_TLV_ITER_FIELD)
    {
        /* Mirror the current version only until F3 supplies the latest one. */
        if(field.tag != V851_TLV_TAG_CURRENT_FW_VERSION)
        {
            continue;
        }
        memset(text, 0, sizeof(text));
        length = field.length;
        if(length >= sizeof(text))
        {
            length = sizeof(text) - 1U;
        }
        if(length != 0U)
        {
            memcpy(text, field.value, length);
        }
        write_dgus_vp(V851_FIRMWARE_CURRENT_VP, text, V851_FIRMWARE_VP_WORDS);
        if(v851_firmware_version_received == 0U)
        {
            write_dgus_vp(V851_FIRMWARE_LATEST_VP, text, V851_FIRMWARE_VP_WORDS);
        }
    }
}

#define V851_NETWORK_STATUS_VP                   0x5201U
#define V851_MQTT_CONNECTED_VP                   0x5202U
/* V851 network-status heartbeat arrives every 10 seconds. */
#define V851_NETWORK_HEARTBEAT_INTERVAL_MS       10000UL
#define V851_NETWORK_STATUS_TIMEOUT_MS           \
    (V851_NETWORK_HEARTBEAT_INTERVAL_MS * 3UL)

static uint32_t v851_network_status_tick;
static uint8_t v851_network_status_active;
static uint8_t v851_network_mqtt_connected;
/* 收到的 NetworkState(0x35) 报文计数，供 WiFi 连接流程按"拍"判断 */
static uint16_t v851_network_state_reports;

uint16_t V851NetworkStateReportCount(void)
{
    return v851_network_state_reports;
}

void V851NetworkStatusReset(void)
{
    uint8_t zero[2] = {0U, 0U};

    v851_network_status_active = 0U;
    v851_network_mqtt_connected = 0U;
    write_dgus_vp(V851_NETWORK_STATUS_VP, zero, 1U);
    write_dgus_vp(V851_MQTT_CONNECTED_VP, zero, 1U);
}

void V851NetworkStatusTask(uint32_t tick)
{
    if((v851_network_status_active != 0U) &&
       ((uint32_t)(tick - v851_network_status_tick) >=
        V851_NETWORK_STATUS_TIMEOUT_MS))
    {
        V851NetworkStatusReset();
    }
}

void V851TlvApplicationFactoryReset(void)
{
    V851NetworkStatusReset();
    v851_bootstrap_result_valid = 0U;
    memset(&v851_bootstrap_result, 0, sizeof(v851_bootstrap_result));
    V851BootstrapWriteQr();
}

static uint8_t V851NetworkHasIpv4(const V851TlvField *field)
{
    uint8_t index, digits, dots, nonzero;
    uint16_t octet;

    if((field->length < 7U) || (field->length > 15U))
    {
        return 0U;
    }
    digits = dots = nonzero = 0U;
    octet = 0U;
    for(index = 0U; index < field->length; ++index)
    {
        uint8_t ch = field->value[index];
        if(ch == '.')
        {
            if((digits == 0U) || (++dots > 3U))
            {
                return 0U;
            }
            digits = 0U;
            octet = 0U;
        }
        else
        {
            if((ch < '0') || (ch > '9') || (++digits > 3U))
            {
                return 0U;
            }
            octet = octet * 10U + (ch - '0');
            if(octet > 255U)
            {
                return 0U;
            }
            nonzero |= (ch != '0');
        }
    }
    return (dots == 3U) && (digits != 0U) && nonzero;
}

static void V851NetworkApplySegment(const V851TlvSegment *segment)
{
    V851TlvFieldCursor cursor;
    V851TlvField field;
    V851TlvIterResult result;
    uint16_t has_ip = 0U;
    uint16_t mqtt_connected = v851_network_mqtt_connected;
    uint16_t status[2];

    V851TlvFieldCursorInit(&cursor, segment->payload, segment->length);
    while((result = V851TlvFieldNext(&cursor, &field)) == V851_TLV_ITER_FIELD)
    {
        if(field.tag == V851_TLV_TAG_NETWORK_IPV4)
        {
            has_ip = V851NetworkHasIpv4(&field);
        }
        else if(field.tag == V851_TLV_TAG_NETWORK_MQTT_CONNECTED)
        {
            if((field.length != 1U) || (field.value[0] > 1U))
            {
                return;
            }
            mqtt_connected = field.value[0];
        }
    }
    if(result == V851_TLV_ITER_END)
    {
        ++v851_network_state_reports;
        if(v851_network_state_reports == 1U)
        {
            /* 第一次收到 0x35(NetworkState)：主动刷新一次 WiFi 列表 */
            V851WifiRefreshOnce();
        }
        status[0] = has_ip ? 1U : 0U;
        status[1] = mqtt_connected ? 1U : 0U;
        write_dgus_vp(V851_NETWORK_STATUS_VP, (uint8_t *)status, 2U);
        Set_Wifi_Sta(status[0]);
        Set_Bound_Sta(status[1]);
        if((v851_network_mqtt_connected == 0U) && (mqtt_connected != 0U))
        {
            V851ProtocolRequestFullReport();
        }
        v851_network_mqtt_connected = (uint8_t)mqtt_connected;
        v851_network_status_tick = GetSysTick();
        v851_network_status_active = 1U;
    }
}

void V851TlvApplicationSegment(uint8_t command,
                               const V851TlvSegment *segment)
{
    if((command == V851_TLV_CMD_BOOTSTRAP_RESULT) &&
       (segment != NULL) &&
       (segment->struct_type == V851_TLV_STRUCT_BOOTSTRAP_RESULT))
    {
        V851BootstrapApplySegment(segment);
    }
    else if((command == V851_TLV_CMD_PROPERTY) &&
            (segment != NULL) &&
            (segment->struct_type == V851_TLV_STRUCT_FIRMWARE))
    {
        V851FirmwareApplySegment(segment);
    }
    else if((command == V851_TLV_CMD_PROPERTY) &&
            (segment != NULL) &&
            (segment->struct_type == V851_TLV_STRUCT_NETWORK))
    {
        V851NetworkApplySegment(segment);
    }
}

#endif /* v851PROTOCOL_ENABLED */
