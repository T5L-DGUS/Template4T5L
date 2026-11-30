# V851 UART4 TLV / Wi-Fi / BOOT OTA 串口测试集

应用固件不再使用 PB-03F 或 JSON。UART4 固定为 115200 波特，接收 TLV、Wi-Fi，以及用于转交 BOOT 的首个 OTA 信息帧：

- TLV：`AA 55 | length BE | 35/36/37/38/39 | segments`，`length = 1 + 所有段字节数`（包含命令字），总长 `4 + length`，最大 2048 字节。`0x37` 按方向复用：T5L → V851 为环境状态、九类执行器及设置的全量 Snapshot，V851 → T5L 为 `0x6C` BootstrapResult。`0x39` 为 T5L → V851 恢复出厂通知，末尾另带 2 字节 CRC16/MODBUS（命令字至 TLV 末尾，低字节先发），这 2 字节也计入 length。
- Wi-Fi：`AA 55 | len BE | C0/C1/C5 | payload`，总长 `4 + len`。
- BOOT 交接：应用仅接受完整合法的首个 `AB CD 04` 文件信息帧（最大 280 字节），持久化 `0x0020 = 5A A5 5A A5` 后软复位，不发送 05。完整 4124 字节 OTA 数据帧由 BOOT 的 UART4 接收。

TLV 十六进制向量位于 `tests/serial_bridge_vectors.json`，包括 Power、Door、Light、Climate、Filter、Firmware、Storage、FactoryDevice 和 FactoryRejection。`tlv_codec.h` 中 Climate、Firmware 和 FactoryRejection 注释行的长度字段与实际字段字节数不一致；测试向量按正式格式重新计算了这三组长度。

常用模拟器命令：

恢复出厂 `0x39/0x6E` 和版本显示 `0x35/0x09` 的字段、时机及完整帧参见 [恢复出厂与版本协议](t5l_factory_reset_firmware.md)。

```powershell
python tools/t5l_serial_simulator.py decode "AA 55 00 0F 35 03 00 0C 01 00 01 01 02 00 01 55 03 00 01 00"
python tools/t5l_serial_simulator.py wifi-scan 0
python tools/t5l_serial_simulator.py wifi-connect TestNet 1234
python tools/t5l_serial_simulator.py monitor --port COM8 --baud 115200
```

边界和恢复测试由 `python -m unittest discover -s tests -v` 执行，覆盖 2048 字节 TLV、04 交接校验、UART4 溢出恢复、粘包、噪声、截断、畸形长度以及坏帧后的重新同步。BOOT 仓库另有 4124 字节 OTA 协议测试。

控制与状态 VP 分离：V851 下发的执行器控制写入 `0x5100–0x5124` 命令槽；滤芯周期通过 `Reset_Filter(month)` 应用。T5L 的 `0x35` 增量和 `0x37` Snapshot 从环境状态 `0x3010` 及执行器实际状态 `0x301A–0x3044` 读取。环境段 `0x05` 上报实时温度和湿度，执行器段为 `0x61–0x69`，设置段 `0x08` 从 `0x3000–0x3006` 读取。启动后的第一次 500ms 扫描只建立状态基线，不触发增量；服务器重复下发但实际状态未变化时也不触发增量。

## 0x35 / 0x69 滤芯设置与状态

帧格式：`AA 55 | lenH lenL | 35 | 69 | segLenH segLenL | TLV 字段序列`。
外层长度包含命令字，段长度只包含 TLV 字段；每个字段为 `tag | length BE16 | value`，不附加 CRC。

| tag | 字段 | 类型 / 长度 | 取值 | 用途 / 上报 VP |
| --- | --- | --- | --- | --- |
| `0x01` | `life_percent` | U8 / 1 | 0–100 | 剩余寿命，只读，`0x3042` |
| `0x02` | `need_replace` | U8 / 1 | 0 / 1 | 是否需要更换，只读，`0x3043` |
| `0x03` | `period_months` | U8 / 1 | 1 / 2 / 3 | 更换周期（月），可设置并上报，`0x3044` |

```text
设置为3个月：AA 55 00 08 35 69 00 04 03 00 01 03
上报80%、无需更换、3个月：AA 55 00 10 35 69 00 0C 01 00 01 50 02 00 01 00 03 00 01 03
```

云端命令 `filter.set` 的 `params` 为 `{"period_months":3}`，仅将周期字段下发。
屏幕收到合法周期即调用 `Reset_Filter(month)`，恢复 `month × 30 × 24` 小时，寿命恢复 100%，清除更换提醒并安排保存；重复设置相同周期仍执行重置。
本地确认周期和立即更换也使用此接口。寿命按剩余小时占周期总小时数的比例向下取整，上限 100%；仍有剩余小时则最低为 1%，到期或更换提醒置位时为 0%，避免云端提前触发耗尽告警。
未提供周期字段不修改滤芯；未知字段跳过，非法范围、错误长度、重复周期字段或截断帧会被拒绝，不执行部分控制。
增量与全量均携带三个字段，周期单独变化也纳入增量检测。

`docs/mqttssl_worker.*`、`docs/tlv_codec.*`、`docs/tlv_worker.*` 是配套 V851 云端参考源码，不参加本仓库 T5L 固件构建；部署时需同步到对应 V851 工程。

## MQTT 连接成功立即全量上报

云端在 MQTT 连接成功和断开回调中立即下发完整网络状态（含当前 IPv4 和 MQTT 标记）；串口队列满时保留待发状态并在工作循环重试，快速重连按断开、连接顺序通知屏幕。
收到网络状态 `0x35 / 0x02` 中 MQTT 连接字段 `0x05 = 1`，且此前为未连接时，请求在下一轮协议任务发送一次 `0x37` 全量 Snapshot（环境、九类执行器、设置，共十一段），无需等待 60 秒周期。
首连、断开后重连、网络心跳超时 30 秒后恢复均触发；持续连接心跳和没有 MQTT 字段的网络更新不重复触发。
队列满或状态尚未齐全时保留请求，待完整快照可入队后清除请求并重新开始 60 秒计时；恢复出厂清除待发请求。

主机行为测试：`python -m unittest discover -s tests -p test_v851_filter_protocol.py`、`python -m unittest discover -s tests -p test_v851_state_reporting.py`。

## 0x35 / 0x08 设置参数

沿用 `AA 55 | len BE16 | 35 | 08 | seg_len BE16 | TLV`。
`len` 包含命令字，`seg_len` 仅包含该结构体的字段；`display` 的 value 是另一组 TLV，没有额外结构体头。

| tag | 字段 | 格式 / 取值 | 屏幕接口 |
| --- | --- | --- | --- |
| `0x01` | `temperature_unit` | 1字节 ASCII `C` / `F`（`43` / `46`） | `Set_Sys_Temperature_Unit(1/2)` |
| `0x02` | `display` | 嵌套 TLV，见下表 | `Set_Sys_Display()` |
| `0x03` | `volume_percent` | U8，0–100 | `Set_Sys_Volume()` |
| `0x04` | `language` | ASCII：`zh-CN` / `ja-JP` / `ko-KR` / `en-US` | `Set_Sys_Language(1/2/3/4)` |
| `0x05` | `local_password_enabled` | U8，0关闭 / 1开启屏幕密码校验 | `Set_Sys_Local_Password_Enabled()` |

| display tag | 字段 | 格式 / 取值 | 屏幕内部值 |
| --- | --- | --- | --- |
| `0x01` | `brightness_percent` | U8，0–100 | 原百分比 |
| `0x02` | `screen_timeout_minutes` | U8，5 / 10 / 15 | 档位1 / 2 / 3 |
| `0x03` | `screen_mode` | U8，0=SCREEN_SAVER / 1=STANDBY | 模式1 / 2 |

例如摄氏度、亮度80、超时10分钟、屏保、音量60、中文、密码校验关闭：

```text
AA 55 00 27 35 08 00 23 01 00 01 43 02 00 0C 01 00 01 50 02 00 01 0A 03 00 01 00 03 00 01 3C 04 00 05 7A 68 2D 43 4E 05 00 01 00
```

共43字节，`display_len=12`、`seg_len=35`、`len=39`；将第9字节（从0计数）的 `43` 改为 `46` 即华氏度。
只设置温度也合法：`AA 55 00 08 35 08 00 04 01 00 01 46`，仍使用 `0x08` 段。

云端 `device_settings.set` 使用 `params.settings` 对象；只下发已给字段，嵌套display也支持局部更新。JSON的 `screen_mode` 接受 `SCREEN_SAVER` / `STANDBY`，线上编码为0/1。
屏幕和云端均拒绝已知字段的非法值、错误长度、重复字段或坏嵌套TLV；未知tag跳过。屏幕先验证整帧，再执行各段，非法后续段不会留下前面段的部分修改。

本地密码开关与其他设置一起掉电保存；旧记录、非法记录及恢复出厂默认开启。关闭后 `compare_passwd()` 放行本地操作，但修改密码仍通过 `Set_Sys_Password()` 校验旧密码，不通过此协议传输密码内容。

屏幕本地修改密码成功后，即使密码开关值未变化，也会主动请求一次 `0x35 / 0x08` 设置上报。上报仍携带当前 `local_password_enabled`，不改变开关值、不携带密码内容，也没有新增改密结果字段。修改失败不触发这次上报；发送队列忙时保留请求并重试。
保存记录第23字用 `A500` / `A501` 表示关闭 / 开启，不改变已有记录长度与其他字段位置。

设置上报读取 `0x3000–0x3006` 七字：温度单位、亮度、超时档位、屏幕模式、音量、语言、密码开关。周期扫描、`0x35` 增量以及 `0x37` 全量均包含设置；全量顺序为 `05, 61..69, 08`。
屏幕本地的常亮模式3没有对应协议枚举，报告时仅省略 `display.screen_mode`，其余设置继续上报，避免发送非法值。

主机行为测试：`test_v851_settings_protocol.py`、`test_v851_settings_api.py`、`test_v851_cloud_settings.py`。

## 0x35 / 0x70 麦克风灯与摄像头灯控制

V851 有更新时下发，沿用 `结构体类型 + 两字节段长度 + TLV 字段` 格式。
整个 `0x70` 段和两个字段均可缺省；未下发的灯保持原状态，不触发控制。

| tag | 含义 | 控制命令字 | 字段长度和值 |
| --- | --- | --- | --- |
| `0x01` | 麦克风灯 | `0x610E` | 1 字节，`0` 关、`1` 开 |
| `0x02` | 摄像头灯 | `0x610F` | 1 字节，`0` 关、`1` 开 |

```text
两个灯打开：AA 55 00 0C 35 70 00 08 01 00 01 01 02 00 01 01
仅关麦克风灯：AA 55 00 08 35 70 00 04 01 00 01 00
仅关摄像头灯：AA 55 00 08 35 70 00 04 02 00 01 00
```

外层长度包含命令字；段长度只包含 TLV 字段；不附加 CRC。
字段顺序不限，通过 `Dev_Switch_Ctrl` 控制对应灯，每个实际下发的字段执行一次。
未知 tag 跳过；已知 tag 长度不为 1、值不是 0/1、重复 tag 或整帧长度错误时，整帧拒绝，不执行部分控制。
`0x70` 仅处理 `0x35` 下行，不加入周期扫描、增量上报或全量 Snapshot。

主机 C 行为测试：`python -m unittest discover -s tests -p test_v851_reset_firmware.py -k indicator_leds`。


