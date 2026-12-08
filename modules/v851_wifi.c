#include "v851_wifi.h"

#if v851PROTOCOL_ENABLED

#include "v851_protocol.h"
#include "t5l_stc.h"
#include "timer.h"

#include <string.h>

#pragma optimize(8, size)

#define V851_WIFI_SSID_MAX                       32U
#define V851_WIFI_PAGE_SIZE                      3U

#define V851_WIFI_KEY_LIST_1                     0xAF01U
#define V851_WIFI_KEY_LIST_5                     0xAF05U
#define V851_WIFI_KEY_CONNECT                    0xAA07U
#define V851_WIFI_KEY_SCAN                       0xAA09U
#define V851_WIFI_KEY_PREVIOUS                   0xAA12U
#define V851_WIFI_KEY_NEXT                       0xAA13U

typedef struct
{
    uint8_t scan_flag;
    uint8_t scan_page;
    uint8_t detail_flag;
    uint8_t detail_page;
    uint8_t transit_scan_flag;
    uint8_t transit_scan_page;
    uint8_t transit_detail_flag;
    uint8_t transit_detail_page;
    uint8_t comic_flag;
    uint8_t comic_page;
    uint8_t store_flag;
    uint8_t store_page;
    uint8_t start_flag;
    uint8_t start_page;
    uint16_t wifi_start_addr;
    
} V851WifiPageConfig;

static V851WifiPageConfig v851_wifi_page;
static uint8_t v851_wifi_page_offset = 0;
static uint8_t xdata v851_wifi_clear_buffer
    [V851_WIFI_SSID_MAX * V851_WIFI_PAGE_SIZE];

/* 连接流程状态：1=连接中（此期间忽略重复的连接按键） */
static uint8_t v851_wifi_connecting;
static uint32_t v851_wifi_connect_tick;
/* 点击连接时的 wifi_sta 快照，用于判断状态是否发生变化 */
static uint16_t v851_wifi_connect_sta_start;
/* 连接结果提示（0x535F）保持计时 */
static uint8_t v851_wifi_result_pending;
static uint32_t v851_wifi_result_tick;

/* 连接状态轮询计时：C3 查询的最小间隔 */
static uint32_t v851_wifi_connect_sta_tick;

/* 扫描刷新状态：1=刷新中（此期间忽略其它 WiFi 按键） */
static uint8_t v851_wifi_refreshing;
static uint32_t v851_wifi_refresh_tick;

static void V851WifiSwitchIfEnabled(uint8_t flag, uint8_t page)
{
    if(flag == 0x5AU)
    {
        SwitchPageById(page);
    }
}

static uint8_t V851WifiTextLength(const uint8_t *text)
{
    uint8_t length;

    length = 0U;
    while((length < V851_WIFI_SSID_MAX) &&
          (text[length] != 0x00U) && (text[length] != 0xFFU))
    {
        ++length;
    }
    return length;
}

static void V851WifiClearList(void)
{
    memset(v851_wifi_clear_buffer, 0, sizeof(v851_wifi_clear_buffer));
    write_dgus_vp(v851_wifi_page.wifi_start_addr,
                  v851_wifi_clear_buffer,
                  sizeof(v851_wifi_clear_buffer) / 2U);
}

static void V851WifiRequestScan(void)
{
    uint8_t frame[7];

    frame[0] = 0xAAU;
    frame[1] = 0x55U;
    frame[2] = 0x00U;
    frame[3] = 0x03U;
    frame[4] = V851_WIFI_CMD_SCAN;
    frame[5] = (uint8_t)(v851_wifi_page_offset * V851_WIFI_PAGE_SIZE);
    frame[6] = V851_WIFI_PAGE_SIZE;
    (void)V851ProtocolSendWifiFrame(frame, sizeof(frame));
}

/* 标记刷新完成：0x5203 写 0，允许其它 WiFi 按键操作 */
static void V851WifiRefreshFinish(void)
{
    uint16_t done = 0U;

    v851_wifi_refreshing = 0U;
    write_dgus_vp(V851_WIFI_REFRESH_VP, (uint8_t *)&done, 1U);
}

/* 标记刷新失败（超时未收到扫描结果）：0x5203 写 2，允许其它 WiFi 按键操作 */
static void V851WifiRefreshFail(void)
{
    uint16_t fail = 2U;

    v851_wifi_refreshing = 0U;
    write_dgus_vp(V851_WIFI_REFRESH_VP, (uint8_t *)&fail, 1U);
}

/* 开始一次扫描：只有首页（offset==0）才算"刷新中"，0x5203 写 1 并屏蔽其它按键 */
static void V851WifiRefreshStart(void)
{
    uint16_t busy = 1U;

    if(v851_wifi_page_offset == 0U)
    {
        v851_wifi_refreshing = 1U;
        v851_wifi_refresh_tick = GetSysTick();
        write_dgus_vp(V851_WIFI_REFRESH_VP, (uint8_t *)&busy, 1U);
    }
    V851WifiRequestScan();
}

/* C3 + wlan0(1)：主动查询一次 wlan0 连接状态 */
static uint8_t V851WifiRequestConnectStatus(void)
{
    uint8_t frame[6];

    frame[0] = 0xAAU;
    frame[1] = 0x55U;
    frame[2] = 0x00U;
    frame[3] = 0x02U;
    frame[4] = V851_WIFI_CMD_CONNECT_STA;
    frame[5] = 0x01U;
    return V851ProtocolSendWifiFrame(frame, sizeof(frame));
}

static void V851WifiRequestConnect(void)
{
    uint8_t frame[74];
    uint8_t text[V851_WIFI_SSID_MAX];
    uint8_t ssid_length;
    uint8_t password_length;
    uint16_t offset;
    uint16_t declared_length;

    memset(frame, 0, sizeof(frame));
    frame[0] = 0xAAU;
    frame[1] = 0x55U;
    frame[4] = V851_WIFI_CMD_CONNECT;
    frame[5] = 0x01U;
    read_dgus_vp(V851_WIFI_SSID_ADDR, text, V851_WIFI_SSID_MAX / 2U);
    ssid_length = V851WifiTextLength(text);
    frame[6] = 0x00U;
    frame[7] = ssid_length;
    offset = 8U;
    if(ssid_length != 0U)
    {
        memcpy(&frame[offset], text, ssid_length);
        offset = (uint16_t)(offset + ssid_length);
    }

    read_dgus_vp(V851_WIFI_PASSWORD_ADDR, text, V851_WIFI_SSID_MAX / 2U);
    password_length = V851WifiTextLength(text);
    frame[offset++] = 0x00U;
    frame[offset++] = password_length;
    if(password_length != 0U)
    {
        memcpy(&frame[offset], text, password_length);
        offset = (uint16_t)(offset + password_length);
    }
    declared_length = (uint16_t)(offset - 4U);
    frame[2] = (uint8_t)(declared_length >> 8);
    frame[3] = (uint8_t)declared_length;
    (void)V851ProtocolSendWifiFrame(frame, offset);
}

/* 结束连接动画：关动画图标并清连接中标志（不处理叠加与结果提示） */
static void V851WifiConnectAnimStop(void)
{
    uint16_t disable = 0U;

    write_dgus_vp(V851_WIFI_CONNECT_ANIM_VP, (uint8_t *)&disable, 1U);
    v851_wifi_connecting = 0U;
}

/* 写一页的校验结果：名称 125/126，密码 127/128 */
static void V851WifiWriteCheckResult(uint16_t ssid_vp, uint16_t password_vp,
                                     uint8_t ssid_ok, uint8_t password_ok)
{
    uint16_t value;

    value = (ssid_ok != 0U) ? V851_WIFI_SSID_CHECK_OK : V851_WIFI_SSID_CHECK_ERR;
    write_dgus_vp(ssid_vp, (uint8_t *)&value, 1U);
    value = (password_ok != 0U) ? V851_WIFI_PASSWORD_CHECK_OK :
                                  V851_WIFI_PASSWORD_CHECK_ERR;
    write_dgus_vp(password_vp, (uint8_t *)&value, 1U);
}

/* 校验 SSID/密码格式：SSID 非空、密码不少于 8 位，结果写 41/49 页校验 VP */
static uint8_t V851WifiCheckCredentials(void)
{
    uint8_t text[V851_WIFI_SSID_MAX];
    uint8_t ssid_ok;
    uint8_t password_ok;
    uint8_t length;

    read_dgus_vp(V851_WIFI_SSID_ADDR, text, V851_WIFI_SSID_MAX / 2U);
    ssid_ok = (V851WifiTextLength(text) != 0U) ? 1U : 0U;

    read_dgus_vp(V851_WIFI_PASSWORD_ADDR, text, V851_WIFI_SSID_MAX / 2U);
    length = V851WifiTextLength(text);
    password_ok = ((length != 0U) &&
                   (length >= V851_WIFI_PASSWORD_MIN)) ? 1U : 0U;

    V851WifiWriteCheckResult(V851_WIFI_PAGE_41_SSID_CHECK_VP,
                             V851_WIFI_PAGE_41_PASSWORD_CHECK_VP,
                             ssid_ok, password_ok);
    V851WifiWriteCheckResult(V851_WIFI_PAGE_49_SSID_CHECK_VP,
                             V851_WIFI_PAGE_49_PASSWORD_CHECK_VP,
                             ssid_ok, password_ok);
    return (uint8_t)((ssid_ok != 0U) && (password_ok != 0U));
}

/* 触发开始连接：下发连接命令，叠加 51 页并记录当前 wifi_sta 快照 */
static void V851WifiConnectStart(void)
{
    uint16_t enable = 1U;

    V851WifiRequestConnect();
    v851_wifi_connect_sta_start = G_Device_Ctrl.Cfg.wifi_sta;
    v851_wifi_connect_tick = GetSysTick();
    v851_wifi_result_pending = 0U;
    v851_wifi_connecting = 1U;
    write_dgus_vp(V851_WIFI_CONNECT_ANIM_VP, (uint8_t *)&enable, 1U);
    ShowPopupPageById(V851_WIFI_PAGE_CONNECT_ANIM, sysPOPUP_TOUCH_OVERLAY);
}

/* 结束连接：关闭叠加/动画，按 wifi_sta 写结果 2=成功 1=失败，2s 后清 0 */
static void V851WifiConnectFinish(void)
{
    uint16_t result;
    uint16_t key;

    V851WifiConnectAnimStop();
    ClosePopupPage();
    result = (G_Device_Ctrl.Cfg.wifi_sta == 1U) ? 2U : 1U;
    write_dgus_vp(V851_WIFI_CONNECT_RESULT_VP, (uint8_t *)&result, 1U);
    v851_wifi_result_tick = GetSysTick();
    v851_wifi_result_pending = 1U;
    /* 连接成功且在 49 页：回 48 页并模拟按下 0x30A1（弹出二维码绑定界面） */
    if((result == 2U) && (ReadPageId() == V851_WIFI_PAGE_WIFI_SET))
    {
        SwitchPageById(V851_WIFI_PAGE_QR);
        key = V851_WIFI_KEY_QR_POPUP;
        write_dgus_vp(V851_WIFI_TOUCH_KEY_ADDR, (uint8_t *)&key, 1U);
    }
}

static void V851WifiSelect(uint8_t list_index)
{
    uint8_t ssid[V851_WIFI_SSID_MAX];

    read_dgus_vp(v851_wifi_page.wifi_start_addr +
                 ((uint16_t)list_index * 0x10U),
                 ssid, V851_WIFI_SSID_MAX / 2U);
    if((ssid[0] == 0x00U) || (ssid[0] == 0xFFU))
    {
        return;
    }
    write_dgus_vp(V851_WIFI_SSID_ADDR, ssid, V851_WIFI_SSID_MAX / 2U);
    // V851WifiClearList();
    // V851WifiSwitchIfEnabled(v851_wifi_page.detail_flag,
    //                         v851_wifi_page.detail_page);
}

static void V851WifiHandleKey(uint16_t key)
{
    /* 一次只允许一个 WiFi 操作：刷新中或连接中，其它 WiFi 按键一律不响应 */
    if((v851_wifi_refreshing != 0U) || (v851_wifi_connecting != 0U))
    {
        return;
    }
    if((key >= V851_WIFI_KEY_LIST_1) && (key <= V851_WIFI_KEY_LIST_5))
    {
        V851WifiSelect((uint8_t)(key - V851_WIFI_KEY_LIST_1));
    }
    else if(key == V851_WIFI_KEY_CONNECT)
    {
        /* 先校验 SSID/密码格式，格式正确才发起连接 */
        if(V851WifiCheckCredentials() == 0U)
        {
            return;
        }
        V851WifiConnectStart();
    }
    else if(key == V851_WIFI_KEY_SCAN)
    {
        v851_wifi_page_offset = 0U;
        V851WifiSwitchIfEnabled(v851_wifi_page.transit_scan_flag,
                                v851_wifi_page.transit_scan_page);
        V851WifiRefreshStart();
    }
    else if(key == V851_WIFI_KEY_PREVIOUS)
    {
        if(v851_wifi_page_offset != 0U)
        {
            --v851_wifi_page_offset;
        }
        V851WifiSwitchIfEnabled(v851_wifi_page.transit_scan_flag,
                                v851_wifi_page.transit_scan_page);
        V851WifiRefreshStart();
    }
    else if(key == V851_WIFI_KEY_NEXT)
    {
        if(v851_wifi_page_offset < 51U)
        {
            ++v851_wifi_page_offset;
        }
        V851WifiSwitchIfEnabled(v851_wifi_page.transit_scan_flag,
                                v851_wifi_page.transit_scan_page);
        V851WifiRefreshStart();
    }
}

void V851WifiClearCredentials(void)
{
    memset(v851_wifi_clear_buffer, 0, sizeof(v851_wifi_clear_buffer));
    write_dgus_vp(V851_WIFI_PASSWORD_ADDR, v851_wifi_clear_buffer,
                  V851_WIFI_SSID_MAX / 2U);
    /* Consume any connect key that has not reached the Wi-Fi task yet. */
    write_dgus_vp(V851_WIFI_KEY_ADDR, v851_wifi_clear_buffer, 1U);
    write_dgus_vp(V851_WIFI_STATUS_ADDR, v851_wifi_clear_buffer, 1U);
}

void V851WifiInit(void)
{
//
//    FlashToDgus(flashMAIN_BLOCK_ORDER,V851_WIFI_PAGE_CONFIG_ADDR,V851_WIFI_PAGE_CONFIG_ADDR,8);
    memset(&v851_wifi_page, 0, sizeof(v851_wifi_page));

//    read_dgus_vp(V851_WIFI_PAGE_CONFIG_ADDR, page_bytes, 7U);
//    memcpy(&v851_wifi_page, page_bytes, sizeof(page_bytes));
//    read_dgus_vp(V851_WIFI_LIST_CONFIG_ADDR,
//                 (uint8_t *)&v851_wifi_page.wifi_start_addr, 1U);
	v851_wifi_page.scan_flag=0x5A;
    v851_wifi_page.scan_page=V851_WIFI_PAGE_SCAN;
    v851_wifi_page.detail_flag=0x5A;
    v851_wifi_page.detail_page=V851_WIFI_PAGE_SCAN;
	
    

    v851_wifi_page.wifi_start_addr=0x1900;
    v851_wifi_page_offset = 0U;
    /* 上电清掉可能残留的连接中动画与结果提示 */
    v851_wifi_connect_tick = 0UL;
    v851_wifi_connect_sta_start = 0U;
    v851_wifi_result_pending = 0U;
    v851_wifi_result_tick = 0UL;
    V851WifiConnectAnimStop();
    /* 上电复位刷新状态为"刷新完成" */
    // v851_wifi_refresh_tick = 0UL;
    // V851WifiRefreshFinish();
    /* 首个 C3 查询在 2s 后再发 */
    v851_wifi_connect_sta_tick = GetSysTick();
}

void V851WifiTask(void)
{
    uint16_t key;
    uint32_t tick;
    const uint16_t zero = 0U;
    
    key = 0U;
    tick = GetSysTick();
    /* 模块不回复扫描结果时兜底结束刷新：0x5203 写 2 表示刷新失败 */
    if((v851_wifi_refreshing != 0U) &&
       ((uint32_t)(tick - v851_wifi_refresh_tick) >=
        V851_WIFI_REFRESH_TIMEOUT_MS))
    {
        V851WifiRefreshFail();
    }
    /* 连接结果以 G_Device_Ctrl.Cfg.wifi_sta 为准：状态变化或 13s 超时即结束 */
    if(v851_wifi_connecting != 0U)
    {
        if(G_Device_Ctrl.Cfg.wifi_sta != v851_wifi_connect_sta_start)
        {
            if((uint32_t)(tick - v851_wifi_connect_tick) >=
                8000){
                    V851WifiConnectFinish();
                }
        }
        else if((uint32_t)(tick - v851_wifi_connect_tick) >=
                V851_WIFI_CONNECT_TIMEOUT_MS)
        {
            V851WifiConnectFinish();
        }
    }
    /* 结果提示保持 2s 后写 0 */
    if((v851_wifi_result_pending != 0U) &&
       ((uint32_t)(tick - v851_wifi_result_tick) >=
        V851_WIFI_CONNECT_RESULT_HOLD_MS))
    {
        write_dgus_vp(V851_WIFI_CONNECT_RESULT_VP, (uint8_t *)&zero, 1U);
        v851_wifi_result_pending = 0U;
    }
    read_dgus_vp(V851_WIFI_KEY_ADDR, (uint8_t *)&key, 1U);
    if(key != 0U)
    {
        V851WifiHandleKey(key);
        write_dgus_vp(V851_WIFI_KEY_ADDR, (uint8_t *)&zero, 1U);
    }
    /* 间隔 2s 用 C3 读一次连接状态；发送队列满时留到下一次任务重试 */
    // if((uint32_t)(GetSysTick() - v851_wifi_connect_sta_tick) >=
    //    V851_WIFI_CONNECT_STA_POLL_MS)
    // {
    //     if(V851WifiRequestConnectStatus() != 0U)
    //     {
    //         v851_wifi_connect_sta_tick = GetSysTick();
    //     }
    // }
}

static void V851WifiStoreSsid(uint8_t list_index,
                              const uint8_t *ssid,
                              uint16_t length)
{
    uint8_t text[V851_WIFI_SSID_MAX];

    memset(text, 0, sizeof(text));
    if(length > V851_WIFI_SSID_MAX)
    {
        length = V851_WIFI_SSID_MAX;
    }
    if(length != 0U)
    {
        memcpy(text, ssid, length);
    }
    write_dgus_vp(v851_wifi_page.wifi_start_addr +
                  ((uint16_t)list_index * 0x10U),
                  text, V851_WIFI_SSID_MAX / 2U);
}

static void V851WifiHandleScanResult(const uint8_t *frame, uint16_t len)
{
    uint16_t start;
    uint16_t offset;
    uint16_t ssid_length;
    uint8_t list_index;
    // write_dgus_vp(0x5300,"\x30\xA1",1);

    /* 收到扫描应答即视为本次刷新完成 */
    V851WifiRefreshFinish();

    if((len < 6U) || (frame[5] != 0x01U))
    {
        // V851WifiSwitchIfEnabled(v851_wifi_page.scan_flag,
        //                         v851_wifi_page.scan_page);
        return;
    }
    if((len > 6U) && (frame[6] == '\n'))
    {
        if(v851_wifi_page_offset != 0U)
        {
            --v851_wifi_page_offset;
        }
        // V851WifiSwitchIfEnabled(v851_wifi_page.scan_flag,
        //                         v851_wifi_page.scan_page);
        return;
    }
    V851WifiClearList();
    list_index = 0U;
    start = 6U;
    offset = start;
    while((offset <= len) && (list_index < V851_WIFI_PAGE_SIZE))
    {
        if((offset == len) || (frame[offset] == '\n'))
        {
            ssid_length = (uint16_t)(offset - start);
            if((ssid_length != 0U) &&
               (frame[start + ssid_length - 1U] == '\r'))
            {
                --ssid_length;
            }
            if(ssid_length != 0U)
            {
                V851WifiStoreSsid(list_index, &frame[start], ssid_length);
                ++list_index;
            }
            start = (uint16_t)(offset + 1U);
        }
        ++offset;
    }
    // V851WifiSwitchIfEnabled(v851_wifi_page.scan_flag,
    //                         v851_wifi_page.scan_page);
}

void V851WifiReceiveFrame(const uint8_t *frame, uint16_t len)
{
    uint16_t declared_length;
    uint16_t status_word;

    if((frame == NULL) || (len < 5U) ||
       (frame[0] != 0xAAU) || (frame[1] != 0x55U))
    {
        return;
    }
    declared_length = (uint16_t)(((uint16_t)frame[2] << 8) | frame[3]);
    if((declared_length < 1U) ||
       ((uint16_t)(declared_length + 4U) != len))
    {
        return;
    }
    switch(frame[4])
    {
        case 0x6D:
            write_dgus_vp(0x600,"\xAA\x09",1);
        break;
        case V851_WIFI_CMD_SCAN:
            V851WifiHandleScanResult(frame, len);
            break;
        case V851_WIFI_CMD_CONNECT:
            break;
        case V851_WIFI_CMD_CONNECT_STA:
            /* 应答：AA 55 lenH lenL C3 wlan0 <连接状态>，状态取末字节 */
            // if(len >= 7U)
            // {
            //     status_word = frame[len - 1U];
            //     write_dgus_vp(V851_WIFI_STATUS_ADDR,
            //                   (uint8_t *)&status_word, 1U);
            // }
            break;
        case V851_WIFI_CMD_STATUS:
            if(len > 8U)
            {
                status_word = (frame[8] == 2U) ? 2U : 1U;
                write_dgus_vp(V851_WIFI_STATUS_ADDR,
                              (uint8_t *)&status_word, 1U);
            }
            break;
        default:
            break;
    }
}





#endif /* v851PROTOCOL_ENABLED */
