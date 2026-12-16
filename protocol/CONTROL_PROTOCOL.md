# Aero Hand Open - 通信协议文档

*Created: 2026/3/28 · Updated: 2026/12/16*
*Version: 1.2*

---

## 1. 概述

本文档定义 Aero Hand Open 机械手的上位机通信协议，支持两种传输模式：

| 模式 | 传输层 | 端口 | 说明 |
|------|--------|------|------|
| WebSocket | TCP | 8765 | 建议用于局域网/无线控制 |
| Serial | USB CDC | COMx, 921600 baud | 官方 16 字节二进制帧，见第 4 节 |

---

## 2. 控制指令格式

### 2.1 WebSocket JSON 格式

设备建立连接后应先发送能力握手：

```json
{
  "type": "hand_info",
  "hand_type": "Left",
  "firmware_type": "firmware_ws",
  "firmware_version": "v0.2.0",
  "protocol_version": 2
}
```

固件还可能附带 `wifi_mode`、`configured_wifi_mode`、`ip`、`mdns_host` 等运行信息；能力判定以 `firmware_type` 与 `protocol_version` 为准。

能力矩阵：

| 固件 | `actuator_control` | 完整静态 IP 配网 |
|------|--------------------|------------------|
| `firmware_ws` v0.2.0 + `protocol_version >= 2` | 支持 | 支持 |
| 未声明 `protocol_version` 的旧 v0.2.0 | 支持 | App 禁用，需更新同版本发布固件 |
| `firmware_ws` v0.1.x | 支持 | 不支持，仅有旧 SSID/密码字段 |
| 当前 `esp32_wifi` 源码 | 支持 | 支持 |
| 无 `firmware_type` 的旧固件 | App 降级为 `multi_joint_control` | 不支持 |

**单关节控制：**
```json
{
  "type": "joint_control",
  "timestamp": 1711641600000,
  "data": {
    "joint_id": "index_proximal",
    "angle": 45.0,
    "duration_ms": 500
  }
}
```

**多关节同步控制：**
```json
{
  "type": "multi_joint_control",
  "timestamp": 1711641600000,
  "data": {
    "joints": [
      {"joint_id": "index_proximal", "angle": 45.0},
      {"joint_id": "index_middle", "angle": 30.0},
      {"joint_id": "index_distal", "angle": 15.0}
    ],
    "duration_ms": 500
  }
}
```

**7执行器直控（Android WiFi 推荐）：**
```json
{
  "type": "actuator_control",
  "timestamp": 1711641600000,
  "data": {
    "actuators": [
      {"id": 0, "angle": 0.0},
      {"id": 1, "angle": 20.0},
      {"id": 2, "angle": 35.0},
      {"id": 3, "angle": 80.0},
      {"id": 4, "angle": 80.0},
      {"id": 5, "angle": 80.0},
      {"id": 6, "angle": 80.0}
    ],
    "duration_ms": 500
  }
}
```

`duration_ms` 是客户端节奏提示。v0.2.0 推荐固件以固定 20 ms 周期应用最新目标，当前不会严格按该字段做轨迹插值。

**查询关节状态：**
```json
{
  "type": "get_states",
  "timestamp": 1711641600000
}
```

**归零/回原点：**
```json
{
  "type": "homing",
  "timestamp": 1711641600000
}
```

**下发 WiFi STA 静态配置：**
```json
{
  "type": "wifi_config_set",
  "request_id": "7-41",
  "timestamp": 1711641600000,
  "data": {
    "sta_ssid": "Lab_2G",
    "sta_password": "password",
    "sta_static_ip": "192.168.1.210",
    "sta_gateway": "192.168.1.1",
    "sta_subnet": "255.255.255.0",
    "sta_dns1": "192.168.1.1",
    "sta_dns2": "114.114.114.114"
  }
}
```

**切换 STA / AP 与查询 WiFi 状态：**
```json
{"type": "wifi_connect_sta", "request_id": "7-42", "timestamp": 1711641600000}
{"type": "wifi_start_ap", "request_id": "7-43", "timestamp": 1711641600000}
{"type": "wifi_clear_sta", "request_id": "7-44", "timestamp": 1711641600000}
{"type": "wifi_status", "timestamp": 1711641600000}
```

**WiFi 状态响应：**
```json
{
  "type": "wifi_status",
  "protocol_version": 2,
  "request_id": "7-41",
  "timestamp": 1711641600100,
  "data": {
    "mode": "AP",
    "ip": "192.168.4.1",
    "sta_ssid": "Lab_2G",
    "sta_static_ip": "192.168.1.210",
    "sta_gateway": "192.168.1.1",
    "sta_subnet": "255.255.255.0",
    "sta_dns1": "192.168.1.1",
    "sta_dns2": "114.114.114.114"
  }
}
```

`sta_static_ip` 到 `sta_dns2` 可全部自定义；只修改静态 IP 时，网关、子网与 DNS 可使用默认值。完整配网能力要求状态响应真实包含这五个字段，客户端不得为缺失字段补默认值后据此宣告成功。

配网因果顺序：

1. 客户端订阅响应后发送带唯一 `request_id` 的 `wifi_config_set`。
2. 固件保存配置，返回相同 `request_id`、`command_type=wifi_config_set` 的成功 ACK，并发送相同 `request_id` 的 `wifi_status`。
3. 客户端同时确认 ACK、SSID、静态 IP 和完整静态网络字段。
4. 客户端发送新的 `wifi_connect_sta` 请求，等待其匹配 ACK 后才提示用户切换手机网络和目标 Host。

`wifi_start_ap` 与 `wifi_clear_sta` 同样必须等待匹配 ACK；WebSocket `send()` 返回 `true` 只表示 OkHttp 已入队，不代表设备执行成功。

### 2.2 关节ID映射表

| joint_id | 描述 | 舵机ID |
|----------|------|--------|
| thumb_proximal | 拇指近端 | 0 |
| thumb_distal | 拇指远端 | 1 |
| index_proximal | 食指近端 | 2 |
| index_middle | 食指中端 | 3 |
| index_distal | 食指远端 | 4 |
| middle_proximal | 中指近端 | 5 |
| middle_middle | 中指中端 | 6 |
| middle_distal | 中指远端 | 7 |
| ring_proximal | 无名指近端 | 8 |
| ring_middle | 无名指中端 | 9 |
| ring_distal | 无名指远端 | 10 |
| pinky_proximal | 小指近端 | 11 |
| pinky_middle | 小指中端 | 12 |
| pinky_distal | 小指远端 | 13 |
| thumb_rotation | 拇指旋转 | 14 |

### 2.3 响应格式

**成功响应：**
```json
{
  "type": "response",
  "success": true,
  "command_type": "wifi_connect_sta",
  "request_id": "7-42",
  "timestamp": 1711641600100,
  "data": {
    "command_type": "wifi_connect_sta",
    "request_id": "7-42",
    "message": "STA switch scheduled",
    "executed": false
  }
}
```

`wifi_connect_sta`、`wifi_start_ap`、`wifi_clear_sta` 的匹配 ACK 表示命令已接受并进入调度，`executed` 为 `false`，不代表网络切换已经完成；实际网络状态需在重连后由 `wifi_status` / `hand_info` 确认。

**状态响应（查询指令）：**
```json
{
  "type": "states_response",
  "success": true,
  "timestamp": 1711641600100,
  "data": {
    "joints": [
      {"joint_id": "index_proximal", "angle": 45.0, "load": 0.3},
      {"joint_id": "index_middle", "angle": 30.0, "load": 0.2}
    ]
  }
}
```

**错误响应：**
```json
{
  "type": "response",
  "success": false,
  "timestamp": 1711641600100,
  "error": {
    "code": "INVALID_ANGLE",
    "message": "Angle 150.0 exceeds maximum limit 90.0"
  }
}
```

### 2.4 错误码表

| 错误码 | 说明 |
|--------|------|
| COMMAND_ERROR | 固件 WebSocket 服务端（`firmware_ws v0.2.0`、`esp32_wifi`）当前统一返回的通用拒绝码 |
| INVALID_ANGLE | 角度值超出范围 |
| INVALID_JOINT_ID | 无效的关节ID |
| INVALID_COMMAND | 指令字段缺失、未知指令或时长超范围 |
| PARSE_ERROR | JSON 解析失败 |
| SERVO_ERROR | 舵机通信错误 |
| TIMEOUT | 指令执行超时 |
| SERIAL_ERROR | 串口通信错误 |

> `firmware_ws v0.2.0` 与 `esp32_wifi` 的 WebSocket 错误响应目前统一返回 `COMMAND_ERROR`；`INVALID_*`、`PARSE_ERROR`、`SERIAL_ERROR` 等由 Python Bridge 使用（`SERVO_ERROR`、`TIMEOUT` 已定义但当前未使用）。C DLL 的返回值使用 `aero_ws.h` 中的 `AERO_WS_*` 错误码，两者不是同一套枚举。

---

## 3. 角度范围定义

| 关节 | 最小角度 | 最大角度 | 默认角度 |
|------|----------|----------|----------|
| proximal (近端) | 0° | 90° | 0° |
| middle (中端) | 0° | 90° | 0° |
| distal (远端) | 0° | 90° | 0° |
| thumb_rotation | -30° | 30° | 0° |

Python Bridge 对 `thumb_proximal` 按拇指 CMC 屈曲校验为 0°–55°；固件与该表按 0°–90° 处理。

---

## 4. 串口二进制协议（官方 USB CDC 帧）

Python Bridge、Android USB 模式与 `firmware_src/` 官方固件使用同一 16 字节帧，小端序，波特率 **921600**：

| 字节位置 | 长度 | 内容 |
|----------|------|------|
| 0 | 1 | 操作码 opcode |
| 1 | 1 | 保留位（0x00） |
| 2–15 | 14 | 7 个小端 `uint16` 数值（0–65535） |

操作码：

| 操作码 | 名称 | 请求 payload | 回复 |
|--------|------|--------------|------|
| `0x11` | `CTRL_POS` | 7 个执行器的归一化目标位置 | 无 ACK（写入即返回） |
| `0x22` | `GET_POS` | 7 个 0 | 相同 opcode + 7 个当前执行器位置 |
| `0x01` | `HOMING` | 7 个 0 | 归位完成后返回 `0x01` 且 7 个值全 0；非零表示失败 |

数值归一化：`raw = floor((actuation - lower) / (upper - lower) * 65535)`（Python Bridge 与 Android 均按截断取整，Android 再限幅到 0–65535），角度单位为度。7 个通道依次为拇指外展、拇指屈曲、拇指肌腱以及食指/中指/无名指/小指屈曲，各通道上下限见 Android `ControlDefinitions`（`Protocol.kt`）与 `python_bridge/aero_ws_python/serial_hand.py`（其上下限取自 `aero-open-sdk` 的 `AeroHandConstants`）；具体关节到执行器的换算由官方 SDK 的运动学模型完成。

- `CTRL_POS` / `GET_POS` / `HOMING` 的 16 字节布局由 `struct "<2B7H"` 定义。
- 回复可能被串口驱动拆成多次短读，接收方必须按字节缓冲直到收齐 16 字节。
- 归位最长可能等待约 175 秒，调用方需自行设置足够的超时。

---

## 5. 使用示例

### 5.1 Python 调用示例

```python
from aero_ws_python import AeroWebSocketClient

client = AeroWebSocketClient("192.168.1.100", 8765)
client.connect()

# 控制单关节
client.set_joint("index_proximal", 45.0, duration_ms=500)

# 控制多关节
client.set_multi_joints([
    {"joint_id": "index_proximal", "angle": 45.0},
    {"joint_id": "index_middle", "angle": 30.0}
], duration_ms=500)

# 获取状态
states = client.get_states()
print(states)

client.disconnect()
```

### 5.2 C DLL 调用示例

```c
#include "aero_ws.h"

// 创建句柄，再连接
AeroWSHandle handle = aero_ws_create("192.168.1.100", 8765);
if (handle != NULL && aero_ws_connect(handle, 5000) == AERO_WS_OK) {
    // 单关节控制
    aero_ws_set_joint(handle, "index_proximal", 45.0f, 500);

    // 多关节控制
    AeroJoint joints[] = {
        {"index_proximal", 45.0f, 0.0f},
        {"index_middle", 30.0f, 0.0f},
    };
    aero_ws_set_joints(handle, joints, 2, 500);

    // 获取状态（max_count 为最多接收的关节数 15）
    AeroStates states = {0};
    if (aero_ws_get_states(handle, &states, 15) >= 0) {
        aero_ws_free_states(&states);
    }
}

// 断开并销毁
aero_ws_disconnect(handle);
aero_ws_destroy(handle);
```

---

## 6. 技术参数

| 参数 | 值 |
|------|-----|
| 建议控制频率 | 20-50 Hz |
| 单指令处理延迟 | < 20 ms |
| WiFi 传输距离 (AP模式) | < 5m |
| WiFi 频段 | 2.4 GHz |
| USB 串口波特率 | 921600 |
