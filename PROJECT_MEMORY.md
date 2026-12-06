# 项目记忆文档 · 基于 ESP32 的桌面语音陪伴机器人

> **给新对话的第一句话：先读这份文件，需要细节再翻 [`docs/history/PROJECT_CONTEXT.md`](docs/history/PROJECT_CONTEXT.md)。**
> 本文档是项目唯一入口摘要；`docs/history/PROJECT_CONTEXT.md` 是按时间累积的完整技术日志（42 节，含每次实验的原始证据）；`README.md` 是对外简介与快速开始；`AGENTS.md` 是协作约定（构建/验证/提交）；`docs/` 下是架构、硬件、云端协议、排错、路线图等专题文档。

| 项 | 值 |
|---|---|
| 最后更新 | 2026-11-30 |
| 仓库 | <https://github.com/yt-222/esp32-desktop-ai-companion>（公开，MIT） |
| 硬件 | ESP32-S3-N16RA8（DevKitC-1 兼容，16 MB flash / 8 MB PSRAM） |
| 当前阶段 | 阶段 C 进行中：**语音闭环已端到端跑通**，正在做交互打磨 + 外设/外观 |
| 板上运行固件 | 2026-11-29 最后一版（待机呼吸 2→120/6 s、开机舵机自检、云端直连三段式），**早于字库替换** |
| 已编译未烧录 | 字库替换版 `0x149460` = 1,349,728 B（分区余量 57%） |
| 串口 | `COM25`（ESP32-S3 USB-Serial-JTAG，VID 303A/PID 1001）；打开端口即触发复位，属正常 |

---

## 1. 目标与形态

做一个桌面级语音陪伴机器人"小诺"：离线语音模块负责唤醒，ESP32-S3 负责拾音、联网、播放与表情动作，ASR/LLM/TTS 全部走云端，**不依赖 PC 常开**。

- 交互闭环：说"小诺同学" → 唤醒 → 说话 → 静音自动结束 → 云端识别 → 大模型回答 → 语音合成 → 喇叭播出 + OLED/灯带/舵机同步表情。
- 会话模型：唤醒后开麦，30 s 无人说话自动关麦；说"小诺同学保持安静"立即闭嘴并闭麦，只有再叫名字才重新开麦。
- 不做的：端侧大模型推理、离线 ASR/TTS、PC 常驻服务（PC 只在开发期用于抓串口与跑探针）。

## 2. 硬件与接线（已实测）

| 部件 | 接线 | 备注 |
|---|---|---|
| INMP441 麦克风 | SCK=GPIO4、WS=GPIO5、SD=GPIO6、L/R=GND、VDD=3V3 | I2S0，32 bit slot 取左声道 |
| MAX98357A 功放 | BCLK=GPIO15、LRCK=GPIO16、DIN=GPIO17、SD→3V3、GAIN 悬空(9 dB) | I2S1；**VIN 必须独立 5V**（≥1 A，并 470 µF+0.1 µF，与板子共地），喇叭 8Ω/3W 接 OUT+/OUT− |
| ASRPRO 5.04M | PA2/TX→电平转换→GPIO44、GPIO43→PA3/RX，115200 8N1，共地 | 唤醒词"小诺同学"，串口发 `WAKE` |
| SH1106 OLED 1.3" | SDA=GPIO8、SCL=GPIO9、VCC=3V3，地址 0x3C | 4 针，模块自带 10k 上拉 |
| WS2812B 灯带 | DIN=GPIO18、+5V、GND，3 颗 | **数据必须从 DIN 端进**；接 DO 端整条不亮 |
| SG90 ×2 | 水平 GPIO10、点头 GPIO11 | LEDC 50 Hz/14 bit，外部 5V 供电更稳 |

引脚占用：4/5/6 麦克风、8/9 OLED、15/16/17 功放、18 灯带、10/11 舵机、43/44 ASRPRO、19/20 USB、35–37 八线 PSRAM、0/45/46 strapping、39–42 JTAG。空闲可用：1/2/7/12/13/14/21/47/48。

## 3. 软件架构

### 3.1 模块

| 文件 | 行数 | 职责 |
|---|---|---|
| `main/main.c` | 2193 | 全部主逻辑：I2S 采集、DSP 前端、VAD、会话状态机、云端三段（ASR/LLM/TTS）、OLED/灯效联动、UART 唤醒 |
| `main/display.c` `.h` | 515 / 44 | SH1106 I2C 驱动 + 8 页帧缓冲（按页脏写）+ 绘图原语（像素/线/矩形/椭圆/字符）+ 中文点阵渲染 |
| `main/face.c` `.h` | 470 / 26 | 表情引擎（16 表情）：圆角头部轮廓 + 实心眼 + 小嘴 + 道具；25 fps，眨眼/飘移/说话嘴型/切换眨眼；`face_set_state()` 与灯带舵机同源 |
| `main/motion.c` `.h` | 434 / 25 | RMT 驱动 WS2812B、LEDC 驱动双舵机、40 Hz 状态机渲染 |
| `main/Kconfig.projbuild` | 110 | Wi-Fi/云端/管线选择/运动开关等可配置项 |
| `main/CMakeLists.txt` | — | 组件依赖 + `EMBED_FILES` 字库 |
| `partitions.csv` | — | 自定义分区：factory 3 MB，nvs 24 KB，storage 1 MB |

### 3.2 任务

| 任务 | 优先级 | 作用 |
|---|---|---|
| `app_main` / `main` | 1 | 初始化、Wi-Fi、会话循环（栈已从 3584 提到 12288，防流式解析栈溢出） |
| `host_audio` | 5 | 串口收 `PCM_BEGIN:<bytes>:<crc>` 整段播放（PC 推 PCM 调试通路，云端模式不用）；空转必须让出 ≥1 tick |
| `motion_task` | 5 | 40 Hz 渲染灯效与舵机目标，3°/tick 限速 |
| `face` | 3 | 25 fps 画表情帧，只推送变化的页（400 kHz 下约 3–12 ms/帧） |

### 3.3 一轮对话的数据流（CLOUD 档，当前默认）

```
ASRPRO --UART "WAKE"--> run_session() 开麦（30 s 空闲窗口）
  I2S0 16 kHz/16 bit 单声道 → 一阶高通(~140 Hz) → RMS 目标 AGC(1×..160×, 软限幅)
  → 20 ms 块 VAD（自适应噪声底 + 迟滞 + 10 块 settle + 至少 6 块发声）
  → PSRAM 缓冲（≤15 s = 480,000 B）
  → WAV → HTTPS multipart → Qwen3-ASR-1.7B
  → HTTPS SSE 流式 → DeepSeek-V4-Flash（按句切分，边收边合成）
  → 每句 HTTPS 流式 PCM → CosyVoice2-0.5B → I2S1 → 喇叭
  → 同时 OLED 四行 + 灯带 + 舵机按状态联动
```

## 4. 关键参数（当前固件）

| 项 | 值 |
|---|---|
| 采样 | 16 kHz / 16 bit / 单声道；I2S0 RX 32 bit slot，`sample = (int16_t)((raw >> 8) >> 8)` |
| AGC | 目标块 RMS 3300（≈ -20 dBFS）、增益 1×–160×、门控 RMS 18、软限幅膝点 26000 |
| VAD | 20 ms/块（320 样本）；噪声底 EMA（降 >>2、升 >>6，夹 1..120）；起声 `clamp(noise×2.2, 22, 100)` RMS；维持 `clamp(noise×1.2, 14, start)`；连续 3 块起声；静音 900 ms 收尾；最短录音 6 块发声；硬上限 15 s |
| 会话 | 唤醒延时 350 ms 开录；空闲 30 s 关麦；"保持安静"后 3 s 唤醒保护；首句免称呼；追问窗口 12 s 且 ≤36 字节；语气词（嗯/啊/哦…）直接丢弃；播完 1.2 s 冷却防自听 |
| 灯效 | 7 颗 WS2812B（`CONFIG_COMPANION_LED_COUNT=7`）；待机暖橙呼吸 2→120/6 s；在听绿 40→190；思考蓝色彗星；说话暖白随音量 + 每句点头；保持安静暗红 22；休眠暗蓝 12；开机白红绿蓝各 400 ms |
| OLED | 128×64 **表情屏**（`main/face.c`，25 fps，按用户 16 宫格设计稿）：待机/在听/思考/说话/保持安静/休眠 常驻，开心/感谢/询问/惊讶/生气/委屈/害羞/困倦/充电/出错 一次性（1.5 s）；眨眼 2.4–5 s、瞳孔每 1–3 s 换目标并 ±5 px 飘移（r=2 圆点）、说话嘴随音量、切换状态先眨一次眼；I2C **400 kHz** + 按页脏写、探测重试 8×100 ms、看门狗 2 s 重探重初始化 |
| 云端 | base `https://api.siliconflow.cn/v1`；ASR `Qwen/Qwen3-ASR-1.7B`；LLM `deepseek-ai/DeepSeek-V4-Flash`（`enable_thinking=false`、`max_tokens=120`）；TTS `FunAudioLLM/CosyVoice2-0.5B` voice `:alex`、`pcm` 16 kHz 流式 |

## 5. 实测性能

| 指标 | 实测值 | 来源 |
|---|---|---|
| 说完 → 第一声 | 3.3–3.5 s（最好 3.0 s） | 2026-11-24 实机日志 |
| ASR | 0.9–2.2 s（Qwen3-ASR；此前 SenseVoice 需 4.9 s） | 同上 |
| LLM 首 token | 0.4–2.4 s（DeepSeek-V4-Flash） | 同上 |
| TTS 首包 | 0.2–0.3 s，边收边播 | 同上 |
| 单轮成本 | ≈ ¥0.005（TTS 按 UTF-8 字节计费为主） | 用户账单反馈 |
| 唤醒词命中 | 近距离稳定；1.5–2 m 正常音量可用（自适应 VAD 后） | 2026-11-24 实测 |

## 6. 仓库结构

```
├── main/                 固件主代码（main.c / display.c / motion.c / Kconfig.projbuild / assets/字库）
├── components/
│   └── esp_websocket_client/   本地 vendored 组件（Apache-2.0，STREAM 档才用，已裁剪为运行所需文件）
├── docs/
│   ├── README.md         文档索引（先读哪一篇）
│   ├── architecture.md   分层、任务、DSP 前端、状态机
│   ├── hardware.md       物料、引脚表、供电与接地
│   ├── cloud-protocol.md 云端三段接口、时延预算、失败模式、成本
│   ├── troubleshooting.md 症状 → 根因 → 处置
│   ├── roadmap.md        阶段进度与计划
│   ├── images/           自制插图（wiring / state-machine / oled-preview）
│   └── history/          PROJECT_CONTEXT.md（42 节技术日志）、HANDOFF.md、README-legacy.md
├── tools/                21 个开发脚本（见 §11；`make_docs_images.py` 生成插图）
├── partitions.csv        自定义分区表（factory 3 MB）
├── sdkconfig.defaults    公开的默认配置（不含任何真实凭证）
├── sdkconfig             本机真实配置（Wi-Fi/密钥，**已 gitignore，永不提交**）
├── PROJECT_MEMORY.md     ← 本文档，项目入口
├── AGENTS.md             协作约定（构建环境、实机验证协议、提交规则、硬件红线）
├── CONTRIBUTING.md       贡献指南
├── CHANGELOG.md          里程碑变更记录
├── README.md             对外简介 + 快速开始 + 文档索引
├── LICENSE / THIRD_PARTY_NOTICES.md / licenses/OFL-1.1.txt
└── _work/                本地草稿（captures / secrets / refs，整目录 gitignore）
```

## 7. 进度总览

| 阶段 | 内容 | 状态 |
|---|---|---|
| A | 硬件点亮：UART 唤醒、I2S 录音、串口 WAV | ✅ 2026-11-07 |
| B | 串口 WAV 字节完整性 / VAD 静音结束 / 15 s 上限 | ✅ 2026-11-22（5 份 WAV 全部字节级对齐） |
| C1 | 麦克风前端：AGC + 自适应 VAD（远场可用） | ✅ 2026-11-24 |
| C2 | 播放通路：MAX98357A 自检 + PC 推 PCM + 供电定案 | ✅ 2026-11-22 |
| C3 | 联网：Wi-Fi + PC 服务 + 录音上传 | ✅ 2026-11-22 |
| C4 | 云端闭环：ASR → LLM → TTS 全部在板上跑通 | ✅ 2026-11-22 |
| C5 | 交互：唤醒才听 / 保持安静 / 冷却 / 称呼过滤 | ✅ 2026-11-24 |
| C6 | 外设：OLED 四行、灯带状态、双舵机 | ✅（OLED 内容待目视确认） |
| C7 | 合规：字库替换、许可证、脱敏、秘密扫描 | ✅ 2026-11-30 |
| C8 | 仓库结构：docs/ 专题文档、tools/ 顶层脚本、AGENTS/CHANGELOG/插图 | ✅ 2026-11-30（编译通过，未烧） |
| D | 外观/结构、长时间稳定性、体验打磨 | ⬜ 未开始 |

### 已完成的里程碑（按时间）

| 日期 | 结论 | 证据 |
|---|---|---|
| 11-07 | ASRPRO 唤醒 + UART `WAKE` 打通；INMP441 I2S 录音；5 s WAV 上传串口 | `PROJECT_CONTEXT.md` §4、§12 |
| 11-22 | LF 行尾修复版 WAV **字节完整**（长度精确、末块能量与设备一致） | §17.3，`_work\captures\20261122-145752-*` |
| 11-22 | VAD 1.5 s 静音结束、15 s 硬上限双双通过 | §17.4、§17.7 |
| 11-22 | 云直连全链路：说出问题 → 板子出声（4.1 s） | §30.5 |
| 11-22 | 首响优化到 3.0 s（LLM 流式 + 按句合成 + 换模型） | §31.5 |
| 11-22 | 修掉 TLS 并发导致 `-0x7F00` 的播放失败（改句子队列串行合成） | §36.2 |
| 11-24 | 远场 1.5–2 m 正常音量可唤醒/起声；自说自话消除 | §35.1、§34 |
| 11-24 | "保持安静"、3 s 唤醒保护、30 s 空闲退出全部验证 | §37.3 |
| 11-29 | 灯带点亮（DIN 端）+ 四状态灯效 + 舵机自检；**舵机确认转动** | §38.6、§41.2 |
| 11-30 | 字库换 Noto/Cascadia、MIT 许可、文档脱敏、提交前密钥扫描 | §39、§40 |
| 11-30 | 仓库重整：`docs/` 专题文档 + `tools/` 顶层 + AGENTS/CHANGELOG + 自制插图；重编通过（`0x149460`） | §42 |

## 8. 当前所处步骤

- 板上固件 = **12-06 版**（`0x149710`，1,349,392 B）：字库换 Noto/Cascadia、7 颗灯、OLED 掉线自恢复。已烧录，冷启动日志 `SH1106 128x64 ready`（首探即通），**屏幕与 7 颗灯的外观确认待用户看图**。
- 12-06 用户换成自制扩展板后报"OLED 有时亮有时不亮、通电不亮"；读 `Netlist_Schematic1_2026-12-06.tel` 网表确认接线正确，问题定位到**载板供电**（3.3V 未连 ESP32 3V3、无去耦电容、无 I2C 上拉）。
- 也就是说：**下一步是硬件侧补 100 nF/10 µF 与 4.7 kΩ 上拉、把 3.3V 换短线**，再验证冷启动 5 次都能亮；之后进入外观/结构（阶段 D）。

## 9. 待办（按优先级）

| # | 事项 | 说明 | 负责 |
|---|---|---|---|
| 1 | 确认表情屏 + 7 颗灯全亮 | `0x149710` 已烧，冷启动首探即通；需目视字形与灯数 | 用户看屏幕反馈 |
| 1b | 载板补去耦与 I2C 上拉 | OLED VCC 并 100 nF+10 µF；SDA/SCL 各 4.7 kΩ 到 3.3V；3.3V 换短线 | 用户焊接 |
| 2 | 外壳/结构 | 3D 打印或亚克力，容纳板子+喇叭+OLED+双舵机+灯带 | 用户 |
| 3 | 打断（barge-in） | 播放中能立刻停下听新指令；真正做需要 AEC（esp-sr 或硬件回采） | 助手，需先解决 esp-sr 下载 |
| 4 | 首响继续压到 <3 s | 复用 TLS 连接、ASR 边说边传（目前整段上传） | 助手 |
| 5 | 录音上限 15 s → 说完即停 | 房间吵时仍会录满 15 s 上传，费钱费时 | 助手 |
| 6 | 唤醒词稳定性 | ASRPRO 侧不可控；可考虑加"点名 + 内容"合并判断 | 助手/用户 |
| 7 | 长时间稳定性 | 连续对话 1 h 看内存/温度/掉线 | 助手 |
| 8 | 可选：GitHub Support 工单 | 清理旧提交 `e1d5f55…` 的残留（用户决定是否提交） | 用户 |

## 10. 已遇到的问题与解决方案

| # | 现象 | 根因 | 解决 |
|---|---|---|---|
| 1 | 串口 WAV 字节数膨胀、末块能量对不上 | USB-Serial-JTAG 把 `\n` 翻成 `\r\n` | `esp_vfs_dev_usb_serial_jtag_set_tx_line_endings(ESP_LINE_ENDINGS_LF)` |
| 2 | PC 推 PCM 校验和永远不匹配 | RX 方向把 `0x0D` 改写成 `0x0A`（`CONFIG_NEWLIB_STDIN_LINE_ENDING_CR`） | `..._set_rx_line_endings(ESP_LINE_ENDINGS_LF)` |
| 3 | 说完回答只有"嗯"，或整段静音 | 并发 TLS + 大 buffer 把内部 RAM 吃穿，`mbedtls_ssl_setup -0x7F00` | 句子队列串行合成、TCP/SSL buffer 回落到 16 KB/4 KB |
| 4 | 启动后无 Wi-Fi 日志、看门狗刷屏 | `pdMS_TO_TICKS(5)==0`（HZ=100）导致 `vTaskDelay(0)` 忙等，饿死 `app_main` | HZ→1000，空转至少 1 tick |
| 5 | 编译报 app 超出分区 | 默认 1 MB 分区装不下 Wi-Fi/HTTP/字库 | `partitions.csv`：factory 3 MB |
| 6 | 播放有持续"沙沙"声 | 功放与板子共用 5V，大信号时供电跌落 | 功放独立 5V + 470 µF/0.1 µF，共地；实测"好多了" |
| 7 | 自己跟自己说话 | I2S 启动瞬态被当语音 + 稳态底噪高于维持阈值 | 10 块 settle、噪声底只学起声前块、最少 6 块发声、播完 1.2 s 冷却 |
| 8 | 远处说话不响应 | 固定阈值 RMS 100，而 1.5–2 m 语音只有 RMS 25–32 | 自适应阈值（随噪声底）+ 增益上限 160× + 门控降到 18 |
| 9 | 识别一句要 4.9 s | SenseVoiceSmall 本身慢 | 换 `Qwen/Qwen3-ASR-1.7B`（527 ms 同级语料） |
| 10 | 天气问题被编造 | 小模型倾向"接话" | 系统提示词明确"没联网、查不到就说不知道、没听清就反问" |
| 11 | OLED 全黑但 I2C 有 ACK | SH1106/CH1116 不认识 SSD1306 的 `0x8D,0x14` 升压命令 | 同时发 `0xAD,0x8B` 与 `0x8D,0x14`，中间延时 100 ms |
| 12 | 灯带不亮 | 数据线接在 `DO`（末颗输出）而非 `DIN` | 改接 DIN 端 |
| 13 | 公开仓库泄露家庭 WiFi 密码 | 默认值写进了 `Kconfig.projbuild` 与 `sdkconfig.defaults` | 默认值清空 + 强推 + 文档脱敏 + `check_secrets.py` pre-commit；旧 SHA 仍可读（已知残留，用户接受） |
| 14 | 改中文源文件后全变乱码 | PowerShell 5.1 用 GBK 读写 UTF-8；`Set-Content -Encoding ascii` 的 here-string 会把中文写成 `?` | 一律用 Python `io.open(encoding="utf-8")` 或 `edit` 工具；控制台乱码只是显示问题，判断编码看文件本身 |
| 15 | esp-sr 组件装不上 | 组件 CDN 403、GitHub raw 被污染、无代理 | 放弃 esp-sr，自研高通+AGC+软限幅+自适应 VAD |
| 16 | `idf.py` 各种环境报错 | cmake 不在 PATH、python 环境缺 click、TMP 在 C: 盘 | 见 §12.1 的固定环境脚本 |
| 17 | 换扩展板后 OLED 有时亮、冷启动不亮 | 载板 3.3V 轨未连 ESP32 3V3（靠外部跳线）、板上无去耦电容（功放/舵机/灯带浪涌拉垮 3.3V 使 SH1106 复位）、无 I2C 上拉而固件跑 400 kHz | 固件：I2C 100 kHz + 探测重试 8 次 + 2 s 看门狗重初始化 + 写失败自动恢复；硬件：OLED VCC 并 100 nF/10 µF、SDA/SCL 各 4.7 kΩ 到 3.3V、3.3V 改短线 |
| 18 | 灯带只亮前 3 颗 | 裁剪后是 7 颗，而 `CONFIG_COMPANION_LED_COUNT=3` | 改 7 并重编（Kconfig 默认同步 7） |
| 19 | OLED 上显示 IP / "启动中" 没意义 | 早期把面板当状态日志用 | 改成表情屏（`face.c`），文字只留串口；`ui_line()` 变空实现 |

## 11. 工具脚本（`tools/`）

| 脚本 | 用途 |
|---|---|
| `preview_face.py` | 离线把 8 种表情渲染成 PNG（镜像 `face.c` 几何），改表情不必烧录即可看 |
| `serial_wav_listener.py` | 监听串口、按 `WAV_BEGIN:<n>` 精确收 WAV、校验头/末块能量，`--exit-after-wav N` |
| `cloud_log.py` | 复位并抓启动/对话日志，逐行打时间戳，收满回合后退出 |
| `boot_log.py` | 复位 + 抓 25–35 s 启动日志（去 ANSI） |
| `pc_server.py` | 开发期 PC 服务：`/ping`、`/upload`（落盘 WAV） |
| `ws_server.py` / `ws_client_test.py` | 小智式 WebSocket 流式方案（STREAM 档用，当前未启用） |
| `pipeline.py` / `llm_probe.py` / `llm_latency.py` / `cloud_probe.py` | 云端模型与延迟探针（只读 key 文件，不打印明文） |
| `play_pcm.py` / `crc_probe.py` / `crc_positions.py` / `make_diag_wavs.py` | PC 推 PCM 播放、校验和/字节定位、诊断音频生成 |
| `gen_oled_font.py` / `preview_font.py` | 生成 OLED 点阵字库 / 渲染预览图核对字形 |
| `check_secrets.py` / `install_git_hooks.py` | 提交前密钥扫描 / 安装 pre-commit hook |
| `check_links.py` | 校验 Markdown 相对链接（当前 46 条、0 断链） |
| `make_docs_images.py` | 生成 `docs/images/wiring.png` 与 `state-machine.png`（纯 Pillow 绘制，无版权素材） |

## 12. 操作手册

### 12.1 构建（固定环境，PowerShell）

```powershell
$env:IDF_PATH="G:\Users\lzz\esp\v5.2.3\esp-idf"
$env:IDF_TOOLS_PATH="G:\Users\lzz\.espressif"
$env:TMP="F:\dsh-cache\tmp\idftmp"; $env:TEMP=$env:TMP
$env:PATH=@(
  "G:\Users\lzz\.espressif\tools\xtensa-esp-elf\esp-13.2.0_20230928\xtensa-esp-elf\bin",
  "G:\Users\lzz\.espressif\tools\cmake\3.24.0\bin",
  "G:\Users\lzz\.espressif\tools\ninja\1.11.1",
  "G:\Users\lzz\.espressif\tools\idf-python\3.11.2",
  $env:PATH) -join ';'
cd F:\espidf\companion-build-src          # 构建副本；改完工作区要同步过去
& "G:\Users\lzz\.espressif\python_env\idf5.2_py3.11_env\Scripts\python.exe" `
  "G:\Users\lzz\esp\v5.2.3\esp-idf\tools\idf.py" build
```

坑：`python_env\idf5.2_py3.11_env` 才是可用解释器（`tools\idf-python\3.11.2` 缺 click）；`sdkconfig` 必须无 BOM；改完工作区记得 `Copy-Item` 到构建副本，否则烧的是旧代码。

### 12.2 烧录

```powershell
idf.py -p COM25 -b 460800 flash     # 环境同上
```

烧完看启动日志确认版本：`ELF file SHA256: …` 要与 `build\companion_uart_probe.bin` 的 app descriptor（偏移 `0xB0`，32 字节）一致；**不要用 `Compile time` 判断新旧**，那是陈旧字符串。

### 12.3 实机验证约定

1. 先起监听脚本并确认打印 `LISTENER_READY`；
2. 在对话里单独发一句"监听已就绪，现在开始呼叫小诺同学"；
3. 用短窗口（≤180 s）+ 收工条件，及时读结果，不留用户长时间空等；
4. 没有 WAV/WAKE 的空监听只记"无有效样本"，不记为失败。

### 12.4 提交约定

```powershell
python tools\check_secrets.py --all          # 必须 clean
git add -A
git -c user.name="yt-222" -c user.email="yt-222@users.noreply.github.com" commit -m "..."
git push origin main                        # 网络不稳时重试并核对远端 SHA
git ls-remote origin main                   # 必须等于本地 HEAD
```

## 13. 关键决策记录

| 决策 | 理由 |
|---|---|
| 云端直连（板子自己调 API），不做 PC 服务端 | 用户要求"不要部署电脑"；PC 只在开发期抓日志 |
| 放弃 xiaozhi 的 WebSocket+Opus 路线 | 云端直连更简单；WebSocket 代码保留在 `COMPANION_PIPELINE_STREAM` 档备用 |
| 自研 DSP 前端替代 esp-sr | esp-sr CDN 403、GitHub 不可达；高通+AGC+软限幅+自适应 VAD 已够用 |
| 唤醒才开麦（`ALWAYS_LISTEN=n`） | 常听会把满屋对话都当提问，且每轮都花 ASR 钱 |
| 一次只开一条 TLS（句子队列串行合成） | 并发 TLS 会把内部 RAM 吃穿，导致整句静音 |
| 保留"保持安静"口令 + 3 s 唤醒保护 | ASRPRO 对名字会二次触发唤醒，必须挡住 |
| 字库换 Noto Sans SC + Cascadia Mono | SimHei/Consolas 不可再分发；仓库已公开 |
| MIT 许可证 | 毕设展示 + 允许他人参考；第三方组件各自保留许可 |
| 不改 WiFi 密码（用户决定） | 用户要求仅为"不要把真实凭证传上仓库"，该要求已满足；旧提交可读列为已知残留风险 |

## 14. 下一步计划（顺序）

1. **烧字库版**（`0x149460`）→ 目视确认 OLED 四行：中文不糊、不溢出、状态切换正常。
2. **外壳设计**：确认尺寸与装配顺序（板、屏、喇叭、舵机、灯带），再定结构件。
3. **体验打磨**：首响压到 3 s 内（复用连接/边说边传）、录音说完即停、减少房间噪声误触发。
4. **打断能力**：先评估硬件回采（喇叭旁加麦）可行性，再决定是否引入 AEC。
5. **稳定性**：连续对话 1 h 记录内存、掉线、重启。

## 15. 文档维护约定（每次都要做）

- 任何代码、配置、字库、文档改动完成后，**同步更新本文件的 §7/§8/§9/§10**（进度、当前步骤、待办、问题），必要时更新 §4 参数表；协作细节见 `AGENTS.md` §5。
- 细节证据追加到 `docs/history/PROJECT_CONTEXT.md`（新开一节，写清"已验证/未验证/失败/无有效样本"与实际日志路径）。
- `CHANGELOG.md` 按日期记里程碑；`docs/roadmap.md` 勾选进度；`docs/` 专题文档只保留"当前有效"内容。
- `README.md` 的状态摘要保持与本文档 §7/§8 一致。
- 改硬件或插图后，重跑 `python tools/make_docs_images.py` 更新 `docs/images/`。
- 提交前跑 `tools/check_secrets.py --all`，提交后核对 `git ls-remote origin main` 与本地 HEAD 一致。
- 本文件顶部的"最后更新"改为当天日期。
