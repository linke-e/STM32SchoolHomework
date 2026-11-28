# ESP8266 Gateway Firmware（T-02 / Agent 02）

独立 Wi-Fi/MQTT 网关：STM32 通过 UART（115200 8N1，帧化 JSON v1.2）接入，
本固件完成 Wi-Fi/MQTT、帧解析与校验、协议转换、命令转发与响应回传、LWT、
事件与状态发布。目标硬件：ESP-01S（1 MB Flash）+ 转接底板。

**当前状态**：M1 实现 + SIMULATED 验证完成（ESP 构建 SUCCESS / 宿主 219 断言全绿 /
TV 向量 52 PASS + 1 处 v1.2 有意差异）；HARDWARE 全部 NOT_RUN（见
`tests/reports/RPT-T02-002_hardware.md`）。**未验收**——待 Agent 00 / Agent 01 /
Agent 05 按 Gate 复核。

## 快速开始

```bash
# 0) 前置：PlatformIO（VSCode 插件已装）；平台已安装 espressif8266@3.2.0
# 1) 配置密钥
cp include/gw_secrets.sample.h include/gw_secrets.h   # 填 Wi-Fi 与 EMQX 地址/账号（不入库）
# 2) 构建 + 烧录
pio run
pio run -t upload
# 3) 观察日志（GPIO2 / Serial1，115200）——见 docs/FLASHING.md §5
```

- 构建/烧录细节：**docs/FLASHING.md**
- 交付与测试记录：**docs/DELIVERY_T02.md**、**tests/reports/**
- 开工确认（v1.2 可实施性 + 内存预算）：**docs/KICKOFF_CONFIRMATION.md**
- 队列满载策略：**ADR-0004**（`docs/decisions/ADR/`，Proposed 待审）

## 目录结构

```text
include/    gw_config.h（有界常量）、gw_secrets.sample.h（模板）
src/core/   可移植核心（宿主与 ESP 同源）：解析器/校验/编解码/命令路由/事件/队列
src/platform/  Arduino 壳层：WiFi/MQTT/UART/NTP/日志/UUID
src/main.cpp   编排（非阻塞主循环）
tests/host/    宿主单元测试 + TV 向量适配器（build_host_tests.py / run_tv_adapter.py）
tests/reports/ RPT-T02-001（SIMULATED）/ RPT-T02-002（HARDWARE，NOT_RUN）
docs/          开工确认 / 烧录 / 交付报告
```

## 设计要点（协议锚点）

- **帧层**：v1.2 回扫重同步（完整性未建立→SOF 后回扫；被拒→跳整帧；超时→不回扫），
  五诊断计数器一帧一归因，噪声不计数；坏 CRC 帧不产生任何 MQTT 发布。
- **JSON**：ArduinoJson（结构遍历）+ 自研严格扫描器（整数字面量规则 `1.0/1e3/"1"`
  拒绝、uint32 位宽、顶层 span 原样透传）——语义权威见 `payload_codec`。
- **命令**：八步校验 → 1004/1001/1002/1003 闸门 → 串行转发（1200/300/3 次，
  最坏 4200 ms < Qt 5000 ms）→ timeout/1006；command_id 幂等 LRU 16。
- **MQTT**：CleanSession=true；LWT retained offline（message_id 每连接新生成）；
  连接后重订阅 + retained online；status 60 s 刷新；11 项事件注册表 + 60 s 限频；
  错帧率 60 s 滚动窗口（≥10 → high）。
- **日志**：走 Serial1（GPIO2），绝不污染与 STM32 共用的 UART0。

## 内存预算（R10，实测 RAM 76.5%）

关键缓冲全部静态有界：出站队列 8×1028 B、幂等缓存 16×~512 B、UART 环 2048 B、
解析器 staged/pending 1.6 KB、ArduinoJson 文档 4 KB（堆上单例复用）、命令收件箱
3×584 B；另设堆水位闸门（<8 KB 时 telemetry 应急丢新）。详见 KICKOFF_CONFIRMATION §4。
