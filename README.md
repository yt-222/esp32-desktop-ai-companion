# 小诺 · 基于 ESP32 的桌面语音陪伴机器人

![license](https://img.shields.io/badge/license-MIT-blue.svg)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.2.3%20%2F%206.0.1-green.svg)
![target](https://img.shields.io/badge/target-ESP32--S3-orange.svg)
![status](https://img.shields.io/badge/status-working%20prototype-brightgreen.svg)

> 毕业设计项目：一个能听、会说、有表情的桌面陪伴机器人。
> 离线语音模块负责唤醒，ESP32-S3 负责拾音、联网与表情动作，ASR / LLM / TTS 全部走云端，**不需要电脑常开**。

<p align="center">
  <img src="docs/images/state-machine.png" width="720" alt="会话状态机">
</p>

## 两条固件路线（同一块板子，都能跑）

| | A. 自研固件（`main/`） | B. 小智移植（`port/`） |
|---|---|---|
| 来源 | 本仓库从零写起 | [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) v2.6.0 + 我们的板级 |
| 云端 | 直连 SiliconFlow（自己的 key） | 接小智官方云 xiaozhi.me |
| 传输 | 16 kHz WAV 上传 + 常驻 TLS 流式播放 | Opus 60 ms 帧，WebSocket 全程流式 |
| 首响 | **2.04 s**（16 回合中位） | 未系统测量（体感更快） |
| 外观层 | 16 态 OLED 表情 + 7 灯 + 双舵机，全部自己控制 | 灯带/舵机已接回；屏幕用 xiaozhi 自带表情 |
| 成本 | ≈ ¥0.005/轮 | 官方云限免 |
| 适配场景 | 想彻底掌控、离线可用的版本 | 想快速得到"成熟交互"的版本 |

**设备上现在跑的是 B（`0x265290`）**，已绑定 xiaozhi.me，唤醒走 ASRPRO 的 `WAKE` 串口帧。

## 它能做什么

| 能力 | 现状 |
|---|---|
| 唤醒 | ASRPRO 离线识别"小诺同学"，串口发 `WAKE`；两条固件都认这帧 |
| 听 | INMP441 + 自适应 VAD：1.5–2 m 正常音量可用，静音 600–900 ms 收尾，最长 15 s |
| 懂 | 自研：Qwen3-ASR → Qwen3.5-9B（带 3 轮记忆、情绪标签）；小智：服务端 ASR/LLM/TTS 流水线 |
| 说 | MAX98357A + 8Ω/3W 喇叭；自研版边收边播 + 句间零空隙 + 叫名字可打断 |
| 闭嘴 | 自研版"小诺同学保持安静"立刻停播并闭麦；小智版按 BOOT 或静默 10–12 s 自动退出 |
| 有表情 | 自研版 16 态表情（眨眼/瞳孔飘移/嘴型）+ 7 颗灯带 + 双舵机；小智版灯带与舵机已接 |
| 省钱 | 自研单轮 ≈ ¥0.005；空闲不录音、不上传 |

## 硬件

<p align="center">
  <img src="docs/images/wiring.png" width="820" alt="接线总览">
</p>

主控 ESP32-S3-N16RA8（16 MB flash / 8 MB PSRAM），外设见 [docs/hardware.md](docs/hardware.md)（含完整引脚表、载板网表核对与供电注意事项）。
一句话版：麦克风 4/5/6、OLED 8/9、功放 15/16/17、灯带 18、舵机 10/11、ASRPRO 43/44、BOOT 0。

## 快速开始

### A. 自研固件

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

### B. 小智移植

需要 ESP-IDF **v6.0.1**（上游要求，不支持 5.x）。完整步骤、引脚对照与"怎么结束对话/换声音"见
[port/xiaozhi-companion-s3/README.md](port/xiaozhi-companion-s3/README.md)：把 `port/` 下 5 个板级文件放进上游 `main/boards/companion-s3/`，
补 `Kconfig.projbuild` 与 `CMakeLists.txt` 的板级分支，然后 `idf.py -p COM25 flash`，手机配网后在 xiaozhi.me 输入 6 位激活码。

## 仓库结构

```
├── main/                    自研固件（main.c / display.c / face.c / motion.c / http_keepalive.c / Kconfig / assets 字库）
├── port/xiaozhi-companion-s3/   小智固件板级（config.h / companion_s3.cc / companion_strip.* / companion_motion.* / README）
├── components/              本地 vendored 组件（esp_websocket_client，Apache-2.0）
├── docs/                    设计文档、排错手册、路线图、为什么小智更顺的拆解、历史记录
├── tools/                   31 个开发脚本（串口监听、表情预览、字库生成、云端探针、密钥扫描…）
├── partitions.csv           自定义分区表（factory 3 MB）
├── sdkconfig.defaults       公开默认配置（不含任何真实凭证）
├── PROJECT_MEMORY.md        项目记忆：状态、参数、决策、待办（新对话先读这个）
├── AGENTS.md                协作约定（给 AI 代理与贡献者）
└── CHANGELOG.md             里程碑变更记录
```

## 文档

| 文档 | 内容 |
|---|---|
| [PROJECT_MEMORY.md](PROJECT_MEMORY.md) | **入口**：双固件状态、参数表、问题-解法、下一步 |
| [port/xiaozhi-companion-s3/README.md](port/xiaozhi-companion-s3/README.md) | 小智移植：构建、配网、绑定、状态→灯效/舵机映射 |
| [docs/architecture.md](docs/architecture.md) | 分层架构、任务划分、DSP 前端、表情引擎、状态机 |
| [docs/hardware.md](docs/hardware.md) | 物料清单、引脚表、供电与地线处理、载板网表核对 |
| [docs/cloud-protocol.md](docs/cloud-protocol.md) | 云端三段调用、时延预算、失败模式与成本 |
| [docs/why-xiaozhi-feels-fluid.md](docs/why-xiaozhi-feels-fluid.md) | 小智为什么"顺"：Opus 流式、队列解耦、AFE 的逐项拆解 |
| [docs/troubleshooting.md](docs/troubleshooting.md) | 症状 → 根因 → 处置（含串口/OLED/功放/灯带） |
| [docs/roadmap.md](docs/roadmap.md) | 阶段进度与后续计划 |
| [docs/history/PROJECT_CONTEXT.md](docs/history/PROJECT_CONTEXT.md) | 完整技术日志（每一次实验与证据） |
| [CHANGELOG.md](CHANGELOG.md) | 按日期的里程碑 |

## 实测数据

| 指标 | 自研固件 | 小智移植 |
|---|---|---|
| 说完 → 第一声 | **2.04 s** 中位（1.22–4.47 s，16 回合） | 未测（体感 1.2–1.6 s，待测） |
| ASR 上传 | 0.66–2.18 s | 说话过程中即已流式上传（不占等待） |
| LLM 首 token | 0.7–3.3 s | 服务端内网串联 |
| TTS 首包 | 244–358 ms | — |
| 录音上限 | 15 s（480,000 B PCM，走 PSRAM） | 服务端 VAD 决定 |
| 单轮成本 | ≈ ¥0.005 | 官方云限免 |

## 状态

两条路线都已实机跑通语音闭环：自研版首响 2.04 s 且外观层完全自控；小智版交互成熟、灯带与舵机已接回，屏幕表情仍是官方样式。
外壳结构（阶段 D）未开始，详见 [docs/roadmap.md](docs/roadmap.md)。

最近一次稳定性修复（2026-12-09）：冷启动“花屏 + 全外设卡死”定位为 LVGL `wait_for_flushing` 空转（未调用 `lv_display_flush_ready`），已修复；修复后连续运行 8 分钟 `task_wdt=0`，画面静止时 I2C 零写入。

## 许可

代码以 [MIT](LICENSE) 许可发布；OLED 点阵字库由 [Noto Sans SC](https://fonts.google.com/noto/specimen/Noto+Sans+SC)（CJK）与 [Cascadia Mono](https://github.com/microsoft/cascadia-code)（ASCII）栅格化生成，两者均为 SIL OFL 1.1，详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 与 [licenses/OFL-1.1.txt](licenses/OFL-1.1.txt)。

### Known issue: cold-boot OLED delay (2026-12-09)

On a true power-on the panel stays dark for about 23 s (3.3 V and 5 V both), while the
firmware is usable after ~3 s. Serial traces show the panel ACKed I2C at 502 ms and the
first frame finished at 705 ms, and a diagnostic build that re-initialised the panel every
second for 30 s still lit up only at ~23 s — so this is the module's own power-on
behaviour, not the firmware. The firmware now applies the vendor CH1116 registers
(`0xD9=0xF1, 0xDA=0x12, 0xDB=0x30, 0x8D=0x94`) and repaints the whole screen at 2/5/10/20/40 s
so the content is correct the moment the panel wakes.

**Status (2026-12-14)**: 显示链路 400 kHz + 12 fps 限帧后，播报中 MQTT 音频丢包从 30+ 降到 1，主观流畅；空闲刷新 0 fps。xiaozhi 端口的板级源码已同步进 `port/xiaozhi-companion-s3/`。
