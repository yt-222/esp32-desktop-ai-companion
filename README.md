# 小诺 · 基于 ESP32 的桌面语音陪伴机器人

![license](https://img.shields.io/badge/license-MIT-blue.svg)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.2.3-green.svg)
![target](https://img.shields.io/badge/target-ESP32--S3-orange.svg)
![status](https://img.shields.io/badge/status-working%20prototype-brightgreen.svg)

> 毕业设计项目：一个能听、会说、有表情的桌面陪伴机器人。
> 离线语音模块负责唤醒，ESP32-S3 负责拾音、联网与表情动作，ASR / LLM / TTS 全部走云端，**不需要电脑常开**。

<p align="center">
  <img src="docs/images/state-machine.png" width="720" alt="会话状态机">
</p>

## 它能做什么

| 能力 | 现状 |
|---|---|
| 唤醒 | ASRPRO 离线识别"小诺同学"，串口发 `WAKE`；ESP32 收到后 350 ms 开录 |
| 听 | INMP441 + 自适应 VAD：1.5–2 m 正常音量可用，静音 900 ms 自动收尾，最长 15 s |
| 懂 | 云端 ASR（Qwen3-ASR）→ 大模型（DeepSeek-V4-Flash 流式）→ 按句流式合成 |
| 说 | MAX98357A + 8Ω/3W 喇叭，边收边播，说完到第一声约 3.3–3.5 s |
| 闭嘴 | "小诺同学保持安静" 立刻停播并闭麦，3 s 内的唤醒帧被丢弃；再叫名字才恢复 |
| 有表情 | OLED 四行状态、WS2812B 三颗灯随状态呼吸/彗星、双 SG90 摆动与点头 |
| 省钱 | 单轮约 ¥0.005；空闲不录音、不上传 |

## 硬件

<p align="center">
  <img src="docs/images/wiring.png" width="820" alt="接线总览">
</p>

主控 ESP32-S3-N16RA8（16 MB flash / 8 MB PSRAM），外设见 [docs/hardware.md](docs/hardware.md)（含完整引脚表与供电注意事项）。
一句话版：麦克风 4/5/6、OLED 8/9、功放 15/16/17、灯带 18、舵机 10/11、ASRPRO 43/44。

## 快速开始

```powershell
# 1) 配好 ESP-IDF v5.2.3 环境后
git clone https://github.com/yt-222/esp32-desktop-ai-companion.git
cd esp32-desktop-ai-companion

# 2) 写入自己的 Wi-Fi 与云端密钥（只落在本地 sdkconfig，永不提交）
idf.py menuconfig     # Companion robot -> Wi-Fi SSID / password / API key

# 3) 构建与烧录
idf.py set-target esp32s3
idf.py -p COM25 build flash monitor
```

要求：ESP-IDF **v5.2.3**、Python 3.9+、`esp32s3` 目标。固件自带 7445 字的 GB2312 点阵字库，无需额外分区工具。

## 仓库结构

```
├── main/                    固件（main.c / display.c / motion.c / Kconfig.projbuild / assets 字库）
├── components/              本地 vendored 组件（esp_websocket_client，Apache-2.0）
├── docs/                    设计文档、排错手册、路线图、历史记录
├── tools/                   开发脚本（串口监听、字库生成、云端探针、密钥扫描…）
├── partitions.csv           自定义分区表（factory 3 MB）
├── sdkconfig.defaults       公开默认配置（不含任何真实凭证）
├── PROJECT_MEMORY.md        项目记忆：状态、参数、决策、待办（新对话先读这个）
├── AGENTS.md                协作约定（给 AI 代理与贡献者）
└── CHANGELOG.md             里程碑变更记录
```

## 文档

| 文档 | 内容 |
|---|---|
| [PROJECT_MEMORY.md](PROJECT_MEMORY.md) | **入口**：当前状态、参数表、问题-解法、下一步 |
| [docs/architecture.md](docs/architecture.md) | 分层架构、任务划分、DSP 前端、状态机 |
| [docs/hardware.md](docs/hardware.md) | 物料清单、引脚表、供电与地线处理 |
| [docs/cloud-protocol.md](docs/cloud-protocol.md) | 云端三段调用、时延预算、失败模式与成本 |
| [docs/troubleshooting.md](docs/troubleshooting.md) | 症状 → 根因 → 处置（含串口/OLED/功放/灯带） |
| [docs/roadmap.md](docs/roadmap.md) | 阶段进度与后续计划 |
| [docs/history/PROJECT_CONTEXT.md](docs/history/PROJECT_CONTEXT.md) | 完整技术日志（每一次实验与证据） |
| [CHANGELOG.md](CHANGELOG.md) | 按日期的里程碑 |

## 实测数据

| 指标 | 值 |
|---|---|
| 说完 → 第一声 | 3.3–3.5 s（最好 3.0 s） |
| ASR / LLM / TTS 首包 | 0.9–2.2 s / 0.4–2.4 s / 0.2–0.3 s |
| 录音上限 | 15 s（480,000 B PCM，走 PSRAM） |
| 单轮成本 | ≈ ¥0.005 |

## 状态

原型可用：语音闭环、会话控制、OLED/灯带/舵机联动均已实机验证。
外观结构（阶段 D）与打断（barge-in）未完成，详见 [docs/roadmap.md](docs/roadmap.md)。

## 许可

代码以 [MIT](LICENSE) 许可发布；OLED 点阵字库由 [Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC)（CJK）与 [Cascadia Mono](https://github.com/microsoft/cascadia-code)（ASCII）栅格化生成，两者均为 SIL OFL 1.1，详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 与 [licenses/OFL-1.1.txt](licenses/OFL-1.1.txt)。
