/*
智能舱鸟舱产品说明书

1.产品功能参数介绍

排风：
    A.app 小程序 控制屏可控制风扇1-6风速调节
      可控制开关时间（定时0.5-8小时后自动开启通风时长10-15分钟）


进风：
    A.app 小程序 控制屏可控制风扇1-4档风速可调节（预留后期可以用负离子替代）
    C.自动开启特殊情况
        1.	开启加热，温度传感器反馈有温差，自动开启加热强风。
        2.	负离子，等离子开启自动开启小风（一档）
        3.	开启加热时，负离子，等离子以加热的进风，优先考虑
        4.	开启加热自动开启，加热时进风不可控制关闭

uvb：（单独控制或单独连接端子）
    A.app 小程序 控制屏可控制UVB 1-4档亮度调节、(1档：0-18/2档：18-25/3档：25-64/4档：64-87.5按照弗格森四区间控制）时间控制（2小时/4小时/6小时/8小时）



雾化：雾化片+雾化液检测
    A.	app 小程序 控制屏可控制开关雾化片，能够根据舱内湿度传感器需要加湿量调节，水位传感器检测雾化液，加液提醒。
    B.	单次运行0.5/1/2小时，间隔时间为2/4/8/12小时


照明：（单独控制或单独连接端子）
    A.app 小程序 控制屏可控制灯光1-4档亮度调节

加热模块:
    A.app 小程序 控制屏可控制温度20-35度(开启时快速升温达到指定温度，
     传感器反馈温度达到了停止加热，温度没达到差-5°正常加热
    （进风风扇和加热模块同步开起，关闭时进风风扇比加热模块晚5秒关闭）


紫外线消杀（uvc）：（单独控制或单独连接端子）
    A.	app 小程序 控制屏可控制开关时间（15分钟/30分钟/1小时）
红外线：（单独控制或单独连接端子）
    A.光线较暗自动开启/光线强自动关闭（开启后 摄像头LRcat模式自动开启）


负离子：
    A.app 小程序 控制屏可控制开关(开启时进风自动开启）


等离子：
    A.app 小程序 控制屏可控制开关(开启时进风自动开启）



电磁锁：
    A.只可控制屏输入电磁锁开启（后台可一键同步开启多台电磁门）



*/
#include "sys.h"
#include "t5l_stc.h"
#include "uart.h"
#include "timer.h"
#include "string.h"
/* Keep the complete control/settings firmware within the 64 KiB code region. */
#pragma optimize(9, size)
#if v851PROTOCOL_ENABLED
#include "v851_protocol.h"
#endif
DeviceCtrl G_Device_Ctrl;
DeviceCtrl G_Back_Device_Ctrl;
static uint8_t t5l_factory_reset_pending;
/* STC 复位重同步：收到 0x611D 后逐步重发已开启设备的参数 */
static uint8_t stc_resync_pending;
static uint8_t stc_resync_step;
/* 最近一次向下位机下发指令的时刻，用于"STC 主动关断跟随"的保护窗口 */
static uint32_t stc_last_cmd_tick;
/* 中途取消紫外：关闭应答到达后按锁状态决定是否弹窗/回设置页(5) */
static uint8_t uvc_back_setup_pending;
/* 紫外命令方向：应答若按 enable 旧值判断方向，会把"关闭应答"当成"开启应答"，
   导致页面在 5/13 之间来回闪，故记录最近一次下发的方向 */
static uint8_t uvc_cmd_target; /* 1=最近一次下发的是"开启" */
static uint32_t uvc_cmd_tick;  /* 下发时刻，用于 3s 保护窗口 */

#define WAIT_ACK_TIMEOUT 1000 // 等待应答超时时间
#define WAIT_ACK_ERROR_CNT 2  // 等待应答错误次数

uint8_t g_showsta = 0;
// 密码输入
uint8_t input_1on[8];
uint8_t input_1off[8];
uint8_t g_page_id = 0;
uint8_t page_cnt1 = 0;

uint8_t input_2on[8];
uint8_t input_2off[8];
uint8_t page_cnt2 = 0;

uint8_t input_3on[8];
uint8_t input_3off[8];
uint8_t page_cnt3 = 0;

uint8_t input_sel = 0;

/**
 * @brief  modbus主机状态
 */
typedef enum
{
    STATE_IDLE = 0X00,      // 主机空闲状态
    STATE_WAIT_ACK,         // 等待接收
    STATE_WAIT_ACK_TIMEOUT, // 等待接收超时
    STATE_WAIT_ACK_FAILURE, // 等待接收错误
    STATE_WAIT_ACK_SUCCESS, // 等待接收成功
    STATE_EXEC,             // 回调处理

} Uart_State;

typedef struct _data_node
{
    uint8_t buf[20];
    uint8_t len;
} DATA_NODE;

typedef struct _queue_node
{
    DATA_NODE Data[16];
    uint8_t head;
    uint8_t tail;
    uint8_t last_head;
    uint8_t err_cnt;
    Uart_State sta;
    uint16_t wait_ack_time; // 等待应答时间
    uint16_t showsuccse_time_ms;
    uint8_t showsuccse_sta;
} QUEUE_NODE;

QUEUE_NODE G_Queue; // 环形队列

/* 关机息屏时序：关机后先等松手（抬起事件），松手才息屏；息屏后下一次
   按下立即恢复背光、抬起即开机（不再设 500ms 屏蔽期，否则"息屏后立马
   触摸"会无效）。兜底超时息屏时手指可能仍在屏上，需先等一次抬起。 */
#define DEV_OFF_PENDING_MAX_MS   3000UL /* 迟迟收不到抬起时的兜底息屏超时 */

/* 屏保/息屏计时：进入延时 = 档位 × 5 分钟；进入屏保后固定每 5 分钟切一张图 */
#define SCRSAVE_ENTRY_S(min)     ((uint16_t)((min) * 5U * 60U))
#define SCRSAVE_SWITCH_S         300U   /* 屏保切图间隔：5 分钟 */
static uint32_t dev_off_tick;      /* 关机时刻 → 息屏后转为息屏时刻 */
static uint8_t  dev_off_pending;   /* 1=已关机，等待松手后息屏 */
static uint8_t  dev_off_wait_rel;  /* 1=息屏后需先抬手才允许唤醒 */

/*================ 事件/告警上报 VP 的本地状态（见 EventAlarmVp_Updata） ================*/
static uint16_t ev_pending;              /* 待写入的事件位（bit = 事件序号） */
static uint8_t  boot_event_pending = 1U; /* 上电补报 device.rebooted */
static uint8_t  filter_low_latched;      /* filter.life_low 边沿锁存 */
static uint8_t  liquid_status_last;      /* humidifier.refilled 边沿检测 */
static uint8_t  inlet_fan1_err;          /* 进风机1故障（STC 0x6009 != 0） */
static uint8_t  inlet_fan2_err;          /* 进风机2故障（STC 0x600C != 0） */

void nor_flash_write(uint32_t addr, uint8_t *buf, uint16_t len);
void Dev_Init(void)
{
    write_dgus_vp(0x5203,"\x00\xFF",1);
    memset(&G_Device_Ctrl, 0, sizeof(G_Device_Ctrl));
    G_Device_Ctrl.dev_enable = 1;
    G_Device_Ctrl.Cfg.local_password_enabled = 1U;
}

void Set_Input(uint8_t pageid, uint8_t sel)
{
    g_page_id = pageid;
    input_sel = sel;
    if (sel == 1)
    {
        memset(input_1off, 0xFF, 8);
        memset(input_1on, 0xFF, 8);

        input_1on[0] = 0x7C;
        page_cnt1 = 0;
    }
    else if (sel == 2)
    {
        memset(input_2off, 0xFF, 8);
        memset(input_2on, 0xFF, 8);

        input_2on[0] = 0x7C;
        page_cnt2 = 0;
    }
    else if (sel == 3)
    {
        memset(input_3off, 0xFF, 8);
        memset(input_3on, 0xFF, 8);

        input_3on[0] = 0x7C;
        page_cnt3 = 0;
    }
    switch (pageid)
    {
    case 4:
        write_dgus_vp(0x5380, (uint8_t *)&input_1on, 3);
        break;
    case 14:

        break;
    case 15:
        write_dgus_vp(0x5360, (uint8_t *)&input_1on, 3);

        break;
    case 28:
        write_dgus_vp(0x5366, (uint8_t *)&input_1on, 3);

        break;
    case 26:
        if (input_sel == 1)
        {
            write_dgus_vp(PASWD26_VP1, (uint8_t *)&input_1on, 3);
            write_dgus_vp(PASWD26_VP2, (uint8_t *)&input_2off, 3);
            write_dgus_vp(PASWD26_VP3, (uint8_t *)&input_3off, 3);
        }
        else if (input_sel == 2)
        {
            write_dgus_vp(PASWD26_VP1, (uint8_t *)&input_1off, 3);
            write_dgus_vp(PASWD26_VP2, (uint8_t *)&input_2on, 3);
            write_dgus_vp(PASWD26_VP3, (uint8_t *)&input_3off, 3);
        }
        else if (input_sel == 3)
        {
            write_dgus_vp(PASWD26_VP1, (uint8_t *)&input_1off, 3);
            write_dgus_vp(PASWD26_VP2, (uint8_t *)&input_2off, 3);
            write_dgus_vp(PASWD26_VP3, (uint8_t *)&input_3on, 3);
        }
        break;
    default:
        break;
    }
}

void Clear_Input(uint8_t pageid)
{
    switch (pageid)
    {
    case 4:
    case 14:
    case 15:
        memset(input_1off, 0xFF, 8);
        memset(input_1on, 0xFF, 8);

        input_1on[0] = 0x7C;

        g_page_id = pageid;
        page_cnt1 = 0;
        break;
        break;
    default:
        break;
    }
}

/* Keep G_Device_Ctrl and the mapped DGUS words in sync. */
static uint8_t T5lStcSyncMappedControlInternal(
    T5lStcMappedControl control,
    uint8_t field_mask,
    uint16_t enabled,
    uint16_t secondary,
    uint16_t tertiary,
    uint8_t sync_command_vp)
{
    uint16_t report[3];
    uint16_t command[3];
    uint32_t report_vp;
    uint32_t command_vp;
    uint8_t valid_mask;
    uint8_t report_words;
    uint8_t save_changed;

    if ((control >= T5L_STC_MAPPED_CONTROL_COUNT) ||
        (((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U) &&
         (enabled > 1U)))
    {
        return 0U;
    }

    valid_mask = T5L_STC_MAPPED_FIELD_ENABLED;
    report_words = 1U;
    save_changed = 0U;
    switch (control)
    {
    case T5L_STC_MAPPED_EXHAUST:
    case T5L_STC_MAPPED_UVB:
    case T5L_STC_MAPPED_HUMIDIFIER:
        valid_mask |= T5L_STC_MAPPED_FIELD_SECONDARY |
                      T5L_STC_MAPPED_FIELD_TERTIARY;
        report_words = 3U;
        break;
    case T5L_STC_MAPPED_LIGHT:
    case T5L_STC_MAPPED_CLIMATE:
    case T5L_STC_MAPPED_INLET_FAN:
        valid_mask |= T5L_STC_MAPPED_FIELD_SECONDARY;
        report_words = 2U;
        break;
    default:
        break;
    }
    field_mask &= valid_mask;
    if (field_mask == 0U)
    {
        return 0U;
    }

    if ((((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U) &&
         (((control == T5L_STC_MAPPED_EXHAUST) &&
           ((secondary < 1U) || (secondary > 6U))) ||
          ((control == T5L_STC_MAPPED_LIGHT) &&
           ((secondary < 1U) || (secondary > 4U))) ||
          ((control == T5L_STC_MAPPED_UVB) &&
           ((secondary < 1U) || (secondary > 4U))) ||
          ((control == T5L_STC_MAPPED_CLIMATE) &&
           ((secondary < 20U) || (secondary > 35U))) ||
          ((control == T5L_STC_MAPPED_HUMIDIFIER) &&
           ((secondary < 1U) || (secondary > 4U))) ||
          ((control == T5L_STC_MAPPED_INLET_FAN) &&
           ((secondary < 1U) || (secondary > 4U))))) ||
        (((field_mask & T5L_STC_MAPPED_FIELD_TERTIARY) != 0U) &&
         (((control == T5L_STC_MAPPED_EXHAUST) &&
           ((tertiary < 1U) || (tertiary > 5U))) ||
          ((control == T5L_STC_MAPPED_UVB) &&
           ((tertiary < 1U) || (tertiary > 4U))) ||
          ((control == T5L_STC_MAPPED_HUMIDIFIER) &&
           ((tertiary < 1U) || (tertiary > 3U))))))
    {
        return 0U;
    }

    switch (control)
    {
    case T5L_STC_MAPPED_EXHAUST:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.Exhaust.enable = enabled;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U)
        {
            if (G_Device_Ctrl.Exhaust.speed != secondary)
                save_changed = 1U;
            G_Device_Ctrl.Exhaust.speed = secondary;
            G_Device_Ctrl.Exhaust.target_speed = secondary;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_TERTIARY) != 0U)
        {
            if (G_Device_Ctrl.Exhaust.interval_time_h != tertiary)
                save_changed = 1U;
            G_Device_Ctrl.Exhaust.interval_time_h = tertiary;
        }
        report[0] = G_Device_Ctrl.Exhaust.enable;
        report[1] = G_Device_Ctrl.Exhaust.speed;
        report[2] = G_Device_Ctrl.Exhaust.interval_time_h;
        command_vp = OUTWIND_VP;
        report_vp = T5L_STC_REPORT_EXHAUST_VP;
        break;

    case T5L_STC_MAPPED_LIGHT:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.Light.enable = enabled;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U)
        {
            if (G_Device_Ctrl.Light.brightness != secondary)
                save_changed = 1U;
            G_Device_Ctrl.Light.brightness = secondary;
            G_Device_Ctrl.Light.target_brightness = secondary;
        }
        report[0] = G_Device_Ctrl.Light.enable;
        report[1] = G_Device_Ctrl.Light.brightness;
        command_vp = LIGHT_VP;
        report_vp = T5L_STC_REPORT_LIGHT_VP;
        break;

    case T5L_STC_MAPPED_UVB:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.UVB.enable = enabled;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U)
        {
            if (G_Device_Ctrl.UVB.brightness != secondary)
                save_changed = 1U;
            G_Device_Ctrl.UVB.brightness = secondary;
            G_Device_Ctrl.UVB.target_brightness = secondary;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_TERTIARY) != 0U)
        {
            if (G_Device_Ctrl.UVB.running_time_h != tertiary)
                save_changed = 1U;
            G_Device_Ctrl.UVB.running_time_h = tertiary;
        }
        report[0] = G_Device_Ctrl.UVB.enable;
        report[1] = G_Device_Ctrl.UVB.brightness;
        report[2] = G_Device_Ctrl.UVB.running_time_h;
        command_vp = UVB_VP;
        report_vp = T5L_STC_REPORT_UVB_VP;
        break;

    case T5L_STC_MAPPED_ANION:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.Anion.enable = enabled;
        }
        report[0] = G_Device_Ctrl.Anion.enable;
        command_vp = ANION_VP;
        report_vp = T5L_STC_REPORT_ANION_VP;
        break;

    case T5L_STC_MAPPED_PLASMA:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.Plasma.enable = enabled;
        }
        report[0] = G_Device_Ctrl.Plasma.enable;
        command_vp = PLASMA_VP;
        report_vp = T5L_STC_REPORT_PLASMA_VP;
        break;

    case T5L_STC_MAPPED_CLIMATE:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.Heater.enable = enabled;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U)
        {
            if (G_Device_Ctrl.Heater.set_temp != secondary)
                save_changed = 1U;
            G_Device_Ctrl.Heater.set_temp = secondary;
            G_Device_Ctrl.Heater.target_temp = secondary;
        }
        report[0] = G_Device_Ctrl.Heater.enable;
        report[1] = G_Device_Ctrl.Heater.set_temp;
        command_vp = HEATER_VP;
        report_vp = T5L_STC_REPORT_CLIMATE_VP;
        break;

    case T5L_STC_MAPPED_HUMIDIFIER:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.Humidifier.enable = enabled;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U)
        {
            if (G_Device_Ctrl.Humidifier.interval_time_h != secondary)
                save_changed = 1U;
            G_Device_Ctrl.Humidifier.interval_time_h = secondary;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_TERTIARY) != 0U)
        {
            if (G_Device_Ctrl.Humidifier.running_time_h != tertiary)
                save_changed = 1U;
            G_Device_Ctrl.Humidifier.running_time_h = tertiary;
        }
        report[0] = G_Device_Ctrl.Humidifier.enable;
        report[1] = G_Device_Ctrl.Humidifier.interval_time_h;
        report[2] = G_Device_Ctrl.Humidifier.running_time_h;
        command_vp = MIST_VP;
        report_vp = T5L_STC_REPORT_HUMIDIFIER_VP;
        break;

    case T5L_STC_MAPPED_INLET_FAN:
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            G_Device_Ctrl.Inlet_Fan.enable = enabled;
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U)
        {
            if (G_Device_Ctrl.Inlet_Fan.speed != secondary)
                save_changed = 1U;
            G_Device_Ctrl.Inlet_Fan.speed = secondary;
            G_Device_Ctrl.Inlet_Fan.target_speed = secondary;
        }
        report[0] = G_Device_Ctrl.Inlet_Fan.enable;
        report[1] = G_Device_Ctrl.Inlet_Fan.speed;
        command_vp = INWIND_VP;
        report_vp = T5L_STC_REPORT_INLET_FAN_VP;
        break;

    default:
        return 0U;
    }

    if (sync_command_vp != 0U)
    {
        read_dgus_vp(command_vp, (uint8_t *)command, report_words);
        if ((field_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            command[0] = report[0];
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_SECONDARY) != 0U)
        {
            command[1] = report[1];
        }
        if ((field_mask & T5L_STC_MAPPED_FIELD_TERTIARY) != 0U)
        {
            command[2] = report[2];
        }
        write_dgus_vp(command_vp, (uint8_t *)command, report_words);
    }
    write_dgus_vp(report_vp, (uint8_t *)report, report_words);
    if (save_changed != 0U)
    {
        Start_Once_SaveData();
    }
    return 1U;
}

uint8_t T5lStcSyncMappedControl(T5lStcMappedControl control,
                                uint8_t field_mask,
                                uint16_t enabled,
                                uint16_t secondary,
                                uint16_t tertiary)
{
    return T5lStcSyncMappedControlInternal(control, field_mask, enabled,
                                           secondary, tertiary, 0U);
}

uint8_t T5lStcSyncLocalMappedControl(T5lStcMappedControl control,
                                     uint8_t field_mask,
                                     uint16_t enabled,
                                     uint16_t secondary,
                                     uint16_t tertiary)
{
    return T5lStcSyncMappedControlInternal(control, field_mask, enabled,
                                           secondary, tertiary, 1U);
}

void Queue_Init(void)
{
    G_Queue.head = 0;
    G_Queue.tail = 0;
    G_Queue.err_cnt = 0;
    G_Queue.sta = STATE_IDLE;
    G_Queue.wait_ack_time = 0;
}

void DeRun_Auto(void)
{
    uint16_t addr_VP = 0;
    uint16_t dataChangeLen;
    uint8_t upLoadF00[4];
    uint8_t buf[16];
    read_dgus_vp(0x0f00, upLoadF00, 2);
    if (upLoadF00[0] == 0x5a)
    {
        addr_VP = *(uint16_t *)&upLoadF00[1];
        dataChangeLen = upLoadF00[3];
        *(uint16_t *)&buf[0] = addr_VP;
        // read_dgus_vp(addr_VP, (uint8_t *)&buf[2], dataChangeLen);
        // if (addr_VP == 0x4C0)
        // {
        //     delay_ms(50);
        //     write_dgus_vp(0xE8, "\x5A\x00\x00\03", 2);
        // }

        // UartSendData(&Uart2, buf, (dataChangeLen * 2) + 2);
        upLoadF00[0] = 0;
        upLoadF00[0] = 0;
        write_dgus_vp(0x0f00, (uint8_t *)&upLoadF00, 1);
    }
}
void T5l_Stc_Init(void)
{
    Dev_Init();
    Queue_Init();
    SysCfg_Init();
}

void Queue_Push(uint8_t *buf, uint8_t len)
{
    uint8_t next;
    if (len > 20)
        return;
    /* 队列满（tail 追上 head）时丢弃本条：否则会覆盖正在等待应答的条目，
       Queue_Sta_Poll 用 last_head 重发时就会把错误的数据发给下位机 */
    next = G_Queue.tail + 1;
    if (next >= 16)
        next = 0;
    if (next == G_Queue.head)
        return;
    memcpy(G_Queue.Data[G_Queue.tail].buf, buf, len);
    G_Queue.Data[G_Queue.tail].len = len;
    G_Queue.tail++;
    if (G_Queue.tail >= 16)
    {
        G_Queue.tail = 0;
    }
}

/**
 * @brief 队列出队函数
 * @details 从队列中取出一个元素，通过移动队列头指针实现
 *          队列采用循环队列实现，当头指针到达队列末尾时会回到起始位置
 */
void Queue_Pop_Poll(void)
{
    if (G_Queue.sta != STATE_IDLE)
    {
        return;
    }
    // 检查队列是否为空（头指针和尾指针不相等表示队列不为空）
    if (G_Queue.head != G_Queue.tail)
    {
        G_Queue.err_cnt = 0;
        G_Queue.sta = STATE_WAIT_ACK;
        G_Queue.wait_ack_time = WAIT_ACK_TIMEOUT;
        G_Queue.last_head = G_Queue.head;

        UartSendData(&Uart2, G_Queue.Data[G_Queue.head].buf, G_Queue.Data[G_Queue.head].len);
        // 头指针后移，实现出队操作
        G_Queue.head++;
        // 循环队列处理：当头指针达到队列容量上限时，回到起始位置
        if (G_Queue.head >= 16)
        {
            G_Queue.head = 0;
        }
    }
}

void Queue_Sta_Poll(void)
{
    switch (G_Queue.sta)
    {
    case STATE_WAIT_ACK_TIMEOUT: // 超时重传
        G_Queue.err_cnt++;
        if (G_Queue.err_cnt > WAIT_ACK_ERROR_CNT)
        {
            G_Queue.sta = STATE_WAIT_ACK_FAILURE;
            break;
        }

        G_Queue.sta = STATE_WAIT_ACK;
        G_Queue.wait_ack_time = WAIT_ACK_TIMEOUT;
        UartSendData(&Uart2, G_Queue.Data[G_Queue.last_head].buf, G_Queue.Data[G_Queue.last_head].len);
        break;
    case STATE_WAIT_ACK_FAILURE: // 无响应判断失败
        G_Queue.sta = STATE_IDLE;
        G_Queue.err_cnt = 0;
        break;
    case STATE_WAIT_ACK_SUCCESS: // 成功
        G_Queue.sta = STATE_IDLE;
        G_Queue.err_cnt = 0;
        break;
    default:
        break;
    }

    if (G_Queue.showsuccse_sta == 1)
    {
        G_Queue.showsuccse_sta = 0;
        write_dgus_vp(0x535C, "\x00\x00", 1);
        write_dgus_vp(0x535A, "\x00\x00", 1);
    }
}

/**
 * @brief 将设置页的时间档位换算为分钟（依据 Docs/功能.docx）
 * @param dev_type 设备类型
 * @param time_type 0=间隔时间 1=单次运行/消杀时间
 * @param th 档位值（0 或越界返回 0）
 * @return 分钟数
 * @note 排风间隔 1=30 2=60 3=120 4=240 5=480
 *       雾化运行 1=30 2=60 3=120；雾化间隔 1=120 2=240 3=480 4=720
 *       UVB 运行  1=120 2=240 3=360 4=480（间隔由 STC 计算）
 *       UVC 消杀  1=15 2=30 3=60
 */
/* 时间档位测试开关：
   1 = 测试模式，档位直接当分钟下发（1档=1分钟、2档=2分钟、3档=3分钟…），
       便于快速验证运行/间隔与轮换逻辑；
   0 = 正式模式，按 Docs/功能.docx 的档位换算（30分钟/2小时/8小时…）。 */
#define T5L_TIME_TEST_MODE 0

uint16_t Get_Interval_Run_Min(DEV_TYPE dev_type, uint8_t time_type, uint16_t th)
{
#if T5L_TIME_TEST_MODE
    /* 测试模式：档位即分钟 */
    if (time_type > 1U)
    {
        time_type = 0U; /* 归一化，同时避免参数未使用告警 */
    }
    if ((dev_type < Type_OutWind) || (dev_type > Type_LOCK))
    {
        return 0U; /* 设备类型非法 */
    }
    return th;
#else
    uint16_t min = 0U;

    switch (dev_type)
    {
    case Type_OutWind: /* 间隔时间 */
        if (time_type == 0U)
        {
            if (th == 1U)
                min = 30U;
            else if (th == 2U)
                min = 60U;
            else if (th == 3U)
                min = 120U;
            else if (th == 4U)
                min = 240U;
            else if (th == 5U)
                min = 480U;
        }
        break;
    case Type_UVC: /* 消杀时间 */
        if (time_type == 1U)
        {
            if (th == 1U)
                min = 15U;
            else if (th == 2U)
                min = 30U;
            else if (th == 3U)
                min = 60U;
        }
        break;
    case Type_UVB: /* 运行时间 */
        if (time_type == 1U)
        {
            if (th == 1U)
                min = 120U;
            else if (th == 2U)
                min = 240U;
            else if (th == 3U)
                min = 360U;
            else if (th == 4U)
                min = 480U;
        }
        break;
    case Type_MIST:
        if (time_type == 0U) /* 间隔时间 */
        {
            if (th == 1U)
                min = 120U;
            else if (th == 2U)
                min = 240U;
            else if (th == 3U)
                min = 480U;
            else if (th == 4U)
                min = 720U;
        }
        else /* 单次运行时间 */
        {
            if (th == 1U)
                min = 30U;
            else if (th == 2U)
                min = 60U;
            else if (th == 3U)
                min = 120U;
        }
        break;
    default: /* 进风/照明/加热/红外/等离子/负离子/锁 无时间档位 */
        break;
    }
    return min;
#endif
}

static uint8_t T5lStcAcknowledgedRunState(uint16_t addr)
{
    DATA_NODE *node;
    uint16_t queued_addr;

    node = &G_Queue.Data[G_Queue.last_head];
    if (node->len >= 8U)
    {
        queued_addr = (uint16_t)(((uint16_t)node->buf[4] << 8) |
                                 node->buf[5]);
        if (queued_addr == addr)
        {
            return node->buf[7];
        }
    }

    switch (addr)
    {
    case OUTWIND_CMDWORD:
        return (uint8_t)G_Device_Ctrl.Exhaust.target_speed;
    case INWIND_CMDWORD:
    case INWIND2_CMDWORD:
        return (uint8_t)G_Device_Ctrl.Inlet_Fan.target_speed;
    case LIGHT_CMDWORD:
        return (uint8_t)G_Device_Ctrl.Light.target_brightness;
    case UVB_CMDWORD:
        return (uint8_t)G_Device_Ctrl.UVB.target_brightness;
    case HEATER_CMDWORD:
        return (uint8_t)G_Device_Ctrl.Heater.enable;
    case ANION_CMDWORD:
        return (uint8_t)G_Device_Ctrl.Anion.enable;
    case PLASMA_CMDWORD:
        return (uint8_t)G_Device_Ctrl.Plasma.enable;
    case HUMIDIFIER_CMDWORD:
        return (uint8_t)G_Device_Ctrl.Humidifier.enable;
    default:
        return 0U;
    }
}

// 应答成功回调
void T5l_Stc_UartRxProcess(uint16_t addr, uint8_t result)
{
    uint16_t tmp;
    uint16_t time_value;
    uint16_t queued_addr;
    DATA_NODE *node;
    if (addr >= 0x6100U && addr <= 0x61FFU)
    {
        /* 1) 应答地址必须等于"在途帧"的地址, 否则是重发/串台的迟到帧, 丢弃。
           若 STC 按交换字节回显地址，这里归一化为在途帧地址以兼容两种字节序 */
        if (G_Queue.sta == STATE_WAIT_ACK)
        {
            node = &G_Queue.Data[G_Queue.last_head];
            if (node->len >= 8U)
            {
                queued_addr = (uint16_t)(((uint16_t)node->buf[4] << 8) | node->buf[5]);
                if (addr != queued_addr)
                {
                    if (addr == (uint16_t)((queued_addr >> 8) | (queued_addr << 8)))
                    {
                        addr = queued_addr;
                    }
                    else
                    {
                        return;
                    }
                }
            }
        }

        /* 2) STC 说没执行 → 不弹"设定成功", 也不做乐观状态更新 */
        if (result == 0U)
        {
            G_Queue.sta = STATE_WAIT_ACK_FAILURE;
            G_Queue.err_cnt = 0;
            write_dgus_vp(0x535C, "\x00\x01", 1); // 设定成功
            G_Queue.showsuccse_time_ms = 1000;
            return;
        }

        G_Queue.sta = STATE_WAIT_ACK_SUCCESS;
        write_dgus_vp(0x535C, "\x00\x02", 1); // 设定成功
        G_Queue.showsuccse_time_ms = 1000;

        switch (addr)
        {
        case OUTWIND_CMDWORD:
            // 排风
            if (G_Device_Ctrl.Exhaust.target_speed == 0)
            {
                G_Device_Ctrl.Exhaust.running = FALSE;
                if (G_Device_Ctrl.Exhaust.auto_vent_en == 0)
                {
                    G_Device_Ctrl.Exhaust.enable = 0;
                    write_dgus_vp(OUTWIND_VP, (uint8_t *)&G_Device_Ctrl.Exhaust.enable, 1); // 更新设置页图标开关状态
                }
            }
            else
            {
                G_Device_Ctrl.Exhaust.auto_vent_en = 1;
                G_Device_Ctrl.Exhaust.enable = 1;
                G_Device_Ctrl.Exhaust.running = TRUE;
                /* 排风运行时/间隔时长仅保存用于显示，不再启动到时自动关闭/间隔自动重开计时 */
                read_dgus_vp(OUTWIND_VP + 2, (uint8_t *)&time_value, 1);
                if (time_value != G_Device_Ctrl.Exhaust.interval_time_h)
                {
                    G_Device_Ctrl.Exhaust.interval_time_h = time_value;
                    Start_Once_SaveData();
                }
                if (G_Device_Ctrl.Exhaust.speed != G_Device_Ctrl.Exhaust.target_speed)
                {
                    G_Device_Ctrl.Exhaust.speed = G_Device_Ctrl.Exhaust.target_speed;
                    Start_Once_SaveData();
                }

                write_dgus_vp(OUTWIND_VP, (uint8_t *)&G_Device_Ctrl.Exhaust.enable, 1); // 更新设置页图标开关状态
            }
            break;
        case INWIND_CMDWORD:
        case INWIND2_CMDWORD:
            if (G_Device_Ctrl.Inlet_Fan.target_speed == 0)
            {
                G_Device_Ctrl.Inlet_Fan.enable = 0;
                G_Device_Ctrl.Inlet_Fan.running = FALSE;
            }
            else
            {
                G_Device_Ctrl.Inlet_Fan.enable = 1;

                G_Device_Ctrl.Inlet_Fan.running = TRUE;
                G_Device_Ctrl.Inlet_Fan.speed = G_Device_Ctrl.Inlet_Fan.target_speed;
            }
            write_dgus_vp(INWIND_VP, (uint8_t *)&G_Device_Ctrl.Inlet_Fan.enable, 1); // 按STC回复结果更新图标
            break;
        case LIGHT_CMDWORD:
            // 照明灯
            if (G_Device_Ctrl.Light.target_brightness == 0)
            {
                G_Device_Ctrl.Light.enable = 0;
                G_Device_Ctrl.Light.running = FALSE;
            }
            else
            {
                G_Device_Ctrl.Light.enable = 1;
                G_Device_Ctrl.Light.running = TRUE;
                if (G_Device_Ctrl.Light.brightness != G_Device_Ctrl.Light.target_brightness)
                {
                    G_Device_Ctrl.Light.brightness = G_Device_Ctrl.Light.target_brightness;
                    Start_Once_SaveData();
                }
            }

            write_dgus_vp(LIGHT_VP, (uint8_t *)&G_Device_Ctrl.Light.enable, 1); // 更新图标状态
            break;
        case IR_CMDWORD:

            break;
        case UVC_CMDWORD:
            // UVC：按"最近一次下发的方向"处理应答，避免应答被误判
            if (uvc_cmd_target != 0U)
            {
                /* 开启应答 */
                G_Device_Ctrl.UVC.enable = 1;
                /* 已开启紫外：关掉可能残留的"断锁"提示 */
                if (G_Device_Ctrl.UVC.remind_flag == 2U)
                {
                    G_Device_Ctrl.UVC.remind_flag = 0;
                    ClosePopupPage();
                }

                if (G_Device_Ctrl.UVC.lock_enable == 0U)
                {
                    /* 开启应答到达时锁已断开：不再进紫外页，立即关闭并回设置页(5) */
                    uvc_back_setup_pending = 1U;
                    UVC_Off();
                }
                else
                {
                    SwitchPageById(13);
                    /* 仅读取并保存消杀时长档位用于显示/记忆；不再启动到时自动关闭计时 */
                    read_dgus_vp(UVC_VP + 1, (uint8_t *)&G_Device_Ctrl.UVC.running_time_h, 1);
                }
            }
            else
            {
                /* 关闭应答：弹窗由锁状态(0x601F)驱动，这里只处理页面返回 */
                G_Device_Ctrl.UVC.enable = 0;
                read_dgus_vp(0x14, (uint8_t *)&tmp, 1);
                if (uvc_back_setup_pending != 0U)
                {
                    /* 断锁/取消流程：无论有无提示，先关提示再回设置页(5) */
                    uvc_back_setup_pending = 0U;
                    if (G_Device_Ctrl.UVC.remind_flag != 0U)
                    {
                        G_Device_Ctrl.UVC.remind_flag = 0U;
                        ClosePopupPage();
                    }
                    SwitchPageById(5);
                }
                else if (tmp == 13)
                {
                    SwitchPageById(5);
                }
            }

            write_dgus_vp(UVC_VP, (uint8_t *)&G_Device_Ctrl.UVC.enable, 1); // 按STC回复结果更新图标
            Start_Once_SaveData();
            break;
        case UVB_CMDWORD:
            // UVB
            if (G_Device_Ctrl.UVB.target_brightness == 0)
            {
                G_Device_Ctrl.UVB.running = FALSE;
                if (G_Device_Ctrl.UVB.auto_UVB_en == 0)
                {
                    G_Device_Ctrl.UVB.enable = 0;
                    write_dgus_vp(UVB_VP, (uint8_t *)&G_Device_Ctrl.UVB.enable, 1); // 更新设置页图标开关状态
                }
            }
            else
            {
                G_Device_Ctrl.UVB.auto_UVB_en = 1;
                G_Device_Ctrl.UVB.enable = 1;
                G_Device_Ctrl.UVB.running = TRUE;
                G_Device_Ctrl.UVB.run_status = 0; // 清除遗留的运行到点标志，避免重新使能时被立即误关

                write_dgus_vp(UVB_VP, (uint8_t *)&G_Device_Ctrl.UVB.enable, 1); // 更新设置页图标开关状态
            }

            if (G_Device_Ctrl.UVB.target_brightness != 0)
            {
                if (G_Device_Ctrl.UVB.brightness != G_Device_Ctrl.UVB.target_brightness)
                {
                    G_Device_Ctrl.UVB.brightness = G_Device_Ctrl.UVB.target_brightness;
                    Start_Once_SaveData();
                }
            }
            read_dgus_vp(UVB_VP + 2, (uint8_t *)&time_value, 1);
            if (time_value != G_Device_Ctrl.UVB.running_time_h)
            {
                G_Device_Ctrl.UVB.running_time_h = time_value;
                Start_Once_SaveData();
            }
            /* 运行时长档位仅保存用于显示；不再启动到时自动关闭/间隔自动重开计时 */
            break;
        case HEATER_CMDWORD:
            if (G_Device_Ctrl.Heater.enable == 1)
            {
                G_Device_Ctrl.Heater.running = FALSE;

                G_Device_Ctrl.Heater.enable = 0;
                write_dgus_vp(HEATER_VP, (uint8_t *)&G_Device_Ctrl.Heater.enable, 1); // 更新设置页图标开关状态
            }
            else
            {
                G_Device_Ctrl.Heater.enable = 1;
                G_Device_Ctrl.Heater.run_status = 2;
                G_Device_Ctrl.Heater.running = TRUE;

                write_dgus_vp(HEATER_VP, (uint8_t *)&G_Device_Ctrl.Heater.enable, 1); // 更新设置页图标开关状态
            }

            if (G_Device_Ctrl.Heater.set_temp != G_Device_Ctrl.Heater.target_temp)
            {
                G_Device_Ctrl.Heater.set_temp = G_Device_Ctrl.Heater.target_temp;
                Start_Once_SaveData();
            }

            break;
        case ANION_CMDWORD: // NAI
            if (G_Device_Ctrl.Anion.enable == 0)
            {
                G_Device_Ctrl.Anion.enable = 1;
                G_Device_Ctrl.Anion.running = TRUE;
            }
            else
            {
                G_Device_Ctrl.Anion.enable = 0;
                G_Device_Ctrl.Anion.running = FALSE;
            }
            write_dgus_vp(ANION_VP, (uint8_t *)&G_Device_Ctrl.Anion.enable, 1);
            break;
        case PLASMA_CMDWORD: // PLASMA
            if (G_Device_Ctrl.Plasma.enable == 0)
            {
                G_Device_Ctrl.Plasma.enable = 1;
                G_Device_Ctrl.Plasma.running = TRUE;
            }
            else
            {
                G_Device_Ctrl.Plasma.enable = 0;
                G_Device_Ctrl.Plasma.running = FALSE;
            }

            write_dgus_vp(PLASMA_VP, (uint8_t *)&G_Device_Ctrl.Plasma.enable, 1);
            break;
        case HUMIDIFIER_CMDWORD: // Humidifier
            // 雾化
            if (G_Device_Ctrl.Humidifier.enable == 1)
            {
                G_Device_Ctrl.Humidifier.running = FALSE;
                // G_Device_Ctrl.Humidifier
                if (G_Device_Ctrl.Humidifier.auto_mist_en == 0)
                {
                    G_Device_Ctrl.Humidifier.enable = 0;
                    write_dgus_vp(MIST_VP, (uint8_t *)&G_Device_Ctrl.Humidifier.enable, 1); // 更新设置页图标开关状态
                }
            }
            else
            {
                G_Device_Ctrl.Humidifier.auto_mist_en = 1;
                G_Device_Ctrl.Humidifier.enable = 1;
                G_Device_Ctrl.Humidifier.running = TRUE;
                G_Device_Ctrl.Humidifier.run_status = 0; // 清除遗留的运行到点标志，避免重新使能时被立即误关

                write_dgus_vp(MIST_VP, (uint8_t *)&G_Device_Ctrl.Humidifier.enable, 1); // 更新设置页图标开关状态
            }

            read_dgus_vp(MIST_VP + 1, (uint8_t *)&time_value, 1);
            if (time_value != G_Device_Ctrl.Humidifier.interval_time_h)
            {
                G_Device_Ctrl.Humidifier.interval_time_h = time_value;
                Start_Once_SaveData();
            }

            read_dgus_vp(MIST_VP + 2, (uint8_t *)&time_value, 1);
            if (time_value != G_Device_Ctrl.Humidifier.running_time_h)
            {
                G_Device_Ctrl.Humidifier.running_time_h = time_value;
                Start_Once_SaveData();
            }
            /* 运行/间隔档位仅保存用于显示；不再启动到时自动关闭/间隔自动重开计时 */
            break;
        case LOCK_CMDWORD:
            break;
        case SM_FAN_CMDWORD:
            if (G_Device_Ctrl.Small_Fan.enable == 0)
            {
                G_Device_Ctrl.Small_Fan.enable = 1;
                // G_Device_Ctrl.Small_Fan.running = TRUE;
            }
            else
            {
                G_Device_Ctrl.Small_Fan.enable = 0;
                // G_Device_Ctrl.Small_Fan.running = FALSE;
            }
            break;
        case MIC_LED_CMDWORD:
            if (G_Device_Ctrl.MicLed.enable == 0)
            {
                G_Device_Ctrl.MicLed.enable = 1;
                // G_Device_Ctrl.Small_Fan.running = TRUE;
            }
            else
            {
                G_Device_Ctrl.MicLed.enable = 0;
                // G_Device_Ctrl.Small_Fan.running = FALSE;
            }
            break;
        case CAMERA_LED_CMDWORD:
            if (G_Device_Ctrl.CameraLed.enable == 0)
            {
                G_Device_Ctrl.CameraLed.enable = 1;
                // G_Device_Ctrl.Small_Fan.running = TRUE;
            }
            else
            {
                G_Device_Ctrl.CameraLed.enable = 0;
                // G_Device_Ctrl.Small_Fan.running = FALSE;
            }
            break;
        default:
            break;
        }
    }
}

// 状态flash双备份（预留）
void Stc_FlashBackup(void)
{
    // TODO
}

/*
cmd（依据 Docs/功能.docx 指令表，数据统一 2 字节）
0x6110 加热功能(0/1)     0x6111 加热设定温度(℃)
0x6112 雾化功能(0/1)     0x6113 雾化运行时间(min)  0x6114 雾化间隔时间(min)
0x6115 排风功能(0/1)     0x6116 排风档位(0~6)      0x6117 排风间隔时间(min)
0x6118 UVB功能(0/1)      0x6119 UVB档位(0~4)       0x611A UVB运行时间(min)
0x611B 紫外消杀功能(0/1) 0x611C 紫外消杀时间(min)
0x611D STC复位通知(STC→T5L，1=已复位)
文档未定义新地址的设备沿用原地址：
0x6101/0x6102 进风、0x6103 照明、0x6104 红外、0x6109 负离子、
0x610A 等离子、0x610C 锁、0x610D 小风扇、0x610E/0x610F 麦克/摄像灯

run_sta:
-只用开关的设备：0=OFF，1=ON
-有档位的设备：0=OFF，1~n=档位
*/

void Send_Cmd_Ctrl(uint16_t cmdword, uint16_t value)
{
    uint8_t cmdbuf[16];
    uint8_t t_len = 0;
    uint16_t crc;
    if (cmdword < 0x6100U || cmdword > 0x61FFU)
        return;
    stc_last_cmd_tick = GetSysTick(); // 记录下发时刻，供"主动关断跟随"判断保护窗口
    cmdbuf[t_len++] = 0x5A;
    cmdbuf[t_len++] = 0xA5;

    cmdbuf[t_len++] = 0x00; // 长度
    cmdbuf[t_len++] = 0x82;

    *(uint16_t *)&cmdbuf[t_len] = cmdword;
    t_len += 2;

    /* 数据统一 2 字节（1 个字），高字节在前 */
    cmdbuf[t_len++] = (uint8_t)(value >> 8);
    cmdbuf[t_len++] = (uint8_t)value;

    // 校验
    crc = crc_16((uint8_t *)&cmdbuf[3], t_len - 3);
    cmdbuf[t_len++] = (uint8_t)(crc & 0x00FF);
    cmdbuf[t_len++] = (uint8_t)(crc >> 8);
    // t_len += 2;
    cmdbuf[2] = t_len - 3; // 长度
    // 添加到发送队列
    Queue_Push(cmdbuf, t_len);
}

/**
 * @brief 按"功能块"下发：从 cmdword 起连续写 count 个字（一条 82 命令）
 * @details 依据 Docs/功能.docx 的指令表，一个功能的开关+参数占用连续地址，
 *          一次写入可保证 STC 侧拿到成套参数，且只产生一次应答。
 * @param[in] cmdword 功能块起始地址（0x6100~0x61FF）
 * @param[in] words 字数组（每项 16 位，高字节在前）
 * @param[in] count 字数 1~4
 */
void Send_Cmd_Block(uint16_t cmdword, uint16_t *words, uint8_t count)
{
    uint8_t cmdbuf[20];
    uint8_t t_len = 0;
    uint8_t i;
    uint16_t crc;

    if ((cmdword < 0x6100U) || (cmdword > 0x61FFU) ||
        (words == NULL) || (count == 0U) || (count > 4U))
    {
        return;
    }

    stc_last_cmd_tick = GetSysTick(); // 记录下发时刻，供"主动关断跟随"判断保护窗口
    cmdbuf[t_len++] = 0x5A;
    cmdbuf[t_len++] = 0xA5;
    cmdbuf[t_len++] = 0x00; // 长度
    cmdbuf[t_len++] = 0x82;

    *(uint16_t *)&cmdbuf[t_len] = cmdword;
    t_len += 2;

    for (i = 0; i < count; i++)
    {
        cmdbuf[t_len++] = (uint8_t)(words[i] >> 8);
        cmdbuf[t_len++] = (uint8_t)words[i];
    }

    crc = crc_16((uint8_t *)&cmdbuf[3], t_len - 3);
    cmdbuf[t_len++] = (uint8_t)(crc & 0x00FF);
    cmdbuf[t_len++] = (uint8_t)(crc >> 8);
    cmdbuf[2] = t_len - 3; // 长度
    Queue_Push(cmdbuf, t_len);
}
/**
 * @brief 队列超时检查函数 放入1ms定时器中
 * @details 该函数用于检查队列等待应答的状态，并在等待超时后更新队列状态
 */
void Queue_Time_Check(void)
{
    // 检查队列当前状态是否为等待应答状态
    if (G_Queue.sta == STATE_WAIT_ACK)
    {
        // 如果存在等待应答的计时器
        if (G_Queue.wait_ack_time)
        {
            // 计时器递减
            G_Queue.wait_ack_time--;
            // 如果计时器减到0，表示应答超时
            if (G_Queue.wait_ack_time == 0)
            {
                // 更新队列状态为等待应答超时状态
                G_Queue.sta = STATE_WAIT_ACK_TIMEOUT;
            }
        }
    }
    if (G_Queue.showsuccse_time_ms)
    {
        G_Queue.showsuccse_time_ms--;
        if (G_Queue.showsuccse_time_ms == 0)
        {
            G_Queue.showsuccse_sta = 1;
        }
    }
}

static uint8_t T5lStcServiceFactoryReset(void)
{
    uint8_t clear_buffer[DATALEN];

    if (t5l_factory_reset_pending == 0U)
    {
        return 0U;
    }
#if v851PROTOCOL_ENABLED
    if (V851ProtocolFactoryResetBusy() != 0U)
    {
        return 1U;
    }
#endif
    /* NOR operations mask interrupts: only start after UART4 has drained. */
    t5l_factory_reset_pending = 0U;
    memset(clear_buffer, 0, sizeof(clear_buffer));
    nor_flash_write(MAIN_ADDR, clear_buffer, 8U / 2U);
    nor_flash_write(BACK_ADDR, clear_buffer, 8U / 2U);
    nor_flash_write(MAIN_DATA_ADDR, clear_buffer, DATALEN / 2U);
    nor_flash_write(BACK_DATA_ADDR, clear_buffer, DATALEN / 2U);
    Flash_DataInit();
#if v851PROTOCOL_ENABLED
    V851ProtocolFactoryResetComplete();
#endif
    return 1U;
}

/* STC 复位（0x611D=1）后重同步：按屏端现有设备状态逐条重发指令，让外设重新运行。
   仅重发"当前为开启"的设备（STC 复位后外设默认关闭，关闭项无需再发关命令）。
   顺序：加热 → 雾化 → 灯光 → 排风 → 负离子 → UVB → 等离子 → 紫外消杀 */
static void StcResyncStep(void)
{
    uint16_t words[2];

    if (stc_resync_pending == 0U)
    {
        return;
    }
    /* 等队列彻底空（含正在等待应答的那条）再发下一条 */
    if ((G_Queue.sta != STATE_IDLE) || (G_Queue.head != G_Queue.tail))
    {
        return;
    }

    switch (stc_resync_step)
    {
    case 0U: /* 加热 */
        if (G_Device_Ctrl.Heater.enable == 1U)
        {
            Heater_On(G_Device_Ctrl.Heater.target_temp);
        }
        break;
    case 1U: /* 雾化 */
        if ((G_Device_Ctrl.Humidifier.enable == 1U) &&
            (G_Device_Ctrl.Humidifier.liquid_status != 2U))
        {
            Humidifier_On();
        }
        break;
    case 2U: /* 灯光 */
        if (G_Device_Ctrl.Light.enable == 1U)
        {
            Light_On(G_Device_Ctrl.Light.brightness);
        }
        break;
    case 3U: /* 排风 */
        if (G_Device_Ctrl.Exhaust.enable == 1U)
        {
            Exhaust_On();
        }
        break;
    case 4U: /* 负离子 */
        if (G_Device_Ctrl.Anion.enable == 1U)
        {
            Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable, ANION_CMDWORD, 1U);
        }
        break;
    case 5U: /* UVB */
        if (G_Device_Ctrl.UVB.enable == 1U)
        {
            UVB_On(G_Device_Ctrl.UVB.brightness);
        }
        break;
    case 6U: /* 等离子 */
        if (G_Device_Ctrl.Plasma.enable == 1U)
        {
            Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable, PLASMA_CMDWORD, 1U);
        }
        break;
    case 7U: /* 紫外消杀：直接下发开关+时长，不能走 UVC_On（它会先关闭所有设备） */
        if (G_Device_Ctrl.UVC.enable == 1U)
        {
            read_dgus_vp(UVC_VP + 1, (uint8_t *)&G_Device_Ctrl.UVC.running_time_h, 1);
            words[0] = 1U;
            words[1] = Get_Interval_Run_Min(Type_UVC, 1U, G_Device_Ctrl.UVC.running_time_h);
            Send_Cmd_Block(UVC_CMDWORD, words, 2U);
        }
        break;
    default:
        break;
    }

    stc_resync_step++;
    if (stc_resync_step >= 8U)
    {
        stc_resync_step = 0U;
        stc_resync_pending = 0U;
    }
}

void T5L_Stc_Poll(void)
{
    // static uint16_t cnt = 0;
    // cnt++;
    if(T5lStcServiceFactoryReset() != 0U)
    {
       
        return;
    }


    Queue_Pop_Poll();
    Queue_Sta_Poll();
    Sys_Cfg();
    Flash_SaveData();
    // Dev_Aotu_Procese();
    StcResyncStep();
    key_scanf();
}
// 系统配置,此方式配置的参数,是掉电不保存的
//  is_beep:是否开启触摸屏提示音
//  is_sleep:是否开启触摸屏自动待机休眠的功能
void sys_config(uint8_t is_beep, uint8_t is_sleep)
{
#define CONFIG_ADDR 0x80
    uint8_t config_cmd[4];

    // 先把之前的设置先读取出来
    read_dgus_vp(CONFIG_ADDR, config_cmd, 2);

    // 是否开启提示音
    if (is_beep)
        config_cmd[3] |= 0x08;
    else
        config_cmd[3] &= 0xf7;
    // 自动休眠控制
    if (is_sleep)
        config_cmd[3] |= 0x04;
    else
        config_cmd[3] &= 0xfb;

    // 再写回去
    config_cmd[0] = 0x5a; // 启动写操作
    write_dgus_vp(CONFIG_ADDR, config_cmd, 2);
}

/* 排风：一次下发 [功能 0/1, 档位 0~6, 间隔分钟] 三个字（0x6115~0x6117） */
void Exhaust_On()
{
    uint16_t words[3];
    uint16_t interval_code;

    G_Device_Ctrl.Exhaust.enable = 0;
    read_dgus_vp(OUTWIND_VP + 1, (uint8_t *)&G_Device_Ctrl.Exhaust.target_speed, 1);
    read_dgus_vp(OUTWIND_VP + 2, (uint8_t *)&interval_code, 1);

    words[0] = 1U;                                                    /* 功能开 */
    words[1] = G_Device_Ctrl.Exhaust.target_speed;                    /* 档位 1~6 */
    words[2] = Get_Interval_Run_Min(Type_OutWind, 0U, interval_code); /* 间隔分钟 */
    Send_Cmd_Block(OUTWIND_CMDWORD, words, 3U);
}

// 正常关闭auto_flag=0; 定时间隔关闭auto_flag=1;0更新开关状态  1不更新开关状态
void Exhaust_Off(uint8_t auto_flag)
{
    uint16_t words[1];

    G_Device_Ctrl.Exhaust.enable = 1;

    G_Device_Ctrl.Exhaust.auto_vent_en = auto_flag;
    if (auto_flag == 0)
    {
        /* 总开关关闭：停止自动循环，清运行/间隔状态，避免残留状态导致再次开启时误动作 */
        G_Device_Ctrl.Exhaust.run_status = 0;
        G_Device_Ctrl.Exhaust.running_time_sec = 0;
        G_Device_Ctrl.Exhaust.interval_time_sec = 0;
    }
    G_Device_Ctrl.Exhaust.target_speed = 0;

    /* 只关闭功能位，档位/间隔保留在 STC 侧 */
    words[0] = 0U;
    Send_Cmd_Block(OUTWIND_CMDWORD, words, 1U);
}

/* 雾化：一次下发 [功能 0/1, 运行分钟, 间隔分钟] 三个字（0x6112~0x6114） */
void Humidifier_On()
{
    uint16_t words[3];
    uint16_t run_code;
    uint16_t interval_code;

    // if (G_Device_Ctrl.Humidifier.liquid_status != 2)
    // {
        G_Device_Ctrl.Humidifier.enable = 0;
        read_dgus_vp(MIST_VP + 2, (uint8_t *)&run_code, 1);      /* 运行时长档位 */
        read_dgus_vp(MIST_VP + 1, (uint8_t *)&interval_code, 1); /* 间隔时长档位 */

        words[0] = 1U;
        words[1] = Get_Interval_Run_Min(Type_MIST, 1U, run_code);      /* 运行分钟 */
        words[2] = Get_Interval_Run_Min(Type_MIST, 0U, interval_code); /* 间隔分钟 */
        Send_Cmd_Block(HUMIDIFIER_CMDWORD, words, 3U);
    // }
}

// 正常关闭auto_flag=0; 定时间隔关闭auto_flag=1;0更新开关状态  1不更新开关状态
void Humidifier_Off(uint8_t auto_flag)
{
    uint16_t words[1];

    G_Device_Ctrl.Humidifier.auto_mist_en = auto_flag;
    G_Device_Ctrl.Humidifier.enable = 1;
    if (auto_flag == 0)
    {
        /* 总开关关闭：停止自动循环，清运行/间隔状态 */
        G_Device_Ctrl.Humidifier.run_status = 0;
        G_Device_Ctrl.Humidifier.running_time_s = 0;
        G_Device_Ctrl.Humidifier.interval_time_s = 0;
    }
    /* 只关闭功能位，运行/间隔保留在 STC 侧 */
    words[0] = 0U;
    Send_Cmd_Block(HUMIDIFIER_CMDWORD, words, 1U);
}

/* UVB：一次下发 [功能 0/1, 档位 0~4, 运行时间分钟] 三个字（0x6118~0x611A）
   运行时间来自设置页档位（1=2h 2=4h 3=6h 4=8h），间隔时间由 STC 主控自行计算 */
void UVB_On(uint16_t target_brightness)
{
    uint16_t words[3];
    uint16_t run_min;

    G_Device_Ctrl.UVB.enable = 0;
    G_Device_Ctrl.UVB.target_brightness = target_brightness;
    read_dgus_vp(UVB_VP + 2, (uint8_t *)&G_Device_Ctrl.UVB.running_time_h, 1);

    run_min = Get_Interval_Run_Min(Type_UVB, 1U, G_Device_Ctrl.UVB.running_time_h);

    words[0] = 1U;
    words[1] = target_brightness; /* 档位 1~4 */
    words[2] = run_min;           /* 运行时间(分钟)，间隔由 STC 计算 */
    Send_Cmd_Block(UVB_CMDWORD, words, 3U);
}

// 正常关闭auto_flag=0; 定时间隔关闭auto_flag=1;0更新开关状态  1不更新开关状态
void UVB_Off(uint8_t auto_flag)
{
    uint16_t words[1];

    G_Device_Ctrl.UVB.auto_UVB_en = auto_flag;
    G_Device_Ctrl.UVB.enable = 1;
    G_Device_Ctrl.UVB.target_brightness = 0;
    if (auto_flag == 0)
    {
        /* 总开关关闭：停止自动循环，清运行/间隔状态 */
        G_Device_Ctrl.UVB.run_status = 0;
        G_Device_Ctrl.UVB.running_time_s = 0;
        G_Device_Ctrl.UVB.interval_time_s = 0;
    }
    /* 只关闭功能位，档位/间隔保留在 STC 侧 */
    words[0] = 0U;
    Send_Cmd_Block(UVB_CMDWORD, words, 1U);
}

void Close_All_Dev()
{
    if (G_Device_Ctrl.Exhaust.enable == 1)
    {
        Exhaust_Off(0);
    }

    /* 进风：联动与延时关闭逻辑已移除，关机/消杀前必须显式关闭 */
    if ((G_Device_Ctrl.Inlet_Fan.enable == 1) ||
        (G_Device_Ctrl.Inlet_Fan.target_speed != 0))
    {
        InWind_Off();
    }

    if (G_Device_Ctrl.Heater.enable == 1)
    {
        Heater_Off();
    }

    if (G_Device_Ctrl.Light.enable == 1)
    {
        Light_Off();
    }

    if (G_Device_Ctrl.Humidifier.enable == 1)
    {
        Humidifier_Off(0);
    }

    if (G_Device_Ctrl.UVB.enable == 1)
    {
        UVB_Off(0);
    }
    if (G_Device_Ctrl.Anion.enable == 1)
    {
        Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable, ANION_CMDWORD, 0);
    }
    if (G_Device_Ctrl.Plasma.enable == 1)
    {
        Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable, PLASMA_CMDWORD, 0);
    }
    if (G_Device_Ctrl.Small_Fan.enable == 1)
    {
        // SMALL_FAN_Off();
        Dev_Switch_Ctrl(&G_Device_Ctrl.Small_Fan.enable, SM_FAN_CMDWORD, 0);
    }
}

/* 紫外消杀：一次下发 [功能 0/1, 消杀分钟] 两个字（0x611B~0x611C） */
void UVC_On()
{
    uint16_t words[2];

    memcpy(&G_Back_Device_Ctrl, &G_Device_Ctrl, sizeof(DeviceCtrl));
    Close_All_Dev();

    G_Device_Ctrl.UVC.enable = 0;
    uvc_cmd_target = 1U; /* 本次为开启命令 */
    uvc_cmd_tick = GetSysTick();
    read_dgus_vp(UVC_VP + 1, (uint8_t *)&G_Device_Ctrl.UVC.running_time_h, 1); /* 消杀时长档位 */
    words[0] = 1U;
    words[1] = Get_Interval_Run_Min(Type_UVC, 1U, G_Device_Ctrl.UVC.running_time_h);
    Send_Cmd_Block(UVC_CMDWORD, words, 2U);
}

void UVC_Off()
{
    uint16_t words[1];

    G_Device_Ctrl.UVC.enable = 1;
    uvc_cmd_target = 0U; /* 本次为关闭命令 */
    uvc_cmd_tick = GetSysTick();
    words[0] = 0U;
    Send_Cmd_Block(UVC_CMDWORD, words, 1U);

    if (G_Back_Device_Ctrl.Exhaust.enable == 1)
    {
        Exhaust_On();
    }

    if (G_Back_Device_Ctrl.Heater.enable == 1)
    {
        Heater_On(G_Back_Device_Ctrl.Heater.target_temp);
    }

    if (G_Back_Device_Ctrl.Light.enable == 1)
    {
        Light_On(G_Back_Device_Ctrl.Light.brightness);
    }

    if (G_Back_Device_Ctrl.Humidifier.enable == 1)
    {
        Humidifier_On();
    }

    if (G_Back_Device_Ctrl.UVB.enable == 1)
    {
        UVB_On(G_Back_Device_Ctrl.UVB.brightness);
    }
    if (G_Back_Device_Ctrl.Anion.enable == 1)
    {
        Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable, ANION_CMDWORD, 1);
    }
    if (G_Back_Device_Ctrl.Plasma.enable == 1)
    {
        Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable, PLASMA_CMDWORD, 1);
    }
    if (G_Back_Device_Ctrl.Small_Fan.enable == 1)
    {
        // SMALL_FAN_On();
        Dev_Switch_Ctrl(&G_Device_Ctrl.Small_Fan.enable, SM_FAN_CMDWORD, 1);
    }
}

/* 加热：一次下发 [功能 0/1, 设定温度℃] 两个字（0x6110~0x6111）
   恒温判断由 STC 主控完成，屏端只负责下发开关与目标温度 */
void Heater_On(int16_t target_tmp)
{
    uint16_t words[2];

    /* 保护：温度越界（含从快照/存储取到的 0）时回退到已保存的设定值，避免下发 0℃ */
    if ((target_tmp < 18) || (target_tmp > 35))
    {
        target_tmp = (int16_t)G_Device_Ctrl.Heater.set_temp;
        if ((target_tmp < 18) || (target_tmp > 35))
        {
            target_tmp = 28;
        }
    }

    /* set_temp/target_temp 双字段保持同步，避免上报值与实际下发值不一致 */
    G_Device_Ctrl.Heater.set_temp = (uint16_t)target_tmp;
    G_Device_Ctrl.Heater.target_temp = (uint16_t)target_tmp;

    /* 保护：温湿度与 NTC 双传感器都故障时不开启加热 */
    // if (G_Device_Ctrl.environment.GXHTC3_err_sta != 0 && G_Device_Ctrl.environment.NTC_err_sta != 0)
    // {
    //     Heater_Off();
    //     return;
    // }

    G_Device_Ctrl.Heater.enable = 0;
    words[0] = (uint16_t)target_tmp; /* 0x6111 设定温度(℃) */
    words[1] = 1U;                   /* 0x6110 功能：1=开 */
    Send_Cmd_Block(HEATER_CMDWORD, words, 2U);
}

// 加热自动温控任务已移除，改为纯手动开关，故不再需要 auto_flag
void Heater_Off(void)
{
    uint16_t words[1];

    G_Device_Ctrl.Heater.run_status = 1;
    G_Device_Ctrl.Heater.enable = 1;
    words[0] = (uint16_t)G_Device_Ctrl.Heater.set_temp; /* 0x6111 设定温度(℃) */
    words[1] = 0U;                   /* 0x6110 功能：1=开 */
    Send_Cmd_Block(HEATER_CMDWORD, words, 2U);
}

void InWind_On(uint16_t speed)
{
    G_Device_Ctrl.Inlet_Fan.target_speed = speed;
    G_Device_Ctrl.Inlet_Fan.enable = 0;
    /* 开关/档位共用，两路风机同步 */
    G_Device_Ctrl.Inlet_Fan2.target_speed = speed;
    G_Device_Ctrl.Inlet_Fan2.enable = 0;
    Send_Cmd_Ctrl(INWIND_CMDWORD, (uint8_t)G_Device_Ctrl.Inlet_Fan.target_speed);
    Send_Cmd_Ctrl(INWIND2_CMDWORD, (uint8_t)G_Device_Ctrl.Inlet_Fan.target_speed);
}
void InWind_Off()
{
    G_Device_Ctrl.Inlet_Fan.target_speed = 0;
    G_Device_Ctrl.Inlet_Fan.enable = 1;
    G_Device_Ctrl.Inlet_Fan2.target_speed = 0;
    G_Device_Ctrl.Inlet_Fan2.enable = 1;
    Send_Cmd_Ctrl(INWIND_CMDWORD, (uint8_t)G_Device_Ctrl.Inlet_Fan.target_speed);
    Send_Cmd_Ctrl(INWIND2_CMDWORD, (uint8_t)G_Device_Ctrl.Inlet_Fan.target_speed);
}

void Light_On(uint16_t target_brightness)
{
    G_Device_Ctrl.Light.enable = 0;
    G_Device_Ctrl.Light.target_brightness = target_brightness;
    Send_Cmd_Ctrl(LIGHT_CMDWORD, (uint8_t)target_brightness);
}

void Light_Off()
{
    G_Device_Ctrl.Light.target_brightness = 0;
    G_Device_Ctrl.Light.enable = 1;
    Send_Cmd_Ctrl(LIGHT_CMDWORD, (uint8_t)G_Device_Ctrl.Light.target_brightness);
}


/**
 * @brief 通用设备开关控制
 * @param pEnable 结构体enable成员指针
 * @param cmdWord 设备命令字
 * @param bOn true=开启，false=关闭
 * 等离子、负离子、小风扇、麦克led、摄像头led
 */
void Dev_Switch_Ctrl(uint16_t *pEnable, uint16_t cmdWord, uint8_t bOn)
{
    if (bOn)
    {
        *pEnable = 0;
        Send_Cmd_Ctrl(cmdWord, 1U);
    }
    else
    {
        *pEnable = 1;
        Send_Cmd_Ctrl(cmdWord, 0U);
    }
}

void Dev_Off()
{
}

uint8_t check_passwd_format(uint8_t *u8buf)
{
    uint8_t i;
    for (i = 0; i < PASSWD_BTYELEN; i++)
    {
        if ((u8buf[i] < '0') || (u8buf[i] > '9'))
        {
            if (i < PASSWD_BTYELEN)
            {

                write_dgus_vp(0x535A, "\x00\x02", 1); // 输入4位密码
                G_Queue.showsuccse_time_ms = 1500;
                return 0;
            }
        }
    }
    return 1;
    // if (i >= 4)
    // {
    //     return 1;
    // }
    // else
    // {
    //     write_dgus_vp(0x535A, "\x00\x02", 1); //输入4位密码
    //     G_Queue.showsuccse_time_ms = 1500;
    //     return 0;
    // }
}

uint8_t compare_passwd(uint8_t *buf)
{
    uint8_t ret;

    if(G_Device_Ctrl.Cfg.local_password_enabled == 0U)
    {
        return 1U;
    }
    ret = check_passwd_format(buf);
    if (ret == 1)
    {
        if (0 == memcmp(buf, G_Device_Ctrl.Cfg.passwd, PASSWD_BTYELEN))
        {
            return 1; // 密码正确
        }
        else
        {
            write_dgus_vp(0x535A, "\x00\x03", 1); // 密码错误
            G_Queue.showsuccse_time_ms = 1500;
        }
    }
    return 0;
}

void touch_ctrl(uint16_t keyvalue)
{
    uint16_t u16buf[4];
    u16buf[0] = 0x5AA5;
    u16buf[1] = 0x0004;
    u16buf[2] = 0xFF00 | (keyvalue);
    u16buf[3] = 0x0001;
    write_dgus_vp(0x00D4, (uint8_t *)&u16buf[0], 4);
}

void PageFunction(void)
{

    uint16_t pageid;
    pageid=ReadPageId();

    g_showsta = !g_showsta;
    switch (pageid)
    {
    case 3:
    case 4:

        if (g_showsta)
        {
            write_dgus_vp(0x5380, (uint8_t *)&input_1on, 4);
        }
        else
        {
            write_dgus_vp(0x5380, (uint8_t *)&input_1off, 4);
        }

        break;
    case 15:
        if (g_showsta)
        {
            write_dgus_vp(0x5360, (uint8_t *)&input_1on, 4);
        }
        else
        {
            write_dgus_vp(0x5360, (uint8_t *)&input_1off, 4);
        }
        break;
    case 28:
        if (g_showsta)
        {
            write_dgus_vp(0x5366, (uint8_t *)&input_1on, 4);
        }
        else
        {
            write_dgus_vp(0x5366, (uint8_t *)&input_1off, 4);
        }
        break;
    case 26:
        if (g_showsta)
        {
            if (input_sel == 1)
            {
                write_dgus_vp(PASWD26_VP1, (uint8_t *)&input_1on, 4);
            }
            else if (input_sel == 2)
            {
                write_dgus_vp(PASWD26_VP2, (uint8_t *)&input_2on, 4);
            }
            else if (input_sel == 3)
            {
                write_dgus_vp(PASWD26_VP3, (uint8_t *)&input_3on, 4);
            }
        }
        else
        {
            if (input_sel == 1)
            {
                write_dgus_vp(PASWD26_VP1, (uint8_t *)&input_1off, 4);
            }
            else if (input_sel == 2)
            {
                write_dgus_vp(PASWD26_VP2, (uint8_t *)&input_2off, 4);
            }
            else if (input_sel == 3)
            {
                write_dgus_vp(PASWD26_VP3, (uint8_t *)&input_3off, 4);
            }
        }
        break;
    default:
        break;
    }
}

// Program Size: data=144.0 xdata=5779 const=412 code=15418
void UVC_Ctrl()
{
    if (G_Device_Ctrl.UVC.enable == 1)
    {
    }
}


void Reset_Filter(uint8_t month)
{
    uint16_t report[3];

    if((month < 1U) || (month > 3U))
    {
        return;
    }
    G_Device_Ctrl.Humidifier.filter_remind_month = (uint16_t)month;
    write_dgus_vp(0x5349, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_remind_month, 1);
    ET0 = 0;
    G_Device_Ctrl.Humidifier.hour = G_Device_Ctrl.Humidifier.filter_remind_month * 30 * 24; // n小时后提醒
    G_Device_Ctrl.Humidifier.sec = H_F_TIME_S;
    ET0 = 1;
    G_Device_Ctrl.Humidifier.filter_life_percense = 100U;
    G_Device_Ctrl.Humidifier.filter_need_replace = 0;
    write_dgus_vp(0x5348, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_need_replace, 1);
    report[0] = G_Device_Ctrl.Humidifier.filter_life_percense;
    report[1] = G_Device_Ctrl.Humidifier.filter_need_replace;
    report[2] = G_Device_Ctrl.Humidifier.filter_remind_month;
    write_dgus_vp(T5L_STC_REPORT_FILTER_VP, (uint8_t *)report, 3U);
    ev_pending |= EV_BIT(EV_IDX_FILTER_RESET);   /* 滤芯重置 → filter.reset 事件 */
    Start_Once_SaveData();
}

void key_scanf(void)
{
    uint8_t u8buf[64];
    uint16_t key_value, tmp;
    // int16_t temp;
    read_dgus_vp(0x5300, (uint8_t *)&key_value, 1);
    if (key_value != 0)
    {
        /* 屏保态下 DGUS 可能不执行页面切换，导致"点了没反应"。
           任何按键到来时先退出屏保、恢复背光并清屏保图，保证切页类按键生效 */
        // if ((G_Device_Ctrl.dev_enable != 0) &&
        //     (G_Device_Ctrl.Cfg.off_display_flag != 0U))
        // {
        //     /* 关机态不恢复背光：息屏唤醒由 screen_touch 的 500ms 规则控制 */
        //     u8buf[0] = G_Device_Ctrl.Cfg.ligth_value;
        //     u8buf[1] = G_Device_Ctrl.Cfg.ligth_value;
        //     write_dgus_vp(0x82, (uint8_t *)&u8buf, 1);  // 恢复背光
        //     write_dgus_vp(0x603, "\x00\x00", 1);        // 退出屏保图
        //     G_Device_Ctrl.Cfg.off_display_flag &= 0x0F; // 回到"未进屏保"
        //     G_Device_Ctrl.Cfg.off_display_time_s =
        //         (uint16_t)(G_Device_Ctrl.Cfg.off_display_time_min * 5U * 60U);
        // }

        // Send_Cmd_Ctrl(Exhaust,1,1,3);
        // UartSendData(&Uart2,"\xAA\xFF\n",3);

        switch (key_value)
        {
        case 0x30:
        case 0x31:
        case 0x32:
        case 0x33:
        case 0x34:
        case 0x35:
        case 0x36:
        case 0x37:
        case 0x38:
        case 0x39:

            if (input_sel == 1)
            {
                if (page_cnt1 <= 3)
                {
                    input_1on[page_cnt1] = (uint8_t)key_value;
                    input_1on[page_cnt1 + 1] = 0x7C;
                    input_1on[page_cnt1 + 2] = 0xFF;

                    input_1off[page_cnt1] = (uint8_t)key_value;
                    input_1off[page_cnt1 + 1] = 0xFF;
                    input_1off[page_cnt1 + 2] = 0xFF;
                    page_cnt1++;
                }
            }
            else if (input_sel == 2)
            {
                if (page_cnt2 <= 3)
                {

                    input_2on[page_cnt2] = (uint8_t)key_value;
                    input_2on[page_cnt2 + 1] = 0x7C;
                    input_2on[page_cnt2 + 2] = 0xFF;

                    input_2off[page_cnt2] = (uint8_t)key_value;
                    input_2off[page_cnt2 + 1] = 0xFF;
                    input_2off[page_cnt2 + 2] = 0xFF;
                    page_cnt2++;
                }
            }
            else if (input_sel == 3)
            {
                if (page_cnt3 <= 3)
                {

                    input_3on[page_cnt3] = (uint8_t)key_value;
                    input_3on[page_cnt3 + 1] = 0x7C;
                    input_3on[page_cnt3 + 2] = 0xFF;

                    input_3off[page_cnt3] = (uint8_t)key_value;
                    input_3off[page_cnt3 + 1] = 0xFF;
                    input_3off[page_cnt3 + 2] = 0xFF;
                    page_cnt3++;
                }
            }

            if (g_page_id == 4)
            {
                write_dgus_vp(0x5380, (uint8_t *)&input_1on, 3);
            }
            else if (g_page_id == 15)
            {
                write_dgus_vp(0x5360, (uint8_t *)&input_1on, 3);
            }
            else if (g_page_id == 28)
            {
                write_dgus_vp(0x5366, (uint8_t *)&input_1on, 3);
            }
            else if (g_page_id == 26)
            {
                if (input_sel == 1)
                {
                    write_dgus_vp(PASWD26_VP1, (uint8_t *)&input_1on, 3);
                }
                else if (input_sel == 2)
                {
                    write_dgus_vp(PASWD26_VP2, (uint8_t *)&input_2on, 3);
                }
                else if (input_sel == 3)
                {
                    write_dgus_vp(PASWD26_VP3, (uint8_t *)&input_3on, 3);
                }
            }

            g_showsta = 0;
            break;
        case 0xF2: // 删除

            if (input_sel == 1)
            {
                if (page_cnt1 > 0)
                {
                    page_cnt1--;
                    input_1on[page_cnt1] = 0x7C;
                    input_1on[page_cnt1 + 1] = 0xFF;

                    input_1off[page_cnt1] = 0xFF;
                    input_1off[page_cnt1 + 1] = 0xFF;
                }
            }
            else if (input_sel == 2)
            {
                if (page_cnt2 > 0)
                {
                    page_cnt2--;
                    input_2on[page_cnt2] = 0x7C;
                    input_2on[page_cnt2 + 1] = 0xFF;

                    input_2off[page_cnt2] = 0xFF;
                    input_2off[page_cnt2 + 1] = 0xFF;
                }
            }
            else if (input_sel == 3)
            {
                if (page_cnt3 > 0)
                {
                    page_cnt3--;
                    input_3on[page_cnt3] = 0x7C;
                    input_3on[page_cnt3 + 1] = 0xFF;

                    input_3off[page_cnt3] = 0xFF;
                    input_3off[page_cnt3 + 1] = 0xFF;
                }
            }

            if (g_page_id == 4)
            {
                write_dgus_vp(0x5380, (uint8_t *)&input_1on, 3);
            }
            else if (g_page_id == 15)
            {
                write_dgus_vp(0x5360, (uint8_t *)&input_1on, 3);
            }
            else if (g_page_id == 28)
            {
                write_dgus_vp(0x5366, (uint8_t *)&input_1on, 3);
            }
            else if (g_page_id == 26)
            {
                if (input_sel == 1)
                {
                    write_dgus_vp(PASWD26_VP1, (uint8_t *)&input_1on, 3);
                }
                else if (input_sel == 2)
                {
                    write_dgus_vp(PASWD26_VP2, (uint8_t *)&input_2on, 3);
                }
                else if (input_sel == 3)
                {
                    write_dgus_vp(PASWD26_VP3, (uint8_t *)&input_3on, 3);
                }
            }

            g_showsta = 0;
            break;

        case 0x301:
            // 进入设置-密码
            Set_Input(4, 1);
            SwitchPageById(4);
            break;
        case 0x402: // 取消
            // Clear_Input(4);
            break;
        case 0x403:
            // touch_ctrl(4);
            break;
        case 0x401:
            read_dgus_vp(0x5380, u8buf, 3);
            if (compare_passwd(&u8buf[0]))
            {
                SwitchPageById(5);
            }
            else
            {
                Set_Input(4, 1);
            }
            break;
        case 0x1401:
            // 锁密码-确认
            break;
            //===============================加热start================================//
        case 0x500: // 加热-开关
            // 需要同步检测温度是否到达目标温度
            if (G_Device_Ctrl.Heater.enable == FALSE)
            {
                read_dgus_vp(HEATER_VP + 1, (uint8_t *)&G_Device_Ctrl.Heater.target_temp, 1);
                Heater_On((int16_t)G_Device_Ctrl.Heater.target_temp);
            }
            else
            {
                Heater_Off();
            }
            break;
        case 0x601: // 加热-确定
            read_dgus_vp(HEATER_VP + 1, (uint8_t *)&G_Device_Ctrl.Heater.target_temp, 1);
            Heater_On((int16_t)G_Device_Ctrl.Heater.target_temp);

            break;
        case 0x602: // 加热-取消
            write_dgus_vp(HEATER_VP + 1, (uint8_t *)&G_Device_Ctrl.Heater.set_temp, 1);

            break;
            //===============================加热end================================//
            //===============================雾化start================================//
        case 0x501: // 雾化-开关
            // 读取时间，设置定时间隔
            if (G_Device_Ctrl.Humidifier.enable == 0)
            {
                Humidifier_On();
            }
            else
            {
                Humidifier_Off(0);
            }
            break;
        case 0x701: // 雾化-确定
            Humidifier_On();
            break;
        case 0x702: // 雾化-取消
            write_dgus_vp(MIST_VP + 1, (uint8_t *)&G_Device_Ctrl.Humidifier.interval_time_h, 1);
            write_dgus_vp(MIST_VP + 2, (uint8_t *)&G_Device_Ctrl.Humidifier.running_time_h, 1);
            break;
            //===============================雾化end================================//
            //===============================照明灯start================================//
        case 0x502: // 照明灯-开关
            // 读取档位
            if (G_Device_Ctrl.Light.enable == 0)
            {
                read_dgus_vp(LIGHT_VP + 1, (uint8_t *)&tmp, 1);
                Light_On(tmp);
            }
            else if (G_Device_Ctrl.Light.enable == 1)
            {
                // G_Device_Ctrl.Light.target_brightness = 0;
                Light_Off();
            }
            break;
        case 0x801: // 照明灯-确定
            // 只执行打开操作
            read_dgus_vp(LIGHT_VP + 1, (uint8_t *)&G_Device_Ctrl.Light.target_brightness, 1);
            Light_On(G_Device_Ctrl.Light.target_brightness);
            break;
        case 0x802: // 照明灯-取消
            write_dgus_vp(LIGHT_VP + 1, (uint8_t *)&G_Device_Ctrl.Light.brightness, 1);
            break;
            //===============================照明灯end================================//
            //===============================排风start================================//
        case 0x503: // 排风-开关
            // 读取档位，设置定时间隔
            if (G_Device_Ctrl.Exhaust.enable == 0)
            {
                Exhaust_On();
            }
            else
            {
                Exhaust_Off(0);
            }
            break;
        case 0x901: // 排风-确定
            // 只执行打开操作
            Exhaust_On();
            break;
        case 0x902: // 排风-取消
            write_dgus_vp(OUTWIND_VP + 1, (uint8_t *)&G_Device_Ctrl.Exhaust.speed, 1);
            write_dgus_vp(OUTWIND_VP + 2, (uint8_t *)&G_Device_Ctrl.Exhaust.interval_time_h, 1);
            break;
            //===============================排风end================================//
            //===============================负离子 start================================//

        case 0x504: // 负离子开关
            if (G_Device_Ctrl.Anion.enable == 0U)
            {
                // Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable,ANION_CMDWORD,1);
                Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable, ANION_CMDWORD, 1);
            }
            else
            {
                // Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable,ANION_CMDWORD,0);
                Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable, ANION_CMDWORD, 0);
            }
            break;
            //===============================负离子 end================================//

            //===============================UVB Start================================//
        case 0x505: // UVB-开关
            // 读取档位，设置定时间隔
            if (G_Device_Ctrl.UVB.enable == FALSE)
            {
                read_dgus_vp(UVB_VP + 1, (uint8_t *)&tmp, 1);
                UVB_On(tmp);
            }
            else
            {
                UVB_Off(0);
            }
            break;
        case 0x1001: // UVB-确定
            // 只执行打开操作
            read_dgus_vp(UVB_VP + 1, (uint8_t *)&tmp, 1);
            UVB_On(tmp);
            break;
        case 0x1002: // UVB-取消
            write_dgus_vp(UVB_VP + 1, (uint8_t *)&G_Device_Ctrl.UVB.brightness, 1);
            write_dgus_vp(UVB_VP + 2, (uint8_t *)&G_Device_Ctrl.UVB.running_time_h, 1);
            break;
            //===============================UVB End================================//
            //===============================等离子 start================================//
        case 0x506: // 等离子开关
            if (G_Device_Ctrl.Plasma.enable == 0U)
            {
                // Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable,PLASMA_CMDWORD,1);
                Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable, PLASMA_CMDWORD, 1);
            }
            else
            {
                // Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable,PLASMA_CMDWORD,0);
                Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable, PLASMA_CMDWORD, 0);
            }
            break;
            //===============================等离子 end================================//
            //===============================紫外消杀 start================================//
        case 0x507:

            SwitchPageById(11);
            break;
        case 0x1101: // 紫外消杀-进入设置页
            SwitchPageById(12);
            break;
        case 0x1503:
            break;

        case 0x1201: // 紫外消杀-确认

            Set_Input(15, 1);
            SwitchPageById(15);
            break;
        case 0x1202: // 紫外消杀-取消
            // Clear_Input();

            write_dgus_vp(UVC_VP + 1, (uint8_t *)&G_Device_Ctrl.UVC.running_time_h, 1);
            break;
        case 0x1301: // 紫外消杀运行中-中途取消
            if (G_Device_Ctrl.UVC.enable == 1U)
            {
                if (G_Device_Ctrl.UVC.lock_enable == 1U)
                {
                    /* 仍闭锁：先弹"断锁"提示，等用户断锁后再关紫外 */
                    ShowPopupPageById(45U, sysPOPUP_TOUCH_OVERLAY); // 弹窗断锁
                    G_Device_Ctrl.UVC.remind_flag = 2;
                }
                else
                {
                    uvc_back_setup_pending = 1U;
                    UVC_Off();
                }
            }
            break;
        case 0x1501: // 紫外消杀-密码确认
                     // 密码比对
            read_dgus_vp(0x5360, u8buf, 3);
            if (compare_passwd(u8buf))
            {
                if (G_Device_Ctrl.UVC.lock_enable == 1)
                {
                    // 锁已使能，密码通过后直接开启紫外
                    UVC_On();
                }
                else
                {
                    // 锁未使能，弹"闭锁"提示等用户上锁
                    ShowPopupPageById(44U, sysPOPUP_TOUCH_OVERLAY); // 弹窗闭锁
                    G_Device_Ctrl.UVC.remind_flag = 1;
                }
            }
            else
            {
                Set_Input(15, 1);
            }

            break;
        case 0x4401: // 取消闭锁提示，不开启紫外
            if (G_Device_Ctrl.UVC.remind_flag != 0U)
            {
                G_Device_Ctrl.UVC.remind_flag = 0;  // 清提示标志，避免锁检测/屏保唤醒再次弹出
                ClosePopupPage(); // 关弹窗
            }
            if (G_Device_Ctrl.UVC.enable == 0U)
            {
                SwitchPageById(5); // 紫外未运行 → 回设置页
            }
            /* 紫外仍在运行时只关提示，等锁状态驱动关闭流程 */
            break;
            //===============================紫外消杀 end================================//
            //===============================滤芯 start================================//
        case 0x508:

            SwitchPageById(34);
            break;
        case 0x3403:
            // 暂时忽略
            if (G_Device_Ctrl.Humidifier.filter_need_replace == 1)
            {
                ET0 = 0;
                G_Device_Ctrl.Humidifier.hour = 24; // 24小时后提醒
                G_Device_Ctrl.Humidifier.sec = H_F_TIME_S;
                ET0 = 1;
                G_Device_Ctrl.Humidifier.filter_need_replace = 0;
                write_dgus_vp(0x5348, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_need_replace, 1);
                ev_pending |= EV_BIT(EV_IDX_FILTER_RESET);   /* 滤芯重置 → filter.reset 事件 */
                Start_Once_SaveData();
            }
            break;
        case 0x3404:
            // 立即更新
            if (G_Device_Ctrl.Humidifier.filter_need_replace == 1)
            {
                Reset_Filter((uint8_t)G_Device_Ctrl.Humidifier.filter_remind_month);
            }

            break;
        case 0x3402:
            // 取消
            write_dgus_vp(0x5349, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_remind_month, 1);
            break;
        case 0x3401:
            // 滤芯设定
            read_dgus_vp(0x5349, (uint8_t *)&tmp, 1);
            if ((tmp >= 1U) && (tmp <= 3U) &&
                (G_Device_Ctrl.Humidifier.filter_remind_month != tmp))
            {
                Reset_Filter((uint8_t)tmp);
            }
            break;
            //===============================滤芯 end================================//
        case 0x2101: // 21页-确认
            read_dgus_vp(0x5126, (uint8_t *)&G_Device_Ctrl.Cfg.temp_uint, 1);
            Set_Sys_Temperature_Unit(G_Device_Ctrl.Cfg.temp_uint);
            break;
        case 0x2102: // 21页-取消
            write_dgus_vp(0x5126, (uint8_t *)&G_Device_Ctrl.Cfg.temp_uint, 1);
            break;
        case 0x2201: // 22页-显示-确认
            read_dgus_vp(LIGHT_ADD_SUB_VP, (uint8_t *)&tmp, 1);
            u8buf[0] = (uint8_t)(tmp);
            u8buf[1] = (uint8_t)(tmp);
            write_dgus_vp(0x82, (uint8_t *)&u8buf, 1);

            read_dgus_vp(SCREEN_MIN_VP, (uint8_t *)&G_Device_Ctrl.Cfg.off_display_time_min, 1);
            read_dgus_vp(SCREEN_SAVESTA_VP, (uint8_t *)&G_Device_Ctrl.Cfg.screen_mode, 1);
            G_Device_Ctrl.Cfg.off_display_flag = (uint8_t)G_Device_Ctrl.Cfg.screen_mode & 0x0F;

            /* 确认后必须按新设置重开倒计时：否则沿用旧值（旧值为 0 时永不触发，
               改了时间档位也不生效）。
               screen_mode: 1=屏保 2=息屏 3=常亮；常亮及非法值不启动计时。
               计时长度 = 档位 × 5 分钟（档位单位为 5 分钟） */
            if ((G_Device_Ctrl.Cfg.off_display_flag == 0x01) ||
                (G_Device_Ctrl.Cfg.off_display_flag == 0x02))
            {
                G_Device_Ctrl.Cfg.off_display_time_s =
                    SCRSAVE_ENTRY_S(G_Device_Ctrl.Cfg.off_display_time_min);
            }
            else
            {
                G_Device_Ctrl.Cfg.off_display_time_s = 0;
            }
            Start_Once_SaveData();
            break;
        case 0x2202: // 22页-显示-取消
            read_dgus_vp(0x82, (uint8_t *)&u8buf, 1);

            write_dgus_vp(SCREEN_MIN_VP, (uint8_t *)&G_Device_Ctrl.Cfg.off_display_time_min, 1);
            write_dgus_vp(SCREEN_SAVESTA_VP, (uint8_t *)&G_Device_Ctrl.Cfg.screen_mode, 1);
            break;
        case 0x2004:
            Set_Input(26, 3);
            Set_Input(26, 2);
            Set_Input(26, 1);
            break;
        case 0x2003: // 进入系统版本号界面
#if v851PROTOCOL_ENABLED
            (void)V851ProtocolRequestVersion();
#endif
            break;
        case 0x26A1:
            Set_Input(26, 1);
            // input_sel=1;
            break;
        case 0x26A2:
            Set_Input(26, 2);
            // input_sel=2;
            break;
        case 0x26A3:
            Set_Input(26, 3);
            // input_sel=3;
            break;
        case 0x26A4:
            // 密码设置确认
            if (input_sel == 1)
            {
                Set_Input(26, 2);
                // input_sel=2;
                break;
            }
            else if (input_sel == 2)
            {
                Set_Input(26, 3);
                // input_sel=3;
                break;
            }
            else
            {
            }
        case 0x2601:
            /* 旧密码 / 新密码 / 确认密码分别位于 0x5370、0x5375、0x537A */
            read_dgus_vp(PASWD26_VP1, &u8buf[0], 14);

            if (Set_Sys_Password(&u8buf[0], &u8buf[10], &u8buf[20]) == 0U)
            {
                SwitchPageById(20);   /* 修改成功 → 返回设置页 */
            }

            Set_Input(26, 3);
            Set_Input(26, 2);
            Set_Input(26, 1);
            break;
        // case 0x26A1:
        // case 0x26A2:
        // case 0x26A3:
        //     tmp = key_value - 0x26A0;
        //     write_dgus_vp(PASWD26_VP1 + ((tmp - 1) * 3), "\xFF\xFF", 1);
        //     touch_ctrl(tmp);
        // break;
        case 0x2006:

            Set_Input(28, 1);
            SwitchPageById(28);
            break;
        case 0x2801:
            read_dgus_vp(0x5366, u8buf, 3);
            if (compare_passwd(u8buf))
            {
#if v851PROTOCOL_ENABLED
                V851ProtocolRequestFactoryReset();
#endif
                t5l_factory_reset_pending = 1U;
                write_dgus_vp(0x535F,"\x00\x00",1);
                write_dgus_vp(0x04B0,"\x00\x00",1);
                write_dgus_vp(0x04C0,"\x00\x00",1);
                SwitchPageById(29);
            }
            else
            {
                Set_Input(28, 1);
            }
            break;
        case 0x2802:
            SwitchPageById(20);
            break;
        case 0x2803:
            touch_ctrl(6);
            break;
        case 0x3001:
            read_dgus_vp(VOLUME_ADD_SUB_VP, (uint8_t *)&G_Device_Ctrl.Cfg.volume, 1);
            Start_Once_SaveData();
            break;
        case 0x3002:
            write_dgus_vp(VOLUME_ADD_SUB_VP, (uint8_t *)&G_Device_Ctrl.Cfg.volume, 1);
            tmp = G_Device_Ctrl.Cfg.volume * 3.6;
            write_dgus_vp(VOLUME_NEEDLE_VP, (uint8_t *)&tmp, 1); // 指针
            break;
#if v851PROTOCOL_ENABLED
        case 0x30A1:
            V851ProtocolRequestFactoryReport();
            G_Device_Ctrl.Cfg.popuppage_sta=2;

            if(G_Device_Ctrl.Cfg.bound){
                ShowPopupPageById(53U, sysPOPUP_TOUCH_OVERLAY); 
            }else{
                ShowPopupPageById(52U, sysPOPUP_TOUCH_OVERLAY); // 弹出二维码未绑定界面（52 页）
            }
            break;
        
            case 0x30A2:
                V851ProtocolRequestFactoryReport();
                break;    
#endif
        case 0x3101:
            break;
        case 0x3102:
            break;
        case 0x3201:
            // 语言-确认
            read_dgus_vp(0x535B, (uint8_t *)&key_value, 1);
            Set_Sys_Language(key_value);
        
            break;
        case 0x200A:
            // 关机
            Close_All_Dev();
            G_Device_Ctrl.dev_enable = 0;
            /* 息屏延后到松手：关机先只关设备，等 screen_touch 收到
               抬起事件后才写 0x82={0,0} 息屏（DGUS 无硬件自动亮屏，
               亮屏由软件按 500ms 唤醒规则控制） */
            dev_off_pending = 1;
            dev_off_tick = GetSysTick();
            // delay_ms(50);
            break;

        case 0x2301:
            /* Wait for V851 permission before entering the upgrade flow. */
#if v851PROTOCOL_ENABLED
            (void)V851ProtocolRequestUpgrade();
#endif
            break;
        case 0x2502:
#if v851PROTOCOL_ENABLED
            V851ProtocolCancelUpgrade();
#endif
            break;
        case 0x5200:
            ClosePopupPage();
            G_Device_Ctrl.Cfg.popuppage_sta=0;
        break;
        case 0x5201:
            ClosePopupPage();
            SwitchPageById(41);
            write_dgus_vp(0x600,"\xAA\x09",1);
            G_Device_Ctrl.Cfg.popuppage_sta=0;
        break;
        case 0x5300:
             write_dgus_vp(0x535F,"\x00\x00",1);
            write_dgus_vp(0x04B0,"\x00\x00",1);
            write_dgus_vp(0x04C0,"\x00\x00",1);
            G_Device_Ctrl.Cfg.popuppage_sta=1;
            
            if(G_Device_Ctrl.Cfg.wifi_sta){
                ShowPopupPageById(55U, sysPOPUP_TOUCH_OVERLAY); 
            }else{
                ShowPopupPageById(54U, sysPOPUP_TOUCH_OVERLAY); // 弹出二维码未绑定界面（52 页）
            }
        break;
     
        default:
            break;
        }
        key_value = 0;
        write_dgus_vp(0x5300, (uint8_t *)&key_value, 1);
    }
}


void Updata_Popupage()
{
    switch (G_Device_Ctrl.Cfg.popuppage_sta)
    {
    case 1:
       if(G_Device_Ctrl.Cfg.wifi_sta){
                ShowPopupPageById(55U, sysPOPUP_TOUCH_OVERLAY); 
            }else{
                ShowPopupPageById(54U, sysPOPUP_TOUCH_OVERLAY); 
            }
        break;
    case 2:
       if(G_Device_Ctrl.Cfg.bound){
                ShowPopupPageById(53U, sysPOPUP_TOUCH_OVERLAY); 
            }else{
                ShowPopupPageById(52U, sysPOPUP_TOUCH_OVERLAY); 
            }
        break;
    default:
        break;
    }
}

/*
brightness 0-100%
*/
void Set_Screen_Param(uint16_t brightness)
{
    uint16_t tmp;
    uint8_t u8buf[2];
    if(brightness > 100U)
    {
        return;
    }
    G_Device_Ctrl.Cfg.ligth_value = (uint8_t)brightness;
    write_dgus_vp(LIGHT_ADD_SUB_VP, (uint8_t *)&brightness, 1); //%
    // 系统显示亮度范围20-100
    tmp = (uint16_t)G_Device_Ctrl.Cfg.ligth_value;

    u8buf[0] = (uint8_t)tmp;
    u8buf[1] = (uint8_t)tmp;
    write_dgus_vp(0x82, (uint8_t *)&u8buf, 1); // 真实亮度

    tmp = (brightness > 20U) ? (brightness - 20U) * 9U / 2U : 0U;
    write_dgus_vp(LIGHT_NEEDLE_VP, (uint8_t *)&tmp, 1);         // 指针
    Start_Once_SaveData();
}

/* Brightness 0..100; timeout 5/10/15 min; mode 1=saver, 2=standby, 3=always on. */
void Set_Sys_Display(uint8_t brightness_percent,uint8_t screen_timeout_minutes,uint8_t screen_mode)
{
    if((brightness_percent > 100U) ||
       ((screen_timeout_minutes != 5U) && (screen_timeout_minutes != 10U) &&
        (screen_timeout_minutes != 15U)) ||
       (screen_mode < 1U) || (screen_mode > 3U))
    {
        return;
    }
    G_Device_Ctrl.Cfg.off_display_time_min=(uint16_t)screen_timeout_minutes/5;
    write_dgus_vp(SCREEN_MIN_VP, (uint8_t *)&G_Device_Ctrl.Cfg.off_display_time_min, 1);
    G_Device_Ctrl.Cfg.off_display_time_s = (screen_mode == 3U) ? 0U :
        SCRSAVE_ENTRY_S(G_Device_Ctrl.Cfg.off_display_time_min);

    if((G_Device_Ctrl.Cfg.off_display_flag & 0x10U) != 0U)
    {
        ClosePopupPage();
    }
    G_Device_Ctrl.Cfg.off_display_flag = screen_mode;
    G_Device_Ctrl.Cfg.screen_mode=(uint16_t)screen_mode;
    write_dgus_vp(SCREEN_SAVESTA_VP, (uint8_t *)&G_Device_Ctrl.Cfg.screen_mode, 1);        

    Set_Screen_Param((uint16_t)brightness_percent);
}



void Set_Sys_Volume(uint8_t volume)
{
    uint16_t needle;
    if(volume<=100U){
        G_Device_Ctrl.Cfg.volume=(uint16_t)volume;
        write_dgus_vp(VOLUME_ADD_SUB_VP, (uint8_t *)&G_Device_Ctrl.Cfg.volume, 1); 
        needle = (uint16_t)volume * 18U / 5U;
        write_dgus_vp(VOLUME_NEEDLE_VP, (uint8_t *)&needle, 1);
        Start_Once_SaveData();
    }
}

void Set_Sys_Local_Password_Enabled(uint8_t enabled)
{
    if(enabled <= 1U)
    {
        G_Device_Ctrl.Cfg.local_password_enabled = enabled;
        Start_Once_SaveData();
    }
}

/*================ 修改系统密码 ================
  入参：old_passwd 旧密码 / new_passwd 新密码 / confirm_passwd 确认密码
        长度默认都是 PASSWD_BTYELEN(4) 字节。必须是 ASCII '0'~'9'
  返回： 0 = 修改成功（已写 flash 保存）
        1 = 旧密码不正确
        2 = 格式不合法（含非数字字符，或两次新密码不一致）
  说明：本函数不做任何界面提示（不写 0x535A），提示由调用方自行决定 */
uint8_t Set_Sys_Password(uint8_t* old_passwd,uint8_t* new_passwd,uint8_t* confirm_passwd)
{
    uint8_t i;

    if ((old_passwd == NULL) || (new_passwd == NULL) || (confirm_passwd == NULL))
    {
        return 2U;
    }

    /* 三组都必须满足 4 位数字格式（本地校验，不调用会弹提示的 check_passwd_format） */
    for (i = 0U; i < PASSWD_BTYELEN; i++)
    {
        if (((old_passwd[i] < '0') || (old_passwd[i] > '9')) ||
            ((new_passwd[i] < '0') || (new_passwd[i] > '9')) ||
            ((confirm_passwd[i] < '0') || (confirm_passwd[i] > '9')))
        {
            return 2U;
        }
    }

    /* 旧密码校验 */
    if (memcmp(old_passwd, G_Device_Ctrl.Cfg.passwd, PASSWD_BTYELEN) != 0)
    {
        return 1U;
    }

    /* 新密码两次输入必须一致 */
    if (memcmp(new_passwd, confirm_passwd, PASSWD_BTYELEN) != 0)
    {
        return 2U;
    }

    memcpy(G_Device_Ctrl.Cfg.passwd, new_passwd, PASSWD_BTYELEN);
    Start_Once_SaveData();                      /* 掉电保存 */
#if v851PROTOCOL_ENABLED
    /* Password bytes are local; notify V851 even when the enable flag is unchanged. */
    V851ProtocolRequestSettingsReport();
#endif
    return 0U;
}


void SysCfg_Init()
{

    Flash_DataInit();
    // sys_config(0, 0);

    Set_Screen_Param((uint16_t)G_Device_Ctrl.Cfg.ligth_value);

    // 息屏or屏保：1=屏保 2=息屏 3=常亮
    G_Device_Ctrl.Cfg.off_display_flag = (uint8_t)G_Device_Ctrl.Cfg.screen_mode & 0x0F;
    // 读取时间
    read_dgus_vp(SCREEN_MIN_VP, (uint8_t *)&G_Device_Ctrl.Cfg.off_display_time_min, 1);
    /* 常亮(3)/非法值不启动计时；屏保(1)/息屏(2) 按设置延时进入 */
    if ((G_Device_Ctrl.Cfg.off_display_flag == 0x01) ||
        (G_Device_Ctrl.Cfg.off_display_flag == 0x02))
    {
        G_Device_Ctrl.Cfg.off_display_time_s =
            SCRSAVE_ENTRY_S(G_Device_Ctrl.Cfg.off_display_time_min);
    }
    else
    {
        G_Device_Ctrl.Cfg.off_display_time_s = 0U;
    }

    // SwitchPageById(3);
}

// 判断屏幕是否被触摸
#define SCREEN_TOUCH_ADDR 0x0016

uint8_t screen_touch(void)
{
    uint8_t rewrite[2];
    uint16_t touch_data[3];
    uint8_t touch_sta;

    rewrite[0] = 0x00;

    read_dgus_vp(SCREEN_TOUCH_ADDR, (uint8_t *)touch_data, 3);
    if ((touch_data[0] >> 8) == 0x5A)
    {
        touch_sta = (uint8_t)(touch_data[0] & 0xFF);

        /* 关机态触摸处理（0x82 写 {0,0} 无硬件自动亮屏，全靠这里控制） */
        if (G_Device_Ctrl.dev_enable == 0)
        {
            uint8_t bl[2];

            rewrite[1] = touch_sta;
            write_dgus_vp(SCREEN_TOUCH_ADDR, (uint8_t *)rewrite, 1);

            /* 等待松手：抬起（或兜底超时）后才真正息屏。
               此阶段吞掉所有触摸事件——关机按键的抬起不能触发开机 */
            if (dev_off_pending != 0U)
            {
                if (((touch_sta & 0x02) != 0U) ||
                    ((uint32_t)(GetSysTick() - dev_off_tick) > DEV_OFF_PENDING_MAX_MS))
                {
                    uint8_t u8b[2];
                    u8b[0] = 0;
                    u8b[1] = 0;
                    write_dgus_vp(0x82, (uint8_t *)&u8b, 1);  /* 息屏 */
                    /* 叠加第 0 页盖住画面（0xE8：0x5A01 启动 + 页号），
                       与自动息屏分支保持一致；唤醒时再关闭叠加 */
                    ShowPopupPageById(0U, sysPOPUP_TOUCH_OVERLAY);
                    SwitchPageById(3);
                    dev_off_pending = 0U;
                    dev_off_tick = GetSysTick();
                    /* 抬手触发：手指已离开，下一次按下直接唤醒；
                       超时触发：手指可能仍按着，先等一次抬手再响应 */
                    dev_off_wait_rel = ((touch_sta & 0x02) != 0U) ? 0U : 1U;
                }
                return 0;
            }

            /* 已息屏：唤醒处理（不再设屏蔽期，息屏后立马触摸也能亮） */
            if (dev_off_wait_rel != 0U)
            {
                if ((touch_sta & 0x02) != 0U)   /* 超时息屏后先等这一次抬手 */
                {
                    dev_off_wait_rel = 0U;
                }
                return 0;
            }

            bl[0] = G_Device_Ctrl.Cfg.ligth_value;
            bl[1] = G_Device_Ctrl.Cfg.ligth_value;

            if ((touch_sta & 0x01) != 0U)       /* 按下 / 按住：关叠加 + 恢复背光 */
            {
                ClosePopupPage();   /* 关闭第 0 页叠加 */
                write_dgus_vp(0x82, (uint8_t *)&bl, 1);
            }

            if ((touch_sta & 0x02) != 0U)       /* 抬起：开机，并再补一次背光 */
            {
                ClosePopupPage();   /* 兜底再关一次叠加 */
                write_dgus_vp(0x82, (uint8_t *)&bl, 1);
                G_Device_Ctrl.dev_enable = 1;
            }

            return 1;   /* 关机态已处理完，跳过下面通用抬起逻辑 */
        }

        rewrite[1] = touch_sta;
        write_dgus_vp(SCREEN_TOUCH_ADDR, (uint8_t *)rewrite, 1);

        /* 按下(1)/抬起(2)/按压中(3) 任一状态都算"有触摸"，用于立即退出屏保 */
        if ((touch_sta & 0x03) != 0U)
        {
            return 1;
        }
    }
    return 0;
}

void Sys_Cfg(void)
{
    static uint16_t volume;
    // static uint16_t last_page;
    static uint8_t page_chage = 0;
    uint8_t u8buf[8];
    uint16_t tmp1, tmp2;

    if (screen_touch())
    {
        /* 只要屏幕被触摸就退出屏保：重置计时、恢复背光、退出屏保图、清屏保标志。
           不依赖是否产生键值，避免屏保态下按键"点了没反应" */
        G_Device_Ctrl.Cfg.off_display_time_s = (G_Device_Ctrl.Cfg.off_display_time_min * 300);
// G_Device_Ctrl.Cfg.off_display_time_s=10;
        /* 只有"已进入屏保/息屏"（bit4=1）才需要退出并恢复；只是配置了
           屏保/息屏（0x01/0x02）时不能每次触摸都重写 0x82/0x603/0xE8 */
        if ((G_Device_Ctrl.dev_enable != 0) &&
            ((G_Device_Ctrl.Cfg.off_display_flag & 0x10U) != 0U))
        {
            /* 关机态不在此恢复背光：息屏唤醒由 screen_touch 的 500ms 规则控制 */
            page_chage = 0;
            G_Device_Ctrl.Cfg.off_display_flag &= 0X0F;   /* 清 bit4，保留低 4 位选择 */

            u8buf[0] = G_Device_Ctrl.Cfg.ligth_value;
            u8buf[1] = G_Device_Ctrl.Cfg.ligth_value;
            write_dgus_vp(0x82, (uint8_t *)&u8buf, 1); // 恢复背光
            write_dgus_vp(0x603, "\x00\x00", 1);       // 退出屏保图，回到正常页面

            /* 同步恢复紫外锁提示弹窗，避免弹窗状态残留 */
            if (G_Device_Ctrl.UVC.remind_flag == 1)
            {
                ShowPopupPageById(44U, sysPOPUP_TOUCH_OVERLAY);
            }
            else if (G_Device_Ctrl.UVC.remind_flag == 2)
            {
                ShowPopupPageById(45U, sysPOPUP_TOUCH_OVERLAY);
            }
            else
            {
                ClosePopupPage();
            }
        }

        // 49页为首次初始化确认页：不自动跳主页，等待用户按键确认(key_scanf里处理)
        if (G_Device_Ctrl.dev_enable == 1)
        {
            read_dgus_vp(0x14, (uint8_t *)&tmp1, 1);
            if (tmp1 != 49 && tmp1 != 48)
            {
                SwitchPageById(3);
                G_Device_Ctrl.dev_enable = 2;
            }
        }
    }

    if (G_Device_Ctrl.dev_enable == 0)
        return;

    // 读取系统亮度
    // 触摸屏背光待机设置：
    //  D3=开启亮度，0x00-0x64；背光待机控制关闭时，D3为软件亮度调节接口。
    //  D2=关闭亮度0x00-0x64；
    //  D1:0=开启时间/10mS。
    read_dgus_vp(LIGHT_ADD_SUB_VP, (uint8_t *)&tmp1, 1);
    if (tmp1 != (uint16_t)G_Device_Ctrl.Cfg.ligth_value)
    {
        Set_Screen_Param(tmp1);
    }

    // volume
    read_dgus_vp(VOLUME_ADD_SUB_VP, (uint8_t *)&tmp1, 1);
    if (tmp1 != volume)
    {
        volume = tmp1;
        tmp2 = tmp1 * 3.6;
        write_dgus_vp(VOLUME_NEEDLE_VP, (uint8_t *)&tmp2, 1); // 指针
    }
    //
    /* ---- 屏保/息屏动作（状态推进在 Dev_Time_Check 中完成） ----
       page_chage 记录"当前已执行到哪一步"：0=正常 1=屏保图1 2=屏保图2 3=已息屏 */
    if ((G_Device_Ctrl.Cfg.off_display_flag == 0x11) ||
        (G_Device_Ctrl.Cfg.off_display_flag == 0x31))
    {
        uint8_t img = (G_Device_Ctrl.Cfg.off_display_flag == 0x11) ? 1U : 2U;

        if (page_chage != img)     /* 只在切换时写，避免每 1ms 重复写 DGUS */
        {
            page_chage = img;
            if (img == 1U)
            {
                ShowPopupPageById(1U, sysPOPUP_TOUCH_OVERLAY);   /* 首次进入屏保的提示 */
                write_dgus_vp(0x603, "\x00\x01", 1);          /* 屏保图1 */
            }
            else
            {
                write_dgus_vp(0x603, "\x00\x02", 1);          /* 屏保图2 */
            }
        }
    }
    else if (G_Device_Ctrl.Cfg.off_display_flag == 0x12)
    {
        if (page_chage != 3U)
        {
            page_chage = 3U;
            /* 息屏：低字节 0 = 关背光，高字节保留恢复亮度 */
            u8buf[0] = 0;
            u8buf[1] = 0;
            write_dgus_vp(0x82, (uint8_t *)&u8buf, 1);
            ShowPopupPageById(0U, sysPOPUP_TOUCH_OVERLAY);
            // write_dgus_vp(0x603,"\x00\x00",1);
        }
    }
    else
    {
        page_chage = 0;
    }
}

// 放入秒中断
void Dev_Time_Check()
{
    if (G_Device_Ctrl.Humidifier.sec)
    {
        G_Device_Ctrl.Humidifier.sec--;
        if (G_Device_Ctrl.Humidifier.sec == 0)
        {
            /* hour 减到 0 后继续递减会回绕成 65535，滤芯计时变 7 年+；
               减到 0 就停并置更换标志 */
            if (G_Device_Ctrl.Humidifier.hour != 0U)
            {
                G_Device_Ctrl.Humidifier.hour--;
            }
            G_Device_Ctrl.Humidifier.sec = H_F_TIME_S;
            Start_Once_SaveData();
            if (G_Device_Ctrl.Humidifier.hour == 0)
            {
                G_Device_Ctrl.Humidifier.filter_need_replace = 1;
            }
        }
    }

    /* 紫外(UVC)到时自动关闭计时已移除：消杀由用户手动关闭 */

    if (G_Device_Ctrl.Cfg.save_interval_times)
    {
        G_Device_Ctrl.Cfg.save_interval_times--;
    }

    // 显示：到点后按"低 4 位选择"推进状态；屏保进入后固定每 5 分钟切一张图
    if (G_Device_Ctrl.Cfg.off_display_time_s)
    {
        G_Device_Ctrl.Cfg.off_display_time_s--;
        if (G_Device_Ctrl.Cfg.off_display_time_s == 0U)
        {
            switch (G_Device_Ctrl.Cfg.off_display_flag)
            {
            case 0x01:   /* 屏保：进入并显示图 1 */
                G_Device_Ctrl.Cfg.off_display_flag = 0x11;
                G_Device_Ctrl.Cfg.off_display_time_s = SCRSAVE_SWITCH_S;
                break;

            case 0x11:   /* 屏保：图1 → 图2 */
                G_Device_Ctrl.Cfg.off_display_flag = 0x31;
                G_Device_Ctrl.Cfg.off_display_time_s = SCRSAVE_SWITCH_S;
                break;

            case 0x31:   /* 屏保：图2 → 图1 */
                G_Device_Ctrl.Cfg.off_display_flag = 0x11;
                G_Device_Ctrl.Cfg.off_display_time_s = SCRSAVE_SWITCH_S;
                break;

            case 0x02:   /* 息屏：关背光，等触摸唤醒 */
                G_Device_Ctrl.Cfg.off_display_flag = 0x12;
                break;

            default:     /* 常亮/非法值：不动作 */
                break;
            }
        }
    }

    /* 排风/雾化/UVB 运行间隔计时、进风延时关闭等任务已移除：计时由 STC 主控完成 */
}

void Dev_Aotu_Procese()
{

    /* 屏端已不再承担任何定时/联动任务（计时统一由 STC 主控完成）：
       - 排风/雾化/UVB 的运行与间隔自动轮换
       - 紫外(UVC) 到时自动关闭
       - 进风的加热强风联动、离子小风联动、加热关闭后 5 秒延时关风
       屏端只保留各设备的开关接口：InWind_On()/InWind_Off() 及 DGUS 开关 VP。 */
}

/*================ STC 版本显示 ================
  0x53B0 文本控件，格式 "STC:V<主版本>.<次版本>"。
  版本字按"高字节.低字节"解析，两段都用十进制显示：
    0x010A → 主 1、次 10  → "STC:V1.10"
    0x0100 → 主 1、次 0   → "STC:V1.0"
    0x000A → 主 0、次 10  → "STC:V0.10"
  数据来源：STC 上报区 0x6023（协议表"STC版本号"）。 */
#define STC_VERSION_VP 0x53B0U
#define STC_VERSION_REPORT_INDEX 0x23U

static uint16_t stc_version_last = 0xFFFFU;

static void StcVersionShow(uint16_t version)
{
    uint8_t text[16]; /* 控件为 16 字节（8 字）宽 */
    uint8_t major;
    uint8_t minor;
    uint8_t n = 0U;

    major = (uint8_t)(version >> 8);      /* 高字节：主版本 0~255 */
    minor = (uint8_t)(version & 0x00FFU); /* 低字节：次版本 0~255 */

    memset(text, 0, sizeof(text)); /* 不足部分补 0，清掉控件里的旧字符 */
    text[n++] = 'S';
    text[n++] = 'T';
    text[n++] = 'C';
    text[n++] = ':';
    text[n++] = 'V';

    /* 主版本：十进制 1~3 位 */
    if (major >= 100U)
    {
        text[n++] = (uint8_t)('0' + (major / 100U));
    }
    if (major >= 10U)
    {
        text[n++] = (uint8_t)('0' + ((major / 10U) % 10U));
    }
    text[n++] = (uint8_t)('0' + (major % 10U));

    text[n++] = '.';

    /* 次版本：十进制 1~3 位 */
    if (minor >= 100U)
    {
        text[n++] = (uint8_t)('0' + (minor / 100U));
    }
    if (minor >= 10U)
    {
        text[n++] = (uint8_t)('0' + ((minor / 10U) % 10U));
    }
    text[n++] = (uint8_t)('0' + (minor % 10U));

    write_dgus_vp(STC_VERSION_VP, text, 8U); /* 8 个字 = 16 字节，整控件刷新 */
}

/*================ STC 开关状态跟随（双向，5s 周期）================
  以 STC 上报的 0x6000 区实际状态为准，开启/关闭两个方向都同步：
  - 屏端开、STC 关 → 跟随关（STC 故障保护、主动关断）
  - 屏端关、STC 开 → 跟随开（STC 本地按键、定时开启）
  节奏：下发任意指令后 5s 内不判断；之后每 5s 轮询一次。
  保护：STC 版本号 0x6023 为 0（旧固件未按新协议上报）时跳过。 */
#define STC_FOLLOW_GUARD_MS     2000UL   /* 指令下发后的静默期 */
#define STC_FOLLOW_PERIOD_MS    2000UL   /* 轮询周期 */

static uint32_t stc_follow_tick;

/* 单设备同步：状态不一致时以 STC 为准并刷新图标 */
static void StcFollowSwitch(uint16_t ctrl_vp, uint16_t *pEnable, uint8_t stc_on)
{
    uint16_t want;

    want = (stc_on != 0U) ? 1U : 0U;
    if (*pEnable == want)
    {
        return;
    }
    *pEnable = want;
    write_dgus_vp(ctrl_vp, (uint8_t *)pEnable, 1);
}

/* 单参数同步：值不一致时以 STC 为准并刷新设置页显示 VP（档位/亮度等） */
static void StcFollowValue(uint16_t ctrl_vp, uint16_t *pVal, uint16_t stc_val)
{
    if (*pVal == stc_val)
    {
        return;
    }
    *pVal = stc_val;
    write_dgus_vp(ctrl_vp, (uint8_t *)pVal, 1);
}

void StcStateFollowTask(void)
{
    uint32_t tick;
    uint16_t buf[0x30];

    tick = GetSysTick();
    if ((uint32_t)(tick - stc_follow_tick) < STC_FOLLOW_PERIOD_MS)
    {
        return; /* 5s 轮询周期未到 */
    }
    stc_follow_tick = tick;

    if ((uint32_t)(tick - stc_last_cmd_tick) < STC_FOLLOW_GUARD_MS)
    {
        return; /* 刚下发过指令，等执行完再判断 */
    }

    read_dgus_vp(0x6000, (uint8_t *)buf, 0x30);

    if (buf[0x23] == 0U)
    {
        return; /* 旧固件未按新协议上报，避免误关全部设备 */
    }

    /* 5 个主功能：只认"功能状态"字 */
    StcFollowSwitch(HEATER_VP,  &G_Device_Ctrl.Heater.enable,
                    (uint8_t)(buf[0x24] != 0U));
    StcFollowSwitch(MIST_VP,    &G_Device_Ctrl.Humidifier.enable,
                    (uint8_t)(buf[0x25] != 0U));
    StcFollowSwitch(OUTWIND_VP, &G_Device_Ctrl.Exhaust.enable,
                    (uint8_t)(buf[0x26] != 0U));
    StcFollowSwitch(UVB_VP,     &G_Device_Ctrl.UVB.enable,
                    (uint8_t)(buf[0x27] != 0U));
    StcFollowSwitch(UVC_VP,     &G_Device_Ctrl.UVC.enable,
                    (uint8_t)(buf[0x28] != 0U));

    /* 其余设备：使用各自的"状态"字 */
    StcFollowSwitch(LIGHT_VP,  &G_Device_Ctrl.Light.enable,
                    (uint8_t)(buf[0x0D] != 0U));
    StcFollowSwitch(ANION_VP,  &G_Device_Ctrl.Anion.enable,
                    (uint8_t)(buf[0x17] != 0U));
    StcFollowSwitch(PLASMA_VP, &G_Device_Ctrl.Plasma.enable,
                    (uint8_t)(buf[0x18] != 0U));

    /* 进风：无功能状态字，任一路档位非 0 视为开 */
    StcFollowSwitch(INWIND_VP, &G_Device_Ctrl.Inlet_Fan.enable,
                    (uint8_t)(((buf[0x08] != 0U) || (buf[0x0B] != 0U)) ? 1U : 0U));

    /*================ 档位跟随 ================
      只跟随"屏端设置过档位"的项（屏端档位非 0 才参与同步）：
      未设置过的不覆盖，避免出厂默认/空值被 STC 报告值改写。 */
    /* 排风档位 0x6005 */
    if (G_Device_Ctrl.Exhaust.target_speed != buf[0x05]&&(buf[0x05]!=0))
    {
        G_Device_Ctrl.Exhaust.speed = buf[0x05];
        StcFollowValue(OUTWIND_VP + 1, &G_Device_Ctrl.Exhaust.target_speed, buf[0x05]);
    }

    /* 照明亮度档位 0x600E */
    if (G_Device_Ctrl.Light.target_brightness != buf[0x0E]&&(buf[0x0E]!=0))
    {
        G_Device_Ctrl.Light.brightness = buf[0x0E];
        StcFollowValue(LIGHT_VP + 1, &G_Device_Ctrl.Light.target_brightness, buf[0x0E]);
    }

    /* UVB 亮度档位 0x6012 */
    if (G_Device_Ctrl.UVB.target_brightness != buf[0x12]&&(buf[0x12]!=0))
    {
        G_Device_Ctrl.UVB.brightness = buf[0x12];
        StcFollowValue(UVB_VP + 1, &G_Device_Ctrl.UVB.target_brightness, buf[0x12]);
    }

    /* 进风档位 0x6008（进风1路） */
    if (G_Device_Ctrl.Inlet_Fan.speed != buf[0x08]&&(buf[0x08]!=0))
    {
        StcFollowValue(INWIND_VP + 1, &G_Device_Ctrl.Inlet_Fan.speed, buf[0x08]);
        G_Device_Ctrl.Inlet_Fan.target_speed = G_Device_Ctrl.Inlet_Fan.speed;
    }

    /* 进风档位 0x600B（进风2路）：开关/档位共用，只做本地记录不回写界面 */
    if (G_Device_Ctrl.Inlet_Fan2.speed != buf[0x0B] && (buf[0x0B] != 0))
    {
        G_Device_Ctrl.Inlet_Fan2.speed = buf[0x0B];
        G_Device_Ctrl.Inlet_Fan2.target_speed = G_Device_Ctrl.Inlet_Fan2.speed;
    }
}

void STC_ReporData_Procese(uint32_t addr)
{
    uint16_t u16buf[48];
    int16_t tmp;

    /* STC 复位通知（0x611D=1）：STC 重启后外设状态丢失，
       屏端按现有设备状态重新下发指令，让外设恢复运行 */
    if (addr == STC_RESET_VP)
    {
        read_dgus_vp(STC_RESET_VP, (uint8_t *)&u16buf[0], 1);
        if (u16buf[0] == 1U)
        {
            stc_resync_pending = 1U;
            stc_resync_step = 0U;
        }
        return;
    }

    if (addr < 0x6000 || addr > 0x602F)
        return;
    read_dgus_vp(0x6000, (uint8_t *)&u16buf, 0x30);

    /* STC 版本显示到 0x53B0：高字节为主版本、低字节为次版本，
       如 0x010A → "STC:V1.10"、0x0100 → "STC:V1.0" */
    if (u16buf[STC_VERSION_REPORT_INDEX] != stc_version_last)
    {
        stc_version_last = u16buf[STC_VERSION_REPORT_INDEX];
        StcVersionShow(stc_version_last);
    }



    // GXHTC3温湿度传感器
    if (u16buf[2] == 0)
    {
        // 正常
        G_Device_Ctrl.environment.humidity = u16buf[1];
        G_Device_Ctrl.environment.GXHTC3_err_sta = 0;
    }
    else
    {
        // 湿度传感器异常
        G_Device_Ctrl.environment.GXHTC3_err_sta = 1;
    }
    /* 温度取值优先级：NTC(0x6003) 正常时用 NTC；
       NTC 故障(0x601E != 0) 时才回退到 GXHTC3 的温度(0x6000)；
       两者都异常则温度置 0。
       注意：NTC 故障标志必须始终置位（原来只在两者都异常时才置 1，
       导致"NTC 坏了但在用 GXHTC3 温度"时图标不报警、TEMP_SENSOR_FAULT 不报） */
    if (u16buf[0x1E] == 0)
    {
        G_Device_Ctrl.environment.temperaturex10 = (int16_t)(u16buf[3]);
        G_Device_Ctrl.environment.temperature = (int16_t)(u16buf[3] / 10);
        G_Device_Ctrl.environment.NTC_err_sta = 0;
    }
    else
    {
        G_Device_Ctrl.environment.NTC_err_sta = 1;   /* NTC 故障，始终标记 */

        if (G_Device_Ctrl.environment.GXHTC3_err_sta == 0)
        {
            /* 回退：采用温湿度传感器的温度 */
            G_Device_Ctrl.environment.temperaturex10 = (int16_t)(u16buf[0]);
            G_Device_Ctrl.environment.temperature = (int16_t)(u16buf[0] / 10);
        }
        else
        {
            /* 温度传感器都异常 */
            G_Device_Ctrl.environment.temperaturex10 = 0;
            G_Device_Ctrl.environment.temperature = 0;
        }
    }

    // 加热器
    if (u16buf[0x14] == 0)
    {
        G_Device_Ctrl.Heater.err_sta = 0;
    }
    else
    {
        G_Device_Ctrl.Heater.err_sta = 1;
    }

    // 雾化器
    // 水位_故障码
    if (u16buf[0x1A] == 2)
    {
        // 无水
        if (G_Device_Ctrl.Humidifier.liquid_status != (uint8_t)u16buf[0x1A])
        {
            G_Device_Ctrl.Humidifier.liquid_status = (uint8_t)u16buf[0x1A];
            // if (G_Device_Ctrl.Humidifier.enable != 0)
            // {
            //     Humidifier_Off(0); // 缺水关闭雾化，退出自动轮换，加水后需重新手动开启
            // }
            G_Device_Ctrl.Humidifier.run_status = 0;
        }
    }
    else
    {
        G_Device_Ctrl.Humidifier.liquid_status = (uint8_t)u16buf[0x1A];
    }

    // 温度图标
    if ((G_Device_Ctrl.environment.GXHTC3_err_sta == 0 && G_Device_Ctrl.environment.NTC_err_sta == 0))
    {
        write_dgus_vp(0x5310, "\x00\x00", 1); // 不显示
    }
    else
    {
        write_dgus_vp(0x5310, "\x00\x01", 1); // 显示红色异常
        // 如果两个传感器都异常就关闭加热
        if ((G_Device_Ctrl.environment.GXHTC3_err_sta != 0) && (G_Device_Ctrl.environment.NTC_err_sta != 0))
        {
            // if (G_Device_Ctrl.Heater.enable != 0)
            // {
            //     Heater_Off(); // 关闭加热
            // }
        }
    }

    // 湿度图标
    if (G_Device_Ctrl.Humidifier.liquid_status != 2)
    {
        write_dgus_vp(0x5318, "\x00\x00", 1);
    }
    else
    {
        write_dgus_vp(0x5318, "\x00\x01", 1);
        // if (G_Device_Ctrl.Humidifier.enable != 0)
        // {
        //     Humidifier_Off(0); // 关闭湿度
        // }
    }

    // 显示温度
    if (G_Device_Ctrl.Cfg.temp_uint == 2)
    {
        tmp = (G_Device_Ctrl.environment.temperature * 9 / 5) + 32;
    }
    else
    {
        tmp = G_Device_Ctrl.environment.temperature;
    }
    write_dgus_vp(0x5311, (uint8_t *)&tmp, 1);

    // 排风扇_故障码
    if (u16buf[6] == 1)
    {

        G_Device_Ctrl.Exhaust.err_sta = 1;
        write_dgus_vp(0x5328, "\x00\x01", 1);
        // if (G_Device_Ctrl.Exhaust.enable != 0)
        // {
        //     Exhaust_Off(0);
        // }
    }
    else if (u16buf[6] == 0)
    {

        G_Device_Ctrl.Exhaust.err_sta = 0;
        write_dgus_vp(0x5328, "\x00\x00", 1);
    }

    /* 进风机1/2 故障分别暂存：新告警表把两台进风风机拆成
       ANION_FAN_FAULT(0x320C) / PLASMA_FAN_FAULT(0x320D) 两个 code */
    inlet_fan1_err = (u16buf[0x09] != 0U) ? 1U : 0U;
    inlet_fan2_err = (u16buf[0x0C] != 0U) ? 1U : 0U;

    // 进风故障判断
    if (u16buf[0x09] == 0 || u16buf[0x0C] == 0)
    {
        G_Device_Ctrl.Inlet_Fan.err_sta = 0;
    }
    else
    {
        G_Device_Ctrl.Inlet_Fan.err_sta = 1;
    }
    /* 进风机2 单独记录（左右区分用）；Inlet_Fan.err_sta 保持原有合并语义，
       不改变旧界面/上报逻辑 */
    G_Device_Ctrl.Inlet_Fan2.err_sta = inlet_fan2_err;

    // 紫外锁检测（0x601F：1=已闭锁，0=未闭锁/断开）
    if (u16buf[0x1F] == 1)
    {
        // 已闭锁：允许紫外
        G_Device_Ctrl.UVC.lock_enable = 1;

        if (G_Device_Ctrl.UVC.remind_flag == 1)
        {
            /* "闭锁"提示：锁已闭锁 → 关弹窗并开启紫外 */
            G_Device_Ctrl.UVC.remind_flag = 0;
            ClosePopupPage(); // 关弹窗
            if (G_Device_Ctrl.UVC.enable != 1)
            {
                UVC_On();
            }
        }
        else if ((G_Device_Ctrl.UVC.remind_flag != 2) &&
                 (G_Device_Ctrl.UVC.enable == 0) &&
                 ((uint32_t)(GetSysTick() - uvc_cmd_tick) > 3000UL))
        {
            /* 没有开紫外但锁是闭合的 → 提示断锁；
               3s 保护避免紫外开启/关闭命令尚未应答时误弹 */
            ShowPopupPageById(45U, sysPOPUP_TOUCH_OVERLAY); // 弹窗断锁
            G_Device_Ctrl.UVC.remind_flag = 2;
        }
    }
    else
    {
        // 未闭锁（断开）
        G_Device_Ctrl.UVC.lock_enable = 0;

        if (G_Device_Ctrl.UVC.remind_flag == 2)
        {
            /* "断锁"提示：锁已断开 → 关弹窗；若紫外还在开则一并关闭 */
            G_Device_Ctrl.UVC.remind_flag = 0;
            ClosePopupPage(); // 关弹窗
            if (G_Device_Ctrl.UVC.enable != 0)
            {
                uvc_back_setup_pending = 1; // 关闭应答后回设置页(5)
                UVC_Off();
            }
            else if (uvc_back_setup_pending != 0)
            {
                uvc_back_setup_pending = 0;
                SwitchPageById(5); // 只有"取消紫外"流程才回设置页
            }else if(uvc_back_setup_pending == 0&&G_Device_Ctrl.UVC.enable==0){
                SwitchPageById(5);
            }
        }
        else if (G_Device_Ctrl.UVC.enable != 0)
        {
            /* 运行中被直接断锁：无需提示，关紫外并回设置页(5) */
            uvc_back_setup_pending = 1;
            UVC_Off();
        }
        else if ((G_Device_Ctrl.UVC.enable == 0) && (uvc_back_setup_pending != 0U))
        {
            /* 兜底：紫外已关但关闭应答没到达（命令丢失），照样回设置页(5) */
            uvc_back_setup_pending = 0;
            SwitchPageById(5);
        }
    }
}

/*****************************************************************************
 函 数 名  :uint16_t Calculate_CRC16_Flash(unsigned char *updata, unsigned char len)
 功能描述  : CRC-16校验
 说明: 在通信协议中，发送方将 原始数据 + 其 CRC 校验码 一起传输。接收方调用此函数计算整个数据包(包括校验码部分)的CRC值，若结果为0，则说明数据无传输错误
 输入参数  : updata		要处理的数据
            len	长度
            mode  0用于验算CRC      1用于生成CRC值，并复制到数组中
 输出参数  :
*****************************************************************************/
uint16_t Calculate_CRC16_Flash(unsigned char *updata, unsigned int len, unsigned char mode)
{
    unsigned int Reg_CRC = 0xffff;
    unsigned int i, j;
    for (i = 0; i < len; i++)
    {
        Reg_CRC ^= *updata++;
        for (j = 0; j < 8; j++)
        {
            if (Reg_CRC & 0x0001)
            {
                Reg_CRC = Reg_CRC >> 1 ^ 0XA001;
            }
            else
            {
                Reg_CRC >>= 1;
            }
        }
    }
    if (mode == 1)
    {
        *updata++ = (uint8_t)Reg_CRC;
        *updata = (uint8_t)(Reg_CRC >> 8);
    }

    return Reg_CRC;
}

#define CACHE_ADDR 0x2000
#define NOR_FLASH_ADDR 0x08
#define NOR_FLASH_R_CMD 0x5A
#define NOR_FLASH_W_CMD 0xA5
uint16_t sector_idx = 0; // 0-3
uint32_t cur_save_cnt;
#define SECTOR_CNT 4
#define SAVEFLASH_CNT 10000
void nor_flash_write(uint32_t addr, uint8_t *buf, uint16_t len)
{
    uint8_t nor_flash_cmd[8];
    write_dgus_vp(CACHE_ADDR, buf, len);

    nor_flash_cmd[0] = NOR_FLASH_W_CMD;
    nor_flash_cmd[1] = (addr >> 16) & 0xFF;
    nor_flash_cmd[2] = (addr >> 8) & 0xFF;
    nor_flash_cmd[3] = addr & 0xFF;
    nor_flash_cmd[4] = (CACHE_ADDR >> 8) & 0xFF;
    nor_flash_cmd[5] = CACHE_ADDR & 0xFF;
    nor_flash_cmd[6] = (len >> 8) & 0xFF;
    nor_flash_cmd[7] = len & 0xFF;

    write_dgus_vp(NOR_FLASH_ADDR + 0x1, &nor_flash_cmd[2], 3);
    write_dgus_vp(NOR_FLASH_ADDR, &nor_flash_cmd[0], 1);
    // EA=0;
    {
        /* NOR 操作最长等待 2000ms：擦写被掉电打断/写保护/忙标志异常时
           原 while(1) 会让整个主循环永久卡死（只能断电），故加超时退让 */
        uint16_t wait_ms = 2000U;
        while (wait_ms != 0U)
        {
            read_dgus_vp(NOR_FLASH_ADDR, nor_flash_cmd, 1);
            if (nor_flash_cmd[0] == 0)
            {
                break;
            }
            delay_ms(1);
            wait_ms--;
        }
    }
    // EA=1;
}

void nor_flash_read(uint32_t addr, uint8_t *buf, uint16_t len)
{
    uint8_t nor_flash_cmd[8];
    nor_flash_cmd[0] = NOR_FLASH_R_CMD;
    nor_flash_cmd[1] = (addr >> 16) & 0xFF;
    nor_flash_cmd[2] = (addr >> 8) & 0xFF;
    nor_flash_cmd[3] = addr & 0xFF;
    nor_flash_cmd[4] = (CACHE_ADDR >> 8) & 0xFF;
    nor_flash_cmd[5] = CACHE_ADDR & 0xFF;
    nor_flash_cmd[6] = (len >> 8) & 0xFF;
    nor_flash_cmd[7] = len & 0xFF;

    write_dgus_vp(NOR_FLASH_ADDR + 0x1, &nor_flash_cmd[2], 3);
    write_dgus_vp(NOR_FLASH_ADDR, &nor_flash_cmd[0], 1);

    // EA=0;
    {
        /* NOR 操作最长等待 2000ms：擦写被掉电打断/写保护/忙标志异常时
           原 while(1) 会让整个主循环永久卡死（只能断电），故加超时退让 */
        uint16_t wait_ms = 2000U;
        while (wait_ms != 0U)
        {
            read_dgus_vp(NOR_FLASH_ADDR, nor_flash_cmd, 1);
            if (nor_flash_cmd[0] == 0)
            {
                break;
            }
            delay_ms(1);
            wait_ms--;
        }
    }
    // EA=1;
    read_dgus_vp(CACHE_ADDR, buf, len);
}

void Flash_DataInit(void)
{
#define IDXLEN 8
    int16_t crc1, crc2, tmp;
    uint16_t err_sta = 0;
    uint16_t databuf[32], backdatabuf[32];
    uint16_t idxbuf[4], backidxbuf[4];
    // memset(&G_Device_Ctrl, 0, 64);
    memset(&databuf, 0, 64);
    memset(&backdatabuf, 0, 64);

    memset(&idxbuf, 0, IDXLEN);
    memset(&backidxbuf, 0, IDXLEN);

    nor_flash_read(MAIN_ADDR, (uint8_t *)&idxbuf, IDXLEN / 2);
    nor_flash_read(BACK_ADDR, (uint8_t *)&backidxbuf, IDXLEN / 2);
    if (0 == Calculate_CRC16_Flash((uint8_t *)&idxbuf, IDXLEN, 0))
    {
        crc1 = 1;
    }
    else
    {
        crc1 = 0;
    }

    if (0 == Calculate_CRC16_Flash((uint8_t *)&backidxbuf, IDXLEN, 0))
    {
        crc2 = 1;
    }
    else
    {
        crc2 = 0;
    }

    err_sta = 0; // 为0时,代表正常,无需更新数据

    if (crc1 == 0 && crc2 == 0)
    {

        idxbuf[0] = 0x5aa5;
        idxbuf[1] = 0xaa55;
        idxbuf[2] = sector_idx = 0;
        Calculate_CRC16_Flash((uint8_t *)&idxbuf, IDXLEN - 2, 1);
        // 复制到备份
        nor_flash_write(MAIN_ADDR, (uint8_t *)&idxbuf, IDXLEN / 2);
        nor_flash_write(BACK_ADDR, (uint8_t *)&idxbuf, IDXLEN / 2);
    }
    else if (crc1 == 1 || crc2 == 1)
    {
        if (crc1 == 1 && crc2 == 0) // 仅主份正常
        {
            nor_flash_write(BACK_ADDR, (uint8_t *)&idxbuf, IDXLEN / 2);
            err_sta = 2;
        }
        else if (crc1 == 0 && crc2 == 1) // 仅备份正常
        {
            memcpy(&idxbuf, &backidxbuf, IDXLEN);
            nor_flash_write(MAIN_ADDR, (uint8_t *)&backidxbuf, IDXLEN / 2);
            err_sta = 3;
        }
        sector_idx = idxbuf[2];
    }

    // UartSendData(&Uart2,&idxbuf,8);
    // 读主区和备份区
    nor_flash_read(MAIN_DATA_ADDR + ((uint32_t)sector_idx * 0x800), (uint8_t *)&databuf, DATALEN / 2);
    nor_flash_read(BACK_DATA_ADDR + ((uint32_t)sector_idx * 0x800), (uint8_t *)&backdatabuf, DATALEN / 2);

    if (0 == Calculate_CRC16_Flash((uint8_t *)&databuf, DATALEN, 0))
    {
        crc1 = 1;
    }
    else
    {
        crc1 = 0;
    }

    if (0 == Calculate_CRC16_Flash((uint8_t *)&backdatabuf, DATALEN, 0))
    {
        crc2 = 1;
    }
    else
    {
        crc2 = 0;
    }

    err_sta = 0; // 为0时,代表正常,无需更新数据

    if (crc1 == 0 && crc2 == 0)
    {
        /*
         * 1. 出场设置
         * 2. 两份都是错误的,需要执行出厂初始化
         * */
        memset(&databuf, 0, DATALEN);
        // 排风
        databuf[0] = G_Device_Ctrl.Exhaust.speed = 2;
        databuf[1] = G_Device_Ctrl.Exhaust.interval_time_h = OutWind_TIMER_1H;
        write_dgus_vp(0x5101, (uint8_t *)&G_Device_Ctrl.Exhaust.speed, 1); // 排风
        write_dgus_vp(0x5102, (uint8_t *)&G_Device_Ctrl.Exhaust.interval_time_h, 1);
        // write_dgus_vp(0x5328, (uint8_t *)&G_Device_Ctrl.Exhaust.speed, 1); //排风

        // UVB
        databuf[2] = G_Device_Ctrl.UVB.brightness = 2;
        databuf[3] = G_Device_Ctrl.UVB.running_time_h = UVB_TIMER_2H;
        write_dgus_vp(0x510D, (uint8_t *)&G_Device_Ctrl.UVB.brightness, 1); // UVB
        write_dgus_vp(0x510E, (uint8_t *)&G_Device_Ctrl.UVB.running_time_h, 1);

        // 雾化
        databuf[4] = G_Device_Ctrl.Humidifier.interval_time_h = MIST_INTERVAL_TIMER_2H;
        databuf[5] = G_Device_Ctrl.Humidifier.running_time_h = MIST_RUN_TIMER_1H;
        write_dgus_vp(0x5111, (uint8_t *)&G_Device_Ctrl.Humidifier.interval_time_h, 1); // 雾化
        write_dgus_vp(0x5112, (uint8_t *)&G_Device_Ctrl.Humidifier.running_time_h, 1);
        // 灯光
        databuf[6] = G_Device_Ctrl.Light.brightness = 2;
        write_dgus_vp(0x5115, (uint8_t *)&G_Device_Ctrl.Light.brightness, 1); // 灯光

        // 加热
        databuf[7] = G_Device_Ctrl.Heater.set_temp = 28;
        // databuf[7] = G_Device_Ctrl.Heater.set_temp = 40;//演示
        write_dgus_vp(0x5119, (uint8_t *)&G_Device_Ctrl.Heater.set_temp, 1); // 加热

        // UVC
        databuf[8] = G_Device_Ctrl.UVC.running_time_h = UVC_TIMER_15M;
        write_dgus_vp(0x5109, (uint8_t *)&G_Device_Ctrl.UVC.running_time_h, 1); // UVC

        // 温度单位
        databuf[9] = G_Device_Ctrl.Cfg.temp_uint = 1;
        write_dgus_vp(0x5126, (uint8_t *)&G_Device_Ctrl.Cfg.temp_uint, 1); // 温度单位
        if (G_Device_Ctrl.Cfg.temp_uint == 1)
        {
            tmp = (uint16_t)(45 << 8) | 0;
            write_dgus_vp(0x5800 + 7, (uint8_t *)&tmp, 1);
        }
        else
        {
            tmp = (uint16_t)(6 << 8) | 0;
            write_dgus_vp(0x5800 + 7, (uint8_t *)&tmp, 1);
        }
        // 屏保&息屏
        //  read_dgus_vp(0x82, u8buf, 1);
        G_Device_Ctrl.Cfg.ligth_value = 80; // 默认80
        databuf[10] = (uint16_t)G_Device_Ctrl.Cfg.ligth_value;
        databuf[11] = G_Device_Ctrl.Cfg.screen_mode = 1;
        databuf[12] = G_Device_Ctrl.Cfg.off_display_time_min = 1;

        write_dgus_vp(SCREEN_SAVESTA_VP, (uint8_t *)&databuf[11], 1); // 屏保&息屏
        write_dgus_vp(SCREEN_MIN_VP, (uint8_t *)&databuf[12], 1);     // 屏保&息屏

        // 音量
        databuf[13] = G_Device_Ctrl.Cfg.volume = 50;
        write_dgus_vp(VOLUME_ADD_SUB_VP, (uint8_t *)&databuf[13], 1); //

        // 进风
        databuf[14] = G_Device_Ctrl.Inlet_Fan.speed = 2;
        G_Device_Ctrl.Cfg.wifi_configured = 0U;   /* 出厂：未配网，下次开机进 49 页 */
        databuf[15] = 0;

        // 密码
        memcpy(&G_Device_Ctrl.Cfg.passwd[0], PASSWD, 4);
        memcpy(&databuf[16], &G_Device_Ctrl.Cfg.passwd[0], 4);
        G_Device_Ctrl.Cfg.local_password_enabled = 1U;
        databuf[23] = 0xA501U;

        // 语言
        databuf[18] = 1;

        Set_Sys_Language(databuf[18]);

        // 滤芯提醒
        databuf[19] = G_Device_Ctrl.Humidifier.filter_remind_month = 2;
        databuf[20] = G_Device_Ctrl.Humidifier.hour = G_Device_Ctrl.Humidifier.filter_remind_month * 30 * 24;
        G_Device_Ctrl.Humidifier.sec = H_F_TIME_S;
        write_dgus_vp(0x5349, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_remind_month, 1);

        databuf[22] = G_Device_Ctrl.Humidifier.filter_need_replace = 0;
        write_dgus_vp(0x5348, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_need_replace, 1);

        *(uint32_t *)&databuf[28] = cur_save_cnt = 1; // 存储次数
        Calculate_CRC16_Flash((uint8_t *)&databuf, DATALEN - 2, 1);
        // 复制到备份
        nor_flash_write(MAIN_DATA_ADDR + ((uint32_t)sector_idx * 0x800), (uint8_t *)&databuf, DATALEN / 2);
        nor_flash_write(BACK_DATA_ADDR + ((uint32_t)sector_idx * 0x800), (uint8_t *)&databuf, DATALEN / 2);
        err_sta = 4;

        SwitchPageById(49);
    }
    else if (crc1 == 1 || crc2 == 1)
    {

        if (crc1 == 1 && crc2 == 0) // 仅主份正常
        {
            nor_flash_write(BACK_DATA_ADDR, (uint8_t *)&databuf, DATALEN / 2);
            err_sta = 2;
        }
        else if (crc1 == 0 && crc2 == 1) // 仅备份正常
        {
            memcpy(&databuf, &backdatabuf, DATALEN);
            nor_flash_write(MAIN_DATA_ADDR, (uint8_t *)&backdatabuf, DATALEN / 2);
            err_sta = 3;
        }
        G_Device_Ctrl.Exhaust.speed = databuf[0];
        G_Device_Ctrl.Exhaust.interval_time_h = databuf[1];
        write_dgus_vp(0x5101, (uint8_t *)&G_Device_Ctrl.Exhaust.speed, 1);           // 排风
        write_dgus_vp(0x5102, (uint8_t *)&G_Device_Ctrl.Exhaust.interval_time_h, 1); // 排风
        // write_dgus_vp(0x5328, (uint8_t *)&G_Device_Ctrl.Exhaust.speed, 1); //排风

        G_Device_Ctrl.UVB.brightness = databuf[2];
        G_Device_Ctrl.UVB.running_time_h = databuf[3];
        write_dgus_vp(0x510D, (uint8_t *)&G_Device_Ctrl.UVB.brightness, 1); // UVB
        write_dgus_vp(0x510E, (uint8_t *)&G_Device_Ctrl.UVB.running_time_h, 1);

        // 雾化
        G_Device_Ctrl.Humidifier.interval_time_h = databuf[4];
        G_Device_Ctrl.Humidifier.running_time_h = databuf[5];
        write_dgus_vp(0x5111, (uint8_t *)&G_Device_Ctrl.Humidifier.interval_time_h, 1); // 雾化
        write_dgus_vp(0x5112, (uint8_t *)&G_Device_Ctrl.Humidifier.running_time_h, 1);
        // 灯光
        G_Device_Ctrl.Light.brightness = databuf[6];
        write_dgus_vp(0x5115, (uint8_t *)&G_Device_Ctrl.Light.brightness, 1); // 灯光
        // write_dgus_vp(0x5320,(uint8_t*)&G_Device_Ctrl.Light.brightness,1);//更新灯光状态页图标状态

        // 加热
        G_Device_Ctrl.Heater.set_temp = databuf[7];
        write_dgus_vp(0x5119, (uint8_t *)&G_Device_Ctrl.Heater.set_temp, 1); // 加热

        // UVC
        G_Device_Ctrl.UVC.running_time_h = databuf[8];
        write_dgus_vp(0x5109, (uint8_t *)&G_Device_Ctrl.UVC.running_time_h, 1); // UVC

        // 温度单位
        /* Valid CRC does not guarantee usable settings in legacy records. */
        G_Device_Ctrl.Cfg.temp_uint = (databuf[9] == 2U) ? 2U : 1U;
        write_dgus_vp(0x5126, (uint8_t *)&G_Device_Ctrl.Cfg.temp_uint, 1); // 温度单位

        if (G_Device_Ctrl.Cfg.temp_uint == 1)
        {
            tmp = (uint16_t)(45 << 8) | 0;
            write_dgus_vp(0x5800 + 7, (uint8_t *)&tmp, 1);
        }
        else
        {
            tmp = (uint16_t)(6 << 8) | 0;
            write_dgus_vp(0x5800 + 7, (uint8_t *)&tmp, 1);
        }

        // 屏保&息屏
        G_Device_Ctrl.Cfg.ligth_value =
            (databuf[10] <= 100U) ? (uint8_t)databuf[10] : 80U;
        G_Device_Ctrl.Cfg.screen_mode =
            ((databuf[11] >= 1U) && (databuf[11] <= 3U)) ? databuf[11] : 1U;
        G_Device_Ctrl.Cfg.off_display_time_min =
            ((databuf[12] >= 1U) && (databuf[12] <= 3U)) ? databuf[12] : 1U;
        write_dgus_vp(SCREEN_MIN_VP, (uint8_t *)&G_Device_Ctrl.Cfg.off_display_time_min, 1); // 屏保&息屏
        write_dgus_vp(SCREEN_SAVESTA_VP, (uint8_t *)&G_Device_Ctrl.Cfg.screen_mode, 1);
        // 音量
        G_Device_Ctrl.Cfg.volume = (databuf[13] <= 100U) ? databuf[13] : 50U;
        write_dgus_vp(VOLUME_ADD_SUB_VP, (uint8_t *)&G_Device_Ctrl.Cfg.volume, 1); 

        // 进风
        G_Device_Ctrl.Inlet_Fan.speed = databuf[14];

        /* WiFi 配网完成标记：0xA55A=已连上或已跳过配网 */
        G_Device_Ctrl.Cfg.wifi_configured =
            (databuf[15] == 0xA55AU) ? 1U : 0U;

        // 密码
        memcpy(&G_Device_Ctrl.Cfg.passwd[0], &databuf[16], 4);
        /* Only the explicit new-format off marker bypasses password checks. */
        G_Device_Ctrl.Cfg.local_password_enabled = (databuf[23] == 0xA500U) ? 0U : 1U;

        // 语言
        Set_Sys_Language(((databuf[18] >= 1U) && (databuf[18] <= 4U)) ?
                            databuf[18] : 1U);
        // 滤芯提醒
        G_Device_Ctrl.Humidifier.filter_remind_month = databuf[19];
        G_Device_Ctrl.Humidifier.hour = databuf[20];
        G_Device_Ctrl.Humidifier.sec = H_F_TIME_S;
        G_Device_Ctrl.Humidifier.filter_need_replace = databuf[22];
        write_dgus_vp(0x5348, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_need_replace, 1);
        write_dgus_vp(0x5349, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_remind_month, 1);

        cur_save_cnt = *(uint32_t *)&databuf[28]; // 存储次数
        /* 已配网/已跳过配网 → 开机进第 3 页；否则进第 49 页配网 */
        SwitchPageById((G_Device_Ctrl.Cfg.wifi_configured != 0U) ? 3U : 49U);
    }
    // UartSendData(&Uart2,&G_Device_Ctrl.Cfg.passwd[0],4);
}

void Start_Once_SaveData()
{
    G_Device_Ctrl.Cfg.save_flag = 1;
    G_Device_Ctrl.Cfg.save_interval_times = 2;
}

void Flash_SaveData()
{
    uint16_t databuf[32];
    uint16_t idxbuf[4];

    if (G_Device_Ctrl.Cfg.save_flag != 1)
        return;
    if (G_Device_Ctrl.Cfg.save_interval_times != 0)
        return;
    G_Device_Ctrl.Cfg.save_flag = 0;
    memset(&databuf, 0, DATALEN);
    memset(&idxbuf, 0, 4);

    // 排风
    databuf[0] = G_Device_Ctrl.Exhaust.speed;
    databuf[1] = G_Device_Ctrl.Exhaust.interval_time_h;

    // UVB
    databuf[2] = G_Device_Ctrl.UVB.brightness;
    databuf[3] = G_Device_Ctrl.UVB.running_time_h;

    // 雾化
    databuf[4] = G_Device_Ctrl.Humidifier.interval_time_h;
    databuf[5] = G_Device_Ctrl.Humidifier.running_time_h;

    // 灯光
    databuf[6] = G_Device_Ctrl.Light.brightness;

    // 加热
    databuf[7] = G_Device_Ctrl.Heater.set_temp;

    // UVC
    databuf[8] = G_Device_Ctrl.UVC.running_time_h;

    // 温度单位
    databuf[9] = G_Device_Ctrl.Cfg.temp_uint;

    // 屏保&息屏
    databuf[10] = (uint16_t)G_Device_Ctrl.Cfg.ligth_value;
    databuf[11] = G_Device_Ctrl.Cfg.screen_mode;
    databuf[12] = G_Device_Ctrl.Cfg.off_display_time_min;

    // 音量
    databuf[13] = G_Device_Ctrl.Cfg.volume;

    // 进风
    databuf[14] = G_Device_Ctrl.Inlet_Fan.speed;

    // WiFi 配网完成标记（0xA55A=已连上或已跳过配网）
    databuf[15] = (G_Device_Ctrl.Cfg.wifi_configured != 0U) ? 0xA55AU : 0U;

    // 密码
    memcpy(&databuf[16], &G_Device_Ctrl.Cfg.passwd[0], 4);
    databuf[23] = 0xA500U | G_Device_Ctrl.Cfg.local_password_enabled;

    // 语言
    databuf[18] = G_Device_Ctrl.Cfg.language;

    // 滤芯提醒
    databuf[19] = G_Device_Ctrl.Humidifier.filter_remind_month;
    databuf[20] = G_Device_Ctrl.Humidifier.hour;

    databuf[22] = G_Device_Ctrl.Humidifier.filter_need_replace; // 滤芯是否需要更换

    cur_save_cnt += 1;
    if (cur_save_cnt >= SAVEFLASH_CNT)
    {
        cur_save_cnt = 0;
        sector_idx = (sector_idx + 1) % SECTOR_CNT;
        idxbuf[2] = sector_idx;
        Calculate_CRC16_Flash((uint8_t *)&idxbuf, 6, 1);
        nor_flash_write(MAIN_ADDR, (uint8_t *)&idxbuf, 4);
        nor_flash_write(BACK_ADDR, (uint8_t *)&idxbuf, 4);
    }
    *(uint32_t *)&databuf[28] = cur_save_cnt; // 存储次数
    Calculate_CRC16_Flash((uint8_t *)&databuf, DATALEN - 2, 1);
    nor_flash_write(MAIN_DATA_ADDR + ((uint32_t)sector_idx * 0x800), (uint8_t *)&databuf, DATALEN / 2);
    nor_flash_write(BACK_DATA_ADDR + ((uint32_t)sector_idx * 0x800), (uint8_t *)&databuf, DATALEN / 2);
}

void Updata_Vpdata_To_Report()
{
    uint16_t databuf[64];
    uint16_t filter_total_hours;
    uint16_t filter_hours;
    databuf[0] = G_Device_Ctrl.Cfg.temp_uint;
    databuf[1] = (uint16_t)G_Device_Ctrl.Cfg.ligth_value;
    databuf[2] = G_Device_Ctrl.Cfg.off_display_time_min;
    databuf[3] = G_Device_Ctrl.Cfg.screen_mode;
    databuf[4] = G_Device_Ctrl.Cfg.volume;
    databuf[5] = G_Device_Ctrl.Cfg.language;
    databuf[6] = G_Device_Ctrl.Cfg.local_password_enabled;
    write_dgus_vp(0x3000, (uint8_t *)&databuf[0], 7);

    *(float *)&databuf[0] = ((float)G_Device_Ctrl.environment.temperaturex10 / 10);
    databuf[2] = G_Device_Ctrl.environment.humidity / 10;
    databuf[3] = 0;
    databuf[4] = 0;
    databuf[5] = 0;
    databuf[6] = 0;
    databuf[7] = 0;

    databuf[8] = G_Device_Ctrl.Lock.enable;
    databuf[9] = G_Device_Ctrl.Lock.enable;

    databuf[10] = G_Device_Ctrl.Exhaust.enable;
    databuf[11] = G_Device_Ctrl.Exhaust.speed;
    databuf[12] = G_Device_Ctrl.Exhaust.interval_time_h;
    databuf[13] = G_Device_Ctrl.Exhaust.running;
    databuf[14] = 0;

    databuf[15] = G_Device_Ctrl.Light.enable;
    databuf[16] = G_Device_Ctrl.Light.brightness;
    databuf[17] = G_Device_Ctrl.Light.running;
    databuf[18] = 0;
    databuf[19] = 0;

    databuf[20] = G_Device_Ctrl.UVB.enable;
    databuf[21] = G_Device_Ctrl.UVB.brightness;
    databuf[22] = G_Device_Ctrl.UVB.running_time_h;
    databuf[23] = G_Device_Ctrl.UVB.running;
    databuf[24] = 0;

    databuf[25] = G_Device_Ctrl.Anion.enable;
    databuf[26] = G_Device_Ctrl.Anion.running;
    databuf[27] = 0;
    databuf[28] = 0;
    databuf[29] = 0;

    databuf[30] = G_Device_Ctrl.Plasma.enable;
    databuf[31] = G_Device_Ctrl.Plasma.running;
    databuf[32] = 0;
    databuf[33] = 0;
    databuf[34] = 0;

    databuf[35] = G_Device_Ctrl.Heater.enable;
    databuf[36] = G_Device_Ctrl.Heater.set_temp;
    if (G_Device_Ctrl.Heater.enable == 0)
    {
        databuf[37] = 0;
    }
    else if ((G_Device_Ctrl.Heater.running != 0) ||
             (G_Device_Ctrl.Heater.run_status == 2))
    {
        databuf[37] = 1;
    }
    else
    {
        databuf[37] = 2;
    }
    databuf[38] = G_Device_Ctrl.Heater.running;
    databuf[39] = 0;

    databuf[40] = G_Device_Ctrl.Humidifier.enable;
    databuf[41] = G_Device_Ctrl.Humidifier.interval_time_h;
    databuf[42] = G_Device_Ctrl.Humidifier.running_time_h;
    databuf[43] = G_Device_Ctrl.Humidifier.running;
    databuf[44] = G_Device_Ctrl.Humidifier.liquid_status;

    databuf[45] = G_Device_Ctrl.Inlet_Fan.enable;
    databuf[46] = G_Device_Ctrl.Inlet_Fan.speed;
    databuf[47] = G_Device_Ctrl.Inlet_Fan.running;
    databuf[48] = 0;
    databuf[49] = 0;

    filter_total_hours = G_Device_Ctrl.Humidifier.filter_remind_month * 720U;
    filter_hours = G_Device_Ctrl.Humidifier.hour;
    if((filter_total_hours == 0U) ||
       (G_Device_Ctrl.Humidifier.filter_need_replace != 0U))
    {
        G_Device_Ctrl.Humidifier.filter_life_percense = 0U;
    }
    else if(filter_hours >= filter_total_hours)
    {
        G_Device_Ctrl.Humidifier.filter_life_percense = 100U;
    }
    else
    {
        G_Device_Ctrl.Humidifier.filter_life_percense =
            (uint8_t)((uint32_t)filter_hours * 100UL / filter_total_hours);
        /* Zero percent drives the cloud exhausted alarm; reserve it for expiry. */
        if((filter_hours != 0U) &&
           (G_Device_Ctrl.Humidifier.filter_life_percense == 0U))
        {
            G_Device_Ctrl.Humidifier.filter_life_percense = 1U;
        }
    }
    databuf[50] = G_Device_Ctrl.Humidifier.filter_life_percense;
    databuf[51] = G_Device_Ctrl.Humidifier.filter_need_replace;
    databuf[52] = G_Device_Ctrl.Humidifier.filter_remind_month;
    databuf[53] = 0;
    databuf[54] = 0;

    write_dgus_vp(0x3010, (uint8_t *)&databuf[0], 55);
}


/* AlarmCode_Updata() 已删除：旧告警表 0x3080 停用，改由 EventAlarmVp_Updata()
   写入 0x3200 逐码（0/1）。其中"滤芯提醒图标"的周期刷新已移入该函数。
   注意：v851_protocol.c 目前仍按 V851_ALARM_VP_BASE=0x3080 读取，
   切到新表之前云端收不到告警，切换清单见 Docs/VP地址规划.xlsx。 */

/*================ 事件/告警上报 VP 映射（供上报模块读取 0x3100/0x3130/0x3200） ================
  布局见 Docs/VP地址规划.xlsx §53（第 99~167 行）。只映射"本地已有数据源"：
    已映射事件：device.rebooted、filter.life_low、filter.reset、humidifier.refilled
    已映射告警：TEMP_SENSOR_FAULT、HUMIDITY_SENSOR_FAULT、OVERHEAT_PROTECTION(Heater.err_sta)、
                LIQUID_LOW_WARNING(液位=1)、LOW_LIQUID(液位=2)、EXHAUST_FAN_FAULT、
                PLASMA_FAN_FAULT(进风机1=左)、ANION_FAN_FAULT(进风机2=右)、FILTER_LIFE_EXHAUSTED
  按需求暂不实现（保持 0）：TEMP_HIGH、TEMP_LOW、HEATER_NO_RISE、NEBULIZER_DRY_BURN
  已确认无数据源（保持 0，勿误认为已实现）：video.session_*、climate.target_reached、
    humidifier.cycle_completed、device.time_synced、device.recovered_from_fault、
    HEATER_FAULT、WATER_LEVEL_SENSOR_FAULT、ANION_FAULT、PLASMA_FAULT、WATCHDOG_RESET
  device.rebooted 的 reason 无法区分，固定 0=power_on。
  事件位写 1 后由上报方清 0；本函数用边沿锁存，避免同一事件反复上报。 */
static uint16_t alm_cache[18];       /* 告警位缓存（只写变化值，减少 DGUS 写次数） */
static uint16_t ev_param_cache[5];   /* 参数区缓存 */
static uint8_t  ev_alm_inited;       /* 首次运行把上报区清零，防止残留值误报 */

static void AlmWrite(uint8_t idx, uint16_t val)
{
    if (alm_cache[idx] != val)
    {
        alm_cache[idx] = val;
        write_dgus_vp((uint16_t)(ALM_VP_BASE + idx), (uint8_t *)&val, 1);
    }
}

static void EvParamWrite(uint8_t idx, uint16_t val)
{
    if (ev_param_cache[idx] != val)
    {
        ev_param_cache[idx] = val;
        write_dgus_vp((uint16_t)(EV_PARAM_VP_BASE + idx), (uint8_t *)&val, 1);
    }
}

void EventAlarmVp_Updata(void)
{
    uint16_t mask;
    uint16_t one = 1U;
    uint8_t i;

    /* 首次运行先清零：避免 22.bin / 上次断电残留值被当成真实事件或告警 */
    if (ev_alm_inited == 0U)
    {
        uint16_t zero = 0U;
        ev_alm_inited = 1U;
        for (i = 0U; i < EV_IDX_MAX; i++)
        {
            write_dgus_vp((uint16_t)(EV_VP_BASE + i), (uint8_t *)&zero, 1);
        }
        for (i = 0U; i < 5U; i++)
        {
            write_dgus_vp((uint16_t)(EV_PARAM_VP_BASE + i), (uint8_t *)&zero, 1);
        }
        for (i = 0U; i < 18U; i++)
        {
            write_dgus_vp((uint16_t)(ALM_VP_BASE + i), (uint8_t *)&zero, 1);
        }
    }

    /* ---------- 事件边沿检测 ---------- */
    if (boot_event_pending != 0U)
    {
        boot_event_pending = 0U;
        ev_pending |= EV_BIT(EV_IDX_DEVICE_REBOOTED);
    }

    /* 滤芯剩余寿命 ≤120h：只触发一次；重置滤芯后再次降到阈值以下才会再报 */
    if ((G_Device_Ctrl.Humidifier.hour > 0U) &&
        (G_Device_Ctrl.Humidifier.hour <= FILTER_LIFE_LOW_HOURS))
    {
        if (filter_low_latched == 0U)
        {
            filter_low_latched = 1U;
            ev_pending |= EV_BIT(EV_IDX_FILTER_LIFE_LOW);
        }
    }
    else
    {
        filter_low_latched = 0U;
    }

    /* 水位从"没水(2)"恢复：用户加水 */
    if ((liquid_status_last == 2U) &&
        (G_Device_Ctrl.Humidifier.liquid_status != 2U))
    {
        ev_pending |= EV_BIT(EV_IDX_HUMIDIFIER_REFILLED);
    }
    liquid_status_last = G_Device_Ctrl.Humidifier.liquid_status;

    /* ---------- 事件参数区 ---------- */
    EvParamWrite(EV_PARAM_IDX_REMAIN_H, G_Device_Ctrl.Humidifier.hour);
    EvParamWrite(EV_PARAM_IDX_PERIOD_M, G_Device_Ctrl.Humidifier.filter_remind_month);
    EvParamWrite(EV_PARAM_IDX_REBOOT, 0U);   /* 0=power_on（无复位源信息） */

    /* 滤芯提醒图标周期刷新（原 AlarmCode_Updata 中的保底同步，现移到这里） */
    write_dgus_vp(0x5348, (uint8_t *)&G_Device_Ctrl.Humidifier.filter_need_replace, 1);

    /* ---------- 告警位（仅有数据源的 code） ---------- */
    AlmWrite(ALM_IDX_TEMP_SENSOR_FAULT,
             (G_Device_Ctrl.environment.NTC_err_sta != 0U) ? 1U : 0U);
    AlmWrite(ALM_IDX_OVERHEAT_PROTECTION,
             (G_Device_Ctrl.Heater.err_sta != 0U) ? 1U : 0U);
    AlmWrite(ALM_IDX_LIQUID_LOW_WARNING,
             (G_Device_Ctrl.Humidifier.liquid_status == 1U) ? 1U : 0U);
    AlmWrite(ALM_IDX_LOW_LIQUID,
             (G_Device_Ctrl.Humidifier.liquid_status == 2U) ? 1U : 0U);
    AlmWrite(ALM_IDX_HUMIDITY_SENSOR_FAULT,
             (G_Device_Ctrl.environment.GXHTC3_err_sta != 0U) ? 1U : 0U);
    AlmWrite(ALM_IDX_EXHAUST_FAN_FAULT,
             (G_Device_Ctrl.Exhaust.err_sta != 0U) ? 1U : 0U);
    /* 左(等离子)/右(负离子)：由 INLET_FAN1_IS_LEFT 决定进风机1/2 的归属 */
#if INLET_FAN1_IS_LEFT
    AlmWrite(ALM_IDX_PLASMA_FAN_FAULT, inlet_fan1_err);
    AlmWrite(ALM_IDX_ANION_FAN_FAULT, inlet_fan2_err);
#else
    AlmWrite(ALM_IDX_ANION_FAN_FAULT, inlet_fan1_err);
    AlmWrite(ALM_IDX_PLASMA_FAN_FAULT, inlet_fan2_err);
#endif
    AlmWrite(ALM_IDX_FILTER_LIFE_EXHAUSTED,
             (uint16_t)((G_Device_Ctrl.Humidifier.filter_need_replace != 0U) ||
                        (G_Device_Ctrl.Humidifier.hour == 0U)));

    /* ---------- 事件位写入（上报方读后清 0） ---------- */
    mask = ev_pending;
    ev_pending = 0U;
    for (i = 0U; i < EV_IDX_MAX; i++)
    {
        if ((mask & EV_BIT(i)) != 0U)
        {
            write_dgus_vp((uint16_t)(EV_VP_BASE + i), (uint8_t *)&one, 1);
        }
    }
}

/*
 @brief 设置温度单位
 @param Unit 1=°C   2=°F
*/
void Set_Sys_Temperature_Unit(uint16_t Unit)
{
    uint16_t tmp, temp;
    if((Unit != 1U) && (Unit != 2U))
    {
        return;
    }
    G_Device_Ctrl.Cfg.temp_uint = Unit;
    write_dgus_vp(0x5126, (uint8_t *)&G_Device_Ctrl.Cfg.temp_uint, 1);
    if (G_Device_Ctrl.Cfg.temp_uint == 1)
    {
        tmp = (uint16_t)(45 << 8) | 0;
        write_dgus_vp(0x5800 + 7, (uint8_t *)&tmp, 1);

        write_dgus_vp(0x5311, (uint8_t *)&G_Device_Ctrl.environment.temperature, 1);
    }
    else
    {
        tmp = (uint16_t)(12 << 8) | 0;
        write_dgus_vp(0x5800 + 7, (uint8_t *)&tmp, 1);

        temp = G_Device_Ctrl.environment.temperature * 9 / 5 + 32;
        write_dgus_vp(0x5311, (uint8_t *)&temp, 1);
    }
    Start_Once_SaveData();
}

void Mult_Task()
{
    Updata_Vpdata_To_Report();
    EventAlarmVp_Updata();
    PageFunction();
    StcStateFollowTask(); //STC 开关状态双向跟随（指令后 5s 起，每 5s 一次）
    Updata_Popupage();
}

//1:zh-CN / 2:ja-JP / 3:ko-KR /4:en-US
void Set_Sys_Language(uint16_t language_tpye)
{
    uint8_t i = 0;
    uint8_t buf[2];

    if (language_tpye == 0 || language_tpye > 4)
        return;
    write_dgus_vp(0x535B, (uint8_t *)&language_tpye, 1);
    if (language_tpye != G_Device_Ctrl.Cfg.language)
    {
        G_Device_Ctrl.Cfg.language = language_tpye;
        Start_Once_SaveData();
        buf[0] = 55 + ((G_Device_Ctrl.Cfg.language - 1) * 5);
        buf[1] = 0;
        write_dgus_vp(0x5400, (uint8_t *)&buf, 1);

        for (i = 0; i < 11; i++)
        {
            if(i==10){
                buf[1] = 1;
            }else{
                buf[1] = 0;
            }


            write_dgus_vp(0x5417 + ((uint16_t)i * 0x10), (uint8_t *)&buf, 1); // 55
        }
    }
}


void Set_Wifi_Sta(uint16_t sta){
    G_Device_Ctrl.Cfg.wifi_sta=(sta>=1)?1:0;
    
    if(G_Device_Ctrl.Cfg.wifi_sta==1)
    {
        write_dgus_vp(0x5261,"\x01\x40\x00\xE8",2);
    }else{

        write_dgus_vp(0x5261,"\x03\x20\x00\xE8",2);
    }
}

void Set_Bound_Sta(uint16_t sta){
    G_Device_Ctrl.Cfg.bound=(sta>=1)?1:0;
    if(G_Device_Ctrl.Cfg.bound==1)
    {
        
        write_dgus_vp(0x5204,"\x00\x01",1);
        write_dgus_vp(0x5255,"\x00\x93",1);
    }else{
        write_dgus_vp(0x5204,"\x00\x00",1);
        write_dgus_vp(0x5255,"\x00\x92",1);
    }
}
