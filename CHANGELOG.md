# Changelog

格式参考 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，本项目按里程碑而非语义化版本推进。

## 2026-12-11 新 OLED：CH1116 初始化 + I2C 总线自检

- `port/xiaozhi-companion-s3/companion_s3.cc`：按亿阳 G1030OLEDMK-4P-W 规格书 p.8 整段下发 CH1116 上电序列（`0xAD 0x8A` 电荷泵、`0x33` VPP），替换旧的零散寄存器补丁。
- 面板探测失败时扫描 I2C 总线，前三次打印 `i2c scan: ...`，用于区分接线/供电/地址问题。
- 构建 `0x266630`，已烧 COM25。

## [Unreleased]

### Added

- `port/xiaozhi-companion-s3/companion_strip.*`: WS2812B (7 LEDs, GPIO18) reacting to the xiaozhi device state, with the same palette as the self-developed firmware.
- `port/xiaozhi-companion-s3/companion_motion.*`: two SG90 servos (GPIO10/GPIO11) on a 40 Hz LEDC task, slewing at 3 deg/tick, driven by the same state source as the strip.
- `port/xiaozhi-companion-s3/`: board port that runs the official xiaozhi v2.6.0 firmware on this hardware (INMP441 / MAX98357 / SH1106 / ASRPRO UART wake), verified end to end: Wi-Fi provisioning, activation-code binding, wake word -> listening -> speaking.

### Fixed

- `port/xiaozhi-companion-s3/companion_s3.cc`: the SH1106 panel stays on its uninitialised RAM (full-screen noise) on a cold power cycle because the init sequence is sent before the panel's own power-on reset finishes. Wait 350 ms, retry init, send it twice and clear the frame.
- `PROJECT_MEMORY.md` had been truncated to 3 lines by a PowerShell `Set-Content` round-trip; restored from `9465f02` and rewritten for the two-firmware state.

### Changed

- ASR 上传改为 8 kHz（2:1 盒式平均），同句转写不变、载荷减半。
- 静音收口 800 → 600 ms；TTS 预缓冲 300 → 160 ms。
- LLM 换成 `Qwen/Qwen2.5-7B-Instruct`，首 token 1.1–2.4 s → 0.79–0.93 s。
- 提示词加反编造约束：被问天气/新闻/比分时只说“我连不上网”，实测不再编造。
- 自听修复：播放 DMA 1.02 s → 512 ms，最后一句播完再等 560 ms 排空。


### Added

- `tools/voice_probe.py`: probe which SiliconFlow TTS voice names are valid and measure each one (F0 mean/std, loudness, voiced ratio) against the reference clip.
- `tools/voice_clone.py`: wrapper for SiliconFlow zero-shot voice cloning (`POST /v1/uploads/audio/voice`, list, and synth with the cloned voice).


- 修复追问过滤器把正常长句误判为杂音（12 字上限 → 32 字）、脸谱日志按枚举名输出。
- 会话节奏：静音收口 900→800 ms、空闲窗口 30→180 s；空闲/「保持安静」时播报「我去休息了，有需要随时叫我哟。」，并把待机外观与「保持安静」统一。
- 语音自然度：整段回答合并成一次 TTS（消除句间 TLS 停顿）、尾部补 120 ms 静音与淡入淡出、语速 90%→100%。
- 日志可读性：`stored=` 更名 `pcmE=`，`face -> N` 改为状态名。
- 已烧录待目视确认：`0x149710`（12-06）—— I2C 降到 100 kHz、上电探测重试 8 次、看门狗每 2 s 重探并自动重初始化、连续 8 次写失败自动恢复
- 灯带按实际裁剪改为 7 颗（`CONFIG_COMPANION_LED_COUNT=7`，Kconfig 默认同步为 7）
- 载板网表核对结论写入 `docs/hardware.md` §6（3.3V 未接 ESP32 3V3、无去耦电容、无 I2C 上拉）
- OLED 从"文字状态屏"改成**表情屏**（`main/face.c`），按用户给的 16 宫格设计稿重画：圆角头部轮廓 + 大号实心眼（带高光）+ 小嘴，配 blush / `?` / `Z` / 星星 / 闪电 / 泪滴等小道具；16 种表情（待机/开心/思考/沟通中/聆听/询问/惊讶/生气/委屈/害羞/困倦/休眠/充电/出错/感谢 + 安静），25 fps，状态切换时用一次 140 ms 眨眼盖住硬切
- 去掉屏幕上的 IP 与"小诺 启动中"文字
- 新增 `tools/preview_face.py`（离线渲染各表情，不需要烧录即可看效果）
- 计划：录音"说完即停"（当前房间嘈杂时会录满 15 s）、首响压到 3 s 内、打断（barge-in）

## 2026-11-30

### Changed
- TTS playback is streamed: 375 ms prebuffer for loudness normalisation, then play while downloading
  (previously the whole clip had to arrive before the first sample).

### Added
- Emotion tags: the model prefixes each answer with `<happy>`/`<think>`/...,
  the firmware strips the tag before TTS and drives the face with it.
- Cloud prewarm task: the first turn of a session used to spend ~7.8 s in its
  TLS handshake; the link is now warmed in the background at boot (544 ms).
- Barge-in: saying the wake word while the robot is talking cuts the answer immediately
  (the wake word is recognised by the ASRPRO module, so no AEC is needed).
- Session-scoped conversation: after one wake word the whole session is accepted without repeating the name;
  only quiet / sleep modes require it.
- 100 ms lead-in silence before every answer so the first syllable is not clipped by the I2S DMA start.

- `PROJECT_MEMORY.md`：单文件项目记忆（状态 / 参数 / 问题-解法 / 决策 / 待办）
- `AGENTS.md`：协作约定（构建环境、实机验证协议、提交规则、硬件红线）
- `docs/`：架构、硬件、云端协议、排错、路线图五篇文档 + 两张自制插图
- `tools/`：开发脚本从 `_work/tools` 迁到顶层（`check_secrets.py`、`serial_wav_listener.py` 等 20 个）
- `CHANGELOG.md`、`CONTRIBUTING.md`、`.clang-format`
- `LICENSE`（MIT）、`licenses/OFL-1.1.txt`、`THIRD_PARTY_NOTICES.md`

### Changed
- 表情瞳孔（眼睛里那颗黑点）改成会飘：每 1–3 s 随机换目标、每帧 1 px 逼近，范围 ±5 px（原来固定在左上角，看着像一直往左上看）
- OLED 字库改由 Noto Sans SC（Medium 16 px）+ Cascadia Mono（14 px）栅格化，替换不可再分发的 SimHei/Consolas
- `README.md` 重写为对外入口；旧版状态流水账移入 `docs/history/README-legacy.md`
- `PROJECT_CONTEXT.md` → `docs/history/PROJECT_CONTEXT.md`、`HANDOFF.md` → `docs/history/HANDOFF.md`
- `components/esp_websocket_client` 裁剪为运行所需文件（保留 LICENSE）
- 文档内网 IP 占位化（`<PC_LAN_IP>` / `<ESP32_LAN_IP>`），示例统一 `192.168.1.100`

### Fixed
- `main/Kconfig.projbuild` 的 help 文案把灯带数据脚写成 GPIO38（板载 RGB），实际为 GPIO18

### Security
- 清除仓库中的 Wi-Fi SSID/密码与 BSSID，强制推送覆盖历史提交
- 新增 `tools/check_secrets.py` + pre-commit hook，提交前拦截凭证与 `sk-` 密钥
- 已知残留：旧提交 `e1d5f55…` 仍可按 SHA 通过 API 读取（GitHub 未 GC），处置见 `PROJECT_MEMORY.md` §10

## 2026-11-29

### Added
- 双 SG90 舵机（水平 GPIO10 / 点头 GPIO11）与开机自检动作
- WS2812B 灯带状态灯效：待机暖橙呼吸、在听绿、思考蓝彗星、说话随音量 + 点头、保持安静暗红
- `main/motion.c` / `motion.h`：RMT + LEDC 驱动，40 Hz 渲染任务

### Fixed
- 灯带不亮：数据线误接 `DO`，改接 `DIN`
- 待机灯效几乎不可见：亮度曲线与周期重新标定（2→120，6 s）

## 2026-11-24

### Added
- 自适应 VAD：噪声底 EMA + 迟滞阈值 + 10 块 settle + 最少 6 块发声，1.5–2 m 正常音量可用
- 会话模型："保持安静"立即闭麦、3 s 唤醒保护、30 s 空闲自动关闭、首句免称呼
- 称呼过滤与 12 s 追问窗口、语气词过滤、播完 1.2 s 冷却（消除自听）
- 灯带/舵机状态联动、OLED 四行状态

### Fixed
- 自己跟自己说话（I2S 启动瞬态 + 稳态底噪被判成语音）
- 一句回答只有"嗯"（并发 TLS 导致 `mbedtls_ssl_setup -0x7F00`）

## 2026-11-22

### Added
- 云端直连全链路：ASR（Qwen3-ASR）→ LLM（DeepSeek-V4-Flash 流式）→ TTS（CosyVoice2 PCM 流式）
- LLM 流式 + 按句切分合成，首响从 4.1 s 降到 3.0–3.5 s
- Wi-Fi STA + 断线重连、分区表改为 factory 3 MB
- 扬声器通路（I2S1 + MAX98357A）与 PC 推 PCM 调试协议（`PCM_BEGIN:<bytes>:<crc>`）

### Fixed
- 串口 WAV 被 CRLF 扩容：TX 改 LF 行尾
- PC 推 PCM 校验和不符：RX 方向把 `0x0D` 改写为 `0x0A`，改 LF 行尾
- 播放"沙沙"：功放改独立 5 V 供电
- `host_audio` 忙等饿死 `app_main`（`pdMS_TO_TICKS(5)==0`）

## 2026-11-13 ~ 11-07

### Added
- ASRPRO 唤醒 + UART `WAKE`、INMP441 I2S 录音、定长 WAV 串口输出
- DSP 前端：一阶高通（~140 Hz）+ RMS 目标 AGC（1×–160×）+ 软限幅
- 15 s 硬上限与 VAD 静音结束（900 ms）

### Verified
- 串口 WAV 字节级完整（长度精确、宿主末块能量 == 设备日志）
- 15 s 上限与 VAD 静音结束均通过实机取证
