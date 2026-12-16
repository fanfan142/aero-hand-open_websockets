# Aero Hand WiFi ESP32 固件

ESP32 WiFi 控制固件，支持 AP 热点模式和 WebSocket 通信。

该目录是独立固件源码与云端编译目标。连续手势跟随和正式左右手发布请使用 `v1.5.5+` Release 中的 `firmware_v0.2.0_lefthand.bin` / `firmware_v0.2.0_righthand.bin`，或与当前 App 同一提交的 Firmware CI artifact；只有明确回传 `protocol_version >= 2` 的构建才支持完整配网。仓库根目录 `firmware_bin/` 是缺少当前 App 完整协议的历史镜像。

## 功能特性

- WiFi AP 模式：ESP32 开启热点，手机/电脑直连控制
- WiFi STA 模式：保存路由器 SSID/密码并用静态 IP 入网
- 上电初始化后自动执行一次 homing 归位
- WebSocket 服务端：接收 JSON 指令控制机械手
- 完整协议支持：单关节/多关节控制、状态查询、归零、WiFi 配网

## 硬件要求

- ESP32-S3 开发板
- 已配置 DC-DC 降压模块（输出 5V）
- 已连接舵机控制板

## 接线

| ESP32 | 舵机控制板 |
|-------|------------|
| GPIO2 (RX) | TX |
| GPIO3 (TX) | RX |
| GND | GND |

引脚来自 `config.h` 的 `SERVO_RX_PIN 2` / `SERVO_TX_PIN 3`（与 `firmware_ws/v0.2.0` 一致）；接线前请对照实际板型丝印确认。

## Arduino IDE 配置

1. 安装 ESP32 开发板支持
   - 工具 -> 开发板 -> 开发板管理器 -> 搜索 "esp32" -> 安装

2. 选择开发板
   - 工具 -> 开发板 -> ESP32 Arduino -> "XIAO_ESP32S3" 或你的具体型号

3. 安装依赖库（库管理器搜索安装）
   - **ArduinoJson**（7.x，CI 使用 7.3.1）
   - **WebSockets** by Markus Sattler / links2004（`WebSocketsServer`，CI 使用 2.6.1；不是 ESP32 内置库）

4. 上传
   - 选择正确的端口
   - 上传 sketch

## 配置

在 `config.h` 中修改:

```cpp
// WiFi模式: 1=AP热点, 2=STA连接路由器, 3=Dual(优先STA，失败回退AP)
#define WIFI_MODE 1

// 左右手选择: 0=左手(AeroHand_Left), 1=右手(AeroHand_Right)
#define HAND_TYPE 1
#define AP_PASSWORD "12345678"
#define AP_CHANNEL 6

// WebSocket端口
#define WS_PORT 8765

// STA 默认连接参数；静态网络可只改 IP，其它项保持默认
#define STA_SSID "Your_WiFi_SSID"
#define STA_PASSWORD "Your_WiFi_Password"
#define STA_STATIC_IP "192.168.1.210"
#define STA_GATEWAY "192.168.1.1"
#define STA_SUBNET "255.255.255.0"
#define STA_DNS1 "192.168.1.1"
#define STA_DNS2 "114.114.114.114"
```

运行后也可通过 Android App 下发并保存 STA 配置。配网响应会回传客户端的 `request_id` 与 `command_type`，App 收到匹配 ACK 和完整 `wifi_status` 后才允许切换网络。

## 云端构建

`.github/workflows/firmware_ci.yml` 在 push、Pull Request 或手动触发时执行：

1. 固件 checker 单元测试；
2. 源码协议契约检查；
3. PlatformIO 云端编译；
4. 生成 bin 协议契约检查；
5. 上传 `firmware-ci-bin` artifact。

## 真机测试

固件上传后:
1. ESP32 初始化并执行一次 homing
2. ESP32 会创建热点：`config.h` 中 `HAND_TYPE == 0` 为 "AeroHand_Left"，否则为 "AeroHand_Right"（默认密码 `12345678`）
3. 手机/电脑连接该热点
4. App 或浏览器连接 `192.168.4.1:8765`
5. App 可扫描 2.4GHz WiFi，填写密码和静态网络参数
6. 下发配置后 ESP32 切换到 STA，之后使用静态 IP 继续控制机械手

## 协议格式

详见 `../../../protocol/CONTROL_PROTOCOL.md`
