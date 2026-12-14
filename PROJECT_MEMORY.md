# 小诺 · 项目记忆（PROJECT_MEMORY）

> 新对话只读这一份就能接手。**每次改动都要回来更新本文件并提交**（约定见 §15）。

| 项 | 值 |
|---|---|
| 最后更新 | 2026-12-08 14:52（Asia/Shanghai） |
| 仓库 | https://github.com/yt-222/esp32-desktop-ai-companion （公开，MIT） |
| 硬件 | ESP32-S3-N16RA8（16 MB flash / 8 MB PSRAM）+ 自制载板 |
| 板上当前固件 | **小智 v2.6.0 移植版**（`0x25E8E0` = 2,484,448 B，已绑定 xiaozhi.me） |
| 自研固件 | `0x14C6B0`（1,361,584 B），可随时烧回 |
| 串口 | COM25（USB-Serial-JTAG，115200 日志） |
| 阶段 | 语音闭环已跑通（两条路线都能对话）；表情/舵机/灯带仍需接回小智固件 |

---

## 1. 目标与形态

桌面语音陪伴机器人"小诺"：喊一声「小诺同学」→ 说话 → 云端识别/理解/合成 → 喇叭回答，同时**屏幕表情 + 灯带 + 舵机**跟随状态变化。

产品级要求（用户原话归纳）：回答快、像真人、不编造实时信息、有情绪、能自然打断、安静时真安静（不偷听）。

---

## 2. 硬件与接线（已实测）

| 模块 | 接线 |
|---|---|
| INMP441 麦克风 | VDD 3V3、L/R→GND（左声道）、SCK=GPIO4、WS=GPIO5、SD=GPIO6 |
| MAX98357A 功放 | VIN **独立 5V ≥1 A**、LRC=GPIO16、BCLK=GPIO15、DIN=GPIO17、**SD=3V3**、GAIN 悬空(9 dB)，OUT±→8 Ω/3 W 喇叭 |
| SH1106 OLED 1.3" | VCC 3V3、SCL=GPIO9、SDA=GPIO8、地址 0x3C |
| SG90 ×2 | 水平=GPIO10、点头=GPIO11，独立 5V，LEDC 50 Hz |
| WS2812B ×7 | +5V、GND、**DIN=GPIO18**（接 DO 端不亮） |
| ASRPRO 5.04M | PA2/TX→电平转换→GPIO44，GPIO43→PA3/RX，115200 8N1，命中「小诺同学」发 `WAKE` |
| BOOT 键 | GPIO0（小智固件里 = 手动开始/结束对话） |

红线：功放必须独立 5V 供电（板上 5V 会随声音跌落到"沙沙"底噪）；全部共地；OLED/麦克风只能 3V3。

---

## 3. 双固件架构

仓库 `main/` 是**自研固件**；`port/xiaozhi-companion-s3/` 是**小智官方固件的板级移植**，两者互不影响。

### 3.1 自研固件（`main/`）

| 文件 | 行数 | 职责 |
|---|---|---|
| `main/main.c` | 2888 | 主逻辑：I2S 采集、DSP 前端、VAD、会话状态机、云端三段、TTS 流式播放、UART 唤醒 |
| `main/http_keepalive.c` `.h` | 309 / 50 | 手写 HTTP/1.1 over `esp_tls`，ASR/LLM/TTS 复用两条常驻连接 |
| `main/face.c` `.h` | 553 / 27 | 16 态表情引擎（25 fps），眨眼/瞳孔飘移/嘴型/道具 |
| `main/display.c` `.h` | 515 / 39 | SH1106 驱动、按页脏写、绘图原语、7445 字点阵字库 |
| `main/motion.c` `.h` | 477 / 31 | WS2812B(RMT) + 双舵机(LEDC)，40 Hz 渲染 |
| `main/Kconfig.projbuild` | 118 | Wi-Fi、云端、模型、TTS、运动、管线选择 |

任务：`main`(12288 栈) / `session`(12288) / `tts_worker`(16384) / `face`(25 fps, 3) / `motion`(40 Hz, 5) / `asr_wake`(小智移植版里)。

### 3.2 小智移植（`port/xiaozhi-companion-s3/` + `F:\espidf\xiaozhi`）

- `config.h`：引脚与上面完全一致；`DISPLAY_MIRROR_X/Y = false`；`AUDIO_INPUT 16000` / `AUDIO_OUTPUT 24000`；`AUDIO_I2S_METHOD_SIMPLEX`。
- `companion_s3.cc`：`CompanionS3Board : WifiBoard`，SH1106 + `NoAudioCodecSimplex` + BOOT 键 + **ASRPRO UART 唤醒任务**（匹配 `WAKE` → `ToggleChatState()`，1.5 s 冷却，带字节级看门狗）。
- `sdkconfig.defaults.companion`：`CONFIG_BOARD_TYPE_COMPANION_S3=y`、`CONFIG_WAKE_WORD_DISABLED=y`。

---

## 4. 关键参数（自研固件）

| 项 | 值 |
|---|---|
| 采样 | 16 kHz / 16 bit / 单声道；I2S0 RX 32 bit slot |
| DSP | 一阶高通（系数 244 ≈ 140 Hz）→ RMS 目标 AGC（目标 3300，1×–160×）→ 软限幅（膝点 26000） |
| VAD | 20 ms/块；噪声底 EMA（降 >>2、升 >>6，夹 1..120）；起声 `clamp(noise×2.2, 22, 100)`；维持 `clamp(noise×1.2, 14, start)`；3 块起声、6 块才有效；**静音 600 ms 收尾**；硬上限 15 s |
| 录音裁剪 | 首尾静音裁掉，前留 250 ms、后留 100 ms（`Trimmed audio: dropped …`） |
| 会话 | 唤醒延时 350 ms；空闲 **180 s** 关麦；"保持安静"立即停 + 告别语；3 s 唤醒保护；会话内免叫名字；播完 1.2 s 冷却 |
| ASR | `Qwen/Qwen3-ASR-1.7B`（16 kHz WAV multipart） |
| LLM | `Qwen/Qwen3.5-9B`（`enable_thinking` 不适用、`max_tokens 200`、3 轮记忆、`<emotion>` 前缀） |
| TTS | `FunAudioLLM/CosyVoice2-0.5B:anna`、`pcm` 16 kHz 流式、`speed=100`、归一化峰值 18000、500 ms 预缓冲 → 现在 160 ms、句间零空隙 |
| 表情 | 16 态：待机/开心/思考/说话/聆听/询问/惊讶/生气/委屈/害羞/困倦/休眠/充电/出错/感谢 |
| 灯效 | 7 颗：待机暖橙呼吸 2→120/6 s、在听绿、思考蓝彗星、说话暖白随音量、安静暗红、休眠暗蓝 |
| 网络 | 两条常驻 TLS（session / tts），空闲 20 s 主动重连；Wi-Fi `WIFI_PS_NONE` |

---

## 5. 实测性能

| 指标 | 自研固件 | 说明 |
|---|---|---|
| 说完 → 出声（中位） | **2.04 s** | 16 回合样本，最快 1.22 s、最慢 4.47 s |
| ASR 上传 | 0.66–2.18 s | 8 kHz 时约减半但擦音受损，已回 16 kHz |
| LLM 首 token | 0.7–3.3 s | Qwen3.5-9B；冷连接时会到 5–8 s（已有 prewarm） |
| TTS 首包 | 244–358 ms | 常驻连接后 |
| 小智移植版 | 未系统测量 | 首包与端到端明显更快（服务端同城、Opus 流式），但未取数 |

成本：自研链路约 ¥0.005/轮（SiliconFlow 语音按量 + LLM 免费档）。

---

## 6. 仓库结构

```
README.md              入口（两张自制图）
PROJECT_MEMORY.md      本文件
AGENTS.md              作业指导书（构建/验证协议/提交规则/硬件红线）
CHANGELOG.md  CONTRIBUTING.md  LICENSE  THIRD_PARTY_NOTICES.md  licenses/
main/                  自研固件（5 个 .c + 头 + Kconfig + assets 字库）
components/            esp_websocket_client（裁剪版）
port/xiaozhi-companion-s3/   小智固件板级（config.h / companion_s3.cc / sdkconfig.defaults.companion / README）
docs/                  architecture hardware cloud-protocol troubleshooting roadmap why-xiaozhi-feels-fluid
docs/images/           wiring / state-machine / face-states / face-gaze
docs/history/          PROJECT_CONTEXT.md（技术日志）HANDOFF.md README-legacy.md
tools/                 31 个脚本（预览、探测、测量、扫描）
partitions.csv         factory 3 MB
```

---

## 7. 进度总览

| 阶段 | 状态 |
|---|---|
| 麦克风/I2S0 采集、WAV 串口回传 | ✅ 已验证（字节级一致） |
| VAD 静音结束、15 s 上限 | ✅ 已验证 |
| AGC/软限幅/自适应噪声底 | ✅ 已验证（远场 1.5–2 m 可拾音） |
| 功放 I2S1 + 喇叭 | ✅ 已验证（独立 5V 后无底噪） |
| Wi-Fi + 云端三段（ASR/LLM/TTS） | ✅ 已验证（一轮中文对话） |
| 常驻连接 + 流式 TTS + 打断 | ✅ 已验证（首响 3.3 s → 2.04 s） |
| 16 态表情 + 灯带 + 舵机 | ✅ 自研固件已验证；⚠️ 小智固件未接 |
| 小智官方固件移植 + 绑定 | ✅ 已验证（在线、可对话） |
| 外壳/整机结构 | ❌ 未开始 |

---

## 8. 当前所处步骤

1. **设备上跑的是小智移植版**（`0x25E8E0`，v2.6.0），已绑定 xiaozhi.me，IP `192.168.1.111`。
2. 唤醒链路已验证：`ASR UART rx … 'W'` → `ASR wake word detected` → `listening` → `speaking`。
3. 当前缺口：
   - 没有"语音关闭"词（只能按 BOOT 或静默超时）；
   - 表情/灯带/舵机在小智固件里没接；
   - 控制台角色还是默认 `zh_female_wan...` + 「小智 Lite」，用户想换成小诺的声音与更强模型。

---

## 9. 待办（按优先级）

1. 小智固件里把 ASRPRO 的 `STOP` 口令接上（语音关闭会话），并在其 `display` 层接回我们的表情/灯带。
2. 控制台换声音与模型（xiaozhi.me → 智能体 → 配置），不用重烧固件。
3. 把自研固件的记忆/情绪策略同步进小智路线（如果继续走小智）。
4. 外壳与整机结构（3D 打印/亚克力）。
5. 自研固件未提交的改动（记忆/提示词/Qwen3.5-9B/连接拆分/空闲重连/裁剪 250 ms/预热）需要补一次提交。

---

## 10. 已遇到的问题与解决方案（摘要）

| 现象 | 根因 | 解法 |
|---|---|---|
| WAV 串口回传被 `\r` 污染 | `CONFIG_NEWLIB_STDOUT/STDIN_LINE_ENDING_CRLF/CR` | `set_tx_line_endings(LF)` + `set_rx_line_endings(LF)` |
| 播放"沙沙" | 功放 VIN 取板载 5V，随音量跌落 | 独立 5V + 470 µF/0.1 µF + 共地 |
| OLED 有时亮有时黑 | 载板 3.3V 无稳压、固件只探一次 | 上电重试 8×100 ms + 2 s 看门狗重初始化 |
| OLED 全黑但 I2C ACK | 照 SSD1306 发 `0x8D,0x14`，SH1106/CH1116 不认 | 改发 `0xAD,0x8B` 升压 + 短延时 |
| 说话没反应 / 要贴近 | VAD 固定阈值 + 用 AGC 前样本 | 自适应噪声底 + 迟滞 + 远场调参（RMS 22/14） |
| 自说自话 | I2S 启动瞬态 + 播放尾音被当人声 | settle 10 块 + 1.2 s 冷却 + DMA 排空 560 ms |
| 问答答非所问 | 每轮只发当前一句，无记忆 | 3 轮 history + 放宽提示词 + 换 Qwen3.5-9B |
| LLM 首轮 7.9 s | 首轮 TLS/DNS 冷启动 | `cloud_prewarm()` 预热常驻连接 |
| 一问就重启 | 会话任务与 TTS worker 共用一条 TLS，双重释放 | 拆 `conn_session` / `conn_tts` |
| 24.5 s 卡死 | 空闲连接被服务端关闭，写死 socket | 空闲 20 s 主动重连 |
| TTS 开头卡 | `i2s_channel_write` 只代表写入 DMA | 100 ms 静音垫 + 预缓冲 + 尾部 560 ms 排空 |
| 唤醒无反应 | ASRPRO UART 未到达 | 字节级看门狗定位；小智版已验证 `W`→`WAKE` |

---

## 11. 工具（`tools/`，共 31 个 .py）

常用：`serial_wav_listener.py`（录音取证）、`cloud_log.py`（跑一轮并计时）、`turn_latency.py`（统计首响）、`preview_face.py` / `preview_gaze.py`（表情离线预览）、`gen_oled_font.py`（字库）、`make_docs_images.py`（插图）、`check_links.py`、`check_secrets.py`、`llm_quality_ab.py`、`voice_probe.py`、`asr_rate_probe.py`。

---

## 12. 操作手册

### 12.1 自研固件

```powershell
$env:IDF_PATH="G:\Users\lzz\esp\v5.2.3\esp-idf"; $env:IDF_TOOLS_PATH="G:\Users\lzz\.espressif"
$env:PATH="G:\Users\lzz\.espressif\tools\cmake\3.24.0\bin;G:\Users\lzz\.espressif\tools\ninja\1.11.1;G:\Users\lzz\.espressif\tools\idf-python\3.11.2;" + $env:PATH
cd F:\espidf\companion-build-src
& "G:\Users\lzz\.espressif\python_env\idf5.2_py3.11_env\Scripts\python.exe" "$env:IDF_PATH\tools\idf.py" build
```

构建副本 `F:\espidf\companion-build-src`，改完工作区要 copy 过去再编。

### 12.2 小智移植

```powershell
$env:IDF_TOOLS_PATH="F:\espidf\espressif"; $env:PATH="G:\Users\lzz\.espressif\tools\idf-python\3.11.2;" + $env:PATH
cd F:\espidf\esp-idf-v6.0.1; . .\export.ps1
cd F:\espidf\xiaozhi
$env:SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32s3;sdkconfig.defaults.companion"
python "$env:IDF_PATH\tools\idf.py" build
python "$env:IDF_PATH\tools\idf.py" -p COM25 -b 921600 flash
```

没有 `export.ps1` 会出现 `ESP_IDF_VERSION` 为 None 的 TypeError；ExecutionPolicy 要先 `-Scope Process Bypass`。

### 12.3 实机验证协议（必须遵守）

1. 先起监听，确认脚本打印 `LISTENER_READY`；
2. 再在对话里**单独**发一条"监听已就绪，现在开始呼叫小诺同学"；
3. 短窗口（≤150 s），及时读日志；
4. 没有数据只记"无有效样本"，不写"验证通过"。

### 12.4 提交

`git -c user.name="yt-222" -c user.email="yt-222@users.noreply.github.com" commit`；push 后 `git ls-remote origin main` 核对；pre-commit 会跑 `check_secrets.py`。

---

## 13. 关键决策

1. **PC 只做开发工具，不做运行时**：板子直连云。
2. 云端选 SiliconFlow 一家（ASR/LLM/TTS 同一个 key、OpenAI 兼容）。
3. 用**常驻 TLS 连接**换首响（自研 2.04 s），不是微调模型。
4. 唤醒用 **ASRPRO 离线模块**（"小诺同学"稳定、免训练），不用 WakeNet。
5. 表情用**几何绘制**（不存位图），16 态 + 眨眼 + 瞳孔飘移。
6. 功放**独立供电**是硬件红线，不是软件能补的。
7. 小智路线：直接跑官方固件 + 官方云，接受"失去表情/舵机/灯带"的代价换取成熟度。

---

## 14. 下一步计划

1. 小智固件接 `STOP` 口令 + 接回表情/灯带（`Display::SetEmotion` 钩子）。
2. 控制台调声音/模型，测一轮真实延迟。
3. 若小智路线稳定 → 把自研固件降级为"离线备用"；否则回到自研继续打磨。
4. 外壳。

---

## 15. 文档维护约定

每次代码或验证有进展，**一次性**做这五件事：

1. 更新本文件 §7（进度）与 §8（当前步骤）、必要时 §4/§10/§13；
2. 在 `docs/history/PROJECT_CONTEXT.md` 追加当天的编号小节（§nn）；
3. `CHANGELOG.md` 加一条（Keep a Changelog 风格）；
4. `python tools/check_links.py` + `python tools/check_secrets.py --all`；
5. 提交并推送，`git ls-remote` 核对远端 SHA。

> 注意：改含中文的 UTF-8 文件一律用 Python `io.open(..., encoding='utf-8')` 或 `write` 工具，**不要**用 PowerShell `Get-Content`/`Set-Content` 往返（会把整篇写成乱码或 `?`）。本文件就曾被这样清空过一次，靠 `git show 9465f02:PROJECT_MEMORY.md` 恢复。

## 12. 显示上电顺序（2026-12-09）

电池供电时 OLED 常比 MCU 晚上电，早期固件把初始化压在 InitializeSh1106Display() 里一次性做完，TaskDelay(350ms) 之后才发初始化，结果冷启动花屏/黑屏，必须手动按 RST。

现在 port/xiaozhi-companion-s3/companion_s3.cc 的顺序改为：

1. esp_lcd_panel_reset 后立即 BringUpPanel(true)：init 重试 3 次 + 清屏 + 画一张开机脸（两只眼 + 微笑）；
2. 再套差异刷新层、创建 OledDisplay、启动 LVGL；
3. panel_reinit 任务在 +2 s、+5 s 各补一次 BringUpPanel(false) + 只标记脏区（ForceRedraw 现在只 lv_obj_invalidate）。

坑：ForceRedraw 里直接 lv_refr_now() 会在 4 KB 的小任务栈上跑 LVGL 绘制，2 s 后必崩（backtrace 落在 lv_draw_sw_blend_color_to_rgb565），改成只标脏区后消失。

实测（COM25，0x2658c0）：无 Backtrace、无重启，display re-init passes done @6.07 s，空闲刷新 0.2 flush/s、1.1 pages/s。

## 13. OLED 显示链路（2026-12-14 已通，四个坑）

**当前可用配置（不要再动）**：文件 `F:\espidf\xiaozhi\main\boards\companion-s3\companion_s3.cc`

| 项 | 结论 |
|---|---|
| 初始化 | `PanelVendorInit()`：照抄卖家 51 例程 18 条（页寻址 `0x20 0x10`、`0xC8`、列偏移 2、`0xA8 0x3F`、`0xD9 0x22`、`0xDA 0x12`、`0xDB 0x20`、`0x8D 0x14`、100 ms 后 `0xAF`）|
| 数据格式 | flush 收到的 `oled_buffer` **已是页格式**（`esp_lvgl_port` 的 `_lvgl_port_transform_monochrome()` 转过了），**禁止再转置** |
| 极性 | `1 = 亮`，**不要取反**（取反会白底黑字）|
| 写入 | 每页 `0xB0|page` + `0x02` + `0x10`，再写 128 字节 |
| 开机 | 不画开机图，屏幕保持黑，直接交给 LVGL |

**四个坑（按出现顺序）**：
1. 用 CH1116 的初始化表（`0xAD 0x8A`/`0xD9 0xF1`/`0xDB 0x30`）→ 16×8 实心块只亮 4 行（隔行）。
2. 对已是页格式的 `oled_buffer` 再转置一次 → 乱码。
3. 多取一次反 → 白底黑字。
4. 重写 flush 函数时删掉了"12 秒保护窗口"→ 只有按 RST 的瞬间能看到开机图，随后被 LVGL 首帧覆盖成乱码。

**教训**：一次只改一个变量；先读依赖库源码（`esp_lvgl_port` monochrome 转换），别靠试错；留一个卖家原图当标定物，用来切开"硬件链路"与"软件格式"的责任。



## 14. 显示性能与 LVGL 缓冲区（2026-12-14）

- **I2C 必须是 400 kHz**：`scl_speed_hz = 400 * 1000`。100 kHz 下单页 ~11 ms，25 fps 会吃掉半条总线，直接导致 MQTT 音频包丢失（`wrong sequence`）。
- **刷新要限帧**：`diff_draw_bitmap()` 里 80 ms 节流 ≈ 12 fps；空闲时 `display load` 应为 **0 flush/s**。
- **`oled_buffer` 是 LVGL 原生 I1**：页格式、`1=亮`、**不需要转置**、**不需要取反**。我们转置+取反的版本显示出来是错的。
- 自检命令：`serial_wav_listener.py` 抓日志后 `Select-String "wrong sequence"` 计数，一段正常播报应 ≤ 2 条。
- 控制台"角色介绍"里的 `% get_random_jokes` 这类占位符会被模型当正文念出来，人设里要删干净。
