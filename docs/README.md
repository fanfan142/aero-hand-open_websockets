# Aero Hand Open - WebSocket Communication Suite

## 扩展文档

本文档目录包含本项目的补充说明、验收记录与历史分析。

### 文档列表

| 文档 | 说明 |
|------|------|
| [CONTROL_PROTOCOL.md](../protocol/CONTROL_PROTOCOL.md) | 通信协议完整定义（WebSocket JSON 与 USB 二进制帧） |
| [bluetooth-and-transport-assessment.md](bluetooth-and-transport-assessment.md) | 当前分支 WiFi / USB / BLE 实现范围与尚未完成的真机验收 |
| [v1.6.0-quickstart.md](v1.6.0-quickstart.md) | v1.6.0 候选版三步校准与 BLE 连接说明 |
| [v1.6.0-ble-calibration-plan.md](v1.6.0-ble-calibration-plan.md) | v1.6.0 引导式校准与 BLE 契约及云端证据 |
| [v1.6.0-rc1-device-acceptance.md](v1.6.0-rc1-device-acceptance.md) | v1.6.0-rc1 真实设备验收记录（仅对应 rc1，尚未通过；rc2 未执行） |
| [v1.5.8-acceptance.md](v1.5.8-acceptance.md) | v1.5.8 实机反馈与验收记录（历史，早于 BLE 与引导式校准） |
| [firmware-v0.2.0-app-compatibility-audit.md](firmware-v0.2.0-app-compatibility-audit.md) | 固件 v0.2.0 与 App 兼容性审计（2026-06/07 历史审计） |
| [固件版本分析.md](固件版本分析.md) | 上游固件版本来源与差异分析（历史） |

### 项目结构

```text
aero-hand-open_websockets/
├── android/          # Android 控制应用（WiFi / USB / BLE、手势跟随）
├── c_dll/            # C ABI WebSocket 客户端库
├── esp32_wifi/       # 独立 ESP32 WiFi + WebSocket 固件与网页客户端
├── firmware_src/     # 上游原始串口固件源码（v0.1.0–v0.2.0）
├── firmware_ws/      # 多版本 WebSocket 改造固件（v0.2.0 为当前统一固件）
├── firmware_bin/     # 历史 Arduino 构建产物，不用于当前 App
├── protocol/         # 通信协议定义
├── python_bridge/    # Python WebSocket 桥接 / SDK
├── scripts/          # 固件构建与协议契约检查脚本
└── docs/             # 本文档目录
```

### 相关链接

- [上游项目 TetherIA/aero-hand-open](https://github.com/TetherIA/aero-hand-open)
- [本项目 GitHub 仓库](https://github.com/fanfan142/aero-hand-open_websockets)
