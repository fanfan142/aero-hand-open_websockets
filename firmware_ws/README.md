# WebSocket 固件 (firmware_ws)

本目录包含将原始串口固件改造为 WiFi + WebSocket 通信的版本。

## 目录结构

```
firmware_ws/
├── README.md              # 本文件
├── generate_ws_firmware.py # 生成脚本
├── lib/                   # 共享库文件
│   ├── config.h           # 通用配置
│   ├── webSocketServer.h  # WebSocket服务器头文件
│   └── webSocketServer.cpp # WebSocket服务器实现
├── v0.1.0/               # 原始版本 v0.1.0 + WebSocket
│   ├── firmware.ino       # 主程序
│   ├── HandConfig.h       # 原始文件
│   ├── Homing.cpp        # 原始文件
│   ├── Homing.h          # 原始文件
│   ├── config.h           # 配置 (同lib/)
│   └── webSocketServer.*  # 服务器 (同lib/)
├── v0.1.3/               # 原始版本 v0.1.3 + WebSocket
├── v0.1.4/               # 原始版本 v0.1.4 + WebSocket
├── v0.1.5/               # 原始版本 v0.1.5 + WebSocket
└── v0.2.0/               # 原始版本 v0.2.0 + WebSocket
```

**注意**: v0.1.x 目录只含源码与共享库文件，构建需通过 `scripts/build_versions.py` 生成 PlatformIO 工程（见下文“编译”）。v0.2.0 为当前统一固件，额外实现 USB CDC、BLE GATT 与 mDNS，并保留 `v0.2.0/firmware/firmware.ino` 作为与顶层 `firmware.ino` 逐字节一致的镜像。

Android App 的完整静态 IP 配网仅对声明 `protocol_version >= 2` 的当前固件开放。发布产物应来自 `v1.5.5+` Release，或来自与 App 同一提交的 Firmware CI artifact。v0.1.x 虽支持 WebSocket 控制和旧 SSID/密码配置，但不会保存或回传静态 IP、网关、子网和 DNS；未声明协议版本的旧 v0.2.0 也没有关联 ACK，二者都不能作为当前 App 的 AP→STA 推荐固件。

## 版本差异

| 版本 | 热保护 | 初始扭矩 | 特性 |
|------|--------|----------|------|
| v0.1.0 | 无 | 1023 | 基础版本 |
| v0.1.3 | 50°C / 200 | 700 | 添加热保护 |
| v0.1.4 | 70°C / 500 | 700 | 更宽松的热保护 |
| v0.1.5 | 70°C / 500 | 700 | 修复电机配置问题 |
| v0.2.0 | 70°C / 500 | 700 | 拇指归位偏移优化 |

## 改造说明

### 主要变更

1. **通信方式变更**
   - 原始: Serial (USB) 16字节二进制协议
   - 改造后: WiFi + WebSocket + JSON协议

2. **保留的核心功能**
   - HLSCL 舵机控制库
   - TaskSyncRead_Core1 核心1同步读取任务
   - 软限位保护
   - 热保护功能 (v0.1.3+)
   - Homing 归位模块

3. **新增功能**
   - WiFi AP/STA 模式
   - WebSocket 服务器
   - JSON 命令解析
   - v0.2.0 配网 `request_id` / `command_type` 关联确认

### 代码变更说明

在原始代码中，需要变更的部分已用注释标记：

```cpp
// ============================================
// WiFi / WebSocket 相关头文件 (新增)
// ============================================
#include <WiFi.h>
#include <WebSocketsServer.h>
#include <ArduinoJson.h>
#include "webSocketServer.h"
```

setup() 和 loop() 中的变更：

```cpp
// 原有串口初始化 (已注释)
// Serial.begin(921600);

// 新增 WiFi 初始化
setupWiFi();
wsServer.begin(WS_PORT);

// 原有 loop 中的串口处理 (已注释)
// if (Serial.available() >= 16) { ... }

// 新增 WebSocket 处理
wsServer.loop();
```

## WebSocket 命令协议

### 连接

连接地址: `ws://<ESP32_IP>:8765/`

### 命令格式

```json
// 单关节控制
{"type": "joint_control", "data": {"joint_id": "index_proximal", "angle": 45.0, "duration_ms": 500}}

// 多关节控制
{"type": "multi_joint_control", "data": {"joints": [{"joint_id": "thumb_proximal", "angle": 30.0}], "duration_ms": 500}}

// 归位
{"type": "homing"}

// 获取状态
{"type": "get_states"}
```

### 响应格式

```json
// 成功响应
{"type": "response", "success": true, "timestamp": 12345, "data": {"executed": true}}

// 错误响应
{"type": "response", "success": false, "timestamp": 12345, "error": {"code": "COMMAND_ERROR", "message": "Invalid joint_id"}}

// 状态响应
{"type": "states_response", "success": true, "timestamp": 12345, "data": {"joints": [{"joint_id": "index_proximal", "angle": 0.0, "load": 0.0}]}}
```

## 编译

正式产物由 GitHub Actions 编译。Firmware CI 构建 v0.2.0 左右手并检查生成 bin 的完整协议标记；版本标签由 Firmware Release 生成可烧录资产。仓库 `firmware_bin/` 中的历史 Arduino 镜像不属于这条发布链。

各版本目录不含 `platformio.ini`；平台工程由 `scripts/build_versions.py` 生成到 `firmware_ws_build/<version>/<hand>/`（v0.2.0 自动追加 NimBLE 依赖与 `espressif32@6.10.0`）：

```bash
# 生成并编译全部版本（需要平台工具 pio）
python scripts/build_versions.py

# 只准备并编译推荐的 v0.2.0 左右手
python -c "from scripts.build_versions import create_project; create_project('v0.2.0', 'lefthand'); create_project('v0.2.0', 'righthand')"
pio run -d firmware_ws_build/v0.2.0/lefthand -e esp32-s3-devkitc-1
pio run -d firmware_ws_build/v0.2.0/righthand -e esp32-s3-devkitc-1
```

v0.2.0 还依赖 `h2zero/NimBLE-Arduino@2.3.6`；直接用 Arduino IDE 打开 `firmware_ws/v0.2.0/` 时需自行在库管理器安装 NimBLE-Arduino、ArduinoJson 与 WebSockets 库。

## 配置

在 `config.h` 中修改:

```cpp
// WiFi 模式: 1=AP, 2=STA, 3=DUAL（优先 STA，失败回退 AP）
#define WIFI_MODE 1

// AP 模式配置：热点名由构建目标决定（lefthand 为 AeroHand_Left，righthand 为 AeroHand_Right）
#define AP_PASSWORD "12345678"
#define AP_CHANNEL 6

// WebSocket 端口
#define WS_PORT 8765
```

---
*最后更新: 2026-12-16*
