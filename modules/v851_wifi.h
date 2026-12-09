#ifndef V851_WIFI_H
#define V851_WIFI_H

#include "sys.h"

#if v851PROTOCOL_ENABLED

#define V851_WIFI_TASK_INTERVAL                  100U

#define V851_WIFI_KEY_ADDR                       0x0600UL
#define V851_WIFI_SSID_ADDR                      0x04B0UL
#define V851_WIFI_PASSWORD_ADDR                  0x04C0UL
#define V851_WIFI_PAGE_CONFIG_ADDR               0x05B8UL
#define V851_WIFI_LIST_CONFIG_ADDR               0x05BEUL
#define V851_WIFI_STATUS_ADDR                    0x06D8UL

/* 连接中动画图标：写 1 启动动画，写 0 结束动画 */
#define V851_WIFI_CONNECT_ANIM_VP                0x5134UL
/* 连接状态轮询周期：每 2s 用 C3 读一次 wlan0 连接状态 */
#define V851_WIFI_CONNECT_STA_POLL_MS            2000UL
/* 点击连接后，第一拍 0x35 若距点击不足该时长（ms），视为旧状态，等下一拍再判 */
#define V851_WIFI_CONNECT_FIRST_WAIT_MS          80000UL
/* 兜底：点击后一帧 0x35 都收不到，超过该时长（ms）强制结束 */
#define V851_WIFI_CONNECT_ARM_TIMEOUT_MS         25000UL
/* 连接结果提示：1=失败 2=成功，保持 RESULT_HOLD_MS 后清 0 */
#define V851_WIFI_CONNECT_RESULT_VP              0x535FUL
#define V851_WIFI_CONNECT_RESULT_HOLD_MS         2000UL
/* 扫描刷新状态：1=刷新中 0=刷新完成 2=刷新失败（超时无结果） */
#define V851_WIFI_REFRESH_VP                     0x5203UL
/* 刷新中收不到扫描结果时的兜底超时（ms），防止界面卡在"刷新中" */
#define V851_WIFI_REFRESH_TIMEOUT_MS             5000UL
/* 连接参数校验结果 VP（41 页 / 49 页各一组）及取值 */
#define V851_WIFI_PAGE_41_SSID_CHECK_VP          0x5215UL
#define V851_WIFI_PAGE_41_PASSWORD_CHECK_VP      0x5225UL
#define V851_WIFI_PAGE_49_SSID_CHECK_VP          0x5235UL
#define V851_WIFI_PAGE_49_PASSWORD_CHECK_VP      0x5245UL
#define V851_WIFI_SSID_CHECK_OK                  125U   /* 名称格式正确 */
#define V851_WIFI_SSID_CHECK_ERR                 126U   /* 名称为空，格式错误 */
#define V851_WIFI_PASSWORD_CHECK_OK              127U   /* 密码格式正确 */
#define V851_WIFI_PASSWORD_CHECK_ERR             128U   /* 密码为空或不足 8 位 */
/* WiFi 密码最少位数 */
#define V851_WIFI_PASSWORD_MIN                   8U
/* 连接动画叠加页 / WiFi 扫描页 */
#define V851_WIFI_PAGE_SCAN                      41U
#define V851_WIFI_PAGE_CONNECT_ANIM              51U
/* 二维码页 / WiFi 设置页，以及页面上的二维码按键 */
#define V851_WIFI_PAGE_QR                        48U
#define V851_WIFI_PAGE_WIFI_SET                  49U
#define V851_WIFI_TOUCH_KEY_ADDR                 0x5300UL
#define V851_WIFI_KEY_QR_POPUP                   0x30A2U

#define V851_WIFI_CMD_SCAN                       0xC0U
#define V851_WIFI_CMD_CONNECT                    0xC1U
#define V851_WIFI_CMD_CONNECT_STA                0xC3U  //0xC3    + wlan0(1)
#define V851_WIFI_CMD_STATUS                     0xC5U

void V851WifiInit(void);
void V851WifiClearCredentials(void);
void V851WifiTask(void);
void V851WifiReceiveFrame(const uint8_t *frame, uint16_t len);
/* 首次收到 NetworkState(0x35 02) 后主动刷新一次 WiFi 列表，重复调用只生效一次 */
void V851WifiRefreshOnce(void);

#endif /* v851PROTOCOL_ENABLED */

#endif /* V851_WIFI_H */
