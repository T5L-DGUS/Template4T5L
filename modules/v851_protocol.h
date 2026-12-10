#ifndef V851_PROTOCOL_H
#define V851_PROTOCOL_H

#include "sys.h"

#if v851PROTOCOL_ENABLED

#define V851_PROTOCOL_TASK_INTERVAL              1U

#define V851_FRAME_MAGIC_HIGH                    0xAAU
#define V851_FRAME_MAGIC_LOW                     0x55U
/* Raw firmware commands: BE16 length includes command and payload; no CRC. */
#define V851_CMD_VERSION                         0xF3U
#define V851_CMD_UPGRADE                         0xF4U
#define V851_UPGRADE_TIMEOUT_MS                  5000UL
#define V851_TLV_CMD_PROPERTY                    0x35U
#define V851_TLV_CMD_FACTORY                     0x36U
#define V851_TLV_CMD_SNAPSHOT                    0x37U
#define V851_TLV_CMD_BOOTSTRAP_RESULT            0x37U
/* Compatibility form observed with 0x6C in the command byte. */
#define V851_TLV_CMD_BOOTSTRAP_RESULT_COMPAT     0x6CU
#define V851_TLV_CMD_EVENT_ALARM                 0x38U
#define V851_TLV_CMD_FACTORY_RESET               0x39U
/* T5L startup: 0x35/0x0A with the single raw byte 0x01. */
#define V851_TLV_STRUCT_HANDSHAKE                0x0AU

#define V851_TLV_FRAME_MAX                       2048U
#define V851_TLV_FRAME_FIXED_SIZE                5U
#define V851_TLV_RX_LENGTH_BASE_SIZE             4U
#define V851_TLV_SEGMENT_HEADER_SIZE             3U
#define V851_TLV_FIELD_HEADER_SIZE               3U

/* Documented structure identifiers. */
#define V851_TLV_STRUCT_DEVICE                   0x01U
#define V851_TLV_STRUCT_NETWORK                  0x02U
#define V851_TLV_STRUCT_POWER                    0x03U
#define V851_TLV_STRUCT_DOOR                     0x04U
#define V851_TLV_STRUCT_ENVIRONMENT              0x05U
#define V851_TLV_STRUCT_ACTUATORS                0x06U
#define V851_TLV_STRUCT_CAMERA                   0x07U
#define V851_TLV_STRUCT_SETTINGS                 0x08U
#define V851_TLV_STRUCT_FIRMWARE                 0x09U
#define V851_TLV_STRUCT_STORAGE                  0x0AU
#define V851_TLV_STRUCT_PASSWORD_CHANGE          0x0BU
#define V851_TLV_STRUCT_PASSWORD_RESULT          0x0CU
#define V851_TLV_STRUCT_TIME_SYNC                0x0DU
#define V851_TLV_STRUCT_EXHAUST                  0x61U
#define V851_TLV_STRUCT_LIGHT                    0x62U
#define V851_TLV_STRUCT_UVB                      0x63U
#define V851_TLV_STRUCT_ANION                    0x64U
#define V851_TLV_STRUCT_PLASMA                   0x65U
#define V851_TLV_STRUCT_CLIMATE                  0x66U
#define V851_TLV_STRUCT_HUMIDIFIER               0x67U
#define V851_TLV_STRUCT_INLET_FAN                0x68U
#define V851_TLV_STRUCT_FILTER                   0x69U
#define V851_TLV_STRUCT_FACTORY_DEVICE           0x6AU
#define V851_TLV_STRUCT_FACTORY_REJECTION        0x6BU
#define V851_TLV_STRUCT_BOOTSTRAP_RESULT         0x6CU
#define V851_TLV_STRUCT_EVENT_ALARM              0x6DU
#define V851_TLV_STRUCT_FACTORY_RESET            0x6EU
#define V851_TLV_STRUCT_INDICATOR_LEDS           0x70U
#define V851_TLV_TAG_RESET_ACTION                0x01U
#define V851_TLV_RESET_WIFI_AND_UNBIND           0x01U

/* PasswordChange (0x0B) -> PasswordResult (0x0C), command 0x35. */
#define V851_TLV_TAG_PASSWORD_OLD                0x01U
#define V851_TLV_TAG_PASSWORD_NEW                0x02U
#define V851_TLV_TAG_PASSWORD_COMMAND_ID         0x03U
#define V851_TLV_TAG_PASSWORD_RESULT_ID          0x01U
#define V851_TLV_TAG_PASSWORD_RESULT             0x02U
#define V851_PASSWORD_COMMAND_ID_MAX_BYTES      64U
#define V851_PASSWORD_RESULT_OK                 0U
#define V851_PASSWORD_RESULT_OLD_MISMATCH       1U
#define V851_PASSWORD_RESULT_FORMAT             2U
#define V851_PASSWORD_RESULT_BUSY               3U

/* TimeSync: ASCII YYYY-MM-DD HH:MM:SS, without a terminating NUL. */
#define V851_TLV_TAG_TIME_SYNC_DATETIME          0x01U
#define V851_TIME_SYNC_TEXT_BYTES               19U

/* IndicatorLeds: optional V851 -> T5L switch updates, 0 = off, 1 = on. */
#define V851_TLV_TAG_MIC_LED                     0x01U
#define V851_TLV_TAG_CAMERA_LED                  0x02U

/* NetworkState. */
#define V851_TLV_TAG_NETWORK_IPV4                0x04U
#define V851_TLV_TAG_NETWORK_MQTT_CONNECTED      0x05U
/* PowerState. */
#define V851_TLV_TAG_POWER_MODE                  0x01U
#define V851_TLV_TAG_BATTERY_PERCENT             0x02U
#define V851_TLV_TAG_CHARGING                    0x03U
/* DoorState. */
#define V851_TLV_TAG_DOOR_STATUS                 0x01U
#define V851_TLV_TAG_LOCK_STATUS                 0x02U
#define V851_TLV_TAG_LAST_OPEN_TIME              0x03U
/* EnvironmentState. */
#define V851_TLV_TAG_TEMPERATURE                 0x01U
#define V851_TLV_TAG_HUMIDITY                    0x02U
#define V851_TLV_TAG_PM25                        0x03U
#define V851_TLV_TAG_CO2                         0x04U
/* ActuatorExhaust. */
#define V851_TLV_TAG_EXH_ENABLED                 0x01U
#define V851_TLV_TAG_EXH_SPEED_LEVEL             0x02U
#define V851_TLV_TAG_EXH_INTERVAL_HOURS          0x03U
#define V851_TLV_TAG_EXH_RUNNING                 0x04U
/* ActuatorLight. */
#define V851_TLV_TAG_LIGHT_ENABLED               0x01U
#define V851_TLV_TAG_LIGHT_BRIGHTNESS            0x02U
#define V851_TLV_TAG_LIGHT_RUNNING               0x03U
/* ActuatorUvb. */
#define V851_TLV_TAG_UVB_ENABLED                 0x01U
#define V851_TLV_TAG_UVB_LEVEL                   0x02U
#define V851_TLV_TAG_UVB_DAILY_HOURS             0x03U
#define V851_TLV_TAG_UVB_RUNNING                 0x04U
/* ActuatorAnion. */
#define V851_TLV_TAG_ANION_ENABLED               0x01U
#define V851_TLV_TAG_ANION_RUNNING               0x02U
/* ActuatorPlasma. */
#define V851_TLV_TAG_PLASMA_ENABLED              0x01U
#define V851_TLV_TAG_PLASMA_RUNNING              0x02U
/* ActuatorClimate. */
#define V851_TLV_TAG_CLIMATE_ENABLED             0x01U
#define V851_TLV_TAG_CLIMATE_TARGET              0x02U
#define V851_TLV_TAG_CLIMATE_CTRL_STATUS         0x03U
#define V851_TLV_TAG_CLIMATE_RUNNING             0x04U
/* ActuatorHumidifier. */
#define V851_TLV_TAG_HUMI_ENABLED                0x01U
#define V851_TLV_TAG_HUMI_INTERVAL_HOURS         0x02U
#define V851_TLV_TAG_HUMI_RUNNING_HOURS          0x03U
#define V851_TLV_TAG_HUMI_RUNNING                0x04U
#define V851_TLV_TAG_HUMI_LIQUID_STATUS          0x05U
/* ActuatorInletFan. */
#define V851_TLV_TAG_INLET_ENABLED               0x01U
#define V851_TLV_TAG_INLET_SPEED_LEVEL           0x02U
#define V851_TLV_TAG_INLET_RUNNING               0x03U
/* ActuatorFilter. */
#define V851_TLV_TAG_FILTER_LIFE_PERCENT         0x01U
#define V851_TLV_TAG_FILTER_NEED_REPLACE         0x02U
#define V851_TLV_TAG_FILTER_PERIOD_MONTHS        0x03U
/* CameraState. */
#define V851_TLV_TAG_CAMERA_STATUS               0x01U
#define V851_TLV_TAG_STREAM_STATUS               0x02U
#define V851_TLV_TAG_PROVIDER                    0x03U
#define V851_TLV_TAG_VIDEO_CODEC                 0x04U
#define V851_TLV_TAG_RESOLUTION                  0x05U
#define V851_TLV_TAG_FPS                         0x06U
#define V851_TLV_TAG_AUDIO_ENABLED               0x07U
#define V851_TLV_TAG_PRIVACY_MODE                0x08U
#define V851_TLV_TAG_LAST_SESSION_ID             0x09U
#define V851_TLV_TAG_LAST_ERROR_CODE             0x0AU
/* DisplaySettings and SettingsState. */
#define V851_TLV_TAG_DISP_BRIGHTNESS             0x01U
#define V851_TLV_TAG_DISP_SCREEN_TIMEOUT         0x02U
#define V851_TLV_TAG_DISP_SCREEN_MODE            0x03U
#define V851_TLV_TAG_TEMP_UNIT                   0x01U
#define V851_TLV_TAG_DISPLAY                     0x02U
#define V851_TLV_TAG_VOLUME_PERCENT              0x03U
#define V851_TLV_TAG_LANGUAGE                    0x04U
#define V851_TLV_TAG_LOCAL_PASSWORD              0x05U
/* FirmwareState and StorageState. */
#define V851_TLV_TAG_FW_VERSION                  0x01U
#define V851_TLV_TAG_HW_VERSION                  0x02U
#define V851_TLV_TAG_CONFIG_VERSION              0x03U
#define V851_TLV_TAG_CURRENT_FW_VERSION          0x04U
#define V851_TLV_TAG_STORAGE_TOTAL               0x01U
#define V851_TLV_TAG_STORAGE_FREE                0x02U
/* Factory data. */
#define V851_TLV_TAG_FACTORY_SALES_COUNTRY       0x01U
#define V851_TLV_TAG_FACTORY_PRODUCT_KEY         0x03U
#define V851_TLV_TAG_FACTORY_MODEL               0x04U
#define V851_TLV_TAG_FACTORY_HW_VERSION          0x05U
#define V851_TLV_TAG_FACTORY_FW_VERSION          0x06U
#define V851_TLV_TAG_FACTORY_REJECT_MAC          0x01U
#define V851_TLV_TAG_FACTORY_REJECT_REASON       0x02U
/* BootstrapResult. */
#define V851_TLV_TAG_BOOT_DEVICE_SN              0x01U
#define V851_TLV_TAG_BOOT_BLE_ID                 0x02U
#define V851_TLV_TAG_BOOT_API_ENDPOINT           0x03U
#define V851_TLV_TAG_BOOT_BIND_STATUS            0x04U
#define V851_TLV_TAG_BOOT_QR_URL                 0x05U
/* EventAlarm: T5L -> V851. */
#define V851_TLV_TAG_EA_IS_ALARM                 0x01U
#define V851_TLV_TAG_EA_CODE                     0x02U
#define V851_TLV_TAG_EA_LEVEL                    0x03U
#define V851_TLV_TAG_EA_RECOVERED                0x04U
#define V851_TLV_TAG_EA_PAYLOAD                  0x05U

#define V851_BOOTSTRAP_DEVICE_SN_SIZE            64U
#define V851_BOOTSTRAP_BLE_ID_SIZE               32U
#define V851_BOOTSTRAP_API_ENDPOINT_SIZE         256U
#define V851_BOOTSTRAP_BIND_STATUS_SIZE          32U
#define V851_BOOTSTRAP_QR_URL_SIZE               256U

typedef struct
{
    uint8_t struct_type;
    char device_sn[V851_BOOTSTRAP_DEVICE_SN_SIZE];
    char ble_id[V851_BOOTSTRAP_BLE_ID_SIZE];
    char api_endpoint[V851_BOOTSTRAP_API_ENDPOINT_SIZE];
    char bind_status[V851_BOOTSTRAP_BIND_STATUS_SIZE];
    char qr_url[V851_BOOTSTRAP_QR_URL_SIZE];
} V851BootstrapResult;

typedef struct
{
    uint8_t struct_type;
    const uint8_t *payload;
    uint16_t length;
} V851TlvSegment;

typedef struct
{
    uint8_t tag;
    const uint8_t *value;
    uint16_t length;
} V851TlvField;

typedef struct
{
    const uint8_t *bytes;
    uint16_t length;
    uint16_t offset;
} V851TlvFieldCursor;

typedef enum
{
    V851_TLV_ITER_END = 0,
    V851_TLV_ITER_FIELD = 1,
    V851_TLV_ITER_INVALID = 2
} V851TlvIterResult;

typedef enum
{
    V851_UPGRADE_IDLE = 0,
    V851_UPGRADE_QUEUED,
    V851_UPGRADE_WAITING,
    /* V851 is preparing the download; only its later command may reboot. */
    V851_UPGRADE_ACCEPTED,
    V851_UPGRADE_REJECTED,
    V851_UPGRADE_TIMEOUT
} V851FirmwareUpgradeState;

void V851ProtocolInit(void);
void V851ProtocolTask(void);
/* Return 1 when queued; return 0 while already pending or resetting. */
uint8_t V851ProtocolRequestVersion(void);
uint8_t V851ProtocolRequestUpgrade(void);
/* Cancel local negotiation only; this cannot cancel V851's download/reset. */
void V851ProtocolCancelUpgrade(void);
V851FirmwareUpgradeState V851ProtocolUpgradeState(void);
/* Application display hooks: F3 updates the latest version, not the current one. */
void V851FirmwareApplyVersion(const uint8_t *version, uint8_t length);
void V851FirmwareVersionReset(void);
/* Latched until local init; means a peer startup notice was received, not online. */
uint8_t V851ProtocolPeerBootReceived(void);
void V851ProtocolRequestFactoryReport(void);
/* Request a snapshot on the next task turn; retry until it is queued. */
void V851ProtocolRequestFullReport(void);
/* Report settings even when their values have not changed (e.g. password changed). */
void V851ProtocolRequestSettingsReport(void);
void V851ProtocolRequestFactoryReset(void);
/* Called after the local reset has restored Flash-backed settings. */
void V851ProtocolFactoryResetComplete(void);
/* Busy until the notification has drained from UART4; not a V851 ACK. */
uint8_t V851ProtocolFactoryResetBusy(void);
void V851ProtocolReceiveFrame(const uint8_t *frame, uint16_t len);
uint8_t V851ProtocolSendSegments(uint8_t command,
                                 const V851TlvSegment *segments,
                                 uint8_t count);
uint8_t V851ProtocolSendWifiFrame(const uint8_t *frame, uint16_t len);

void V851TlvFieldCursorInit(V851TlvFieldCursor *cursor,
                            const uint8_t *bytes,
                            uint16_t length);
V851TlvIterResult V851TlvFieldNext(V851TlvFieldCursor *cursor,
                                   V851TlvField *field);
uint8_t V851TlvWriteU8(uint8_t *buffer, uint16_t capacity,
                       uint16_t *offset, uint8_t tag, uint8_t value);
uint8_t V851TlvWriteU32(uint8_t *buffer, uint16_t capacity,
                        uint16_t *offset, uint8_t tag, uint32_t value);
uint8_t V851TlvWriteBytes(uint8_t *buffer, uint16_t capacity,
                          uint16_t *offset, uint8_t tag,
                          const uint8_t *value, uint16_t length);
uint8_t V851TlvWriteBinary64Uint16(uint8_t *buffer, uint16_t capacity,
                                   uint16_t *offset, uint8_t tag,
                                   uint16_t value);
uint8_t V851TlvReadBinary64Uint16(const uint8_t *value,
                                  uint16_t length,
                                  uint16_t *result);

/* Returns NULL until a complete 0x37/0x6C result has been received. */
const V851BootstrapResult *V851BootstrapResultGet(void);

/* Clear connection indicators and invalidate the cached binding/QR result. */
void V851TlvApplicationFactoryReset(void);

/* Clear Wi-Fi/MQTT indicators on startup, reset, or a 30-second RX timeout. */
void V851NetworkStatusReset(void);
void V851NetworkStatusTask(uint32_t tick);
/* NetworkState(0x35) 报文计数：WiFi 连接流程按"拍"判断，不依赖 C3 查询 */
uint16_t V851NetworkStateReportCount(void);

/* Single project-level extension hook; Bootstrap is cached by its implementation. */
void V851TlvApplicationSegment(uint8_t command,
                               const V851TlvSegment *segment);

#endif /* v851PROTOCOL_ENABLED */

#endif /* V851_PROTOCOL_H */
