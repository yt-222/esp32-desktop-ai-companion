# 基于 ESP32 的桌面语音陪伴机器人（技术日志 · 历史存档）

> ⚠️ 这是按时间累积的**完整技术日志**，保留每次实验的原始证据与结论（含已废弃方案）。
> 想了解"现在是什么状态"请看 [../../PROJECT_MEMORY.md](../../PROJECT_MEMORY.md) 与 [../architecture.md](../architecture.md)。
> 文中出现的 `_work/tools/...` 路径是当时的目录，这些脚本现位于仓库根目录的 `tools/`。

> 项目交接与进度记录
>
> 快速了解全局请先读 [../../PROJECT_MEMORY.md](../../PROJECT_MEMORY.md)（单文件项目记忆）；本文件保留全部历史细节与证据。
>
> 最后更新：2026-11-13
>
> 用途：新建对话时先阅读本文件，快速恢复项目背景、已完成工作、当前验证阶段和后续开发顺序。

## 1. 项目目标

本项目是毕业设计《基于ESP32的桌面语音陪伴终端的设计与实现》，定位为桌面学习与办公场景中的独立语音陪伴机器人。设备使用自定义唤醒词触发对话，唤醒后录制用户语音，经局域网 Windows 后端调用云端 ASR、LLM、TTS 服务，再由设备播放语音，并配合 OLED、RGB 灯效和双舵机完成状态与情绪表达。

最终目标包括：

- ASRPRO 离线自定义唤醒词，例如“小诺同学”。
- ESP32-S3 采集 INMP441 音频并上传后端。
- 后端完成短语音 ASR、LLM 对话和短文本 TTS。
- ESP32-S3 播放 TTS 音频，显示状态和对话摘要。
- 两个 SG90 实现点头、摇头等动作。
- RGB 灯效与 OLED 表情配合待机、唤醒、录音、思考、播放、异常状态。
- 使用 SolidWorks 设计并 3D 打印机器人外壳。

## 2. 已确定的总体架构

### 2.1 端云分工

| 部分 | 设备/服务 | 职责 |
|---|---|---|
| 离线唤醒 | ASRPRO 2.0 4M | 识别自定义唤醒词，播放“我在”等本地提示音，通过 UART 通知 ESP32 |
| 主控 | ESP32-S3 N16R8 | 管理状态机、录音、网络、后端通信、音频播放、OLED、RGB、舵机 |
| 音频输入 | INMP441 | 向 ESP32 提供 I2S 数字麦克风数据 |
| 音频输出 | MAX98357A + 扬声器 | 播放 TTS 音频 |
| 后端 | Windows 同一局域网电脑 | 接收设备音频，调用云端 ASR、LLM、TTS，返回文本和音频 |
| 云端 | 当前倾向百度智能云/千帆 | 短语音 ASR、LLM、短文本 TTS |

局域网 Windows 后端是答辩阶段的首选部署方式。机器人上电后自行连接 Wi-Fi 和后端，不需要人工逐次操作电脑。需要在论文中如实说明：该方案运行时依赖局域网中的 Windows 后端；若后续需要完全脱离电脑，再增加云服务器部署版本。

### 2.2 MVP 交互流程

1. ASRPRO 监听唤醒词“小诺同学”。
2. 识别成功后，ASRPRO 播放“我在”，并向 ESP32 发送 `WAKE`。
3. ESP32 进入录音状态，采集 16 kHz、16 bit、单声道音频。
4. 检测到约 1～1.5 秒静音后结束录音，最长录音时间为 15 秒。
5. ESP32 将整段 WAV/PCM 上传到 Windows 后端。
6. 后端调用 ASR 获取用户文本，再调用 LLM 生成回复，最后调用 TTS 得到语音。
7. ESP32 播放 TTS，OLED 显示回复摘要，RGB 和舵机执行配套动作。
8. 播放结束后回到待机，等待下一次唤醒。

MVP 暂不实现报时、番茄钟、备忘录等附加功能，优先保证完整语音问答链路稳定。

## 3. 已购硬件与功能

| 硬件 | 数量 | 作用 | 当前状态 |
|---|---:|---|---|
| ESP32-S3 N16R8 | 1 | 主控、Wi-Fi、I2S、PWM、OLED、灯效、网络 | 已到货，USB 调试中 |
| ASRPRO 2.0 4M 完整开发板 | 1 | 离线唤醒、唤醒提示音、串口事件输出 | 已到货并已烧录 |
| INMP441 I2S 麦克风 | 1 | 录音输入 | 基础 I2S、受控声学响应及 UART 唤醒后 WAV 实机采集均已验证 |
| MAX98357A I2S 功放 | 1 | 驱动扬声器 | 已到货，尚未完成播放验证 |
| 4/8 Ω 小喇叭 | 1 | 语音播放 | 已到货 |
| 1.3 英寸 128×64 SH1106 I2C OLED | 1 | 状态、文字、表情 | 已到货，尚未接入固件 |
| SG90 9g 舵机 | 2 | 点头、摇头 | 已到货，尚未接入固件 |
| WS2812B 灯效器件/灯带 | 1 | 状态和情绪灯效 | 已到货，尚未接入固件 |
| 电平转换模块 | 1 | ASRPRO 与 ESP32 UART 电平适配 | 已接好并验证通信 |

USB 供电用于当前调试，后续再增加可充电电池方案。目标电源规格为 5 V、3 A。舵机电源和音频电源需要注意瞬时电流与噪声隔离。

## 4. 已完成并验证的内容

### 4.1 ASRPRO 唤醒词

- 当前唤醒词：`小诺同学`。
- ASRPRO 可以本地播报“我在”。
- ASRPRO 固件的 `ASR_CODE()` 在 `snid == 0` 时发送 `WAKE`。
- 天问 Block 工程中的唤醒词和播报文本后续可以修改。
- 默认唤醒词“天问五幺”曾作为调试备用入口，最终是否保留可后续决定。

### 4.2 UART 接线与参数

当前实际接线已经验证成功：

- ASRPRO `PA2/TX` → 电平转换 → ESP32-S3 `GPIO44/RX`。
- ESP32-S3 `GPIO43/TX` → 电平转换 → ASRPRO `PA3/RX`。
- ASRPRO 与 ESP32 共地。
- UART 参数：`115200 baud`、`8N1`、无流控。

注意：ASRPRO 端的命名曾出现 `PB_5/PB_6` 与 `PA2/PA3` 两套资料标识。当前已经实际验证可用的物理连接是 ASRPRO TX 接 ESP32 GPIO44/RX，ASRPRO RX 接 ESP32 GPIO43/TX，后续以实物接线和串口测试结果为准，不要仅依据名称推断。

### 4.3 ESP32 UART 探针验证

Arduino 探针程序已验证成功，核心配置如下：

```cpp
Serial.begin(115200);
Serial1.begin(115200, SERIAL_8N1, 44, 43);
```

ESP32 USB 串口监视器曾显示：

```text
ESP32-S3 UART probe ready
UART1 RX=GPIO44 TX=GPIO43 baud=115200
[UART1 RX] WAKE
```

这证明 ASRPRO 唤醒事件已经能够从 ASRPRO 传到 ESP32。当前只完成了“唤醒事件链路”，还没有完成录音、云端请求和播放。

### 4.4 ESP-IDF 工程

当前工作区：

```text
F:\基于ESP32的桌面语音陪伴机器人
```

主要文件：

- `main/main.c`：当前为 UART 唤醒 + INMP441 I2S/VAD（最多 15 秒）+ WAV USB Serial/JTAG 输出集成固件，含 VAD/PSRAM 能量对照及显式 LF 行尾设置；此前五秒固定录音版本的实机验证保留在历史记录中。
- `main/CMakeLists.txt`：注册 `driver`、`esp_timer` 和 `vfs` 组件。
- `CMakeLists.txt`：ESP-IDF 项目入口。
- `sdkconfig.defaults`：默认配置。
- `README.md`：当前构建、烧录和 UART 接线说明。
- `UART_Probe/UART_Probe.ino`：之前使用的 Arduino UART 探针。

ESP-IDF 程序当前配置：

- UART1。
- RX：GPIO44。
- TX：GPIO43。
- 波特率：115200。
- 支持 `WAKE` 无换行或带换行输入。
- 收到 `WAKE` 后打印 `ASR wake event accepted`，等待 1 秒后进入 INMP441 录音/VAD，并通过 USB Serial/JTAG 输出带长度的 WAV。

### 4.5 当前 GPIO 占用与 INMP441 推荐接线

根据当前工程源码，已经实际分配的 ESP32 GPIO 只有：

| GPIO | 当前用途 | 状态 |
|---:|---|---|
| GPIO43 | UART1 TX，发送到 ASRPRO PA3/RX | 已使用并验证 |
| GPIO44 | UART1 RX，接收 ASRPRO PA2/TX | 已使用并验证 |

USB 调试使用开发板的 USB 接口；GPIO19/20 属于 USB D-/D+ 相关引脚，GPIO0 是启动配置脚，GPIO45/46 属于特殊用途脚，板载 RGB 数据脚在不同板卡资料中出现 GPIO38 或 GPIO48 两种标注。这些脚暂不分配给麦克风。

用户已确认，标题为 `YD-ESP32-S3-COREBOARD V1.4` 的原理图和标题为 `ESP32-S3-DevKitC-1` 的引脚图对应同一块实际开发板，只是文件标题/命名不同。后续按同一板卡资料使用。综合当前已用 GPIO、板载功能和排针位置，仍优先选择普通排针上的 GPIO4、GPIO5、GPIO6。

当前推荐的 INMP441 接线如下。用户已回复“接线好了”；本轮测试固件按此方案配置，但尚未通过电气测量或录音结果独立确认每一根线：

| INMP441 引脚 | ESP32-S3 接线 | 说明 |
|---|---|---|
| SCK | GPIO4 | I2S BCLK/串行时钟，ESP32 输出 |
| WS | GPIO5 | I2S LRCLK/字选择，ESP32 输出 |
| SD | GPIO6 | I2S 数据输出，接 ESP32 输入 |
| L/R | GND | 选择左声道；程序读取单声道左通道 |
| VDD | 3V3 | 只能接 3.3 V，不接 5 V |
| GND | GND | 与 ESP32 共地 |

测试固件对应参数为：`I2S_BCLK_GPIO=4`、`I2S_WS_GPIO=5`、`I2S_DATA_IN_GPIO=6`。用户表示接线完成，开始验证该接线方案。

#### INMP441 数据手册与厂家测试资料核对

资料路径：

- 数据手册：`D:\One Drive\OneDrive\桌面\INMP441全向麦克风资料\INMP441.pdf`
- 厂家测试资料：`D:\One Drive\OneDrive\桌面\INMP441全向麦克风资料\测试资料`

从 INMP441 数据手册确认：

- 供电允许范围为 1.62～3.63 V，当前模块使用 ESP32-S3 的 3V3。
- `L/R` 低电平时麦克风在 I2S 左声道输出；高电平时在右声道输出。当前推荐接 GND，使用左声道。
- 原始音频为标准 I2S、24-bit 二进制补码、MSB first；每个立体声帧需要 64 个 SCK，单个声道槽为 32 个 SCK。
- 后续 ESP-IDF 录音程序应使用 32-bit I2S 接收槽读取 24-bit 有效数据，再缩放/截取为 16-bit 单声道 PCM/WAV；“16-bit”是导出的 WAV 格式，不是 INMP441 的原始输出位宽。
- 数据手册要求器件 `CHIPEN` 为高电平才能工作；当前六针成品模块通常已在板上处理 CHIPEN 和去耦，但接线前仍以模块丝印和厂家模块电路为准。
- 数据手册建议 SD 数据线在总线三态期间使用 100 kΩ 下拉。对于单麦克风成品模块，先按模块原有电路测试；若后续出现空闲漂移或多麦共线，再检查/增加该下拉。

用户提供的模块实物图片确认该成品只引出六个焊盘：`L/R`、`WS`、`SCK`、`SD`、`VDD`、`GND`，没有外露 `CHIPEN`。因此当前不增加第七根控制线，按模块板上电路处理 `CHIPEN` 和去耦。

厂家测试目录中的示例使用过 ESP32 GPIO2/13/15 或 GPIO26/22/34、Arduino 旧版 `driver/i2s.h` API、16 kHz/44.1 kHz 等不同配置。这些示例用于确认 INMP441 的 I2S 读取方法和 32-bit 接收思路，不直接复制其 GPIO 或旧 API 到当前 ESP32-S3 + ESP-IDF 5.2.3 工程。

### 4.6 2026-11-04 至 2026-11-07 当前验证记录

本次继续项目时，先读取了本文件和上一轮对话。当前结论必须区分为两层：

1. **Arduino UART 探针已经完成实机验证**。上一轮在 USB 串口监视器中看到：

   ```text
   ESP32-S3 UART probe ready
   UART1 RX=GPIO44 TX=GPIO43 baud=115200
   [UART1 RX] WAKE
   ```

   这证明“小诺同学”唤醒、ASRPRO 发送 `WAKE`、电平转换、ESP32 UART1 接收这一条链路已经打通。

2. **ESP-IDF 主程序已经完成构建、烧录和启动验证**。原中文路径曾在 ESP-IDF 自带组件 `esp_lcd_panel_rgb.c` 处出现 Xtensa GCC 内部编译器错误：

   ```text
   internal compiler error: Segmentation fault
   ```

   该错误发生在 `esp_lcd` 组件，未指向 `main/main.c` 的语法错误。随后将源码逐文件复制到英文路径 `F:\espidf\companion-build-src`，使用 ESP-IDF 5.2.3 成功构建，生成 `build/companion_uart_probe.bin`（216816 bytes）和 `build/companion_uart_probe.elf`（3229584 bytes），并成功烧录、哈希校验和硬复位到 `COM25`。启动日志已确认：

   ```text
   ASRPRO UART1 ready: RX=GPIO44 TX=GPIO43 baud=115200
   ```

   随后累计捕获 3 条实际唤醒接受日志；由于日志证据不能确认三次呼叫连续发生，按累计接收成功记录，详见下面的 2026-11-07 验证记录。

3. **2026-11-07 首次重新验收尝试**：确认 ESP32-S3 仍枚举为 `COM25`，使用 Python 115200 原始串口监听 45 秒。该窗口内用户没有呼叫“小诺同学”，因此没有收到新的串口输出，也没有捕获到 `WAKE` 或 `ASR wake event accepted`。这是一次空闲监听、无效样本，不作硬件通过或失败结论。

4. **2026-11-07 第二次验收尝试**：先明确提醒用户后，使用 `COM25` 以 115200 波特率监听 60 秒。用户完成了 1 次呼叫，成功捕获：

   ```text
   I (309795) companion: ASR wake event accepted; ready for the audio-capture stage
   ```

   这证明当前 ESP-IDF 固件的实际唤醒接收已经成功 1 次。

5. **2026-11-07 第三次验收尝试**：重新明确提醒用户后，使用 `COM25` 监听另一个唤醒窗口，成功捕获两次：

   ```text
   I (359265) companion: ASR wake event accepted; ready for the audio-capture stage
   I (484465) companion: ASR wake event accepted; ready for the audio-capture stage
   ```

   加上前一次的 `I (309795)`，ESP-IDF UART 一共捕获了 3 条唤醒接受日志。日志时间戳不构成“连续三次呼叫”的验收证据，因此只记录为累计 3 次接收成功；未观察到乱码或重启日志。

6. **2026-11-07 INMP441 测试记录**：用户确认麦克风已经接线。本轮按此前推荐的 `SCK=GPIO4`、`WS=GPIO5`、`SD=GPIO6`、`L/R=GND`、`VDD=3V3`、`GND=GND` 配置独立测试固件。为建立单模块基线，本测试固件暂不初始化 ASRPRO UART；启动后等待 20 秒，再以 16 kHz、双声道 32-bit I2S slot 采集 5 秒，仅统计左声道（24-bit 有效样本）的总帧数、零值比例、RMS 和峰值。

   - 首次刷写后固件在开始采集前发生主任务栈溢出并复位，未产生采样数据；原因是 2 KB 缓冲区放在主任务栈上。已将缓冲区移至静态内存。
   - 第二次运行时监视器未捕获采样日志，判断为一次性采集窗口在监视器接入前已经结束；预备时间增加到 20 秒。
   - 第三次运行成功采集 80,000 帧，耗时 4,921 ms。输出：`zero=0.01%`、`rms=3678.6`、`peak=265224`。这证明 I2S 收到非零数据且采集程序未重启；本轮没有完成明确的安静环境/说话环境对照，因此尚不能确认语音引起的幅度变化，也不能把麦克风验收标记为全部通过。

7. **2026-11-07 后续基线重测**：用户已准备进行安静环境采样。串口监视期间遇到 USB 串口复位断连，增加 COM25 自动重连后捕获完整日志。采样结果为 `frames=80000`、`elapsed_ms=4921`、`zero=0.02%`、`rms=13064.1`、`peak=126570`。该轮按安静基线记录；结果明显高于此前一次未控制采样的 RMS，需在后续声学对照中考虑环境噪声/手部碰线等因素。

   随后计划进行说话采样时，监视输出直到 5 秒窗口结束后才被取回，未能在窗口内向用户发出约定的说话提示。该次数据为 `frames=80000`、`elapsed_ms=4921`、`zero=0.04%`、`rms=1269.8`、`peak=49053`，按未受控样本处理，不作为说话测试证据。用户此前明确指出未听到提醒便没有呼叫；后续必须先安排可见倒数/提前提示，再触发采集，不能仅靠串口日志事后推断用户已说话。

8. **2026-11-07 提示流程复测**：再次复位启动同一单次采集固件，但监听输出取回延迟，未在 5 秒采样期间提醒用户开始说话。数据为 `frames=80000`、`elapsed_ms=4921`、`zero=0.02%`、`rms=1282.9`、`peak=13290`，仍只记作未受控样本，不作为说话证据。当前方法不足以保证及时提示；下一步应先延长固件预备时间或增加明确的串口触发/倒数，再重新烧录并验证提醒时序，然后进行受控说话采样。

9. **2026-11-07 INMP441 受控说话对照**：由于串口提示回传延迟，改用覆盖式操作提示：用户在按下 `RST/EN` 后立即持续重复“小诺同学，你好”约 30 秒，覆盖固件启动后等待 20 秒再采集 5 秒的整个窗口。COM25 捕获启动日志、I2S 就绪日志和完整采样统计，无复位/读数错误。输出 `frames=80000`、`elapsed_ms=4921`、`zero=0.00%`、`rms=107890.9`、`peak=755239`。与安静基线 `rms=13064.1`、`peak=126570` 相比，RMS 约为 8.3 倍、峰值约为 6.0 倍；支持 I2S 信号会随说话显著增大。由此完成 INMP441 基础 I2S 与声学响应验证；尚未生成 WAV，也未与 ASRPRO 唤醒和 UART 主流程整合，不能据此宣称语音唤醒/录音上传已完成。

10. **2026-11-07 UART + I2S + WAV 集成实现/构建/刷写**：将 `main/main.c` 从独立 I2S 统计程序改为 UART1 等待 `WAKE`，GPIO44/RX、GPIO43/TX、115200 baud；收到 token 后留 1 秒响应间隔，再新建 I2S 接收通道（BCLK GPIO4、WS GPIO5、SD GPIO6），录制 5 秒 16 kHz 左声道音频，将 24-bit 样本转换为 16-bit PCM，并经 USB Serial/JTAG 控制台输出 RIFF/WAVE 二进制流。WAV 前有 `WAV_BEGIN:<byte_count>` 标记，后有 `WAV_END`，主机端可按长度提取。源码已同步至 `F:\espidf\companion-build-src` 并在 ESP-IDF 5.2.3 构建通过；最终应用大小 `0x3f390` bytes。esptool 对 bootloader、应用和分区表均报告 hash verified。实机唤醒、WAV 传输和文件格式校验已完成，见第 12 节。

11. **2026-11-07 首次集成实机采集等待**：主机端监听器已按 `WAV_BEGIN:<byte_count>` 协议在 COM25 等待 120 秒，但没有收到 WAV 标记或负载，因此没有生成 WAV 文件。该轮没有取得可用于判断的唤醒/音频样本，不记作麦克风或固件失败。当时仍待用户实际呼叫“小诺同学”触发一次 WAKE；后续成功验证见第 12 节。

12. **2026-11-07 集成实机采集重试**：COM25 WAV 监听 180 秒没有收到 `WAV_BEGIN` 或生成录音文件。用户随后确认当时确实说话并唤醒了“小诺同学”。由于该监听器只筛选 WAV 标记、没有保留普通串口日志，无法判断 ESP32 是否收到 `WAKE`，也无法区分录音未启动、USB WAV 输出异常或主机端捕获问题。本轮应标为“用户报告已唤醒/说话，但串口侧缺少证据”，不能要求用户重复操作来代替诊断；下一步需同时记录可读日志和 WAV 帧，检查实际卡点。

13. **2026-11-07 联合诊断监听**：新监听器同时输出可读串口日志并按长度抓取 WAV，180 秒内未观察到 COM25 串口数据。不能从该空窗口判断前一轮的设备状态。为查明用户报告的唤醒为何未形成 WAV，在 UART 收包处新增原始十六进制日志；ESP-IDF 5.2.3 构建通过，应用大小 `0x3f390` bytes。该调试固件现已刷写到 COM25，esptool 对 bootloader、应用和分区表均报告 hash verified。下一轮按实时串口证据检查 ASRPRO 实际发出的字节，以及是否匹配 `WAKE`。

当前设备管理器仍可看到 ESP32-S3 USB 串行设备 `COM25`，但串口号可能随插拔变化，后续操作前必须重新确认。

## 5. 当前未完成内容

以下内容不能描述为已实现：

- INMP441 接线尚未逐根电气测量；独立 I2S 采样、受控安静/说话对照，以及 UART 唤醒后实机 WAV 采集和格式校验均已通过。
- VAD 的 1.5 秒静音结束已实现，但实机日志与对应 WAV 波形相互矛盾，验收未完成；15 秒最长录音上限实测待完成。
- LF 行尾修复版已构建并刷写，但尚未取得修复后的受控 WAV 实测；详见第 15 节和 `HANDOFF.md`。
- ESP32 到 Windows 后端的 Wi-Fi 与 HTTP/HTTPS 上传。
- Windows 后端的 ASR、LLM、TTS 接口调用。
- TTS 音频返回、解码和 MAX98357A 播放。
- OLED SH1106 驱动和页面切换。
- WS2812B 灯效。
- 两个 SG90 的 PWM 控制和动作时序。
- 完整有限状态机、超时、异常恢复和网络断开提示。
- SolidWorks 外壳建模、装配干涉检查和 3D 打印验证。
- GitHub 远程仓库创建和自动同步。目前不能声称已经同步到 GitHub，除非用户提供仓库地址并完成授权。

## 6. 当前开发阶段

### 阶段 A：已完成

ASRPRO 自定义唤醒词 → UART 发送 `WAKE` → ESP32 接收并打印日志。

### 阶段 B：已完成

先完成 ESP-IDF UART 接收版本的“构建 → 烧录 → 串口日志 → 实际唤醒”闭环，再进入 INMP441 录音验证。这样可以确认主工程中的 GPIO、UART 配置和消息解析与已经验证的 Arduino 探针一致。

当前 ESP-IDF UART 验证状态：

- `idf.py` 重新配置：已成功。
- ESP-IDF 版本：5.2.3。
- 目标芯片：ESP32-S3。
- 编译：已通过英文路径副本构建，生成 `companion_uart_probe.bin`。
- 固件烧录：已成功烧录到 `COM25`，写入和哈希校验通过。
- COM25 串口日志：已取得 ESP-IDF 主程序启动日志，并累计捕获 3 条实际唤醒接受日志；未观察到乱码或重启，UART 接收验证完成（非连续性验收）。

INMP441 基础 I2S 和受控声学响应验证已通过。UART `WAKE` 触发 I2S 录音和 WAV 串口输出集成固件已在 COM25 完成真实唤醒、音频采集和主机端 WAV 校验。

### 阶段 C：后续开发顺序

1. [已完成] 构建并刷写 UART + I2S + WAV 集成固件。
2. [已完成] 在 COM25 同时监听启动/唤醒日志与 WAV 数据，确认原始 `WAKE` 字节到达并接受。
3. [已完成] 在主机端提取 WAV，验证 RIFF 头、16 kHz、单声道、16-bit、80,000 帧和 5 秒时长。
4. [进行中] VAD 20 ms 分帧、连续 3 帧起声阈值、1.5 秒静音结束及 15 秒上限均尚未完成实机验收；先查明实时 VAD 能量与导出 WAV 不一致，再分别验证静音结束和硬上限。
5. 在 Windows 后端先用电脑 WAV 文件独立验证 ASR → LLM → TTS。
6. ESP32 连接 Wi-Fi，向后端上传 WAV。
7. 验证后端返回文本和音频。
8. 独立验证 MAX98357A 播放。
9. 加入 OLED 状态页和文字摘要。
10. 加入 WS2812B 状态灯效。
11. 加入两个 SG90 的点头、摇头动作。
12. 将以上模块合入有限状态机。
13. 做网络断开、后端超时、录音超时、音频播放失败等异常保护。
14. 完成外壳建模、装配和 3D 打印。
15. 准备答辩演示流程和论文测试数据。

## 7. 推荐的验证验收标准

### UART 唤醒

- 说“小诺同学”后，ASRPRO 播放“我在”。
- ESP32 串口监视器在 115200 波特率下收到 `WAKE`。
- 连续唤醒多次时，事件不丢失、不乱码。

### I2S 录音

- 采样率为 16 kHz。
- 采样位宽为 16 bit。
- 单声道。
- 录音文件可在 Windows 播放。
- 安静时不是持续满幅噪声，也不是全零。
- 说话时波形有明显变化。

### 网络与后端

- ESP32 能连接指定 Wi-Fi。
- 能访问 Windows 后端地址。
- 后端能返回明确的错误信息。
- 后端关闭时，设备进入异常状态并能回到待机，而不是卡死。

### 完整对话

- 唤醒、录音、请求、播放四个阶段状态切换正确。
- 15 秒上限有效。
- 静音约 1～1.5 秒能结束录音。
- TTS 能从 MAX98357A 播放。
- 播放期间 OLED、灯效、舵机动作不互相阻塞。

## 8. 已知注意事项

- 不要把“ASRPRO 能唤醒”误认为“整机语音对话已经完成”。目前只验证到 UART 唤醒事件。
- ESP32-S3 的 UART 接收 GPIO 是 GPIO44，发送 GPIO 是 GPIO43，这是已验证的 UART 探针配置。
- Arduino 的串口监视器必须设置为 115200。
- 之前出现过分区表 `partitions.csv` 找不到的 Arduino 编译错误。遇到同类错误时，先检查开发板型号、分区方案和 Arduino 临时构建目录，不要修改业务代码来规避。
- ESP-IDF 工程使用 `idf.py set-target esp32s3`、`idf.py build`、`idf.py -p COM25 flash monitor`。
- 当前设备串口曾使用 COM25；ASRPRO 串口曾使用 COM26、COM27、COM28。COM 号会随插拔变化，后续以设备管理器实际显示为准。
- 舵机和功放不能直接从不稳定的 USB 3.3 V 逻辑电源取大电流。完成整机时要单独考虑 5 V 供电、共地和滤波。

## 9. 新对话恢复规则

新建对话后，先读取本文件，再按以下顺序工作：

1. 复述当前已完成到 UART 唤醒触发、INMP441 五秒录音及 WAV 主机端校验，不要假设静音检测、网络后端或播放模块已经完成。
2. 只询问当前阶段一个必要问题。
3. 如果继续录音验证，先确认 INMP441 六根线的实际接法。
4. 每完成一个独立模块，就更新本文件中的“已完成”“当前阶段”和“后续步骤”。
5. 修改代码后同步更新 `README.md` 和本文件中的文件路径、引脚、命令和验证结果。
6. 每次继续项目时，都要在本文件追加或修正当前进度、实际验证证据、失败原因和下一步，不得只依赖聊天记录。
7. 只有在用户提供 GitHub 仓库地址并完成授权后，才能执行远程同步。

## 10. 关键文件索引

| 文件 | 用途 |
|---|---|
| `PROJECT_CONTEXT.md` | 本项目交接、进度和验证路线，优先阅读 |
| `README.md` | 当前 ESP-IDF 工程使用说明 |
| `main/main.c` | UART 唤醒、INMP441 I2S 录音及 WAV 输出集成固件 |
| `main/CMakeLists.txt` | ESP-IDF 主组件配置 |
| `CMakeLists.txt` | ESP-IDF 项目配置 |
| `UART_Probe/UART_Probe.ino` | Arduino UART 探针程序 |

## 11. 2026-11-07 集成唤醒复测：主机端收到零字节

用户明确报告已说话并成功唤醒“小诺同学”。对应 COM25 联合监听器随后结束，输出 `WAV_CAPTURE_INCOMPLETE phase=0 received=0 expected=0`，目标 WAV 文件未产生有效内容。`phase=0` 表示监听器尚未看到 WAV 帧标记；同时本轮也没有收到 ESP-IDF 启动日志或 UART 原始字节日志。因此这次结果**不能证明 ASRPRO 没有发送 WAKE，也不能否定用户确实唤醒**，只能确认主机监听端没有从所选串口收到任何数据。

已检查当前工程 `sdkconfig`：`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`，固件日志预期经 ESP32-S3 原生 USB Serial/JTAG 输出。2026-11-07 17:53 的设备枚举查询仍显示 `USB 串行设备 (COM25)` 状态 `OK`，因此设备当前可枚举，但监听窗口仍没有读到任何串口数据。仍需确认串口监视器实际打开该 COM25、没有被其他程序占用，并在打开监视器后复位板卡观察启动日志。`main/main.c` 已包含 `ESP_LOG_BUFFER_HEX` 原始 UART 接收打印；控制台链路有效时，即使未匹配 `WAKE` 也应先看到启动日志。

**后续状态**：上述主机零字节诊断已由支持 COM 断线重连的监听器复测解决。成功的启动日志、唤醒、录音及 WAV 验证证据见第 12 节。

## 12. 2026-11-07 UART 唤醒到 WAV 实机验证通过

COM25 串口监视器收到 ESP-IDF 启动日志。板卡输出的 ELF SHA 前缀 `2a380f57f` 与 `F:\espidf\companion-build-src\build\companion_uart_probe.elf` 的 SHA256 前缀一致。启动日志里的应用编译时间仍显示 `Nov 4 2026 13:05:21`，但该字段来自未更新的应用描述元数据，不能据此判断固件为旧版；当前 ELF 和 `.bin` 含有集成版 `WAV_BEGIN`、I2S 录音及 UART 原始 HEX 日志字符串。

采用支持 COM 断线后重连的串口监听器后，捕获到：

```text
57 41 4b 45
ASR wake event accepted; recording starts in 1000 ms
Recording 5 seconds: I2S GPIO4/5/6 at 16000 Hz
Capture complete: frames=80000, PCM bytes=160000
WAV_BEGIN:160044
```

主机端生成并二次解析文件 `C:\Users\lzz\AppData\Local\Temp\inmp441_wake_capture_20261107_180704.wav`：RIFF/WAVE、16,000 Hz、单声道、16-bit PCM、80,000 帧、160,000 字节音频数据、5.0 秒；文件总长 160,044 字节。波形 RMS 为 10,240.6，峰值幅度 32,768；达到满量程的样本共 70/80,000（0.0875%）。后续可在更自然距离/音量下继续关注峰值，但本轮文件结构和采集链路通过。监听器在 WAV 已保存和解析后处理尾部终端字符时发生 GBK 编码异常，不影响已保存 WAV 内容。

本轮验证完成：ASRPRO UART `WAKE` → ESP32 接收 → INMP441 录制 5 秒 → USB Serial/JTAG 传输 → 主机端 WAV 保存及格式解析。静音结束与 15 秒最长录音实现/验证状态见第 13 节。

## 13. 2026-11-07 VAD 实现与异常实测

在 `main/main.c` 增加 20 ms RMS 分帧检测，16-bit PCM RMS 阈值为 200，连续 3 帧超过阈值判定起声；起声后连续 75 帧（1,500 ms）低于阈值即结束录音。录音硬上限为 15 秒。15 秒单声道 PCM 缓冲需要 480,000 字节，因此配置 ESP32-S3 Octal PSRAM 自动识别，并用 `heap_caps_malloc(..., MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)` 动态申请。源码及 `sdkconfig.defaults` 已同步到英文路径构建副本。

ESP-IDF 5.2.3 完整构建通过，应用大小 `0x40ef0` bytes；新固件已刷写 COM25，bootloader、应用和分区表哈希校验通过。复位启动日志显示 `SPI SRAM memory test OK`、`Adding pool of 8192K of PSRAM memory to heap allocator`，UART1 初始化正常，确认缓冲区所需 PSRAM 可用。

两轮测试均捕获 UART `57 41 4b 45`，且日志显示 `Speech detected` 后以 `Silence detected; stopping after 28480 frames` 提前结束。对应 WAV 均为 16 kHz、单声道、16-bit、28,480 帧、1.78 秒。复算 `inmp441_vad_20261107_182904.wav` 与 `inmp441_vad_max_20261107_183200.wav` 的 PCM 后发现，两份文件末尾多个连续 20 ms 块 RMS 高于固件阈值 200；按源码的 3 帧起声/75 帧静音规则离线重放，两份 WAV 都不会在 28,480 帧处触发静音停止。因此这两轮只能证明 WAKE、采音及 WAV 传输可用，**不能证明静音结束通过，也不能用于 15 秒上限验收**。

2026-11-07 18:47 的第三轮联合监听再次捕获 `WAKE`，但同一 WAV 中的块能量与实时日志冲突：`VAD block=89 energy=1192932 threshold=12800000 silence=75`，相当于该 20 ms 块 RMS 约 61；文件 `C:\Users\lzz\AppData\Local\Temp\inmp441_vad_diag_20261107_184748.wav` 的第 89 块 RMS 为 12,114，能量为 46,958,744,399。离线统计 89 块中有 62 块超过能量阈值。因此静音和上限仍均未验收。

第一版 VAD 诊断固件（应用 `0x40fb0` bytes）已刷写并通过哈希校验；实机启动确认 `SPI SRAM memory test OK`、8192 KB PSRAM 和 UART1 ready。为区分实时 VAD 累计、PSRAM 缓冲和串口/WAV 提取路径，源码随后增加同块 PSRAM PCM 能量复算，以及 WAV 输出前末块能量复算。该对照版已在 ESP-IDF 5.2.3 构建通过（应用 `0x410c0` bytes），并再次刷写 COM25，bootloader、应用和分区表哈希均通过。烧录后的启动监听器已打开，但用户要求暂停时尚未捕获该版复位启动日志；因此该版的启动/PSRAM状态尚未确认，新增能量对照也尚未实机验证。

**暂停位置 / 恢复步骤**：当前没有运行中的串口监听器。恢复时先打开 COM25、115200、支持 USB 断连自动重连的启动监听，再按一次 `RST/EN`；确认 PSRAM 和 UART1 日志后，打开联合日志/WAV 监听，进行一轮“唤醒后等提示音结束、持续说约 4 秒、安静至少 3 秒”的受控测试。对照 `VAD ... energy=... stored=...`、`Final stored PCM block energy=...` 和同一 WAV 离线 20 ms 块能量，定位矛盾。静音结束与 15 秒上限均仍未验收通过。

启动日志还提示芯片检测到 16 MB Flash，而当前固件镜像头配置为 2 MB。该警告与本次 VAD 矛盾无直接关系，后续单独统一 `sdkconfig` 与 `sdkconfig.defaults`。

## 14. 2026-11-10 恢复测试记录

恢复项目后重新核对源码、英文构建副本和项目文档，`main/main.c` 两份副本 SHA256 一致。对照版固件已经在板上启动，串口捕获到 ELF SHA 前缀 `a02d8f54d`、`Found 8MB PSRAM device`、`SPI SRAM memory test OK`、8192 KB PSRAM 加入堆，以及 `ASRPRO UART1 ready`。这证明对照版固件、PSRAM 和 UART1 正常启动。

随后打开 COM25 联合日志/WAV 监听，并明确提示进行“呼叫小诺同学、提示音结束后连续说约 4 秒、再安静至少 3 秒”的受控测试。监听持续约 5 分钟后以 `LISTENER_TIMEOUT` 结束，期间没有收到新的 `WAKE`、VAD 日志或 WAV 数据。该轮只能记录为**监听窗口内没有测试事件**，不能据此判断 ASRPRO、麦克风或固件失败，也不能验收静音结束或 15 秒上限。当前没有运行中的串口监听器。下一轮必须在用户明确回复已准备好后再启动短时监听，并等待用户回复“说完了”后立即读取结果，避免无反馈长时间等待。

## 15. 2026-11-10 WAV 行尾修复与后续空监听

### 15.1 PSRAM 读回对照结果

对照版启动后，串口日志确认 `Found 8MB PSRAM device`、`SPI SRAM memory test OK`、8192 KB PSRAM 加入堆，且 UART1 ready。受控监听捕获到 `WAKE`，录音在 28,480 帧（1.780 秒）因静音计数达到 75 提前停止。块 89 的实时 VAD 能量和 PSRAM 读回能量均为 `8,468,209`，最终 PSRAM PCM 块能量也为 `8,468,209`。但主机解析 WAV `C:\Users\lzz\AppData\Local\Temp\inmp441_vad_readback_20261110_185724.wav` 得到末块能量 `6,007,285`、RMS `137.0`。因此采集到 PSRAM 的路径一致，差异仍在 WAV 输出/主机接收路径；静音逻辑依旧未验收。

### 15.2 LF 行尾修复

检查发现有效配置为 `CONFIG_NEWLIB_STDOUT_LINE_ENDING_CRLF=y`，而 WAV 二进制通过 `stdout`/`fwrite` 输出。CRLF 转换可能改写二进制中的 LF 字节。源码现于 `app_main()` 调用 `esp_vfs_dev_usb_serial_jtag_set_tx_line_endings(ESP_LINE_ENDINGS_LF)`，`main/CMakeLists.txt` 加入 `vfs` 依赖。该修复的具体根因仍是待实测假设。

修复版在 `F:\espidf\companion-build-src` 使用 ESP-IDF 5.2.3 构建通过，应用 `0x410d0` bytes；随后刷写 COM25，bootloader、应用与分区表哈希均通过。工作区源码和英文构建副本需在下一次操作前核对哈希。到本次记录时，还没有得到该修复版成功捕获并离线验证的受控 WAV。

### 15.3 修复后的空监听与暂停状态

刷写后启动 COM25 监听，工具输出显示 `LISTENER_READY COM25 115200`，但一个约 300.7 秒窗口以超时结束，没有新的 `WAKE`、VAD 日志或 WAV。用户后来明确说自己呼叫了“小诺同学”，并指出对话中没有清楚、单独收到“监听已就绪”的提示，且等待过久。该轮是无有效采集事件的空监听，不是修复版通过/失败证据。用户要求停止后监听器已终止；当前没有后台测试运行。用户报告的约 15 分钟等待与工具中单个 300.7 秒监听记录分开保留，不据此推定精确总等待时间。

后续实机测试采用显式握手：先等用户说“准备好了”，打开监听并确认端口成功后，在对话里单独提示“监听已就绪，现在开始呼叫小诺同学”；用户操作后及时读取，建议使用 30–60 秒短窗口，不再无反馈长时间等待。完整交接请见 `HANDOFF.md`。

## 16. 2026-11-13 接手核对（纯离线，未做任何硬件操作）

本节只记录可在电脑上核实的证据；没有启动串口监听、没有复位、没有烧录。

### 16.1 源码与构建副本一致性（已验证）

工作区 `F:\基于ESP32的桌面语音陪伴机器人` 与英文构建副本 `F:\espidf\companion-build-src` 逐文件 SHA-256 比对，四个源码文件全部一致：

| 文件 | SHA-256 前缀 | 结论 |
|---|---|---|
| `main/main.c` | `CB325E99B92CFF74` | 一致 |
| `main/CMakeLists.txt` | `BE8125B8C262D26F` | 一致 |
| `CMakeLists.txt` | `DB9B92358BE8BA84` | 一致 |
| `sdkconfig.defaults` | `74DE9AA0A91C7646` | 一致 |

构建产物 `build\companion_uart_probe.bin` 为 266,448 bytes = `0x410D0`，时间戳 2026-11-10 19:09:55，与文档记录的 LF 修复版大小一致；`companion_uart_probe.elf` 为 3,700,640 bytes。ELF 符号表确认包含 `esp_vfs_dev_usb_serial_jtag_set_tx_line_endings`、`write_wav_stream`，即该二进制确实带了修复代码（符号存在只证明链接进来，不证明运行时行为）。

### 16.2 LF 修复在 IDF 5.2.3 中的生效路径（源码已核实）

- `components/vfs/vfs_usb_serial_jtag.c:358` 的 `esp_vfs_dev_usb_serial_jtag_set_tx_line_endings()` 只是写静态上下文 `s_ctx.tx_mode`。
- `components/vfs/vfs_usb_serial_jtag.c:155-160` 的 `usb_serial_jtag_write()` 只有在 `c == '\n' && s_ctx.tx_mode != ESP_LINE_ENDINGS_LF` 时才插入 `\r`，因此设为 LF 后不再插入多余字节。
- `components/vfs/vfs_console.c:212-214` 在 `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG` 下把 `esp_vfs_usb_serial_jtag_get_vfs()` 注册为 console 主路径，说明 `printf`/`fwrite` 到 stdout 确实走到上述 `usb_serial_jtag_write()`。

结论：修复方向与代码路径对应，机制成立；但“运行时确实不再改写 WAV 字节”仍属未验证，必须有新的受控 WAV 才能确认。

### 16.3 仍存在的已知风险（未验证，供后续排查）

- `usb_serial_jtag_tx_char()` 在 USB FIFO 连续 50 ms 不可写时会**静默丢弃字节**，而 `fwrite` 仍返回成功。WAV 负载按 512 字节块逐块写、逐字节入 FIFO，若主机端读得慢，可能出现无报错的丢字节。LF 修复只解决“插入 `\r`”，不解决丢字节，两者需分别验证。
- `usb_serial_jtag_tx_char()` 对每个 `0x0A` 字节调用 `usb_serial_jtag_ll_txfifo_flush()`，PCM 中随机出现的 `0x0A` 会触发额外 flush；这本身不改字节值，但会增加 USB 事务，需与上面丢字节风险一起观察。

### 16.4 证据文件状态（重要变更）

- `C:\Users\lzz\AppData\Local\Temp` 下已无任何 `inmp441*.wav`；`%TEMP%` 现存 3 个 `*.tmp.wav`（2026-11-13 14:46，139,748 / 102,674 / 169,034 bytes）与本项目无关。项目目录内也没有 `*.wav`。
- 因此 2026-11-07 与 2026-11-10 记录中的历史 WAV **已无法重新离线复算**，此前“末块能量矛盾”的结论只能沿用旧记录，不能再用文件复核。后续必须用新采集的 WAV 建立证据链，并把文件复制到项目目录留档（不要只留在 `%TEMP%`）。

### 16.5 硬件枚举状态（未验证/不可测）

- `[System.IO.Ports.SerialPort]::GetPortNames()` 当前只返回 `COM6`、`COM7`、`COM10`、`COM12`；`Win32_PnPEntity` 中这四项均为“蓝牙链接上的标准串行”。
- 没有 ESP32-S3 的 USB 串行设备，也没有 `COM25`。因此**本轮无法进行任何实机 WAV 验证**；不是修复版失败，只是设备未枚举。
- 同时确认 `sdkconfig` 与构建副本的 `sdkconfig` 仍为 `CONFIG_ESPTOOLPY_FLASHSIZE="2MB"`，与 `sdkconfig.defaults` 的 `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y` 矛盾（`sdkconfig` 已存在时 defaults 不会覆盖旧键）；板上实际 16 MB Flash。该问题仍未修，属 P2。
- Git 仓库 `main` 分支尚无任何提交，`.gitignore`/`CMakeLists.txt` 等为 `A`，`README.md`/`main/main.c` 等为 `AM`，`HANDOFF.md`、`PROJECT_CONTEXT.md`、`UART_Probe/`、`_work/` 未跟踪。本轮未执行 reset/checkout/clean。

## 17. 2026-11-22 首次实机 WAV 采集（LF 修复版验证）

用户接好线后，首次在真实硬件上跑通“唤醒 → 录音 → WAV 上传”全链路。本轮**没有烧录**，只做了串口监听；固件是板上已有镜像。

### 17.1 端口与设备（已验证）

- `COM25` = `USB 串行设备 (COM25)`，`USB\VID_303A&PID_1001&MI_00`，即 ESP32-S3 内置 USB-Serial/JTAG。
- `COM28` = `USB-SERIAL CH340K`（另一块开发板的 USB 转串口，与本项目无关）；`COM6/7/10/12` 仍是蓝牙串口。
- 打开串口会让芯片打印 `rst:0x15 (USB_UART_CHIP_RESET),boot:0x8 (SPI_FAST_FLASH_BOOT)`，这是 USB-Serial-JTAG 被主机打开时的自动复位，不是烧录、也不是手动复位；约 1 秒完成启动，不影响测试。**后续每次重开监听都会复位一次，属预期行为。**

### 17.2 板上的固件 = 工作区构建产物（已验证）

- 启动日志 `cpu_start: ELF file SHA256: 5183d4d23...`；`build\companion_uart_probe.bin` 的 app descriptor 中 `app_elf_sha256 = 5183d4d231d46979ff3b0ac02b8b4a35d57ad6dd14953a1cccbade983029859d`，完全一致。
- 启动日志的 5 个 segment 大小（`0x0d440/0x02bb0/0x20c7c/0x0039c/0x10060`）与 bin 总长 266,448 B（`0x410D0`）吻合。
- `objdump` 在 `app_main` 中找到 `42007eb3: movi.n a10, 2` + `42007eb5: call8 esp_vfs_dev_usb_serial_jtag_set_tx_line_endings`，`a10=2` 即 `ESP_LINE_ENDINGS_LF`，**LF 修复确实在运行中的固件里**。
- 注意：app descriptor 里的 `Compile time: Nov  7 2026 18:24:07` 是陈旧字符串（该 TU 未重编），不能当构建时间用；真实重编证据是 `main.c.obj` = 2026-11-10 19:09:40、`elf/bin` = 19:09:55。
- 启动日志同时确认：`SPI Flash Size : 2MB` + `Detected size(16384k) larger than the size in the binary image header(2048k)`（2 MB/16 MB 配置矛盾仍在），factory 分区 `0x10000` 长 `0x100000`（1 MB），PSRAM 8 MB octal 正常，CPU 160 MHz。

### 17.3 采集 1：WAV 字节完整性（已验证，1 份样本）

目录 `_work\captures\20261122-145752-lf-fix-check-2\`，`capture.wav` 83,244 B。

- 设备日志：`ASR wake event accepted`（t=38,091 ms）→ `Recording up to 15 seconds` → `Speech detected` → VAD 块日志 → `VAD block=130 energy=6442860 ... silence=75` → `Final stored PCM block energy=6442860` → `Silence detected; stopping after 41600 frames` → `Capture complete: frames=41600, PCM bytes=83200` → `WAV_BEGIN:83244` … `WAV_END` → `WAV stream sent`。
- 宿主实际收到 **正好 83,244 字节**，紧接其后就是干净的 `WAV_END` 行，没有多余字节。
- 头校验：`RIFF`/`WAVE`/`fmt `/`data` 全部正确；`riff_size=83,236 = 文件长-8`；`data_size=83,200 = 实际 PCM 长`；16000 Hz、16 bit、单声道。
- 无 CRLF 膨胀：PCM 体内 `0x0D` 252 字节 < `0x0A` 322 字节；若每个 `0x0A` 前仍被插入 `\r`，`0x0D` 必然 ≥ `0x0A`。
- 末块字节级对照：宿主 WAV 的 block 129 能量 = **6,442,860**，与设备日志 `Final stored PCM block energy=6442860` **完全相等**（与 11-10 的 PSRAM 对照法同样的判据）。
- 结论：**LF 行尾修复版的 WAV 数据完整性已验证**（本次 1 个有效样本；仍建议再积累 2–3 次样本以排除偶发丢字节）。
- 采集 3（2026-11-22 14:59:59，`_work\captures\20261122-145959-15s-cap-test\capture-1.wav`，57,644 B）是第二个独立样本：`WAV_BEGIN:57644` 正好收到 57,644 字节，头自洽（`riff_size+8=57,644`、`data_size+44=57,644`、PCM 57,600），`0x0D=139 < 0x0A=159`，宿主 block 89 能量 `571,248` 与设备 `Final stored PCM block energy=571248` **完全相等**。→ LF 修复已有 2 个独立样本通过。

### 17.4 采集 2：VAD 静音结束（已验证，2 次）

- 采集 1：`silence=75` 于 block 130 → 41,600 帧（2.60 s）停止。
- 采集 2（同一次监听内第二次唤醒，t=42,921 ms）：`speech detected` → `VAD block=89 ... silence=75` → `Final stored PCM block energy=9590`（RMS≈5.5，远低于阈值 12,800,000）→ `Silence detected; stopping after 28480 frames`（1.78 s）。
- 关键变化：11-10 记录里“WAV 尾部 20 ms 块 RMS 仍 >200”的疑点，在本次主机侧能量与设备侧能量一致的前提下**不再复现**；采集 2 尾部能量 9,590 与“安静”一致。旧矛盾最可能来自当时被 CRLF 污染的 WAV 字节，而非 VAD 逻辑。
- 仍需注意：本轮 2 次都停在 1.5 s 静音判定上，**尚未验证 15 秒硬上限**。

### 17.5 监听脚本缺陷（已修复，`_work\tools\serial_wav_listener.py`）

首版脚本在第二次唤醒时暴露 3 个缺陷，已全部修复：

1. `payload` 缓冲区在下一个 `WAV_BEGIN` 前没清空 → 第二次解析把首个 WAV 的字节算进去，导致“收到 83,244 但期望 57,004”的假象并覆盖首个文件。现改为每个 WAV 独立 `capture-N.wav`，`need<=0` 时强制收尾。
2. Windows 控制台 GBK 编码在打印二进制解码出的 `\xde` 时抛 `UnicodeEncodeError`，进程 exit 1，监听提前结束。现已 `sys.stdout.reconfigure(encoding="utf-8", errors="backslashreplace")` 并对非 ASCII 做点号替换。
3. 缺少每个 WAV 的头校验与尾部块能量输出。现脚本自动打印 `HEADER_CONSISTENT`、`BYTES cr_0x0D/lf_0x0A`、`TAIL block=… energy=…` 与 `RESULT=…`。

### 17.6 VAD 代码事实（复核，用于解释日志）

- `vad_threshold_energy = 200×200×320 = 12,800,000`；起声要求连续 3 块高于阈值（`MIC_VAD_START_FRAMES=3`）；静音结束要求连续 75 块（1,500 ms）低于阈值；硬上限 `MIC_MAX_FRAMES=240,000` 帧（15 s），到限打印 `Maximum recording duration reached`。
- 因此日志里 `VAD block=15 energy=8638617 ... silence=1` 是“起声后的第一个静音块”，不是起声块；`silence=1` 必与 `Speech detected` 相邻出现。

### 17.7 15 秒上限：4 次尝试，第 4 次通过

| 采集 | 目录 | 结果 |
|---|---|---|
| 3 | `20261122-145959-15s-cap-test` | 28,800 帧（1.8 s）被静音结束，`MAX_DURATION_LINES=0` |
| 4 | `20261122-150139-15s-cap-test-2` | 28,480 帧（1.78 s）被静音结束，`MAX_DURATION_LINES=0` |
| 5 | `20261122-150345-15s-cap-test-3` | 91,200 帧（5.70 s）被静音结束，`MAX_DURATION_LINES=0` |
| 6 | `20261122-150609-15s-cap-test-4` | **240,000 帧（15.00 s）触发硬上限** |

采集 6（2026-11-22 15:06:09，用户连续大声数数）是**有效样本**：

- 日志：`Speech detected` → 56 条 `VAD block=` → `VAD block=750 energy=62074145 ... silence=0` → `Final stored PCM block energy=62074145` → `Maximum recording duration reached` → `Capture complete: frames=240000, PCM bytes=480000` → `WAV_BEGIN:480044` … `WAV_END` → `WAV stream sent`。
- 宿主正好收到 **480,044 字节**，头自洽（`riff_size+8=480,044`、`data_size+44=480,044`、PCM 480,000），`0x0D=1970 < 0x0A=2537`（无 CRLF 膨胀），宿主 block 749 能量 `62,074,145` 与设备日志**完全相等**。
- 过程中出现多次短时低于阈值（`silence` 最大到 30），但都未到 75，**没有误停**——说明连续语音下静音判定不会误触发；第 750 块正好收满 240,000 帧后跳出循环，上限分支与边界条件都正确。
- → **15 秒硬上限：已验证**（1 个有效样本；480 KB 单包 USB 传输无损）。

- 三次都没有触发 `Maximum recording duration reached`，因此 **15 秒上限 = 未验证（无有效样本）**；不能写成“上限失败”，也不能写成“通过”。
- 采集 5 同时是第 3 个独立 LF 完整性样本：`WAV_BEGIN:182444` 正好收到 182,444 字节，头自洽（`riff_size+8`、`data_size+44` 均等于 182,444），`0x0D=410 < 0x0A=520` → **182 KB 长包传输无损**。
- 采集 5 暴露 VAD 阈值贴边问题：`VAD block=211 energy=12419241 ... silence=1`，即 RMS 197.9，仅比阈值 200 低一点就被判为静音；`block=154 energy=8679936` 也出现过短时跌破后恢复（silence 未到 75，未停）。这说明 `MIC_VAD_RMS_THRESHOLD=200` 对当前麦克风增益偏紧——用户“稍轻、稍停 1.5 秒”就会结束录音，是后续 VAD 调参的直接依据。
- 结论：录音长度实测被“静音 1.5 s”主导，正常说话很难自然达到 15 秒；第 6 次改用“连续大声数数 1→20”后成功触发上限，**不需要改代码、不需要重新烧录**。

### 17.8 三项首要验证的当前结论（2026-11-22）

| 目标 | 状态 | 有效样本 | 关键证据 |
|---|---|---|---|
| LF 修复版 WAV 数据完整性 | **已验证** | 5 份（83,244 / 57,644 / 57,004 / 182,444 / 480,044 B） | 每份 `riff_size+8` 与 `data_size+44` 均等于文件长；`0x0D < 0x0A`；宿主末块能量与设备 `Final stored PCM block energy` 逐个相等 |
| VAD 1.5 s 静音结束 | **已验证** | 4 次（41,600 / 28,480 / 28,800 / 91,200 帧） | 每次都打印 `Silence detected; stopping after …`，且停止时尾部能量（6.4M / 0.57M / 0.97M / 6.8M）与设备侧一致，11-10 的“尾部仍 >200 RMS”矛盾不再复现 |
| 15 秒硬上限 | **已验证** | 1 次（240,000 帧） | `Maximum recording duration reached`，480,044 B 单包完整、头自洽、末块能量与设备日志完全相等 |

补充观察（供后续调参）：

- 逐秒能量包络（`capture-1.wav`，15 s）：每秒 RMS 在 100–660 之间，峰值最高 3,410（约 -20 dBFS），说明**录音电平偏低**，后续 ASR 前需要增益或 AGC。
- VAD 阈值 200 贴边：多次出现 12.2M–12.8M 的块（RMS 196–200）被判为静音，用户“说话稍轻/停顿”就会触发结束；这是后续调 VAD 的第一手依据。
- 5 份 WAV 全部保存在 `_work\captures\` 下，可按目录名复算；`%TEMP%` 不再是证据存放点。

## 18. 2026-11-22 增益 + Flash 配置修改（已构建，**未烧录**）

### 18.1 改动内容

`main/main.c`：

- 新增宏 `#define MIC_PCM_GAIN 4`（带一段注释说明为什么是 ×4）。
- 新增函数（在第 40 行附近的静态变量之后）：

  ```c
  static int16_t apply_pcm_gain(int32_t sample, uint32_t *clipped_samples)
  {
      const int32_t scaled = sample * MIC_PCM_GAIN;
      if (scaled > INT16_MAX) { ++(*clipped_samples); return INT16_MAX; }
      if (scaled < INT16_MIN) { ++(*clipped_samples); return INT16_MIN; }
      return (int16_t)scaled;
  }
  ```

- 采样转换由 `const int16_t sample = (int16_t)(sample_24 >> 8);` 改为
  `const int16_t sample = apply_pcm_gain(sample_24 >> 8, &clipped_samples);`，
  即增益作用在“写入 PSRAM 缓冲”和“累计 VAD 能量”之前，两条路径用的是同一份增益后样本。
- 新增 `uint32_t clipped_samples = 0;` 与汇总日志 `PCM gain=4x clipped_samples=<n>`，用于判断是否削顶。
- **VAD 逻辑没有改**：仍是 RMS 200（能量 12,800,000）、连续 3 块起声、连续 75 块（1,500 ms）静音、240,000 帧上限。×4 后该阈值等价于“原始信号 RMS 50”。

`sdkconfig`（工作区和英文构建副本各一份，共 3 行）：

- `CONFIG_ESPTOOLPY_FLASHSIZE_2MB=y` → `# CONFIG_ESPTOOLPY_FLASHSIZE_2MB is not set`
- `# CONFIG_ESPTOOLPY_FLASHSIZE_16MB is not set` → `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y`
- `CONFIG_ESPTOOLPY_FLASHSIZE="2MB"` → `CONFIG_ESPTOOLPY_FLASHSIZE="16MB"`

`sdkconfig.defaults` 原本就是 `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y`，未改；矛盾来自已存在的 `sdkconfig` 旧键（defaults 不覆盖已有键）。

### 18.2 为什么这样改

- **电平**：15 s 样本峰值 3,410（约 -20 dBFS）、逐秒 RMS 100–660。×4 = +12 dB 后，已知峰值 13,640 « 32,767，不会削顶；噪声底 6–45 RMS 变成 24–180，仍低于阈值 200，信噪分离反而变好。
- **阈值**：不改 VAD 代码可以避免“改完阈值又要重验整套静音逻辑”；×4 相当于把有效阈值降到原始 RMS 50，直接解决 17.7 记录的 “RMS 197.9 就被判静音”。
- **Flash**：板上 16 MB，镜像头 2 MB，启动日志有 `Detected size(16384k) larger than the size in the binary image header(2048k)`。直接改 `sdkconfig` 是唯一确定生效的做法。

### 18.3 构建（已验证）

- 构建环境三个坑（记录备查）：
  1. `export.ps1` 被执行策略拦截 → 需先 `Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force`。
  2. `IDF_TOOLS_PATH` 必须显式设为 `G:\Users\lzz\.espressif`（默认的 `C:\Users\lzz\.espressif` 不存在）。
  3. `idf.py` 需要 Python 3.11.2 的 IDF venv：把 `G:\Users\lzz\.espressif\tools\idf-python\3.11.2` 放在 PATH 最前，否则会去找不存在的 `idf5.2_py3.9_env`（系统 `python` 是 3.9.19）。
  4. 用 PowerShell `Set-Content -Encoding UTF8` 改 `sdkconfig` 会写入 BOM，`idf.py` 以 GBK 读它会直接 `UnicodeDecodeError: 'gbk' codec can't decode byte 0xbf in position 2`；必须用无 BOM 写回。
- `idf.py build` 在 `F:\espidf\companion-build-src` 通过，exit 0：`companion_uart_probe.bin` = **266,592 B = `0x41160`**（比上版 `0x410D0` 大 144 B），2026-11-22 15:16:17，SHA-256 `22236F59007C6425…`。
- esptool 命令行已带 `--flash_size 16MB` → 配置生效；分区检查 `Smallest app partition is 0x100000 bytes, 0xbeea0 bytes (75%) free`。
- 代码确实编进去：`nm` 有 `42007830 t apply_pcm_gain`；`objdump` 该函数是 `slli a2, a2, 2`（×4）+ 与 `0x7fff`/`0xffff8000` 比较 + `l32i/addi/s32i` 累加计数器，即增益、饱和、削顶计数都在。
- 源码一致性：工作区与构建副本 4 文件哈希相同 —— `main/main.c` `3811944DE772314B`、`main/CMakeLists.txt` `BE8125B8C262D26F`、`CMakeLists.txt` `DB9B92358BE8BA84`、`sdkconfig.defaults` `74DE9AA0A91C7646`。

### 18.4 未验证（尚未烧录）

- 板上跑的还是 11-10 的 `0x410D0` 固件；本次 `0x41160` 新固件**没有烧录**，等用户确认。
- 待验证项：`PCM gain=4x clipped_samples=` 是否接近 0、峰值是否到 -8 dBFS 附近、起声是否更稳、静音结束与 15 s 上限在 ×4 下是否仍正确。

### 18.5 下一步

1. 用户确认后烧录（`idf.py -p COM25 flash`），启动日志应显示 `SPI Flash Size : 16MB` 且不再有 2048k 警告。
2. 用 `_work\tools\serial_wav_listener.py` 复测，WAV 存 `_work\captures\`；重点读 `PCM gain=4x clipped_samples=` 与逐秒 RMS。
3. 若削顶样本偏多 → 退到 ×3；若仍不够响 → 用 ×6 + 限幅器（软削波），而不是继续简单乘。

## 19. 2026-11-22 烧录增益版并复测（已验证）

用户确认后烧录，随后完成一次有效复测。**本节结论与第 18 节的"未烧录"状态互为替代**，以本节为准。

### 19.1 烧录与启动自检（已验证）

- `idf.py -p COM25 flash`：`Wrote 266592 bytes (134198 compressed) at 0x00010000`，`Hash of data verified`，`Hard resetting via RTS pin`。
- 启动日志（`_work\captures\20261122-152035-boot-16mb-check\serial.log`）：
  - `I (48) boot.esp32s3: SPI Flash Size : 16MB` → **配置修复生效**；
  - **不再出现** `Detected size(16384k) larger than the size in the binary image header(2048k)`；
  - `cpu_start: Compile time: Nov 22 2026 15:13:55`、`cpu_start: ELF file SHA256: 56241a16a...`（旧固件是 `5183d4d23...`）→ 板上确实是新镜像；
  - PSRAM 8 MB octal 正常、`ASRPRO UART1 ready` 正常。

### 19.2 前两次监听的失败原因（记录，避免重犯）

- 15:21:02 起的 75 秒窗口：空监听，`WAKE_COUNT=0`。原因是"监听已就绪"的提示消息在我这一侧发出时机偏晚，用户还没开始呼叫窗口就快结束了。
- 15:22:21 起的 90 秒窗口：`WAKE` 在**第 85 秒**才到（`I (85351)`），录音只跑了 4 秒窗口就到点，WAV 被截断 → `RESULT=NO_WAV_MARKER`。这是**监听窗口长度问题，不是固件问题**，记"无有效样本"。
- 教训：窗口必须比"用户读到消息 + 呼叫 + 说完"更长；现已在 `_work\tools\serial_wav_listener.py` 增加 `--exit-after-wav N`（收到 N 份完整 WAV 立即收工），窗口给到 240 秒也不会让用户干等。

### 19.3 复测采集（有效样本，已验证）

`_work\captures\20261122-152443-gain-x4-retest-3\capture-1.wav`（240 秒窗口，`--exit-after-wav 1`）：

```text
I (188801) companion: 57 41 4b 45
I (188801) companion: ASR wake event accepted; recording starts in 1000 ms
I (189801) companion: Recording up to 15 seconds: I2S GPIO4/5/6 at 16000 Hz
I (189871) companion: Speech detected; silence timeout is 1500 ms
...
I (195201) companion: VAD block=269 energy=171536 stored=171536 threshold=12800000 silence=75
I (195201) companion: Final stored PCM block energy=171536
I (195201) companion: Silence detected; stopping after 86080 frames
I (195201) companion: Capture complete: frames=86080, PCM bytes=172160
I (195201) companion: PCM gain=4x clipped_samples=0
WAV_EXPECTED=172204 -> WAV_SAVED ... received=172204 complete=1
RESULT=WAV_COMPLETE
```

- 录音时长 86,080 帧 = **5.38 s**，由 `silence=75`（1.5 s）正常结束 → **VAD 静音结束在 ×4 下仍成立**。
- **削顶 = 0**（`clipped_samples=0`）：×4 对当前音量安全。
- 完整性：`WAV_BEGIN:172204` 收到正好 172,204 字节，`riff_size+8=172,204`、`data_size+44=172,204`、PCM 172,160，`HEADER_CONSISTENT=1`。
- 字节级对照：宿主 `TAIL block=268 energy=171,536` 与设备 `Final stored PCM block energy=171536` **完全相等**。

### 19.4 电平对照（×4 前 vs ×4 后）

| 指标 | 旧固件（无增益，15 s 样本） | 新固件（×4，5.38 s 样本） |
|---|---|---|
| 全文件峰值 | 3,410（-19.7 dBFS） | **9,184（-11.0 dBFS）** |
| 全文件 RMS | 307.1（-40.6 dBFS） | 1,102.1（-29.5 dBFS） |
| 削顶样本 | 0 | 0 |
| 逐秒 RMS（说话段） | 103–663 | 259–324（t=1–3 s） |
| 逐秒 RMS（静音段） | ~100 | 26–27（-62 dBFS） |

结论：**增益确实抬高了电平**（峰值 +8.7 dB），噪声底仍很低（-62 dBFS），信噪比明显改善；但**正常说话的逐秒 RMS 仍只有 259–324（约 -42…-40 dBFS）**，而第 0 秒的提示音峰值已经到 9,184 —— 固定增益再翻一倍（×8）就会削顶提示音，**说明固定增益已到它能做到的极限**。

### 19.5 一个必须记住的判据变化

×4 之后每个样本都是 4 的整数倍，PCM 低字节只可能是 `0x00/0x04/…/0xFC`，`0x0A`、`0x0D` **不可能出现在低字节**。因此本轮 `cr_0x0D=0 lf_0x0A=0` 属正常现象，但**"cr < lf" 这个 CRLF 判据对本版固件已失去判别力**（它给不出"没有膨胀"的正证据，也给不出反证）。今后完整性只能靠：

1. `WAV_BEGIN:n` 收到正好 n 字节 + 紧随干净 `WAV_END`；
2. `riff_size+8` 与 `data_size+44` 都等于文件长；
3. 宿主末块能量 = 设备 `Final stored PCM block energy`（字节级等价）；
4. 需要"无 CRLF 膨胀"的正证据时，临时把增益设 1（或奇数增益）再跑一次。

### 19.6 下一步判断

固定增益已到极限（再大就削顶提示音），而安静说话 RMS 还差约 20 dB 才到常见的 ASR 输入区间（-20…-12 dBFS）。因此下一步不是继续加常数增益，而是**动态增益（AGC）+ 噪声抑制 + 更稳的 VAD**，这也是同类开源项目（小智 xiaozhi-esp32）的做法：其 ESP32-S3 版本用 `AfeAudioEngine`，即 esp-sr 的 AFE（AEC/NS/AGC/VAD），而不是手写 RMS 门限。方案对比见下一节。

## 20. 2026-11-22 软件 AGC + 滞回 VAD（**已构建，未烧录**）

### 20.1 改了什么

`main/main.c`：

- 删除 `MIC_PCM_GAIN 4` 固定增益与 `apply_pcm_gain()`，改为 `static int16_t clamp_int16(int32_t value, uint32_t *clipped_samples)`。
- 新增 AGC 宏：`MIC_AGC_TARGET_PEAK 12000`（≈ -8.7 dBFS）、`MIC_AGC_MIN_GAIN_Q8 256`（1×）、`MIC_AGC_MAX_GAIN_Q8 (16 * 256)`（16× = +24 dB）、`MIC_AGC_RELEASE_DIV 8`、`MIC_AGC_ENV_FLOOR 64`、`MIC_AGC_GATE_PEAK 200`。
- 每个 I2S read 块做**两遍**：第一遍只取原始样本峰值更新包络（攻击即时、释放每块衰减 1/8），`gain_q8 = (MIC_AGC_TARGET_PEAK << 8) / agc_env`，钳在 [1×, 16×]；`chunk_peak < MIC_AGC_GATE_PEAK` 时强制 1×（静音不放大噪声底）。第二遍逐样本 `(raw * gain_q8) >> 8` 再做 int16 饱和并计削顶。`raw = i2s_samples[frame * 2] >> 16`，与原 `>>8` 两次等价。
- VAD 改为在**AGC 前原始样本**上累加能量（`vad_energy += (int64_t)raw * raw`），阈值语义仍是 dBFS。
- 滞回：起声仍用 `MIC_VAD_RMS_THRESHOLD 200`（12,800,000），起声后改用 `MIC_VAD_KEEP_RMS_THRESHOLD 100`（3,200,000），避免"RMS 197 的块"把静音计数清零。
- 日志：`VAD block=... threshold=... keep=... silence=...`（新增 `keep=`）；结尾 `PCM AGC gain_q8 min=%u max=%u clipped_samples=%u` 取代 `PCM gain=4x ...`。

### 20.2 构建结果（已验证）

- 工作区与构建副本 `main/main.c` SHA-256 一致：`E208CE273E6973BD501CF47F33AD97669A15A8B6BE5818CDB3E16695058B2B2F`。
- 构建必须用 IDF venv 的 python（`G:\Users\lzz\.espressif\tools\idf-python\3.11.2\python.exe` 缺 `click`，会报 `Cannot import module "click"`）：
  `G:\Users\lzz\.espressif\python_env\idf5.2_py3.11_env\Scripts\python.exe G:\Users\lzz\esp\v5.2.3\esp-idf\tools\idf.py build`，环境 `IDF_PATH=G:\Users\lzz\esp\v5.2.3\esp-idf`、`IDF_TOOLS_PATH=G:\Users\lzz\.espressif`、`IDF_PYTHON_ENV_PATH=G:\Users\lzz\.espressif\python_env\idf5.2_py3.11_env`，PATH 前置 `xtensa-esp-elf\esp-13.2.0_20230928\xtensa-esp-elf\bin`、`ninja\1.11.1`、`cmake\3.24.0\bin`。
- 产物 `F:\espidf\companion-build-src\build\companion_uart_probe.bin` = **266,864 B（0x41270）**，2026-11-22 15:33:17，SHA-256 `B2DECAEE750107CED57E8B2844A97B36C5AFCCD3D8A74836D75D02CDD576FA16`；app 分区余量 75%。
- `nm` 证据：`42007834 t clamp_int16`、`420079a0 t record_wav`、`42007910 t write_wav_stream`；`apply_pcm_gain` 已不存在。
- **未烧录**：等待用户明确确认（协作规则 2）。设备上仍在跑 ×4 固定增益版（`ELF file SHA256: 56241a16a...`）。

### 20.3 预期行为（未验证，烧录后逐条核对）

1. 正常说话峰值被拉到约 12,000（≈ -8.7 dBFS），逐秒 RMS 目标 -20…-16 dBFS；
2. 提示音（原峰值 9,184）只会得到约 1.3× 增益，不削顶，`clipped_samples` 期望 0；
3. 静音段 `chunk_peak < 200` → 保持 1×，噪声底仍在 -62 dBFS 附近；
4. 静音结束仍为 1.5 s（75 块），但句中轻声停顿不再重置计数；
5. WAV 完整性判据不变：`WAV_BEGIN:n` 字节精确 + `riff_size+8`/`data_size+44` 等于文件长 + 宿主末块能量等于设备 `Final stored PCM block energy`。

### 20.4 下一步

烧录（需确认）→ 240 秒窗口 `--exit-after-wav 1` 复测 → 看 `PCM AGC gain_q8 min=/max=`、逐秒 RMS、`Silence detected`、末块能量。之后按第 19.6 节的判断，把 esp-sr AFE（NS + AGC + VADNet）作为接 ASR 前的集成方案——`esp-sr 2.6.2` 的 `idf_component.yml` 声明 `idf: ">=5.0"`，与本机 IDF 5.2.3 兼容。

## 21. 2026-11-22 15:41 AGC 版烧录并复测（**已烧录，已验证**）

### 21.1 烧录与固件身份（已验证）

- `idf.py -p COM25 -b 460800 flash` → `Wrote ... Hash of data verified`、`Hard resetting via RTS pin`。
- 打开 COM25 重启日志：`SPI Flash Size : 16MB`、`Compile time: Nov 22 2026 15:32:07`、`ELF file SHA256: d7952c8bc...`（上一版为 `56241a16a...`）、`ASRPRO UART1 ready: RX=GPIO44 TX=GPIO43 baud=115200`。
- 注意：bootloader 的 `compile time Nov 22 2026 15:14:36` 未变（bootloader 未重编），应用编译时间才是判据。

### 21.2 第一次 240 秒窗口：无有效样本（时序失误，非固件问题）

`_work\captures\20261122-153616-agc-retest/`：窗口 15:36:16–15:40:16，`WAKE_COUNT=0`、`VAD_LINES=0`。原因："监听已就绪"消息到我这一侧送达时间正好是 15:40:16（窗口关闭时刻），用户没有可用时间。**教训：短窗口 + 消息延迟 = 必然空跑；改为 900 秒长窗口靠 `--exit-after-wav 1` 提前收工。**

### 21.3 第二次 900 秒窗口：有效样本（已验证）

`_work\captures\20261122-154033-agc-retest-long\capture-1.wav`（窗口 15:40:33 开，15:41:29 收工）：

```text
I (56050) companion: 57 41 4b 45
I (56050) companion: ASR wake event accepted; recording starts in 1000 ms
I (57120) companion: Speech detected; silence timeout is 1500 ms
I (57530) companion: VAD block=24 energy=1463976 stored=102183366 threshold=12800000 keep=3200000 silence=1
...
I (62570) companion: VAD block=276 energy=20777 stored=20777 threshold=12800000 keep=3200000 silence=75
I (62570) companion: Final stored PCM block energy=20777
I (62570) companion: Silence detected; stopping after 88320 frames
I (62570) companion: Capture complete: frames=88320, PCM bytes=176640
I (62570) companion: PCM AGC gain_q8 min=256 max=4096 clipped_samples=0
WAV_EXPECTED=176684 -> received=176684 complete=1
RESULT=WAV_COMPLETE
```

- 时长 88,320 帧 = **5.52 s**，`silence=75`（1.5 s）正常结束。
- **AGC 生效**：`gain_q8 min=256`（1×）到 `max=4096`（16×），`clipped_samples=0`。
- 完整性：176,684 B 精确收到，`riff_size+8=176684`、`data_size+44=176684`、PCM 176,640、`HEADER_CONSISTENT=1`；`cr_0x0D=946 < lf_0x0A=1295`。
- 字节级：宿主 `TAIL block=275 energy=20,777` = 设备 `Final stored PCM block energy=20777`。

### 21.4 电平（宿主侧逐秒，已算）

| 指标 | ×4 固定增益（5.38 s） | AGC（5.52 s） |
|---|---|---|
| 全文件 RMS | 1,102.1（-29.5 dBFS） | **2,120.7（-23.8 dBFS）** |
| 全文件峰值 | 9,184（-11.0 dBFS） | **12,000（-8.7 dBFS）** |
| 削顶 | 0 | 0 |
| 逐秒 RMS（t=1…4 s 说话段） | 259–324（-42…-40） | **566–1,152（-35…-29）** |
| 逐秒峰值（说话段） | — | 4,752–9,888 |
| 静音段 RMS | 26–27 | 8（-72 dBFS） |

结论：相比 ×4 **整体又提升约 6 dB，说话段提升 5–11 dB，且零削顶、静音段更干净**。但离常见 ASR 输入区间（-20…-12 dBFS）仍差约 10 dB。

### 21.5 为什么还没到 -20 dBFS（分析，未验证）

1. **峰值包络 AGC 有滞后**：包络按块内峰值快速上升、每 16 ms 只衰减 1/8，提示音（峰值 9,184）把包络抬高后要 ~200 ms 才落下来，这段时间增益被压到 1.3×。
2. **语音波峰因数大**：t=1…4 s 的峰值 4,752–9,888 对应 RMS 566–1,152，波峰因数 13–18 dB；AGC 追的是"峰值 12,000"，RMS 必然落在 -30 dBFS 附近。
3. **16× 上限**：`max=4096` 说明安静段曾顶到上限，再往上要靠更大上限或 RMS 目标。
4. 可选修法：把 `MIC_AGC_TARGET_PEAK` 提到 20,000（配合饱和钳位）+ 用 RMS 而非峰值做目标；更彻底的是 esp-sr AFE 的 AGC（RMS 目标 + 限幅）。

### 21.6 VAD 滞回的实际表现（已验证，含隐患）

日志里大量 `energy=1,463,976 / 2,792,369 / 8,367,708` 的块（原始 RMS 66–162）位于 keep(3.2M) 与 start(12.8M) 之间：起声后它们**正确清零 silence 计数**，滞回按设计工作。但原始语音能量大多只有 1–8M（RMS 66–162），**起声仍依赖少数超过 12.8M（RMS 200）的块**——说话稍轻就可能起不来。下一步可把起声阈值降到 150（9M），或直接交给 AFE 的 VADNet。

### 21.7 结论

- AGC + 滞回 VAD：**运行时已验证**（电平 +6 dB、零削顶、静音结束仍精确、字节完整性保持）。
- 仍未达到 ASR 理想电平；继续手工调参边际收益低，**下一步按第 19.6 节方案 B 引入 esp-sr AFE（NS + AGC + VADNet）**。

## 22. 2026-11-22 自研 DSP 前端（esp-sr 无法下载后的替代方案）

### 22.1 esp-sr 组件的网络取证（失败，非代码问题）

计划按 19.6 节方案 B 接入 `espressif/esp-sr` 2.6.2。`idf.py reconfigure` 第一次失败：`C:\Users\lzz\AppData\Local\Temp\tmpw0gze74l\component.zip is not a zip file`（临时目录在 C: 且下载截断）；把 `TMP`/`TEMP` 指向 `F:\dsh-cache\tmp\idftmp` 后重试，`cjson 1.7.19`、`dl_fft 0.8.0`、`esp-dl 3.3.13` 下载成功（1.3/0.3/44.3 MB），**`esp-sr` 2.6.2 卡住 42 分钟且临时文件恒为 0 字节**。

逐项取证：

| 通道 | 结果 |
|---|---|
| `components-file.espressif.com/.../esp-sr-2.6.2.zip` | 302 到 `.com.cn` 后 **403 AccessDenied**（S3 XML，RequestId `H26JFZ0YSWBKHWYR`） |
| esp-dl 3.3.13 同类 URL | 同样 403 |
| `git ls-remote https://github.com/espressif/esp-sr` | `Recv failure: Connection was reset` |
| ghproxy.net / gitclone.com / gh-proxy.com / cdn.jsdelivr.net | 超时或被拒绝 |
| Gitee 上的 esp-sr 镜像 | 404（三个可能的仓库名均无） |
| 本机代理 | 无：WinHTTP 为 Direct，7890/7891/7897/1080/10808/10809/8080/8889/2080 均未监听 |

结论：**当前网络无法取得 esp-sr**，`main/idf_component.yml`、`dependencies.lock`、`managed_components\` 已删除，工程回到纯 ESP-IDF 依赖。esp-sr 的价值在 NS + AGC + VADNet，而当前缺口是"电平不足 + 起声阈值贴边"，可用自研 DSP 覆盖，且零外部依赖。

### 22.2 实现（`main/main.c`）

| 环节 | 做法 | 宏 |
|---|---|---|
| 去直流/低频 | 一阶高通 `hp_out = (253*(hp_out + x - hp_in))>>8`，约 30 Hz | `MIC_DSP_HP_SHIFT 8` |
| 电平 | 每 16 ms 块算 RMS，增益 = `TARGET_RMS*256/rms`，钳到 [1×, 24×] | `MIC_DSP_TARGET_RMS 3300`（≈ -19.9 dBFS）、`MIC_DSP_MIN_GAIN_Q8 256`、`MIC_DSP_MAX_GAIN_Q8` |
| 静音保护 | 块 RMS < 60 时保持 1×，不放大底噪 | `MIC_DSP_GATE_RMS 60` |
| 平滑 | `gain = (gain*3 + target)/4`（≈64 ms），再按帧线性插值 | — |
| 防削顶 | 软膝点 26000，`mag = knee + over*span/(over+span)` | `MIC_DSP_SOFT_KNEE 26000` |
| VAD | 用**高通后、增益前**样本算能量（阈值语义保持 dBFS）；起声 150→**100**、维持 100→**70** | `MIC_VAD_RMS_THRESHOLD`、`MIC_VAD_KEEP_RMS_THRESHOLD` |

新增函数：`high_pass()`、`integer_sqrt()`、`soft_limit()`；日志 `PCM DSP gain_q8 min=%u max=%u limited=%u hard_clipped=%u`；每次录音前清零 `hp_state_in/out`。

### 22.3 第一次实机复测（24× 上限，已验证）

烧录 `0x41380`（267,136 B，`ELF file SHA256: e69fc6a14…`，`Compile time: Nov 22 2026 16:54:03`），采集目录 `_work\captures\20261122-170130-dsp-retest\`：

- `WAKE` t=59,212 ms → 81,280 帧（5.08 s）→ `silence=75` @ block 254 → `PCM DSP gain_q8 min=256 max=6111 limited=0 hard_clipped=0`（max 6111 ≈ 23.9×，**已顶到上限**）→ `WAV_BEGIN:162604` 精确收到 162,604 B → `RESULT=WAV_COMPLETE`。
- 完整性：`riff_size+8 = data_size+44 = 162604`、`HEADER_CONSISTENT=1`、`cr_0x0D=472 < lf_0x0A=652`、宿主 `TAIL block=253 energy=844,149` == 设备 `Final stored PCM block energy=844149`。
- 电平（宿主逐秒）：全文 RMS 1,346.2（-27.7 dBFS）、峰值 8,616（-11.6 dBFS）；t0 -24.1、t1 -28.6、t2 -29.5、t3 -26.6、t4 -43.7（已停）、t5 -56.2（静音）。
- 判断：比 AGC 版说话段好 3–6 dB，但**增益被 24× 上限卡住**，未到 -20 dBFS。

### 22.4 VAD 观察（重要）

本轮大部分语音块的原始能量只有 2.4M–5.5M（RMS 87–131），**低于当时 150（7.2M）的起声阈值**；起声是由少数更响的块触发的，随后靠 keep=100（3.2M）维持。说明"说话稍轻就起不来"的风险是真实的。

### 22.5 第二次构建（已编译，未烧录）

改动：`MIC_DSP_MAX_GAIN_Q8` 24×→**64×**（+36 dB）；门控由"块峰值 ≥200"改为"块 RMS ≥60"（底噪峰值与轻声峰值接近，但 RMS 分得开）；`MIC_VAD_RMS_THRESHOLD` 150→**100**（3.2M）、`MIC_VAD_KEEP_RMS_THRESHOLD` 100→**70**（1.57M）。

构建结果：`companion_uart_probe.bin` = **267,120 B（0x41370）**，工作区与构建副本 `main/main.c` 一致 SHA-256 `A2B1F71D8052AB06…`，app 分区余量 75%。已于 17:14 烧录并复测，见 22.6。

### 22.6 第二次实机复测（64× 上限 + RMS 门控 + VAD 100/70，已验证）

固件身份核对：设备启动打印 `ELF file SHA256: 94f36eac9…`；直接读 `companion_uart_probe.bin` 的 app descriptor（偏移 `0xB0`）得到的 SHA-256 为 `94f36eac9c1805c4df8e3b3ee0f4acb5d066816fcc1e7f940f0ac4490cd7ba7d`，与设备一致。注意 descriptor 里的 `Compile time: 16:54:03` 是第二版未重编 `esp_app_desc.c` 的旧串，**不能用时间戳判断固件新旧**，要用 SHA。

采集 `_work\captures\20261122-171417-dsp2-retest\capture-1.wav`：

- `WAKE` t=534,680 ms → 175,040 帧 = **10.94 s** → `silence=75` @ block 547 → `PCM DSP gain_q8 min=256 max=11162 limited=0 hard_clipped=0`（max 11162 ≈ 43.6×，**未顶到 64× 上限**）→ `WAV_BEGIN:350124` 精确收到 → `RESULT=WAV_COMPLETE`。
- 完整性：`riff_size+8 = data_size+44 = 350124`、`HEADER_CONSISTENT=1`、`cr_0x0D=1188 < lf_0x0A=1548`、宿主 `TAIL block=546 energy=780,217` == 设备 `Final stored PCM block energy=780217`。
- 电平（宿主逐秒）：全文 RMS 2,041（-24.1 dBFS）、峰值 15,888（-6.3 dBFS）；说话段 t0–t9 = -23.5/-23.1/-21.5/-24.0/-23.7/-22.2/-24.3/-25.6/-24.4/-28.4 dBFS；t10 静音 45（-57.2 dBFS）。
- 说明：逐秒 RMS 含停顿（停顿处门控回到 1×，原始 RMS<60），所以比"块级目标 -19.9 dBFS"低；**块级 AGC 已达标**（`max=11162` 说明安静块拿到 43.6×，正是 3300/75 的量级）。
- 门控有效：t10 静音段 RMS 45、峰值 114，**没有被 64× 放大成底噪**（这是该版最大风险，已排除）。
- 软限幅未介入（`limited=0`），峰值 -6.3 dBFS 无削顶。
- VAD：起声阈值 3.2M 下，能量 1.1M–7.1M 的块交替出现，`silence` 计数被正确清零，最后 1.5 s 掉到 780k 才结束 —— 比上一版"靠少数 >12.8M 的块起声"稳健。

结论：**麦克风前端达到设计目标**（块级 -20 dBFS、零削顶、静音不放大、静音结束准确、字节完整性不变）。仍未做 NS（噪声抑制）与 AEC。

## 23. 2026-11-22 播放通路（MAX98357A）自检固件

### 23.1 代码（`main/main.c`，已编译，未烧录）

麦克风占用 I2S0，所以功放单独用 **I2S1**，独立引脚：

| 信号 | ESP32-S3 GPIO | 说明 |
|---|---|---|
| BCLK | GPIO15 | 位时钟 |
| LRCK / WS | GPIO16 | 帧时钟 |
| DOUT | GPIO17 | 数据 |
| SD（关断） | 3V3（拉高） | 拉低会让功放静音；悬空可能不工作 |
| GAIN | 悬空 | 模块默认 9 dB，接 GND/3V3 可换增益 |
| OUT+ / OUT− | 4Ω/3W 喇叭 | **不要**把喇叭接到 GND |

要点：`speaker_init()` 用 `I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(16bit, STEREO)`、`auto_clear=true`；`speaker_write_mono()` 把单声道样本复制到左右两槽（模块选 L/R 都无所谓）；`speaker_play_tone()` 用 1024 点正弦表 + 相位累加器，首尾各 8 ms 斜坡避免爆音；`speaker_self_test()` 在 `app_main()` 里 UART 初始化后执行，播 `1 kHz 600 ms → 1.5 kHz 300 ms → 800 Hz 300 ms`（-12 dBFS）。

构建：`companion_uart_probe.bin` = **272,800 B（0x429A0）**，SHA-256 `977AEB9862F7DB57…`，`nm` 见 `speaker_init` / `speaker_write_mono` / `speaker_play_tone` / `speaker_self_test` 与 `sinf`，app 分区余量 74%。

### 23.2 实机验证（已验证，2026-11-22 17:51）

烧录 `Wrote 272800 bytes … at 0x00010000` + `Hash of data verified`；设备启动 `ELF file SHA256: 50081b4b7…`（新的；`Compile time` 仍是 16:54:03 这个旧串，同样不可作判据）。

串口日志（`_work\captures\20261122-175159-spk-selftest\serial.log`）：

```
I (1002) companion: Speaker self-test: I2S1 BCLK=GPIO15 LRCK=GPIO16 DOUT=GPIO17
I (1602) companion: Tone 1000 Hz for 600 ms played
I (1902) companion: Tone 1500 Hz for 300 ms played
I (2202) companion: Tone 800 Hz for 300 ms played
I (2202) companion: Speaker self-test done
```

关键证据：`i2s_channel_write()` 是阻塞写，三个音的完成时间戳相隔正好 600/300/300 ms —— **I2S1 的 DMA 确实按 16 kHz 在消费数据**（否则会瞬间返回、三条日志挤在同一毫秒）。用户确认**实际听到三声提示音**（m00971："听到了"）。

结论：**MAX98357A 播放通路已验证**（I2S1 GPIO15/16/17 → 功放 → 4Ω/3W 喇叭），音量 -12 dBFS、9 dB 模拟增益下可闻。未测：大音量/长时间播放、TTS 语音播放、与麦克风的 AEC 配合。


## 24. 2026-11-22 主机推 PCM 到喇叭（PC → USB 串口 → MAX98357A）

### 24.1 固件侧（已验证：编译 + 烧录 + 命令应答）
新增 `host_audio_task`，在 stdin 上接收两段式帧：

```
PCM_BEGIN:<字节数>\n   +   <字节数> 字节 16 kHz / 16-bit / 单声道 PCM
```

播完回一行 `PCM_PLAYED:<字节数>`。要点：按**声明长度**精确读取（PCM 里出现 `0x0A` 不会被误判成换行）；`host_play_pcm()` 用 `fread` + `vTaskDelay(2 ms)` 补数据、阻塞写 I2S1；`fcntl(fileno(stdin), F_SETFL, O_NONBLOCK)` 避免空等；`SPK_SELF_TEST_ON_BOOT` 置 0（自检音已验证过，不再每次开机响）。

构建：`companion_uart_probe.bin` = **273,584 B（0x42CB0）**，SHA-256 `8C5AE493466049C7EB3096FC2AAA3AC60E229D1832EF3D771C619F29A8B42B01`；`main/main.c` SHA-256 `932067D97C4C40C8DB1A7E9B10ABCAD626EE0EB979454DE2106B0773B40B80E8`（工作区=构建副本）；无编译警告。
烧录：`Wrote 273584 bytes … at 0x00010000` + `Hash of data verified`。

### 24.2 播放测试（命令层已验证；可听性待用户确认）
素材：`_work\captures\tts-test-16k.wav`，Windows SAPI `Microsoft Huihui Desktop`（zh-CN）合成，16 kHz/单声道/16-bit，275,246 B，8.60 s，内容"小诺同学，你好。我是你的桌面小伙伴，现在已经能听见你说话了。"

| 版本 | 发送节奏 | 实际耗时 | 结果 |
|---|---|---|---|
| v1 | 每 512 B `flush()` + `sleep(16 ms)` | 275,200 B / **16.45 s**（0.52× 实时） | `RESULT=PLAY_OK`，但欠喂约 2 倍，I2S DMA 会周期性断流 |
| v2 | 按墙钟 `32,000 B/s` 调度、1024 B 块 | 275,200 B / **8.60 s**（1.00× 实时） | `RESULT=PLAY_OK`，与音频时长精确一致 |

v1 的教训：`serial.flush()`（tcdrain）每块约 14 ms，叠加 16 ms 睡眠把吞吐压到一半；改用"目标时刻表 + 块写"后不再受单次写开销影响。

未验证：用户是否听到清晰连贯的中文；音量是否合适；与麦克风同时工作时的干扰。

### 24.3 协议适用边界
- 单次帧长上限 = `HEAP` 可用量（当前一次性读入内存，未做流式）；8.6 s 约 275 KB，按 PSRAM 8 MB 估算可支持约 4 分钟单帧。
- 播放期间麦克风采集不工作（`host_audio_task` 独占 I2S1，录音仍走 I2S0）；AEC 需要播放参考信号，待后续统一。

## 25. 2026-11-22 主机推 PCM：从"杂音"追到根因（接收方向行尾翻译把 0x0D 改写成 0x0A）

### 25.1 现象与两个初始假设
用户反馈：第一版"断断续续/一顿一顿"，第二版"好多了，但还是有杂音"。
- 假设 A：欠喂。第二版按 1.00× 实时喂，零余量，宿主抖动一次就让 I2S DMA 环空一次。
- 假设 B：播放期间 USB 在传数据，电流噪声/GPIO 翻转窜进功放。

### 25.2 加固版本（已编译、已烧录）
- `host_play_pcm()` 改为**两阶段**：先把整段 PCM 收进 PSRAM，再整段播放；播放期间串口完全静默。
- 新增校验和协议 `PCM_BEGIN:<字节数>:<校验和>`（`host_pcm_checksum()`：`sum = sum*31 + byte`，32 位回绕），不匹配回 `PCM_CRC_MISMATCH`，不硬播。
- I2S1 DMA 环加深到 `dma_desc_num = 8`、`dma_frame_num = 512`（256 ms）。
- 烧录后第一次测试：`RESULT=PLAY_CRC_MISMATCH`（275,200 B，96 kB/s）→ **假设 A/ B 都不成立，字节在路上就被改写了**。

### 25.3 定位过程（全部有日志）
| 载荷 | 条件 | 结果 |
|---|---|---|
| 2048 × 0x00 | 一次写入 | `OK`（假阴性：全同字节对重排/替换不敏感） |
| 2048 × 0x01 | 一次写入 | `OK`（同上） |
| ramp 64 / 256 / 2048 B | 一次写入 | 全部 `MISMATCH` |
| ramp 2048 B | 64 B/2 ms | `MISMATCH`，与快写得到**同一个** got 值 |
| ramp 2048 B | 512 B/10 ms | `MISMATCH`，同上 |
| 16 字节 `00..0F` | 一次写入 | sent `e4c87008`，dev `e4c864c5` |

- 同一载荷在不同节奏下得到**完全相同的错误校验和** → 不是丢字节、不是随机噪声，而是**确定性替换**。
- 在 Python 里枚举变换（as-is / 0A→0D / 0D→0A / 互换 / 取反 / 反序），只有 **`0x0D → 0x0A`** 精确命中 `e4c864c5`。
- 机制：`sdkconfig` 里 `CONFIG_NEWLIB_STDIN_LINE_ENDING_CR=y` → `vfs_usb_serial_jtag.c` 的 `DEFAULT_RX_MODE = ESP_LINE_ENDINGS_CR` → 读路径 `usb_serial_jtag_read()`（`vfs_usb_serial_jtag.c:197-199`）把每个 `'\r'` 改写成 `'\n'`。
- 为什么早先没暴露：发送方向（设备→PC）在 2026-11-10 就用 `set_tx_line_endings(ESP_LINE_ENDINGS_LF)` 修过；接收方向只收过 `WAKE` 这类 ASCII，从没进过二进制。
- 修复：`app_main()` 里加 `esp_vfs_dev_usb_serial_jtag_set_rx_line_endings(ESP_LINE_ENDINGS_LF)`（setter 在 `vfs_usb_serial_jtag.c:363`，LF 模式不做任何翻译）。

### 25.4 修复后验证（已验证）
- 构建 274,224 B（0x42F30），烧录 `Hash of data verified`。
- 播放 275,200 B TTS：设备 `Host PCM buffered: 275200 bytes (8600 ms of audio), checksum 8873b6af` == PC 端 `8873b6af`，`RESULT=PLAY_OK`。
- 加压测试：160,000 B/s 上传 812,800 B（25.40 s 信标文件），校验和 `7dd471b8` 一致，`PLAY_OK` → 速率不是约束，链路干净。

### 25.5 顺带修掉：上传期间看门狗告警
- 日志出现 `task_wdt: IDLE0` 未按时喂狗（CPU0 被 `host_audio` 连续占用）。`CONFIG_ESP_TASK_WDT_PANIC` 未开，只打印不重启。
- 处置：下载循环每 8 KB `vTaskDelay(1)`，构建 274,240 B。

### 25.6 遗留问题（未解决）
数据完整性已闭环，但用户报告**说话时仍有持续的"沙沙/嗡嗡"**。已播放 25.4 s"信标+静音"文件（4 × [0.35 s 1 kHz 嘀 + 6 s 纯零]）用于区分模拟侧与信号侧，**结论待用户听感确认**。

## 26. 2026-11-22 播放杂音根因：功放由板载 5V 供电 → 电压跌落（已验证）

### 26.1 现象与逐条排除
| 观察 | 结论 |
|---|---|
| 数字静音（96,000 B 全零）播放干净 | 排除固定噪声底、DMA 欠喂、I2S 时钟问题 |
| 1 kHz 正弦 -20/-6 dBFS 干净 | 排除功放静态自激、喇叭中频失真 |
| 20 Hz→8 kHz 扫频“越到高音越沙” | 初判高频失真（后被否） |
| 同一句加 4 阶 5 kHz 低通，用户听感“没变化” | **排除齿音/高频失真**（齿音在 5 kHz 以上，滤掉必变闷） |
| 同一文件在 PC 上播放（音量小）干净 | 排除 TTS 文件本身 |
| 板子逐级降电平：-2.7 / -10.7 / -18.7 dBFS | 用户：“越来越好，第三句基本没噪声” → **噪声随电平单调下降 = 大信号相关** |

### 26.2 决定性实验
把 MAX98357A 的 **VIN 从 ESP32 板载 5V 改接充电宝/充电器 5V（GND 共地）**，重放同一句 `tts-atten0.wav`（峰值 -2.7 dBFS，校验和 `8873b6af` 两端一致）。
- 用户判定（m01349）：**“确实好多了”**；并确认硬件已改接（m01356）。
- 结论：**根因是功放供电跌落/电源内阻**，不是 I2S 数据、不是固件、不是喇叭本身（同一喇叭换电源即改善）。

### 26.3 处置
- 最终硬件方案固定为：**功放独立 5V（≥1 A）+ VIN/GND 并 470 µF 电解 + 0.1 µF 瓷片 + 尽量短的电源线**，与 ESP32 共地。
- 软件侧仍保留兜底：网络 TTS 的下行 PCM 目标峰值约 **-12 dBFS**，固件播放前做软限幅，避免用户把音量推爆。
- 待办：用户手头暂无 470 µF，尚未加电容；未做 A/B 盲听；未测量跌落幅度（需示波器）。

### 26.4 不采信的证据（记录以免误导）
- PC 麦克风（Realtek 阵列）录音 `_work\captures\pc-mic-recording.wav`：peak 30,422（32,767 满量程，接近限幅），测得 1 kHz 的 3 次/5 次谐波 -23.5/-21.2 dB。该数值与“1 kHz 正弦干净”的听感矛盾，判定为 PC 麦克风 AGC/限幅产生的假象，**不作为结论依据**。
- 诊断素材（保留）：`diag-silence-3s.wav`、`diag-sine1k-20dbfs.wav`、`diag-sine1k-6dbfs.wav`、`diag-beep-silence.wav`、`diag-sweep.wav`、`diag-sweep-low.wav`、`diag-measure.wav`、`tts-atten0/8/16.wav`、`tts-lpf4k.wav`、`tts-lpf5k.wav`。

## 27. 2026-11-22 Wi-Fi 入网 + 局域网服务连通（已验证）

### 27.1 固件改动
- 新增 `wifi_start_sta()`：`nvs_flash_init`（含 `NO_FREE_PAGES`/`NEW_VERSION_FOUND` 擦除重试）→ `esp_netif_init` → 事件组 → `esp_wifi_init` → 注册 `WIFI_EVENT`（STA_START 自动 `esp_wifi_connect`、DISCONNECTED 自动重连）与 `IP_EVENT_STA_GOT_IP`（记录 IP、置位事件组）→ 20 s 超时。
- 新增 `http_probe()`：`esp_http_client_open` + `fetch_headers` + `read`，GET `http://<host>:<port>/ping`，打印状态码与 body 前 127 字节。
- 凭证/地址走 Kconfig（新增 `main/Kconfig.projbuild`）：`CONFIG_COMPANION_WIFI_SSID="<ssid>"`、`CONFIG_COMPANION_WIFI_PASSWORD="<password>"`、`CONFIG_COMPANION_SERVER_HOST="<PC_LAN_IP>"`、`CONFIG_COMPANION_SERVER_PORT=8000`；`sdkconfig.defaults` 同步写入默认值。
- `main/CMakeLists.txt` REQUIRES 增补：`esp_wifi nvs_flash esp_netif esp_event esp_http_client`。
- Wi-Fi 失败只 `ESP_LOGW`，不阻塞本地录音（`app_main` 继续进 UART 循环）。

### 27.2 分区表（顺带修掉的容量隐患）
- 加 Wi-Fi/HTTP 后 app 达 **941 KB**，默认 `partitions_singleapp` 只给 app **1 MB**（余量 10%）→ 新增 `partitions.csv`：
  `nvs 0x9000/0x6000`、`phy_init 0xf000/0x1000`、`factory 0x10000/0x300000`、`storage 0x310000/0x100000`。
- `CONFIG_PARTITION_TABLE_CUSTOM=y`，`CONFIG_PARTITION_TABLE_FILENAME="partitions.csv"`。余量回到 **70%**。

### 27.3 烧录后暴露的严重 bug：串口播放任务饿死 app_main（已修）
- 现象：烧录成功，但启动日志只有
  `I (1129) main_task: Calling app_main()` → `I (1129) companion: ASRPRO UART1 ready ...` → 之后每 5 s 一条
  `E (6129) task_wdt: ... IDLE0 (CPU 0)` / `task_wdt: CPU 0: host_audio`，**没有任何 Wi-Fi 日志**。
- 根因：`host_audio_task` 在 stdin 无数据时执行 `vTaskDelay(pdMS_TO_TICKS(5))`；`CONFIG_FREERTOS_HZ=100` 时 `pdMS_TO_TICKS(5) == 0`，`vTaskDelay(0)` 不让出 CPU → 优先级 5 的任务纯忙等，饿死 IDLE0 与优先级 1 的 `app_main`，Wi-Fi 初始化永远执行不到。
- 为什么之前一直没暴露：串口被 PC 打开时 `fgetc` 阻塞，忙等分支走不到；复位瞬间端口断开、`fgetc` 立刻返回 EOF，才稳定进入忙等。
- 修复：① 空转分支保证至少 1 tick（`pdMS_TO_TICKS(5) > 0 ? pdMS_TO_TICKS(5) : 1`）；② `CONFIG_FREERTOS_HZ` 100 → **1000**（毫秒换算正确，音频节奏也更准）。
- 构建：`companion_uart_probe.bin` = **941,568 B（0xE5E00）**，SHA-256 `BCC39F10CB7F430329CFC0C53F7D1B0568C14FA331AA84EF5B94E263ED72EB71`。

### 27.4 验证结果（已验证）
烧录 `Wrote 941568 bytes ... Hash of data verified` 后启动日志：
```
I (1175) wifi:Password length matches WPA2 standards, authmode threshold changes from OPEN to WPA2
I (1222) companion: Wi-Fi STA started, connecting to "<ssid>"
W (2253) companion: Wi-Fi link lost; retrying          (首次关联失败，自动重连)
I (4877) wifi:connected with <ssid>, aid = 2, channel 6, 40D, bssid = <ap-bssid>
I (4878) wifi:security: WPA2-PSK, phy: bgn, rssi: -45
I (5885) companion: Wi-Fi connected: ip=<ESP32_LAN_IP>
I (5885) companion: Wi-Fi AP: ssid="<ssid>" rssi=-44 dBm channel=6
I (5915) companion: HTTP probe http://<PC_LAN_IP>:8000/ping -> status=200 length=96
        body="{"ok": true, "server": "companion-pc", "time": "2026-11-22T19:26:46", "client": "<ESP32_LAN_IP>"}"
```
- 板子 IP **<ESP32_LAN_IP>**，PC **<PC_LAN_IP>**，同网段、AP 未做客户端隔离。
- PC 端服务：`_work\tools\pc_server.py`（`ThreadingHTTPServer`，`GET /ping` 返回 JSON），后台运行，日志 `F:\dsh-cache\tmp\pc_server.log`。
- 防火墙：PC 当前网络类别为"公用"，公用配置文件默认关闭，故**无需添加放行规则**（新建私有规则因非管理员被拒，未使用）。

### 27.5 工具
- `_work\tools\boot_log.py`：打开串口 → 等 1 s → DTR/RTS 复位 → 采集 25~35 s → 去 ANSI → 存 `F:\dsh-cache\tmp\bootlog-wifi.txt` 并打印。**注意**：直接开串口再读会丢掉复位后前 1 s 的日志（USB-CDC 需要主机端先就绪），必须用复位序列。

---

## 28. 2026-11-22 录音 HTTP 上传（端到端已验证）

### 28.1 固件改动
- `main/main.c` 新增 `upload_recording(uint32_t frames)`：录音结束、串口 WAV 发完后，若 Wi-Fi 在线，按 `POST /upload`（`Content-Type: audio/wav`）上传 44 字节头 + PCM，2 KB 分块写，读回状态码与响应体。
- 新增 `wifi_is_connected()`：读 Wi-Fi 事件组 `BIT0`（Wi-Fi 段用 `WIFI_CONNECTED_BIT` 设位），离线只打 `Wi-Fi offline; recording not uploaded`，不影响录音与串口输出。
- 串口 WAV 输出路径（`write_wav_stream()`）**未改动**，仍走已验证的 `WAV_BEGIN:<n>` 协议。
- 编译错误一处：`wifi_is_connected()` 定义在第 415 行，而 `#define WIFI_CONNECTED_BIT BIT0` 在第 742 行 → `error: 'WIFI_CONNECTED_BIT' undeclared`；改为直接判 `BIT0` 并加注释。
- 构建：`companion_uart_probe.bin` = **942,512 B（0xE61B0）**，SHA-256 `7F5C81E324C152491DDAAFAC39DBF788828BF1A2463F0ED4577DE4F1CE29689D`，分区余量 70%，`main/main.c` 工作区与构建副本 SHA-256 `2FCEE20792B6F662FFB53C4E590781CD3BEC3D46F84803D5DAF99F0179611682` 一致。

### 28.2 PC 端
- `_work\tools\pc_server.py` 升到 CompanionPC/0.2：新增 `POST /upload`，校验 `RIFF/WAVE`、`Content-Length`、解析 fmt 块（audio_format/channels/sample_rate/bits），落盘 `_work\captures\uploads\upload-<YYYYmmdd-HHMMSS>.wav`，返回 `{"ok":true,"bytes":N,"ms":M,"frames":F,"seconds":S,"format":{...},"file":"..."}`。
- 自测：`/ping` 200；`/upload` 对 10 字节垃圾体返回 400（头校验生效）。

### 28.3 实机结果（已验证，一次成功）
- 烧录：`Wrote 942512 bytes (583747 compressed) at 0x00010000`、`Hash of data verified`。
- 启动：`Wi-Fi connected: ip=<ESP32_LAN_IP>`、`HTTP probe ... -> status=200`（20:11:43）。
- 唤醒：`I (114262) companion: 57 41 4b 45` + `ASR wake event accepted; recording starts in 1000 ms`。
- 录音：`Speech detected` → `silence=75` @ block 170 → `Silence detected; stopping after 54400 frames` → `Capture complete: frames=54400, PCM bytes=108800` → `PCM DSP gain_q8 min=256 max=10862 limited=0 hard_clipped=0`。
- 串口 WAV：`WAV_EXPECTED=108844` / `WAV_SAVED ... received=108844 complete=1` / `HEADER_CONSISTENT=1`；`cr_0x0D=263 < lf_0x0A=368`；`TAIL block=169 energy=628190` == 设备 `Final stored PCM block energy=628190`。
- 上传：`I (119333) companion: Recording uploaded: 108844 bytes -> status=200 body="{"ok": true, "bytes": 108844, "ms": 310, "frames": 54400, "seconds": 3.4, ...}"`；PC 日志同一秒 `[20:13:40] upload 108844 bytes (54400 frames) -> ... in 310 ms` + `POST /upload 200`。
- **字节级一致**：串口抓的 `capture-1.wav` 与上传落盘的 `upload-20261122-201340.wav` 均为 108,844 B，SHA-256 同为 `823EA4E9CC42ED2547082BA9CA446A68AC777352E41AF595B2DBF1F8D674B398`（`identical=True`）。
- 电平（上传文件复算）：RMS 1,584.5（-26.3 dBFS）、峰值 9,105（-11.1 dBFS）、clipped 0；逐秒 -23.6 / -24.4 / -52.9 / -57.2 dBFS（t2 起是静音尾）。
- 时长参考：54,400 帧 = 3.40 s，108 KB 上传耗时 310 ms（≈350 KB/s 有效）。

### 28.4 结论
- 板子 → PC 的音频通路**已验证**（一次成功，字节一致）。
- 监听器在 `WAV_END` 后立即退出并关串口，但上传发生在其后约 300 ms，本轮日志仍完整收到 `Recording uploaded`；若以后要抓上传后的更多日志，需要把 `--exit-after-wav` 换成"收工后多等 3 s"的模式。

---

## 29. 2026-11-22 流式语音链路（WebSocket，沿用小智状态机；固件已编译，未烧录）

### 29.1 为什么换掉 HTTP 上传
- 读完 `78/xiaozhi-esp32`（`_work\refs\xiaozhi\` 有本地副本）后的对照：小智端侧只采集/播放，`Mic → AudioInputTask → AudioEngine → 16 kHz 单声道 PCM → OpusCodecTask（60 ms）→ WebSocket`，状态机 `listen start/stop` → `stt` → `llm` → `tts start/stop`；我们原来"整段 WAV + POST"要等说完才上传，延迟天然差一截。
- 决策（用户 m01815："我要别人那种流程的效果，就按这个来吧"）：改成 WebSocket 流式，但**先用 PCM 不用 Opus**——局域网 16 kHz×16 bit = 256 kbps，省掉编解码依赖，链路更短。
- 网络前提：`raw.githubusercontent.com` 被 DNS 污染为 `0.0.0.0`，但 `api.github.com` / `codeload.github.com` 可达（200）→ `esp_websocket_client` 由 `espressif/esp-protocols` tarball 取得（v1.8.0，59 文件），已放到工作区与构建副本的 `components\esp_websocket_client`。

### 29.2 自建协议 v1（PCM 版，`_work\tools\ws_server.py` 顶部有完整注释）
```
robot -> {"type":"hello","version":1,"audio_params":{"format":"pcm","sample_rate":16000,"channels":1,"bits":16,"frame_duration":20}}
server-> {"type":"hello","ok":true,"server":"companion-pc","audio_params":{...}}
robot -> {"type":"listen","state":"start"}     唤醒命中
robot -> <binary 640 B>                        每 20 ms 一帧，边录边发
robot -> {"type":"listen","state":"stop"}      VAD 判定说完
server-> {"type":"stt","text":"..."}           Whisper 结果
server-> {"type":"llm","text":"...","ok":bool}
server-> {"type":"tts","state":"start","sample_rate":16000,"text":"<该句>"}
server-> <binary 640 B>                        边合成边发，板子边收边播
server-> {"type":"tts","state":"stop"}
```

### 29.3 固件改动（`main\main.c`，工作区=构建副本）
- 新增 include `esp_websocket_client.h`；`main\CMakeLists.txt` REQUIRES 追加 `esp_websocket_client json`。
- `main\Kconfig.projbuild` 新增 `COMPANION_WS_HOST`（默认 `<PC_LAN_IP>`）、`COMPANION_WS_PORT`（默认 8001）。
- 新增：`ws_send_text()`、`ws_send_audio()`、`ws_play_append()`（16 kHz 单声道→`speaker_write_mono`，攒满 320 帧即写 I2S1）、`ws_play_flush()`、`ws_event_handler()`（`WEBSOCKET_EVENT_CONNECTED` 发 hello；`op_code==0x02` 收音频；`0x01/0x00` 打印 JSON，遇到 `tts stop` flush 余数）、`ws_start()`（`reconnect_timeout_ms=3000`、`buffer_size=2048`、`task_stack=6144`）。
- `record_wav()`：每个 I2S 读块（256 帧 = 16 ms）在 AGC/VAD 处理完后立即 `ws_send_audio()` 上行；结束时若 WS 在线则只发 `listen stop`，**不再**打串口 WAV、不再 HTTP 上传；WS 离线则回退到原路径（串口 WAV + `/upload`），保持离线可测。
- `process_uart_byte()`：唤醒命中后先发 `{"type":"listen","state":"start"}` 再延时 1 s 开录。
- `app_main()`：`wifi_start_sta()` 成功后 `http_probe()` + `ws_start()`。
- 构建：`companion_uart_probe.bin` = **963,232 B（0xEB2A0）**，SHA-256 `65ABAEF449A89894899EB2937F576D38D45AACF336E97707D111076D0E92D30A`，app 分区余量 69%；`nm` 见 `ws_start` / `ws_event_handler` / `ws_send_audio` / `ws_play_append`；`main\main.c` SHA-256 前缀 `5064A402DCF453D2`。

### 29.4 PC 端与无硬件验证（已验证）
- `_work\tools\ws_server.py`（`websockets 12.0`，装在 `F:\dsh-cache\venvs\asr`）：`asyncio` + `to_thread` 跑 Whisper/SAPI，`listen start` 可打断正在播放的回复（barge-in），回复按句切分（`。！？!?；;`，36 字上限）逐句合成逐句下发，节奏 640 B / 18 ms（略快于实时，板端 256 ms DMA 缓冲吸收）；每轮把上行落盘 `_work\captures\ws-sessions\utt-<ts>.wav`、TTS 落盘 `tts-<ts>-NN.wav`。
- `_work\tools\ws_client_test.py`（无硬件客户端，按 640 B/20 ms 推流）：用 `tts-test-16k.wav`（8.60 s）跑通全链路 —— `hello` 回执 → `stt` 逐字正确："小诺同学,你好,我是你的桌面小伙伴,现在已经能听见你说话了。" → `llm` 兜底（`ok=false`，`no_api_key`）→ `tts start` → `tts stop`，回程 206,560 B / 6.46 s 已存 `_work\captures\ws-reply.wav`。
- 时延（PC，int8 small）：8.60 s 音频 Whisper 约 4.6 s；SAPI 单句 0.7 s；首帧在 `listen stop` 后约 5.3 s（其中 ASR 占 4.6 s）。**这是当前最大瓶颈**，真实 3–5 s 语料约 2–3 s；后续可换 `base` 模型 / 提高线程数 / 用 VAD 切句流式识别。

### 29.5 状态
- 已验证：服务端协议、流式上/下行、断句逐句 TTS、无硬件命令行客户端全链路。
- 未验证：固件侧 WebSocket 连接与实际"说一句→听到回答"（**尚未烧录**，设备仍跑 HTTP 上传版 `0xE61B0`）。
- 已知待办：LLM key 仍缺（`_work\secrets\dashscope_key.txt` 不存在）；打断（barge-in）只用 `listen start` 触发，尚未做播放中录音；`host_audio_task`（stdin PCM）与 WS 播放并存但互不干扰，后续可删。

## 30. 2026-11-22 云端直连方案（已编译，未烧录）

用户要求（m01917）："别你别给我部署电脑，直接跑云端我要回复快准稳"。因此 PC 从链路里退场，板子自己调云端 API。
已核实的限制：DeepSeek 只有文本接口（`deepseek-chat` 391 ms 可用；`deepseek-reasoner` 的正文会被 max_tokens 截断，不适合对话），**没有 ASR/TTS**；语音服务改用硅基流动（同一把 key 覆盖 ASR + TTS + LLM，全部 OpenAI 兼容）。

### 30.1 固件改动（`main/main.c`、`main/Kconfig.projbuild`、`main/CMakeLists.txt`）
- `Kconfig.projbuild` 新增三选一 `choice COMPANION_PIPELINE`：`CLOUD`（默认）、`STREAM`（PC 上的 ws_server）、`SERIAL`（最早的串口 WAV）。可选值：
  `COMPANION_CLOUD_BASE_URL="https://api.siliconflow.cn/v1"`、`COMPANION_CLOUD_API_KEY`、`COMPANION_ASR_MODEL="FunAudioLLM/SenseVoiceSmall"`、`COMPANION_TTS_MODEL="FunAudioLLM/CosyVoice2-0.5B"`、`COMPANION_TTS_VOICE="FunAudioLLM/CosyVoice2-0.5B:alex"`、`COMPANION_LLM_BASE_URL`（空=同上）、`COMPANION_LLM_API_KEY`（空=同上）、`COMPANION_LLM_MODEL="Qwen/Qwen3-8B"`。
- `CMakeLists.txt` REQUIRES 追加 `json mbedtls`（`cJSON` 与 `esp_crt_bundle_attach`）。
- 新增云端段（`#if CONFIG_COMPANION_PIPELINE_CLOUD`）：
  - `cloud_asr(frames, text, size)`：multipart/form-data 直接 POST `<base>/audio/transcriptions`，边界 `----companion7f3a`，`model` 字段 + 44 字节 WAV 头 + `pcm_samples` 按 4 KB 分块流式写出，避免 480 KB 复制；响应解析 `{"text":...}`。
  - `cloud_chat(text, reply, size)`：`cJSON` 组 `messages`（system = "你是桌面语音陪伴机器人“小诺”…1-2 句话说重点…"，`max_tokens=160`、`temperature=0.7`），解析 `choices[0].message.content`。
  - `cloud_tts(text)`：`response_format=pcm`、`sample_rate=16000`、`stream=true`，边收边 `speaker_write_mono()` 播，末行 `Cloud TTS played: %u samples (%.2f s)`；奇数尾字节留到下一轮，不丢。
  - `cloud_turn(frames)`：ASR → CHAT → TTS，逐段日志 `Cloud heard:` / `Cloud says:`；任一段失败即中止并打印原因（无 key 时 `cloud: no API key configured`）。
  - 所有请求走 `cloud_open()`（`timeout_ms=20000`、`crt_bundle_attach`、`Authorization: Bearer`），响应体读进 4 KB 静态缓冲。
- `record_wav()` 结尾三选一：CLOUD → `cloud_turn()`；STREAM → 原 WS 分支（离线回退串口 WAV + `/upload`）；SERIAL → 串口 WAV。
- WS 段全部函数、上行推流、`listen start`、`ws_start()` 都被 `#if CONFIG_COMPANION_PIPELINE_STREAM` 包住；CLOUD 模式下这些代码不进固件。

### 30.2 构建结果（已验证：编译通过）
- `companion_uart_probe.bin` = **1,042,192 B（0xFE710）**，SHA-256 `19476C7860C807A6C86DCB122CFAA4548D8B81BDF892D37D29DDE62592144920`，app 分区（3 MB）余量 67%。
- `sdkconfig` 已生成：`CONFIG_COMPANION_PIPELINE_CLOUD=y`、`# CONFIG_COMPANION_PIPELINE_STREAM is not set`、`CONFIG_COMPANION_CLOUD_BASE_URL="https://api.siliconflow.cn/v1"`、`CONFIG_COMPANION_CLOUD_API_KEY=""`、`CONFIG_COMPANION_LLM_MODEL="Qwen/Qwen3-8B"`。
- 三文件工作区 = 构建副本：`main\main.c` `AFAB528641E1FF87`、`main\CMakeLists.txt` `4229A8127B1FFDD9`、`main\Kconfig.projbuild` `5E3DD5BC786308C2`（SHA-256 前缀）。
- 仅 3 条无害告警：`write_wav_stream` / `upload_recording` / `wifi_is_connected` 在 CLOUD 模式下未被引用（`-Wunused-function`），保留是因为 STREAM/SERIAL 档与回退路径还要用。

### 30.3 状态
- 已验证：代码结构、三档条件编译、编译通过、产物与哈希、`sdkconfig` 选项落地。
- 未验证：**没有任何一次云端往返**（`COMPANION_CLOUD_API_KEY` 为空，且没有硅基流动 key）；固件**未烧录**，设备仍跑 HTTP 上传版 `0xE61B0`。
- 待用户提供：硅基流动 API Key（免费模型需实名认证）。拿到后流程：写入 `sdkconfig` 的 `COMPANION_CLOUD_API_KEY` → 重新构建 → 主机侧先用 curl 复现同一条 multipart/TTS 请求（确认模型名与参数）→ 用户确认 → 烧录 → 实机说一句测三段耗时。
- 风险提示：`SenseVoiceSmall` 的 multipart 字段名与 `CosyVoice2` 的 `voice` 取值若与文档不符，会直接 400/404；所以先在 PC 上用同一份参数打通，再烧板子。
### 30.4 实机首轮（2026-11-22 21:21–21:27）：链路走到 HTTP，被 402 拦住

用户（m02067）"打通就烧吧" → 烧录 → 监听 → 唤醒采集一次。

- 烧录：`Wrote 1043248 bytes (656648 compressed) at 0x00010000`，`Hash of data verified`；启动 `Compile time: Nov 22 2026 21:17:56`、`ELF file SHA256: 6ceaf3cd3...`，16 MB flash、PSRAM 8 MB、`Wi-Fi connected: ip=<ESP32_LAN_IP>`（rssi -37 dBm）、`HTTP probe -> status=200`。
- 第一轮（`_work\captures\20261122-212115-cloud-turn\serial.log`）：
  - `[194.5 s] 57 41 4b 45` → `ASR wake event accepted`
  - `[195.6 s] Recording up to 15 seconds: I2S GPIO4/5/6 at 16000 Hz`
  - `[199.6 s] Silence detected; stopping after 62720 frames`（= 3.92 s 语音）
  - `Capture complete: frames=62720, PCM bytes=125440`、`PCM DSP gain_q8 min=256 max=10859 limited=0 hard_clipped=0`
  - `[199.778 s] esp-x509-crt-bundle: Certificate validated` → TLS 握手成功，开始上传
  - 下一轮读串口时捕获到上一轮的收尾：`I (201133) companion: Cloud ASR: status=402 bytes=82 body…`（`{"code":30001,"message":"Sorry, your account balance is insufficient"}`）
- PC 侧复测（同一 key、同一文件）：`POST /audio/transcriptions -> 402 in 413 ms`，`/models` 仍 200。→ **402 是账户额度问题，不是固件问题**。
- 21:06 首测时同一 key 四类接口全 200（ASR 2,238 ms、LLM 1,042 ms、TTS 826 ms），21:19 前后开始出现 402；期间只有探针与一次板子调用，消耗极小 → 更可能是**免费额度需要实名认证**，或新账号赠送额度已用尽。

#### 已验证 / 未验证
- 已验证：固件 CLOUD 档能编译、烧录、启动、Wi-Fi 上行、唤醒采集、VAD 结束、TLS 信任链（`Certificate validated`）、把 multipart 请求发到云端并拿到 HTTP 响应。
- 未验证：ASR 返回文字之后的 LLM 与 TTS 环节在**板上**的行为（`Cloud heard:` / `Cloud says:` / `Cloud TTS played:` 一条都没出现过）；也没有任何一次板子出声。
- 结论：链路代码本身没有暴露缺陷，卡在服务端额度。

#### 下一步（需用户操作）
1. 硅基流动控制台完成**实名认证**（左侧「实名认证」），再让助手复测一次；实名后免费模型才可用。
2. 若仍 402：充最低额度（¥10 级别，`Qwen3-8B`+`SenseVoiceSmall`+`CosyVoice2` 单价很低，¥10 够几百轮），或改用阿里百炼（90 天免费额度）/讯飞语音（各有免费次数，但要另写接口）。
3. 拿到可用额度后的复测流程不变：`cloud_log.py --timeout 360` → 单独发"监听已就绪" → 用户说一句 → 读 `Cloud heard/says/TTS played` 三段耗时。
### 30.5 实机第二轮（2026-11-22 21:31–21:33）：全链路打通，板子出声

用户充值 ¥10 后复测（`_work\captures\20261122-213123-cloud-turn\serial.log`）。**固件未改、未重烧**（21:17 那版 `0xFEB30` 已在板上），只是账户额度到位。

设备时间轴（uptime ms）：

| 时刻 | 事件 |
|---|---|
| 53,780 | `57 41 4b 45` → `ASR wake event accepted` |
| 54,781 | 开始录音 `I2S GPIO4/5/6 at 16000 Hz` |
| 59,493 | `Silence detected; stopping after 75200 frames`（4.70 s 语音），`gain_q8 max=11095`、`hard_clipped=0` |
| 59,674 | `Certificate validated`（ASR 连接，握手 181 ms） |
| 61,648 | `Cloud ASR: status=200 bytes=123` → `Cloud heard: 网络今天天气有点冷，我该穿什么呢？`（**2,155 ms**） |
| 63,184 | `Cloud LLM: status=200 bytes=563` → `Cloud says: 今天天气挺冷的，建议你穿厚点，比如加绒外套或者毛衣，别光着膀子。`（**1,532 ms**） |
| 63,330 | `Certificate validated`（TTS 连接） |
| 70,070 | `Cloud TTS played: 95319 samples (5.96 s)` |

- **端到端**：说完（59,493）→ 第一声（约 63,600）≈ **4.1 s**；唤醒（53,780）→ 第一声 ≈ 9.8 s（其中含 1 s 唤醒延时与 4.7 s 说话时间）。
- 三段耗时：ASR 2.16 s（4.70 s 语料，约 0.46× 实时）、LLM 1.53 s、TTS 首包约 0.27 s + 播放 5.96 s（流式，边收边播）。每段各含一次 TLS 握手（181/133/146 ms）。
- 已知问题一：ASR 把"今天"前多识别出"网络"两字（`网络今天天气有点冷`）——SenseVoice 在句首的插入错误，后续可用 `hotwords`/上下文提示或前置噪声抑制缓解，不影响对话内容。
- 已知问题二：4.1 s 首响偏慢。可优化项：三个连接复用（省 3 次 TLS ~0.45 s）、LLM 与 TTS 之间不做整段等待（按句切分边生成边合成）、ASR 用更高并发或更短语料。

#### 状态
- 已验证：唤醒 → 录音 → VAD 结束 → ASR → LLM → TTS → 板载 I2S 播放，**完整一轮在设备上跑通**，无 PC 参与。
- 待用户确认：喇叭是否真的出声、音量/音质是否可接受（这一项只能靠耳朵，串口日志证明的是"PCM 已写入 I2S1 并播完"）。
## 31. 2026-11-22 降本提速第一版：LLM 流式 + 按句合成（已编译，未烧录）

用户（m02188）确认云端一轮可用（回复正常、成本约 0.005 元/轮），要求"更便宜也更快"，并让参考开源做法。
参考结论（小智 xiaozhi-esp32 及其服务端）：端侧不做推理，服务器用"流式 ASR（边说边转）→ 流式 LLM（边生成边切句）→ 流式 TTS（第一句就合成）"的流水线，配合 Opus 压缩与 AEC 打断，把首响压到 1 s 量级；关键不是换更便宜的模型，而是**不要等整段生成完**。

### 31.1 本轮改动（`main/main.c`）
- `CLOUD_SYSTEM_PROMPT` 改为"一句话说重点，最多 25 个字"；`cloud_chat()` 的 `max_tokens` 160 → 120（TTS 按字符计费，回答变短直接降本）。
- 新增流式管线：
  - `stream_sentence_end()`：按 `。！？；;!?.\n` 找句末（UTF-8 三字节序列按 `0xE3 0x80 0x82` 与 `0xEF 0xBC 0x81/0x9F/0x9B` 匹配）。
  - `stream_speak()`：过滤只有标点/空白的片段，打印 `Cloud says: <句>` 后立即 `cloud_tts()` 播放。
  - `stream_push()`：逐字符累积，命中句末就送合成；缓冲到 `STREAM_SOFT_FLUSH_BYTES`（96 B ≈ 32 汉字）仍无句末则强制切分，避免长句憋住首响；缓冲上限 `STREAM_SENTENCE_BYTES` 384。
  - `cloud_chat_stream()`：`stream: true` 的 SSE 解析（`data: {...}` 逐行，取 `choices[0].delta.content`，`[DONE]` 收尾），打印 `Cloud LLM first token in N ms` 与 `Cloud LLM stream done in N ms`；非 200 打印响应体。
  - `cloud_turn()`：先走流式；流式失败才回退 `cloud_chat()` + 整段 `cloud_tts()`（保留旧路径做兜底，同时消除未使用告警）。
- `MIC_SILENCE_DURATION_MS` 1500 → **900**：VAD 静音收尾从 1.5 s 缩到 0.9 s，直接省 0.6 s 等待（代价是说话中间停顿超过 0.9 s 会被判结束）。
- 新增 `#include "esp_timer.h"`（`esp_timer_get_time()` 计首 token 与整段耗时）。

### 31.2 模型与成本的实测依据
- 硅基流动 `/models?sub_type=text-to-speech` 只有 2 个 TTS：`fnlp/MOSS-TTSD-v0.5`、`FunAudioLLM/CosyVoice2-0.5B`；`?sub_type=speech-to-text` 有 7 个 ASR，其中 `FunAudioLLM/SenseVoiceSmall` 在免费清单内。
- 因此一轮的**成本几乎全部来自 TTS**（CosyVoice2 按 UTF-8 字节计费，1 个汉字 = 3 字节）。上一轮回答 32 字 ≈ 96 字节；压到 25 字以内等于把 TTS 成本砍掉约 1/4–1/3。
- LLM 用 `Qwen/Qwen3-8B` + `enable_thinking:false`（PC 实测首 token 588 ms、整段 956 ms / 45 字）；ASR 用 `SenseVoiceSmall`（4.7 s 语料 2.16 s）。
- 若能接受，还可把 TTS 语速调快（`speed` 参数）——成本不变但听感更快；本轮未加。

### 31.3 构建结果（已验证：编译通过）
- `main/main.c` SHA-256 `9F19BFD4ACF5EC1CC0C062D3E2F38778CA197D21913408C7D2977B62CA476F91`，工作区 = 构建副本（`F:\espidf\companion-build-src\main\main.c`）。
- `companion_uart_probe.bin` = **1,045,888 B（0xFF180）**，app 分区（3 MB）余量 67%；仅 3 条 `-Wunused-function` 告警（CLOUD 档用不到的 `write_wav_stream` / `upload_recording` / `wifi_is_connected`）。

### 31.4 状态
- 已验证：SSE 流式解析代码编译通过；PC 侧同样参数实测首 token 588 ms（`requests` + `stream=True`）。
- 未验证：**板子上的流式行为一次都没跑过**（固件未烧录，设备仍跑 21:17 那版 0xFEB30）、按句合成后的听感（句间是否有不自然停顿）、0.9 s 静音判定是否会把用户打断。
- 预期：说完 → 第一声从 4.1 s 降到 **约 2.4–2.8 s**（ASR 2.2 s + 首句生成 0.6 s + TTS 首包 0.3 s，静音尾省 0.6 s）。

### 31.5 实机验证（2026-11-22 21:37：已验证，首响 4.1 s → 3.0 s）
烧录 `Wrote 1044864 bytes … Hash of data verified`（`0xFF180` = 1,044,864 B，第 31.3 节原写的 1,045,888 B 为换算笔误，以本节为准）；启动 `ELF file SHA256: 9cace0c90...`（上一版 `6ceaf3cd3...`）。
日志 `_work\captures\20261122-213708-cloud-turn\serial.log`（设备 uptime）：

| 时刻 | 事件 |
|---|---|
| 54,589 | `57 41 4b 45` → `ASR wake event accepted; recording starts in 1000 ms` |
| 55,591 | 开始录音 |
| 55,666 | `Speech detected; silence timeout is 900 ms` |
| 56,987 | `Silence detected; stopping after 22080 frames`（1.38 s） |
| 58,288 | `Cloud ASR: status=200` → `Cloud heard: 怎么样啊？`（**1.30 s**，`usage.seconds=2`） |
| 58,426 | LLM 请求发出（TLS 握手后） |
| 59,428 | `Cloud LLM first token in 8 ms`（**该 8 ms 从 fetch_headers 之后起算，不含 TLS/prefill；实际请求→首 token ≈ 1.0 s**） |
| 59,565 | `Cloud says: 挺好的，你今天过得怎么样？`（首句 11 字） |
| 59,705 | TTS 连接建立 |
| 63,159 | `Cloud TTS played: 45399 samples (2.84 s)` |
| 63,170 | `Cloud LLM stream done in 3750 ms` |

- **说完 → 第一声 ≈ 3.0 s**（56,987 → 约 59,990，含 TTS 首包 ≈0.28 s），比上一版 4.1 s 快 **1.1 s**。
- 三段：ASR 1.30 s（语料只有 1.38 s）、LLM 首句 1.14 s、TTS 首包 0.43 s（含 TLS）。
- 成本侧：回答 11 字 ≈ 33 UTF-8 字节，TTS 计费字节比上一轮 96 字节少约 2/3。
- 流式管线本身**工作正常**：单句走 `stream_push` → `stream_speak` → TTS，日志顺序与预期一致，未触发兜底路径。

### 31.6 本轮暴露的新问题（未修）
- **1 s 预录延时吞掉句首**：唤醒词由 ASRPRO 消化，板子仍 `vTaskDelay(1000)` 才开录；用户"小诺同学，今天天气怎么样"里的前半句落在延时里，只录到"怎么样啊？"，ASR 也就只认出这三个字（LLM 因此回了一句泛泛的"你今天过得怎么样？"）。修法：把 `process_uart_byte()` 里唤醒后的 1000 ms 降到 300–400 ms（ASRPRO 已吐完整 `WAKE` 并静音，无需等这么久），或改为 200 ms 后开录、由 VAD 起声判定。
- **首 token 计时口径**：`stream_*` 的计时起点在 `fetch_headers` 之后，日志里的 `first token in 8 ms` 会误导；应把起点挪到 `cloud_open()` 之前，或在日志里注明。
- 0.9 s 静音判定本轮未出现误切（用户说完即停），但字间停顿超过 0.9 s 仍有被切断的风险，需再测 2–3 轮确认。

## 32. 2026-11-22 自适应 VAD（修"必须贴近麦克风说话 / 有时不回复"）

用户（m02408）："不过它怎么有时候不回复我，什么情况（我要贴麦克风很近说话才行）。"

### 32.1 证据：起声阈值根本够不着（已测）

把最近三轮成功对话的 `VAD block=... energy=...` 逐块统计（能量 / 320 = 均方，开方 = RMS）：

| 会话 | 块数 | 能量最小/中位/最大 | 对应 RMS 最小/中位/最大 |
|---|---|---|---|
| `20261122-213708-cloud-turn` | 3 | 592,703 / 1,557,420 / 1,557,420 | 43 / 70 / 70 |
| `20261122-214045-cloud-turn` | 13 | 673,243 / 1,078,786 / 5,060,991 | 46 / 58 / 126 |
| `20261122-214552-cloud-turn` | 36 | 552,529 / 1,240,566 / 50,625,008 | 42 / 62 / 398 |

- 当时起声阈值是 **RMS 100（能量 3,200,000）**，而说话块的中位只有 **RMS 58–62（1.0M–1.2M）**——绝大多数语音块**在阈值以下**，起声只能靠个别爆音块（如 50.6M）。
- 这就是"要贴很近说话"的直接原因；起不来的那几轮会一直录到 15 s 上限，再拿 15 s 静音去 ASR，用户感受就是"没反应"。
- 另一条独立原因无法从板子日志判断：唤醒词由 ASRPRO 识别，若它没命中，本固件连 `57 41 4b 45` 都不会打印。**排查口径：日志里有没有 `ASR wake event accepted`** —— 有，问题在 VAD/云端；没有，问题在 ASRPRO。

### 32.2 开源做法（参考）

- 小智 xiaozhi-esp32（S3 版）用 esp-sr `AfeAudioEngine`：AGC/NS 在 VAD **之前**，VADNet 是神经网络判定，WakeNet 同在前端；`main/audio/engines/afe_audio_engine.cc` 里能直接看到 `aec_init`/`vad_init`/`afe->fetch` 的顺序（本地副本 `_work\refs\xiaozhi\`）。
- ESP32-P4 硬件 VAD：**开跑先学习噪声参数**（初始帧 100–200 帧），运行期持续更新噪声底，再配合能量阈值 + 频带能量检查（[P4 技术参考手册 VAD 章](https://www.espressif.com/documentation/esp32-p4_technical_reference_manual_cn.pdf)）。
- 结论：固定阈值 + 近距离假设是错的，**阈值必须跟着噪声底走**，且 VAD 判定的信号应是"增益后"或至少有自适应门限。

### 32.3 改动（`main/main.c`）

| 项 | 旧 | 新 |
|---|---|---|
| 起声阈值 | 固定 `MIC_VAD_RMS_THRESHOLD 100`（能量 3.2M） | `clamp(噪声底 × 2.2, 40, 100)`，每块重算 |
| 维持阈值 | 固定 70（1.57M） | `clamp(噪声底 × 1.2, 24, 起声阈值)`（滞回 ≈6 dB） |
| 噪声底 | 无 | 每块 RMS 的慢速 EMA（`>> 6`，≈1.3 s），**只接受起声前、且低于当前起声阈值的块**，避免一句话把噪声底抬高 |
| 无语音 | 录满 15 s 再说 | 连续 3 s 无起声即中止（`MIC_VAD_NO_SPEECH_ABORT_FRAMES`），打 `No speech within 3000 ms (noise=… start_rms=…); turn skipped`，并**播两声短提示音**（600 Hz/90 ms ×2）告诉用户"听到了唤醒但没听到说话" |
| 日志 | `threshold=… keep=… silence=…` | 追加 `noise=%u start_rms=%u keep_rms=%u` |

新增宏：`MIC_VAD_NOISE_SHIFT 6`、`MIC_VAD_START_MULT_NUM/DEN 22/10`、`MIC_VAD_KEEP_MULT_NUM/DEN 12/10`、`MIC_VAD_START_RMS_MIN 40`、`MIC_VAD_KEEP_RMS_MIN 24`、`MIC_VAD_NO_SPEECH_ABORT_FRAMES (16000*3)`；`MIC_VAD_RMS_THRESHOLD` 保留为**上限**。

### 32.4 构建（已验证：编译通过）

- `main/main.c` SHA-256 `2D75BB5B6FC6C9C1…`（工作区 = 构建副本）。
- `companion_uart_probe.bin` = **1,047,456 B（0xFF7A0）**，app 分区余量 67%，无新增告警。
- **未烧录**（设备仍跑 21:40 的 `0xFF390` 版，`ELF file SHA256` 前缀待下次启动核对）。

### 32.5 待验证 / 待用户决定

1. 烧录后先测"远一点说话"（0.5–1 m，正常音量）能否起声——日志里应看到 `start_rms` 降到 40–60 区间、`Speech detected` 在 1 s 内出现。
2. 3 s 中止 + 双提示音是否让"没反应"变成可理解的行为。
3. 若噪声底本身偏高（>45），自适应阈值会被顶到 99，仍可能起不来 → 那时需要上 esp-sr 的 VADNet 或加硬件增益。
4. "有时完全没反应"若日志里连 `ASR wake event accepted` 都没有，则属于 ASRPRO 唤醒词问题，需单独调它的识别灵敏度（不在本固件范围内）。

## 33. 2026-11-22 免唤醒常听模式 + 换 LLM（已编译，未烧录）

### 33.1 触发

用户（m02544）："不是，隔远了，听不见。也有点答非所问。" → 两个独立问题。

诊断：

| 现象 | 根因判断 | 依据 |
|---|---|---|
| 隔远完全没反应 | **唤醒词在上游**：唤醒由 ASRPRO 自己的麦克风识别，它不命中，本固件连 `57 41 4b 45` 都收不到，后面的 VAD/云端根本不会启动 | 21:54 那轮日志有 `57 41 4b 45` 才有一切；"没反应"那几轮没有任何 hex 行 |
| 近处也偶尔没反应 | VAD 起声阈值仍可能高于远场语音；噪声底播种逻辑刚修（见 32.x） | 见 32 节证据表 |
| 答非所问 | 模型不知道实时信息，却硬答（"今天天气挺好的"）；且 `max_tokens=120` 让它只能给泛泛一句 | 实测 `Qwen2.5-7B-Instruct` 对"今天天气怎么样"回"今天天气不错，适合外出"，`DeepSeek-V4-Flash` 会补"建议带伞"，`GLM-5.3-Flash` 会诚实说"查不到实时天气"但 7 s 太慢 |

### 33.2 改动一：免唤醒常听（`CONFIG_COMPANION_ALWAYS_LISTEN`，默认开）

- `main/Kconfig.projbuild` 新增 `COMPANION_ALWAYS_LISTEN`（bool，默认 y）。
- `main/main.c` 新增 `#define MIC_ALWAYS_LISTEN_WAIT_SECONDS 10` 与文件级 `static bool always_listen;`。
- `app_main()`：`CONFIG_COMPANION_ALWAYS_LISTEN` 时不再进 UART 循环，改为
  `always_listen = true;`
  `ESP_LOGI(TAG, "Always-listen mode: speak and the turn starts by itself");`
  `while (true) { record_wav(); vTaskDelay(pdMS_TO_TICKS(500)); }`
  → **不需要唤醒词**，说完自动走 ASR→LLM→TTS；500 ms 间隔是为了让喇叭余音散掉，避免自己的回复把下一轮点着。
- `record_wav()`：无语音等待窗口由固定 3 s 改为 `always_listen ? 10 s : 3 s`（10 s < `MIC_MAX_FRAMES` 15 s，避免"满 15 s 当成语音上传"）；常听模式下**不播双提示音**（否则用户会把提示音当成回复）。
- UART 唤醒通路保留（`#else` 分支），可用 Kconfig 关掉常听回到唤醒词模式。

### 33.3 改动二：换 LLM + 改提示词

- `COMPANION_LLM_MODEL` 默认 `Qwen/Qwen2.5-7B-Instruct` → **`deepseek-ai/DeepSeek-V4-Flash`**（PC 实测 831/1,170 ms，回答最自然）。
- `CLOUD_SYSTEM_PROMPT` 追加三条硬约束：
  1. "你没有联网，查不到实时信息（天气、新闻、比分、股价等），被问到时直接说实话，比如“我连不上网，看不到今天天气”，绝对不要编造。"
  2. "如果没听清或问题不完整，就用一句话问回去，不要瞎猜着答。"
  3. 保留"一句话说重点，最多 25 个字"。

### 33.4 构建（已验证：编译通过 + 字符串落盘）

- `companion_uart_probe.bin` = **1,044,528 B（0xFF030）**，mtime 2026-11-22 22:03:59，SHA-256 `EFB87EA1DEB87D5F1047719F06A525E167D5DC2C44E51DDDA1EE5DBB5346940D`，app 分区余量 67%。
- 固件内字符串核对：`看不到今天天气` = True、`Always-listen mode` = True、`deepseek-ai/DeepSeek-V4-Flash` = True、`Qwen/Qwen3-ASR-1.7B` = True。
- 告警：`process_uart_byte` / `write_wav_stream` / `upload_recording` / `wifi_is_connected` 未使用（常听模式与 CLOUD 档用不到），保留给其它档位。

### 33.5 状态

- 已验证：编译、产物哈希、关键字符串进入镜像、配置项落地（`CONFIG_COMPANION_ALWAYS_LISTEN=y`、`CONFIG_COMPANION_LLM_MODEL="deepseek-ai/DeepSeek-V4-Flash"`）。
- **未烧录**：设备仍跑 21:47 那版（`ELF file SHA256: c705ca014...`）。
- 待验证（烧录后）：① 1.5–2 m 正常音量能否自动起声（看 `Speech detected` 出现时 `start_rms` 是否 40–60）；② 不说话时是否会误触发（看有没有空 `Cloud heard:`）；③ 回答是否还会编造天气；④ 静音结束 0.9 s 是否够。

## 34. 2026-11-22 22:09 自说自话定位与修复 + 远场 VAD 调整（部分已验证，部分已编译未烧录）

用户反馈（m02680）："他自己跟自己说话，一直我在"。22:05 那一轮 9 次回合 / 84 秒、
其中 6 轮 ASR 只得到"嗯。"，回复"嗯，我在呢，有啥事儿说？"反复出声。

根因两条（都有日志证据）：

1. `_work\captures\20261122-220543-cloud-turn\serial.log` 里每轮开录后
   `block=4`（80 ms）就 `Speech detected`，能量 600k–880k —— 是 I2S 通道启动瞬态，
   不是人声。
2. 房间有稳定的 ~52 万能量（原始样本 RMS 40）底噪，而当时
   `noise=4 → start_rms=40、keep=184,320`：底噪本身就高于 keep 阈值，`silence`
   永远清零，每轮都要拖满 15 秒，上传 480 KB 噪声，云端 ASR 只能给出"嗯。"。

修复（`0xFF0E0` = 1,044,704 B，SHA-256 `2F870EF0…`，已烧录）：

| 项 | 改前 | 改后 | 理由 |
|---|---|---|---|
| `high_pass()` 系数 | 253（约 30 Hz） | 244（约 140 Hz） | 滤掉工频与低频隆隆声 |
| `MIC_VAD_SETTLE_BLOCKS` | 无 | 10（200 ms） | 跳过 I2S 启动瞬态 |
| 噪声底学习范围 | 仅"低于阈值的块" | 起声前且已过 settle 的所有块 | 贴着阈值的稳态底噪以前永远学不到 |
| `MIC_VAD_START_RMS_MIN` | 40 | 55 | 底噪 RMS 40 时阈值至少 55 |
| `MIC_VAD_KEEP_RMS_MIN` | 24 | 35 | 同上 |
| `MIC_VAD_MIN_VOICED_BLOCKS` | 无 | 6（120 ms） | 咳一声、关门声不再触发云端回合 |

已验证：烧录后 50 秒无人说话（`_work\captures\20261122-220940-cloud-turn\serial.log`）
`turns=0`，每 10 秒
`No speech within 10000 ms (noise=10 start_rms=55); waiting for the next attempt`，
`noise` 从修复前的 4–5 变为 10–12。自说自话消失。

### 34.1 远场仍不达标（22:10 实测）

用户 1.5–2 米正常音量说了一句，`_work\captures\20261122-221033-cloud-turn\serial.log`：

- 第 1 次"Speech detected"靠的是一个瞬态块，随后 `block=475/500/508` 能量
  42,847 / 35,918 / 43,233（RMS 11–12），远低于起声阈值 968,000，900 ms 后收工，
  上传的几乎全是静音 → `Cloud heard: 嗯。` → 回"嗨，我在呢，有啥事儿说？"。
- 第 2 次由 `block=100 energy=969,560` 压线触发，说话段能量在
  228,613 / 291,359 / 2,071,79 / 329,905 之间跳动（RMS 25–32），大量块仍低于阈值。

结论：1.5–2 米、正常音量下，INMP441 的原始 RMS 只有 25–32，而当时起声阈值是
RMS 55（能量 968,000），**差约 6 dB**，所以只能靠瞬态或凑近说话触发。另外
`noise=16` 是被 I2S 瞬态播种污染的（真实房间底噪 RMS 10–12）。

### 34.2 已编译但**未烧录**的下一版（`0xFF0F0` = 1,044,720 B）

| 项 | 改前 | 改后 | 理由 |
|---|---|---|---|
| 噪声底播种 | 前 10 块取最小（含瞬态） | settle 之后的前 25 块取最小 | 修复 `noise=16` 的污染，应回到 10–12 |
| `MIC_VAD_START_RMS_MIN` | 55 | 22 | 远场语音 RMS 25–32 要能起声 |
| `MIC_VAD_KEEP_RMS_MIN` | 35 | 14 | 同一段话中途不要被安静吞掉 |
| `MIC_DSP_GATE_RMS` | 60 | 18 | 远场块以前完全不放大（保持 1×） |
| `MIC_DSP_MAX_GAIN_Q8` | 64× | 160× | 把 RMS 25–32 拉到云端 ASR 好认的电平 |

SHA-256 `B35D4A8B61FFD5B9591DF1D967416806AD5018AC8426DEAA25347A132D66445E`。
风险：阈值降低后要复查空房间不误触发（旧的 `MIC_VAD_MIN_VOICED_BLOCKS 6` 仍在）。

### 34.3 本轮未验证 / 待办

- 未验证：远场版本能否在 1.5–2 米稳定起声并得到正确转写（需烧 `0xFF0F0` 后实测）。
- 未验证：阈值降到 RMS 22 后，空房间是否仍零误触发（烧录后先空跑 60 秒）。
- 待办：`答非所问` 里真正属于 LLM 的部分（`deepseek-ai/DeepSeek-V4-Flash` 已换）
  要等转写正确后再评估，当前多数"答非所问"其实是转写只拿到"嗯。"。
- 待办：OLED（SH1106）、SG90×2、WS2812B、外壳仍未开始。

## 35. 2026-11-24 16:31 远场版本 `0xFF0F0` 烧录 + 实测（拾音解决，副作用暴露）

烧录 `0xFF0F0`（1,044,720 B，SHA-256 `B35D4A8B…`，`Hash of data verified`）。

### 35.1 远场拾音：已验证通过

- 空跑窗口 `_work\captures\20261124-163045-cloud-turn\serial.log`：开机后连续 3 次
  回合都由**房间里 1.5–2 米外的真实说话**触发，且转写准确：
  - `Cloud heard: 什么东西？你说为什么要十块钱？你也是花钱了吗？` →
    `Cloud says: 哈哈，我是免费的小诺，不要钱！` / `你可能是看到别的收费机器人了吧。`
  - `Cloud heard: 听到没有？你不要去，他都说。` → `听到啦！` / `你不想让我去，我就不去，听你的。`
- 阈值确实随噪声底走：第一轮 `noise=15 → start_rms=33`（能量 348,480），
  第二轮 `noise=6 → start_rms=22`（能量 154,880），说话块 RMS 50–88 正常越阈。
- 对比修复前的固定 RMS 55（能量 968,000）：远场语音 RMS 25–32 根本过不去，
  这与 m02722 那轮"只能靠瞬态触发"的结论一致。

### 35.2 副作用：把整间屋子的对话都吸进去（需要收敛）

- 同一份日志里，它把用户与旁人聊天的整段对话都当成了提问并逐句回答
  （`挺准，对，还是好，但是他容易把背景也吸进去啊…` → `懂啊，背景杂音确实烦…`；
  `对，为什么识别呢？首先，语音转文字…` → `我明白了，你是说语音识别时背景噪音…`）。
- 这正是用户（m02722 前后）自己说的问题："他容易把背景也吸进去啊，很难挑"。
  免唤醒常听没有"是否在对我说话"的判据，任何人说话都会触发一轮云端回合，
  既吵也费钱。

### 35.3 下一步（待用户确认）

1. **称呼过滤（推荐，改动最小）**：`cloud_turn()` 拿到转写后，只有包含"小诺"
   （或"小诺同学"）才继续走 LLM/TTS，否则静默丢弃并打
   `Ignored: not addressed (text="…")`；连续丢弃 N 次可自适应提高阈值。
2. 备选：恢复 ASRPRO 的 `WAKE` 作为门（`COMPANION_ALWAYS_LISTEN=n`），
   但用户之前反馈"隔远喊不醒"。
3. 备选：加"说完后 1.5 s 内没人继续说话才回答"，减少半句就被打断式回答。

### 35.4 本轮工具修复

`_work\tools\cloud_log.py` 增加"必须看到本次启动的 `Always-listen mode`/`Calling app_main`
横幅后才开始计回合"：此前 USB CDC 复位前残留的 `Cloud TTS played` 会让脚本在第 0.2 秒
就误判"完成一回合"并退出（2026-11-24 16:31 那次空跑就是因此作废的）。

## 36. 2026-11-24 17:15 免唤醒常听 + 称呼过滤 + 串行 TTS（已验证主链路，仍有两点待验）

### 36.1 本轮目标
用户报告三件事：(a) 播放"断断续续"；(b) 隔远听不见；(c) 任何背景对话都会被当成提问回答（自说自话、抢话）。本轮按"先取证、再改一处、再复测"推进。

### 36.2 播放断续：先怀疑 DMA，真因是 TLS 内存不够（已验证）
- 第一版加固：`dma_desc_num 8→16`、`dma_frame_num 512→1024`（启动报 `dma frame num is out of dma buffer size, limited to 1023`）、新增 500 ms 预缓冲 `TTS_PREBUFFER_SAMPLES 8000`、`read()==0` 且数据未收完时 `vTaskDelay(5)` 重试。构建 `0xFF150` = 1,044,816 B。
- 烧后每句都失败，日志给出真因：
  `E esp-tls-mbedtls: mbedtls_ssl_setup returned -0x7F00` = `MBEDTLS_ERR_SSL_ALLOC_FAILED`。
  原因是 LLM 流式连接的 TLS 尚未关闭，每合成一句又开一条；此前为提速把 `CONFIG_LWIP_TCP_SND/WND_DEFAULT` 调到 32768、`CONFIG_MBEDTLS_SSL_OUT_CONTENT_LEN` 调到 16384，内部 RAM 被吃穿。
- 处置：`LWIP_TCP_SND/WND` 32768→16384、`MBEDTLS_SSL_OUT_CONTENT_LEN` 16384→4096；`cloud_open()` 失败打印 `free heap`/`largest internal`；`cloud_tts()` 前打印 `TTS open: free heap …, largest internal …`。
- 结构修复（参照 xiaozhi-esp32）：`stream_speak()` 只把句子入队（`STREAM_QUEUE_MAX 4`），`cloud_chat_stream()` 返回后再由 `stream_flush_queue()` 逐句合成 —— **同一时刻只存在一条 TLS**。
- 验证（`0xFF2B0`）：`Cloud heard: 小诺同学，讲个笑话。` → `Cloud says: 程序员最讨厌两件事：写注释，别人不写注释。` → `TTS open: free heap 8009680, largest internal 31744` → `Cloud TTS played: 58199 samples (3.64 s)`，全程无 `-0x7F00`。

### 36.3 自听闭环：播放后冷却（已验证）
- 病象：播放结束 0.8 s 后 `Speech detected`，把尾巴"不写注释。"转成新问题再答一遍。
- 处置：`MIC_POST_PLAY_COOLDOWN_US (1200*1000)`，`cloud_tts()` 播完写 `last_playback_end_us`，`record_wav()` 开录前不足 1.2 s 就静音等待。
- 验证：多次出现 `Post-playback cooldown: muting 696 ms`，尾巴不再触发新回合。

### 36.4 称呼过滤：只回答点了名的句子（已验证）
- `turn_is_addressed()`：转写前 40 字节内命中名字才继续，否则 `Ignored: not addressed (text="…")`，不调 LLM、不出声、不产生费用。
- 名字名单经历过一次修正：初版只有 `小诺/小鹿/诺同学`，17:07 实测 ASR 把名字写成 **`小罗同学`** → 该回合被误丢，用户报"说话没反应"。现名单：`小诺 / 小罗 / 小鹿 / 小洛 / 小娜 / 诺同学 / 同学`，命中时打 `Addressed as "<命中词>"`，便于看出它把名字听成了什么。
- 追问例外：上一回合**播放结束**后 25 s 内不点名也算提问（`FOLLOWUP_WINDOW_US 25 s`，打 `Follow-up within 25 s of our reply: accepting without the name`）。
  - 曾用 8 s、从 ASR 时刻起算，实测 `再讲一个` 在 17.7 s 后被误丢 → 改为"从播放结束起算 + 15 s"→ 仍差 2.7 s → 最终 25 s。
- 验证：背景对话 6 条全部 `Ignored`；`小罗同学，讲个笑话。` → `Addressed as "小罗"` → 正常回答；`小鹿同学，讲个笑话。` → `Addressed as "小鹿"` → 正常回答；`再讲一个。` → `Follow-up within 25 s of our reply` 被接受。

### 36.5 汉字被切坏（已修，待复测）
- 病象：日志里 `…结果老婆说梦�` / `��都喊"修bug"！`。原因是按 96 字节软切句时切点落在三字节汉字中间，发给 TTS 的是残缺 UTF-8。
- 处置：新增 `utf8_complete_prefix()`，软切与缓冲区满时只切在字符边界，剩余字节留到下一句。
- 状态：已随 `0xFF6C0` 烧录，尚未专门复测"长句不再出现 `�`"。

### 36.6 构建记录
| 构建 | 大小 | 变更 |
|---|---|---|
| `0xFF150` | 1,044,816 B | 预缓冲 + DMA 加深（未解决断续） |
| `0xFF1F0` | 1,044,976 B | TLS 内存参数回落 + 堆打印 |
| `0xFF2B0` | 1,045,168 B | 句子队列 + 串行合成（解决断续） |
| `0xFF570` | 1,045,872 B | 播放后冷却 + 称呼过滤（8 s 窗口） |
| `0xFF5A0` | 1,045,920 B | 窗口改为从播放结束起算（15 s） |
| `0xFF620` | 1,046,048 B | 名字变体 + `Addressed as` 日志 |
| `0xFF6C0` | 1,046,208 B | UTF-8 安全切句 + 窗口 25 s（当前烧录版） |

### 36.7 尚未验证 / 已知限制
- `0xFF6C0` 本轮日志在"追问被接受"处被监听脚本收工截断，**第二次回答的内容没有取到证据**（用户是否听到第二段笑话待确认）。
- 仍未做 AEC：喇叭与麦克风同时工作时，靠 1.2 s 冷却规避自听；若把音量调大，仍可能自触发。
- 网络里 `HTTP probe … cannot connect` 是 PC 端 8000 端口服务已停，云端链路不依赖它；板子本次 IP 为 `<ESP32_LAN_IP>`。
- 每次唤醒/起声都会上传整段录音（不做流式上行），长句仍有 1.3 s 左右的"上传 + ASR"延迟。

## 37. 2026-11-24 18:47 会话模式（唤醒才听 + "保持安静"）实测通过（已验证）

### 37.1 用户要求
- m03326："我没唤醒它，它就不需要听…我说小诺同学别说了，就关闭它，不再录音，当30秒没人话就停止，不要把背景音识别，只识别人声"。
- m03489 / m03540：停止用的口令改为 **"小诺同学保持安静"**；停止后连麦克风都不能再录，只能等 ASRPRO 的唤醒词重新触发。

### 37.2 实现（`main/main.c`）
| 位置 | 内容 |
|---|---|
| `MIC_SESSION_IDLE_SECONDS` | 30 —— 会话空闲 30 s 自动关闭麦克风 |
| `MIC_QUIET_WAKE_GUARD_MS` | 3000 —— "保持安静"后 3 s 内的 WAKE 一律丢弃（ASRPRO 会因听到自己的名字再触发一次） |
| `run_session()` | 只有 WAKE 分支调用；循环 `record_wav()` 直到 `stop_requested` 或 deadline |
| `mark_turn_end()` | 每回合结束把 deadline 推到 now+30 s |
| `is_stop_request()` | `保持安静 / 别说了 / 不说了 / 别讲了 / 闭嘴 / 安静 / 停一下 / 停下来` |
| `quiet_mode` | 停止后进入，UI 显示"保持安静"，WAKE 到时打 `Wake name heard; leaving quiet mode` 才恢复 |
| `is_just_filler()` | 纯语气词（嗯/啊/哦/呃/哎…）不送云端 |
| `FOLLOWUP_WINDOW_US` / `FOLLOWUP_MAX_BYTES` | 12 s / 36 B —— 追问窗口收紧，防止把旁人长句当追问 |
| `session_first_turn` | 会话第一句免"叫名字"（唤醒词已经叫过了） |
| `COMPANION_ALWAYS_LISTEN` | 默认 **n**（Kconfig + sdkconfig + sdkconfig.defaults 三处） |

### 37.3 实机日志（`_work\captures\20261124-184700-cloud-turn\serial.log`，设备 uptime）
```
 46.9 s  ASR wake event accepted
 47.3 s  Session open: closes after 30 s without a word
 62.3 s  Maximum recording duration reached          (房间吵，录满 15 s)
 64.3 s  Cloud heard: 快！你给断电啊！我想想，今天几号？
 64.3 s  First turn of the session: accepting without the name
 66.5 s  Cloud says: 我连不上网，看不到日期，你手机看下呗。
 77.3 s  Cloud heard: 小诺同学，保持安静。
 77.3 s  Stop requested; staying quiet until the name is called again
 77.7 s  Session closed on request; microphone released, staying quiet until the name is called
 78.7 s  Wake ignored: 1719 ms of settle time left after "别说了"    ← 3 s 保护生效
 85.0 s  Wake name heard; leaving quiet mode → Session open
 97.2 s  Cloud heard: 妈！别叫小诺同学…保持安静… → Stop requested → Session closed on request
106.6 s  Wake name heard; leaving quiet mode → Session open
111.4 s  Cloud heard: 怎么样？ → First turn → Cloud says: 挺好呀，你今天过得咋样？
131.7 s  Maximum recording duration reached
133.8 s  Cloud heard: …保持安静… → Stop → Session closed on request
```

### 37.4 结论
- 已验证：① 不唤醒不录音（日志里没有 `Session open` 就没有 `VAD block`）；② 唤醒后正常对话；③ "保持安静"当轮立即停录（`Session closed on request`）；④ 停止后 3 s 内的重复 WAKE 被丢弃；⑤ 30 s 静默自动关闭（上一轮 18:28 日志 `Session closed after the idle timeout` @164.6 s、257.8 s）。
- 已知限制：房间持续有人说话时，一回合会录满 15 s 并上传 480 KB（一次 ASR 计费）；`Wake ignored` 日志文案仍写"别说了"。

### 37.5 当前固件
- `0x143ea0` = **1,326,752 B**，app 分区余量 58%（字库 254 KB 已含）；OLED 已点亮（`"好了"`），四行内容尚未逐字取证。

## 38. 2026-11-29 15:50 舵机 + WS2812B 灯带：状态化动作（灯带已验证，舵机待验证）

### 38.1 需求
用户（m03602）："先验证做舵机和灯带（可裁剪）吧。就是舵机和灯带在思考和待机和回答时有对应的反应和信息" —— 三个状态（待机 / 思考中 / 回答）必须有可看出的物理反应，且整套动作可裁剪（硬件不装也能跑）。

### 38.2 硬件与接线（含一次真实事故）
| 部件 | 接法 | 说明 |
|---|---|---|
| WS2812B 灯带（用户裁成 3 颗） | `+5V`→板 5V，`GND`→GND，`DIN`→**GPIO18** | 数据必须从 **DIN** 端进；接成 `DO` 端则整条不亮（本次事故就出在这里） |
| SG90 #1（水平） | 信号→**GPIO10**，5V/GND 见下 | 50 Hz PWM，500–2500 us |
| SG90 #2（点头） | 信号→**GPIO11** | 同上 |

- 为什么换到 GPIO18：用户贴的 ESP32-S3-DevKitC-1 引脚图上 **GPIO38 是板载 RGB LED**，接灯带会和板载灯抢同一脚。
- 灯带两端丝印分别是 `+5V DIN GND` 与 `+5V DO GND`，中间有箭头指示数据流向；用户最初把信号焊在 `DO` 端 → 自检日志正常但灯全黑，改到 `DIN` 端后（m03774）"可以了，亮了"。
- 12V 三通道模拟 RGB 灯带不能用于本项目：它没有任何可寻址芯片，只能整条同色，且需要 12V + 3 路 MOS。
- 供电：两个 SG90 建议独立 5V（≥1 A）并与主板共地；板载 5V 带两个舵机很容易掉压导致"只抖不转"。

### 38.3 固件结构
- 新增 `main/motion.h` / `main/motion.c`（约 460 行）：RMT 驱动 WS2812B（`resolution_hz = 10 MHz`，`bit0 = 4/9 ticks`、`bit1 = 8/5 ticks`），LEDC 50 Hz/14 bit 驱动两路舵机，40 Hz `motion_task` 统一渲染。
- 状态机：`MOTION_BOOT / IDLE / LISTEN / THINK / SPEAK / QUIET / SLEEP`；`motion_set_state("在听"|"思考中"|"说话"|"保持安静"|"休眠"|"启动中")` 由 `ui_state()` 统一转发，OLED 文字与灯效永远同步。
- `main.c` 钩子：`speaker_write_mono()` 把每块 PCM 峰值送 `motion_note_audio_level()`（说话时灯随音量起伏）；`cloud_tts()` 进入播放时 `motion_set_state("说话")` + `motion_note_answer()`（每句点头一次）。
- 可裁剪：`CONFIG_COMPANION_ENABLE_MOTION=n` 时整套走空实现，不影响语音链路；灯珠数量由 `CONFIG_COMPANION_LED_COUNT` 配置（当前 3）。

### 38.4 灯效参数（当前固件）
| 状态 | 效果 | 亮度范围 |
|---|---|---|
| 待机（未唤醒） | 暖橙呼吸，一轮 **6 s** | 2 → 120 |
| 在听 | 绿色呼吸 | 40 → 190 |
| 思考中 | 蓝色彗星从第 1 颗扫到第 3 颗 | 满亮度 |
| 说话 | 暖白 + 随音量闪烁（每颗错相位） | 150 → 255 |
| 保持安静 | 暗红常亮 | 22 |
| 休眠 | 暗蓝常亮 | 12 |
| 开机自检 | 白 → 红 → 绿 → 蓝 各 400 ms，随后进待机 | 满亮度 |

待机呼吸的相位用 `tri_wave(tick * 16 / 15)`：40 Hz 渲染，每 tick 推进 1.0667 个相位单位，256 相位 = 6 s。

### 38.5 构建序列（本轮）
| 镜像 | 大小 | 内容 |
|---|---|---|
| `0x149200` | 1,349,120 B | 首版（60 颗灯、GPIO38） |
| `0x1491D0` | 1,348,048 B | 4 颗灯 + GPIO18 |
| `0x149370` | 1,348,976 B | 3 颗灯 + 自检 + `state ->` 日志 |
| 后续 | 同量级 | 待机亮度/周期调参（0..140/4 s → 2..140/6 s → 2..120/6 s）、开机舵机自检 |

### 38.6 验证状态
- **已验证**：灯带能亮、自检序列可见（用户"亮了"/"可以看到了"）；状态日志与动作一致（`_work\captures\20261129-152640-cloud-turn\serial.log`：`在听 → 思考中 → 说话 → 保持安静` 全部按预期打点）；待机呼吸肉眼可辨。
- **未验证**：舵机是否真的转动（用户反馈"待机情况舵机表现是不动的"，已加开机自检：水平 60°→130°、点头 92°→58°，尚未观察）；"说话随音量"的视觉效果未逐帧确认。
- **无有效样本**：无。

### 38.7 事故教训
- 用 PowerShell 5.1 的 `Get-Content -Raw` + `Set-Content -Encoding utf8` 改含中文的 UTF-8 源文件，会按 GBK 解码造成**双重编码**（`小诺` → `灏忚`），`main.c` 里 13 处中文字符串被毁。恢复办法：以未污染的 `F:\espidf\companion-build-src\main\main.c` 为基准，用 Python 重新施加钩子。**此后所有含中文的源码改动一律用 Python `io.open(encoding="utf-8")`。**
- `Select-String` 输出中文乱码通常只是控制台按 GBK 解码显示，不代表文件损坏——用 `read` 工具或 Python 复核再判断。


## 39. 2026-11-30 合规收尾：字体替换、许可证、秘密扫描

### 39.1 为什么换字体
- 原 `_work/tools/gen_oled_font.py` 用 `C:\Windows\Fonts\simhei.ttf`（中易黑体）与 `consola.ttf`（Consolas）渲染 `main/assets/*.bin`，两者都不是可再分发授权，仓库公开后构成版权风险。公开的只是位图，但位图是字体的衍生表现，仍按保守做法替换。

### 39.2 新字体与生成方式
- 中文：`C:\Windows\Fonts\NotoSansSC-VF.ttf`（可变字重），取 **Medium** 实例、16 px；ASCII：`C:\Windows\Fonts\CascadiaMono.ttf`，自动选到 14 px（8 px 单元格内放得下）。
- 生成逻辑改动：不再对每个字单独居中（会造成基线跳动），改为**全表统一基线**（中文用 "国" 的 ink box 定偏移，ASCII 用整组 95 个字符的 ink 范围定偏移）；阈值 96/255。
- 墨量对比（7445 个 GB2312 字，平均点亮像素/字）：SimHei 16 px = 89.0、Noto Regular 16 = 88.0、Noto Medium = 107.1、Noto Bold = 129.3 → 选 Medium，比旧字体略粗，1 bit 屏上笔画不易断。
- 产物尺寸与旧版一致：`cjk_glyph.bin` 238,240 B、`cjk_idx.bin` 14,890 B、`ascii.bin` 1,520 B。生成命令见 `THIRD_PARTY_NOTICES.md`。
- 新增 `_work/tools/preview_font.py`：直接读三个 bin，按 `display.c` 的规则渲染 128×64 预览图（`python _work/tools/preview_font.py out.png`），用于换字体后目视校验。

### 39.3 许可证文件
- 根目录 `LICENSE`：MIT（Copyright (c) 2026 yt-222），只覆盖本项目自有代码。
- `THIRD_PARTY_NOTICES.md`：列出 Noto Sans SC、Cascadia Mono（均 SIL OFL 1.1）、`components/esp_websocket_client`（Apache-2.0，保留其自带 LICENSE）、ESP-IDF（Apache-2.0）、cJSON（MIT）。
- `licenses/OFL-1.1.txt`：OFL 1.1 全文（取自 SPDX）。

### 39.4 文档脱敏
- `README.md` 与 `PROJECT_CONTEXT.md` 中真实内网地址替换为占位符：PC 地址 → `<PC_LAN_IP>`（3 处），板子地址 → `<ESP32_LAN_IP>`（10 处）。示例统一用 `192.168.1.100`。
- WiFi SSID/密码/BSSID 已在上一轮清理（`<ssid>` / `<password>` / `<ap-bssid>`）。

### 39.5 提交前秘密扫描
- 新增 `_work/tools/check_secrets.py`：7 条规则（`CONFIG_COMPANION_WIFI_PASSWORD` / `_WIFI_SSID` / `_CLOUD_API_KEY` / `_LLM_API_KEY` 非空值、Kconfig 里 password/secret/key/ssid 相关的非空 default、`sk-` 字面量、`Bearer` token），命中即以 1 退出。
- 用法：`python _work/tools/check_secrets.py`（扫暂存区）、`--all`（扫全部跟踪文件）、或直接给文件名。
- `--all` 结果：103 个跟踪文件全部 clean。
- `_work/tools/install_git_hooks.py` 写入 `.git/hooks/pre-commit`（`core.hooksPath=.git/hooks`），提交时自动跑扫描；hook 本身不在仓库里，需在本机执行一次安装脚本。

### 39.6 构建
- 新字库参与构建：`companion_uart_probe.bin` = **1,349,728 B（0x149460）**，app 分区余量 57%；体积与换字体前同量级（字库大小不变）。
- 未烧录：本轮只改资源与许可证，功能逻辑未变。

### 39.7 仍未完成（用户侧）
- 路由器 WiFi 密码尚未更换；GitHub Support 工单未提交；旧提交 `e1d5f553f552760a763a2367ca79e7691cf858f4` 仍可经 API 读取。
- 舵机是否真转动仍未反馈（开机自检已加）。

### 39.8 又一次编码教训
- 用 PowerShell 5.1 `Get-Content` 查看 UTF-8 文档会在控制台显示成 GBK 乱码，**这只是显示问题**；本轮一度误判为文件损坏并按"双重编码"修复，反而改坏了 5 行，已用备份 `F:\dsh-cache\tmp\PROJECT_CONTEXT.bak.md` 还原。以后判断编码一律用 `read` 工具或 Python `io.open(encoding="utf-8")`。


## 40. 2026-11-30 发布核对

- 本轮推送两个提交：①替换字库 + MIT/LICENSE/THIRD_PARTY_NOTICES + 文档脱敏 + 秘密扫描 + hook 安装脚本；②修正 §39.4 里又把旧内网地址复述一遍的问题。
- 发布核对方式：`git clone --depth 1` 一份公开仓库到临时目录，对跟踪文件用正则扫 `WiFi 密码 / SSID / sk- 密钥 / BSSID / 三个真实内网地址` → **CLEAN**，跟踪文件 109 个。
- 构建产物仍是 `0x149460` = 1,349,728 B（未烧录，功能逻辑未变，只换了字形位图）。
- 仍需用户执行：改路由器 WiFi 密码（改了之后旧提交里的那串弱密码即失效）、提交 GitHub Support 清理工单、确认舵机是否转动。


## 41. 2026-11-30 关于泄露处置的决定（按用户意见）

### 41.1 用户意见（m04188）
用户说（m04188）："我为什么要改密码，我只是让你开源不要上传我的真实密码而已。舵机动了"

- 用户的要求是**仓库里不出现真实凭证**，不是轮换密码；助手此前把"改密码"当成必选项属于越界建议，已撤回。
- 已满足的部分：公开树（`a1fdb9b`，109 文件）经全新 clone 扫描，弱密码字串、SSID、`sk-` 密钥、BSSID、三个真实内网地址全部 0 命中；`sdkconfig` 与 `_work/secrets/` 始终在 `.gitignore` 内。
- 仍存在的客观事实（记录在案，作为"已知可接受风险"）：强推前的旧提交 `e1d5f553f552760a763a2367ca79e7691cf858f4` 仍可按 SHA 通过 GitHub API 读取（2026-11-30 复核 `HTTP 200`），其中含旧 WiFi 密码。只要不轮换，该值仍是家庭网络的真实口令。
- 可选、且**不需要改密码**的收尾手段：向 GitHub Support 提交 "Remove sensitive data"，请其清理不可达对象与缓存视图（模板见 §40 之前的对话记录）。是否提交由用户决定。
- 防范层面已落地：`_work/tools/check_secrets.py` + pre-commit hook，后续任何提交都会先扫凭证；文档里也不再复述旧口令。

### 41.2 舵机验证
- 用户 m04188 确认"舵机动了" → 舵机（水平 GPIO10 / 点头 GPIO11，LEDC 50 Hz）从"未验证"转为**已验证**；此前"待机时不动"的说法是待机姿态静止，不是故障。

## 42. 2026-11-30 建立单文件项目记忆并重整仓库结构

- 目的：让新对话只读一份文件即可掌握背景、已完成、当前步骤、待办、问题与解法、推进顺序。
- 新增 `PROJECT_MEMORY.md`（15 节）：元信息表、目标形态、硬件接线、架构（模块/任务/数据流）、关键参数、实测性能、仓库结构、阶段进度与里程碑、当前步骤、待办、问题-解法（16 条）、脚本说明、操作手册、关键决策、下一步、文档维护约定。
- 新增 `AGENTS.md`（协作约定：构建环境、实机验证协议、提交规则、硬件红线）、`CONTRIBUTING.md`、`CHANGELOG.md`、`.clang-format`。
- 新增 `docs/`：`README.md`（索引）、`architecture.md`、`hardware.md`、`cloud-protocol.md`、`troubleshooting.md`、`roadmap.md`，以及两张自制插图 `images/wiring.png`、`images/state-machine.png`（由 `tools/make_docs_images.py` 生成）与 `images/oled-preview.png`。
- 目录重整：`PROJECT_CONTEXT.md` → `docs/history/PROJECT_CONTEXT.md`，`HANDOFF.md` → `docs/history/HANDOFF.md`，旧 README → `docs/history/README-legacy.md`；`_work/tools/` → 顶层 `tools/`；`_work/` 整目录 gitignore。
- 清理：`components/esp_websocket_client` 裁掉 `examples/`、`tests/`、`CHANGELOG.md`、`README.md`，只留运行所需文件（保留 Apache-2.0 LICENSE）；`_work/inmp441-datasheet/*.png` 与 `_work/esp32_schematic-1.png` 移出仓库（第三方资料版权）。
- 新增工具：`tools/make_docs_images.py`（生成插图）、`tools/check_links.py`（Markdown 相对链接校验）。
- 修正：`main/Kconfig.projbuild` 的 help 文案把灯带数据脚写成 GPIO38（板载 RGB），实际是 **GPIO18**（`LED_COUNT` 默认 60，本机 `sdkconfig` 为 3）。
- 验证：重整后重新编译通过，`companion_uart_probe.bin` 仍为 **1,349,728 B（0x149460）**，分区余量 57%；`check_links` 0 断链、`check_secrets --all` clean。
- 状态：仅文档与目录调整 + 组件裁剪，**未改固件逻辑、未烧录**；板上仍是 2026-11-29 版本，字库版 `0x149460` 待烧。

## 43. 2026-12-06 换自制载板后的 OLED 偶发不亮

### 43.1 现象
用户换上焊接好的扩展板（1×22 排针载板）后：OLED 有时亮、有时不亮；冷启动时通电不亮；灯带已裁剪为 7 颗。

### 43.2 网表核对（证据）
读取 `Netlist_Schematic1_2026-12-06.tel`（59 行）：
- `'3.3V' ; 3.3V.1 3.3V.2 3.3V.3 OLED1.1 U2.5 U4.5` → OLED VCC 接 3V3，正确；但该网络**不含** `U1.1/U1.2`（ESP32 3V3 引脚）。
- `'$1N1648' ; H1.12 OLED1.4 U1.12`（SDA→GPIO8）、`'$1N1654' ; H1.15 OLED1.3 U1.15`（SCL→GPIO9），接线正确。
- `'+5.0V'`（U3.15/U4.7/U5.1/H3.2/H4.2）与 `'+5V'`（U1.21/H1.21）是两个独立网络。
- 全文无电容、无 I2C 上拉电阻。

### 43.3 固件改动（`0x149710`，1,349,392 B，已烧录）
- `main/display.c`：`scl_speed_hz` 400000 → **100000**；`display_init()` 探测 **8 次 × 100 ms**；新增 `display_watchdog_start()` + `display_watchdog_task()`（2 s 周期：未出现则重探并初始化，成功后 `display_repaint()` 重画四行；连续 8 次 I2C 写失败判定掉线并重初始化）；白屏自检只在首次初始化执行（`s_flashed`）。
- `main/main.c`：`display_init()` 之后调用 `display_watchdog_start()`。
- `main/Kconfig.projbuild`：`COMPANION_LED_COUNT` 默认 60 → **7**；构建副本 `sdkconfig` 中已置 `CONFIG_COMPANION_LED_COUNT=7`。

### 43.4 烧录与冷启动日志（已验证部分）
```
I (1194) main_task: Calling app_main()
I (2802) motion: LED self-test done (white/red/green/blue/off)
I (4002) motion: servos pan=GPIO10 nod=GPIO11, WS2812B 7 LEDs on GPIO18
I (4107) display: init sequence written, display should be on now
I (4708) display: SH1106 128x64 ready on SDA=8 SCL=9
```
- 说明：本次冷启动**首探即通**，未触发重试分支；7 颗灯已按新配置初始化。
- 未验证：屏幕四行内容与 7 颗灯是否全部点亮（需目视）；看门狗生效路径（需要一次失败的冷启动才能复现）。

### 43.5 待办
- 硬件：OLED VCC 并 100 nF + 10 µF；SDA/SCL 各 4.7 kΩ 到 3V3；3.3V 供电路径改短/加粗。
- 复测：冷启动 5 次，统计首探成功率与看门狗补位次数。

## 44. 2026-12-06 OLED 改为表情屏

### 44.1 用户要求（m04707）
"oled显示192.168.1.107和小诺，启动中有什么用，去掉。直接切换为各种表情，我这里有相关表情图片。可以表现动态效果，眨眼摇头等。"并给了 16 张参考表情（生气/睡觉/充电/低电/疑惑/兴奋/思考/故障/开机/启动/等待/申请/同意/答应/开心/难过）。

### 44.2 实现
- `main/display.c` 新增绘图原语：`display_pixel/fill_rect/hline/vline/line/ellipse/char`；`display_flush()` 改为**按页脏写**（只发变化的页）；I2C 回到 **400 kHz**（表情需要帧率，掉线由看门狗与重试兜底）。
- 新增 `main/face.c` / `face.h`：25 fps `face_task`，六种常驻表情（待机/在听/思考/说话/保持安静/休眠）+ 四种一次性表情（开心/疑惑/生气/故障），眨眼 2.4–5 s 随机、瞳孔 sin 飘移、说话嘴型随 `face_note_audio_level()`、休眠 z 上飘、`face_shake()` 摇头。
- `main/main.c`：`ui_state()` 改为 `face_set_state()` + `motion_set_state()`（表情/灯带/舵机同源）；`ui_line()` 变空实现（文字只进串口）；开机不再画文字，`display_init()` 成功后 `face_init()`；`speaker_write_mono()` 里同步 `face_note_audio_level(peak)`；三处钩子：连接失败→故障+摇头、ASR 空→疑惑、播完→开心 1.5 s。
- `main/CMakeLists.txt` 加 `face.c`。

### 44.3 离线预览（已验证）
`tools/preview_face.py` 渲染 8 种状态到 `F:\dsh-cache	mpace_states.png`，并把最终版复制进 `docs/images/face-states.png`。目视检查：眼睛为 2 px 环 + r=8 瞳孔，可读；开心 `^ ^`、生气斜线、休眠闭眼、疑惑一大一小眼均符合预期。

### 44.4 构建
`companion_uart_probe.bin` = **1,353,152 B（0x14A5C0）**，分区余量 57%。**未烧录**，等用户确认。

### 44.5 待验证
烧录后看：眨眼节奏、说话嘴型是否跟声音、思考三点、休眠 z、故障摇头；以及 25 fps 下 I2C 是否稳定（400 kHz 无外部上拉，观察 `consecutive I2C write errors` 与看门狗日志）。
## 45. 2026-12-06 表情按 16 宫格设计稿重画

### 45.1 用户要求（m04919）
用户贴了 16 种表情的设计稿（待机/开心/思考/沟通中/聆听/询问/惊讶/生气/委屈/害羞/困倦/休眠/充电/出错/感谢）并要求"重新生成表情，不太好看，要可爱点、自然点、好看点，可以去网上看别人的 OLED 表情机器人怎么设计"。

### 45.2 参考
- FluxGarage RoboEyes（Arduino/GFX）——眼睛用可配置宽高/圆角/间距的形状，配 mood（default/happy/tired/angry）与 autoblinker、idle、saccade 等动画，状态切换做平滑过渡（<https://github.com/FluxGarage/RoboEyes>、<https://blog.adafruit.com/2025/06/09/how-to-draw-smoothly-animated-robot-eyes-on-oled-displays/>）。
- BoopFace（33 种表情、自动眨眼与环视，1 bit OLED 可用）——<https://github.com/cx-artlab/boopface>。
- 结论：可爱感来自"大而简单的实心形状 + 少量高光 + 小道具"，而不是细线条；状态切换要遮住硬切。

### 45.3 实现（`main/face.c` 重写）
- 头部：`(5,3)-(122,60)` 圆角 13、2 px 描边（两圈偏移绘制）。
- 眼睛：`EYE_RX 9 / EYE_RY 11` 实心椭圆 + 左上 3×3 暗高光；`eye_closed/happy/half/x/angry/sad` 各一套。
- 嘴：`mouth_small/smile/frown/flat/oval/open`（说话按音量 2–9 px 开合）。
- 道具：`blush()`（两颊 4 px 双线）、`sparkles()`、`question_mark()`、`sleep_z()`（三个 Z 轮播）、`bolt()`、`tear()`。
- 16 个 `face_mode_t`；`face_set_state()` 映射 待机/在听/思考/说话/安静/休眠；`face_express()` 接受 开心/感谢/询问/惊讶/生气/委屈/害羞/困/充电/故障。
- 状态切换与一次性表情触发时各强制一次 140 ms 眨眼（`s_blink_until_us`），遮住硬切——对应 RoboEyes 的平滑过渡思路。
- 预览器同步重写：`tools/preview_face.py` 用同一套几何渲染 16 格 PNG。

### 45.4 构建
`companion_uart_probe.bin` = **1,354,208 B（0x14A9E0）**，分区余量 57%。未烧录。

### 45.5 待验证
眨眼密度、说话嘴型跟音量、切换时那一下眨眼是否自然；`docs/images/face-states.png` 已更新为 16 格新设计。

### 46. 会话节奏与语音自然度（2026-12-06 19:30）

#### 46.1 用户反馈
- "它要听很久，我已经说完了"：静音判定 900 ms + 20 ms 块粒度，体感偏长。
- "回答完就不听了，是回到待机状态吗"：会话在最后一句话之后 30 s 就关麦。
- "回答有时候给人感觉较卡顿，每次结束前给人一种话没说完被卡断的感觉"。
- "如果 3 分钟没人回复就进入待机状态（表情灯光和保持安静一样）…进入待机或我说保持安静，都要回复我：我去休息了，有需要随时叫我哟。"

#### 46.2 改动
| 项 | 旧 | 新 |
|---|---|---|
| 静音结束判定 `MIC_SILENCE_DURATION_MS` | 900 | **800** |
| 会话空闲窗口 `MIC_SESSION_IDLE_SECONDS` | 30 | **180** |
| 回答合成 | 逐句两次 TTS 请求 | **整段合并成一次请求** |
| 音频尾部 | 直接截到最后一个采样 | 补 **120 ms 静音** + 10/25 ms 淡入淡出 |
| 进入安静/待机 | 无提示 | 播报 `我去休息了，有需要随时叫我哟。`（`MIC_FAREWELL_TEXT`） |
| 待机外观 | 浅色待机 | 与"保持安静"同一套（暗红 + 半闭眼） |
| 语速 `COMPANION_TTS_SPEED` | 90% | **100%**（模型本速；0.9 听着拖沓） |

- "保持安静"走出声告别；"别说了 / 闭嘴"仍**完全静音**（`strstr(text, "保持安静")` 区分）。
- 日志：`stored=` 改名 `pcmE=`（它是 AGC 之后的能量，量级与 `energy=` 不同）；`face -> 4` 改为 `face -> listen/think/...`。

#### 46.3 实机验证（`_work\captures\20261206-192128-cloud-turn\serial.log`，3 个回合）
- 回合 1：`Session open: closes after 180 s`、`silence timeout is 800 ms`、`Capture complete: frames=58560`、`Cloud heard: 今天天气怎么样啊？`、`Cloud TTS: 62411 samples, trimmed 431 leading / 0 trailing, peak 6190 -> gain x4.52`、播放 3.90 s。
- 回合 2（未叫名字）：`Cloud heard: 讲个笑话`、`Follow-up within 12 s of our reply`、`Cloud TTS: 88754 samples … gain x3.75`、播放 5.55 s。
- 回合 3：`Cloud heard: 保持安静`、`Stop requested (spoken good-bye); staying quiet`、随即 `TTS open`（告别语）。
- 用户听感（m05359）："回答听起来勉强连贯，听到'我去休息了，有需要随时叫我哟'，但它的语速有点慢了，有点不太正常感觉" → 语速 90→100、尾静音 180→120 ms。

#### 46.4 构建
`0x14AD30` = 1,355,056 B，分区余量 57%。

#### 46.5 仍待观察
- 整段合成后首响会多等约 0.5–0.8 s（等 LLM 出完整句），与"更自然"是取舍。
- 800 ms 收口对"说到一半停顿"的人可能偏早，若误截再调 1000 ms。
#### 46.6 语速 100 % 复测发现的自身缺陷（2026-12-06 19:36）
- 日志 `_work\captures\20261206-193334-cloud-turn\serial.log` 四个回合里，"今天天气怎么样，要不要带伞"被 **追问过滤器**丢弃：
  `Not a follow-up: 42 bytes within 12 s is the room talking`。原因是我把 `FOLLOWUP_MAX_BYTES` 设成 36 字节（12 个汉字），
  正常的一句话就超了 → 已改为 **96 字节（32 字）**。
- `face -> quiet` 实际打印的是"在听"：上一条把状态名做成数组，但 `face_mode_t` 的枚举顺序里 `FACE_HAPPY` 插在第二位，下标全部错位。
  改为 `switch` 逐项映射（`idle/happy/think/speak/listen/quiet/sleep/ask/...`），不再依赖数组顺序。
- 其余三个回合正常：`讲个笑话` → `Cloud TTS played: 87286 samples (5.46 s)`；`保持安静` → 出声告别 2.68 s → `Session closed on request`；
  期间一次噪声段 ASR 返回空文本，`Cloud turn aborted: ASR returned nothing` 正确中止。
- 构建 `0x14ADA0` = 1,355,168 B，余量 57%；提交 `8bc4ff5`。

## 47. 会话内免唤醒 + 播放起头静音垫（2026-12-06 19:55）

### 47.1 用户反馈

- "追问窗口 12 s / 20 s 为什么？在进入待机前都是可以不再叫的呀" —— 认为唤醒后的整段会话都应免名字。
- "每句刚开头回复有点卡"。
- "那几次不回我时屏幕是绿眼睛（在听）却仍不答"。

### 47.2 改动

- `turn_is_addressed()`：去掉 20 s 追问窗口与 96 字节上限，改为**会话内一律接受**
  （`if (session_active && !quiet_mode && !sleeping)`，日志 `Session active: accepting without the name`）。
  名字只在 安静态 / 休眠态 才是必需条件 —— 与"唤醒开一次会话、3 分钟无话才关"的模型一致。
- `cloud_tts()` 播放前写入 **100 ms 静音垫**（`static int16_t lead[MIC_SAMPLE_RATE * 100 / 1000]`），
  目的是先给 I2S DMA 灌满，避免第一个音节被"吃掉"造成的起头卡顿。
- 删除不再使用的 `FOLLOWUP_WINDOW_US` / `FOLLOWUP_MAX_BYTES`。

### 47.3 构建

- `companion_uart_probe.bin` = `0x14ACE0` = 1,354,976 B，余量 57%；已烧录（`Hash of data verified`）。
- 构建仍有 4 条 `-Wunused-function` 告警（`http_probe` / `write_wav_stream` / `upload_recording` /
  `wifi_is_connected`，均为云端链路接管后遗留的旧路径），计为待清理项。

### 47.4 待验证

- 会话内连续追问不再需要叫名字；
- 回答起头是否不再"磕一下"；
- "绿眼睛却不答"若复现，需要该时段的 `serial.log` 定位是
  `No speech within 3000 ms`（VAD 未起声）、`Ignored`（门禁）还是云端错误。

## 48. 流式播放 + 叫名字打断（2026-12-07 13:06）

### 48.1 改动

- `cloud_tts()` 改为**流式播放**：先收 500 ms（`TTS_PREBUFFER_SAMPLES 8000`）估峰值算增益，
  之后每读到一块就换算并写出，不再"整段下载完才播"。
- 新增 `speaker_flush()`（disable/enable I2S 通道丢 DMA 缓冲）与 `speaking` / `speak_abort` 两个状态。
- 会话不再阻塞在 UART 读取里：新增 `session_task` + `session_sem`，`app_main` 的 UART 循环只负责解析
  唤醒帧；唤醒时若 `speaking` 为真则置 `speak_abort`，播放循环立刻退出并 flush，
  于是"叫名字即打断"成立（ASRPRO 硬件识别，不受喇叭回声影响，不需要 AEC）。
- 会话中重复唤醒只记 `Wake word ignored: the session is already open`，不再嵌套开会话。

### 48.2 实机验证（`_work\captures\20261207-130246-cloud-turn\serial.log`）

```
 29.8 s  WAKE → Session open → face -> listen
 32.0 s  Capture complete: frames=28800 (1.80 s) → Cloud heard: 啊，笑话。
 34.9 s  Cloud says: 给你讲个：为什么程序员分不清万圣节和圣诞节？…
 35.87 s motion: state -> 说话（开始播放）
 39.54 s 57 41 4b 45 → Wake word while speaking: cutting the answer short
 39.69 s Playback aborted: the wake word arrived while speaking
 39.89 s Recording up to 15 seconds（立刻回到听）
 42.6 s  Cloud heard: 和圣诞。→ 回答 → Cloud TTS streamed: 73255 samples, prebuffer 8192, gain x5.30
133.8 s  Cloud heard: 保持安静 → 告别 → Session closed on request
```

- **打断已验证**：回答在 35.9 s 起播，39.5 s 被唤醒词截断（原本 4.6 s 的回答只放了约 3.7 s）。
- **流式播放已验证**：每轮日志出现 `Cloud TTS streamed: … prebuffer 8192 …`，不再是整段下载。
- 会话中重复唤醒（111.3 s）被正确忽略。

### 48.3 待改进

- 说完到出声仍约 3.8 s：ASR 1.6 s + LLM 1.6 s + TTS 首包 0.9 s，瓶颈已移到云端往返与识别，
  下一步是 keep-alive 连接复用、上行流式、以及 esp-sr AFE（见 `docs/why-xiaozhi-feels-fluid.md`）。

## 49. 情绪标签 + 首轮 TLS 预热 + 音量（2026-12-07 13:30）

### 49.1 情绪标签（已验证）

- 系统提示词要求每条回答以 `<happy>`/`<sad>`/`<angry>`/`<shy>`/`<surprise>`/
  `<think>`/`<thanks>`/`<ask>`/`<neutral>` 开头，并给了一个示例。
- 固件在流式拼接处（`stream_push()` 的取字循环）调用 `emotion_gate()`：
  标签字符被吞掉、不进入 TTS；遇到 `>` 时查表驱动 `face_express()`。
- 第一次实现漏了在 `stream_push()` 里调用，日志出现
  `Sentence -> TTS: <think>压力大的话…`（标签被念出来）。补上调用后：

```
 89,865 ms  Emotion: <think> -> 思考
 90,418 ms  Sentence -> TTS: 压力大的话…先给自己放个假…
112,201 ms  Emotion tag ignored: <neutral>      ← 已改为静默
```

- `<neutral>` 是"没有特定情绪"，现在直接忽略、不再刷日志。

### 49.2 首轮 TLS 预热（已验证）

- 复盘发现"第一个回合特别慢"不是模型慢，而是 **TLS 握手 7.8 s**：
  `Cloud ASR: status=200`（81,786）之后 `Certificate validated` 在 89,620，
  首 token 89,753；同一会话后续回合的握手只有 0.2 s。
- 新增 `cloud_prewarm()`：开机 Wi-Fi 就绪后，在**独立任务**里对
  `{base}/models` 发一次 GET，把 DNS/TCP/TLS 都走一遍再关掉。
  放在独立任务是必须的：第一版直接写在 `app_main()` 里，会把 UART 循环卡住。
- 验证：启动日志 `I (6750) companion: Cloud prewarm: connected after 544 ms`。

### 49.3 音量

- `TTS_TARGET_PEAK` 28000（-1.4 dBFS）→ **18000**（-5.2 dBFS），
  实测 TTS 增益从 x4.6 降到 x3.8–4.2，听感明显小于上一版。

### 49.4 构建

- `0x14B6E0` = 1,357,536 B，分区余量 57%，`Hash of data verified`。

## 50. 2026-12-07 换 Qwen2.5-7B + 反编造约束（已烧录、已验证）

### 50.1 动机

DeepSeek-V4-Flash 首 token 1.1–2.4 s、冷连接时 5.3/7.9 s；Qwen2.5-7B-Instruct 实测首 token 0.38–0.5 s，代价是更容易编造实时信息。用提示词约束补这个短板。

### 50.2 改动

| 文件 | 改动 |
|---|---|
| `main/Kconfig.projbuild` | `COMPANION_LLM_MODEL` 默认 → `Qwen/Qwen2.5-7B-Instruct` |
| `sdkconfig`（构建副本） | 同步该值 |
| `main/main.c` | `CLOUD_SYSTEM_PROMPT` 末尾加"再强调一次：被问天气、新闻、比分、股价这类实时信息时，只说'我连不上网，看不到这个'，不要猜、不要编、不要说'让我查一下'。" |
| `main/main.c` | 自听修复一并烧录：`SPK_DRAIN_MS 560`、播放 DMA 16×1024 → 8×1024（512 ms） |

构建 `0x14B800` = 1,357,824 B，余量 57%，SHA-256 `3CBF92AF55B80EE4…`。

### 50.3 实机验证（`_work/captures/20261207-155128-cloud-turn/serial.log`，4 回合）

| 回合 | ASR | LLM 首 token | 情绪标签 | 回答 | 说完→出声 |
|---|---|---|---|---|---|
| 1 | 今天的天气怎么样？ | 795 ms | 无 | 我连不上网，看不到今天天气。 | 3.36 s |
| 2 | 你叫什么名字？ | 932 ms | `<ask>` → 询问 | 你叫我小诺就可以了。 | 3.45 s |
| 3 | 做个自我介绍吧。 | 790 ms | `<happy>` → 开心 | 我叫小诺，是个语音陪伴机器人，能和你聊天解闷哦。 | 3.60 s |

- **不编造：已验证**（问天气直接承认连不上网）。
- **情绪标签：已验证**（`<ask>`/`<happy>` 被剥离并驱动表情，TTS 不再念标签）。
- **自听：本轮未复现**（每轮回答后进入 listen，3 s 无人声即跳过，没有把自己的尾音当提问）。
- 首响仍偏慢，拆开看（回合 1，设备 uptime）：

```
29.08 s  Capture complete（静音 800 ms 收口，33,920 帧）
29.26 s  ASR TLS 开始
30.13 s  ASR 上传完成（1,045 ms / 68,115 B）
30.35 s  ASR 返回文字（服务端 219 ms）
31.14 s  LLM 首 token（795 ms）
32.44 s  开始出声（TTS 握手 + 首包 + 预缓冲 320 ms）
```

### 50.4 剩余瓶颈（按占比）

1. **ASR 上传 1.0–1.2 s**：每次新开 TLS，握手 + 慢启动占一半；连接复用可省 300–400 ms。
2. **TTS 首包前 1.3 s**：可把预缓冲从 5,120 采样（320 ms）降到 2,560（160 ms），并在 LLM 流式期间预连 TTS。
3. **静音收口 800 ms**：可降到 600 ms。

### 50.5 结论

- LLM 已从 1.1–2.4 s 降到 0.79–0.93 s，且不再编造天气。
- 端到端 3.4 s 里，模型只占 0.8 s，剩下是网络握手与预缓冲；下一轮做连接复用 + 缩短预缓冲，目标 2.5 s 以内。

## 51. 2026-12-07 首响优化第二轮：8 kHz 上传 + 更短的收口与预缓冲（已编译，未烧录）

### 51.1 为什么动这三处

§50 的耗时分解显示模型只占 0.8 s，剩下是上传（1.0–1.2 s）、TTS 首包前（1.3 s）、静音收口（0.8 s）。

### 51.2 改动

| 项 | 之前 | 现在 | 依据 |
|---|---|---|---|
| ASR 上传采样率 | 16 kHz（68 KB / 3.4 s） | **8 kHz 盒式平均降采样**（34 KB） | `tools/asr_rate_probe.py` 在两条真实录音上 16k/8k 转写**完全一致** |
| 静音收口 | 800 ms | **600 ms** | 实测停顿 0.6 s 已足以切句 |
| TTS 预缓冲 | 4,800 采样（300 ms） | **2,560 采样（160 ms）** | 首包后即可起播，DMA 512 ms 兜底 |

- 新增 `make_wav_header_at(header, frames, rate)`，`make_wav_header()` 变成它的 16 kHz 包装。
- `cloud_asr()` 先用 PSRAM 分配 `frames/2` 的缓冲做 2:1 平均（`up[i] = (pcm[2i] + pcm[2i+1]) / 2`），WAV 头写 8 kHz，上传完 `heap_caps_free(up)`；`cloud_open` 失败也走 `done` 释放。
- 构建 `0x14B8B0` = 1,358,000 B，余量 57%，SHA-256 `28D87045AC6512A6…`，无告警。
- 提交 `1d1ce50`。

### 51.3 预期

上传 68 KB → 34 KB，按实测 TLS 吞吐 ~65 KB/s 计约 −500 ms；收口 −200 ms；预缓冲 −160 ms。合计预期 **3.4 s → 2.5 s 左右**。

### 51.4 风险

8 kHz 会丢掉 4 kHz 以上频段，对中文辅音（s/sh/x）理论上不利；两条样本一致不足以覆盖全部口音，若出现识别退化，把 `cloud_asr()` 里的 `/ 2u` 与 `MIC_SAMPLE_RATE / 2u` 改回 1:1 即可（一个开关的位置已在注释里写明）。

## 52. 2026-12-07 8 kHz 实测结果 + 裁剪静音（已编译，待烧）

### 52.1 实测（`_work/captures/20261207-163140-cloud-turn/serial.log`，4 回合）

| 回合 | 语音时长 | 上传字节 | 上传耗时 | ASR 文本 | LLM 首 token | 说完→出声 |
|---|---|---|---|---|---|---|
| 1 | 1.92 s | 30,995 B | 664 ms | 自我介绍。 | 944 ms | 3.64 s |
| 2 | 6.20 s | 99,475 B | 1,010 ms | 你会什么工？你会什么吗？ | 773 ms | 2.98 s |
| 3 | 6.80 s | 109,075 B | 1,353 ms | 哦，你能介绍一下全国大学生电子设计竞赛是什么比赛吗？ | 758 ms | 3.72 s |
| 4 | 15.0 s（封顶） | 240,275 B | 2,175 ms | 全国大学生电子设计竞赛是什么比赛？ | 751 ms | 3.65 s |

- 载荷确实减半（旧版 3.4 s 录音 = 68 KB，现在 1.92 s = 31 KB），但**上传耗时只降了约 20–30%**：TLS 握手是固定成本（约 300 ms），占小片段的一半。
- 端到端仍在 3.0–3.7 s，没达到 2.5 s 的预期。
- 质量：4 条里 3 条完全正确；"你会什么功能"被转成"你会什么工"——8 kHz 存疑点，若后续频繁出现就退回 16 kHz。

### 52.2 本轮新改动：上传前裁掉首尾静音

- `record_wav()` 记录 `first_voiced_frame` / `last_voiced_frame`（按 VAD 判定的发声块），录音结束后把 `[first-50ms, last+100ms]` 之外的部分 `memmove` 掉，再上传。
- 日志新增 `Trimmed audio: dropped %u leading + %u trailing frames`。
- 典型收益：唤醒后 350 ms 空白 + 600 ms 收口尾巴，约 1 s 音频 → 载荷再少 25–30%，15 s 封顶那种回合收益更大。
- 构建 `0x14B9A0` = 1,358,240 B，余量 57%。

### 52.3 结论与下一步

固定开销（三次 TLS 握手 ≈ 0.9 s）现在是主要来源。下一步候选：
1. 打开 `CONFIG_MBEDTLS_SSL_PROTO_TLS1_3`（1-RTT 握手，省约 100–150 ms/次）；
2. ASR/TTS 用 keep-alive 复用连接（esp_http_client 需改成常驻句柄，改动大）；
3. 接受现状，转去做 AEC / 唤醒词本地化。

## 53. 小智 v2.6.0 移植并接到官方云（2026-12-08，已验证）

### 53.1 为什么切过去

用户（m06803）："直接用全部模仿小智的做法，全部模仿它，我受不了了，你直接把它复刻"。自研链路当时首响 2.04 s、回答仍偏"蠢"（每轮无记忆、模型偏小），而小智是成熟产品形态（Opus 流式 + AEC + VADNet + 服务端记忆 + 情绪协议）。

### 53.2 移植内容

- **IDF 6.0.1**：`F:\espidf\esp-idf-v6.0.1`（乐鑫国内镜像 `dl.espressif.cn` 20.9 MB/s；GitHub release 只有 18 KB/s）。
- **工具链**：`IDF_TOOLS_PATH=F:\espidf\espressif`，python 3.11.2（系统 3.9 会被 export.ps1 拒绝）。
- **板级** `main/boards/companion-s3/`：`config.h`（引脚与自制载板一致、`DISPLAY_MIRROR_X/Y=false`、`AUDIO_OUTPUT 24000`）+ `companion_s3.cc`（`CompanionS3Board : WifiBoard`，SH1106、`NoAudioCodecSimplex`、BOOT 键、ASRPRO UART 唤醒任务）。
- **注册**：`Kconfig.projbuild` 的 `BOARD_TYPE_COMPANION_S3`、`CMakeLists.txt` 的板级分支、`sdkconfig.defaults.companion`（关 WakeNet）。
- 产物 `xiaozhi.bin` = `0x25E8E0`（2,484,448 B），app 余 40%。

### 53.3 验证（串口证据）

```
Ota: Current version: 2.6.0 → Current is the latest version
Application: Alert [link] Activation: xiaozhi.me
527295                                  ← 激活码（屏幕当时 180° 反装，导致第一次输错）
Application: Activation done
State: activating -> idle
CompanionS3: ASR UART rx 1 byte(s) in the last second, last 0x57 ('W')
CompanionS3: ASR wake word detected, starting a turn
State: idle -> connecting -> listening
State: listening -> speaking            ← 服务端识别并在回答
State: speaking -> listening            ← 多轮往返
```

- 绑定后控制台显示「未命名智能体 在线 / 角色 zh_female_wan... / 模型 小智 Lite / 设备(1)」。
- 屏幕 180° 反装已修（`DISPLAY_MIRROR_X/Y=false`），重烧后方向正确。
- 唤醒词**不走 WakeNet**：`CONFIG_WAKE_WORD_DISABLED=y`，ASRPRO 命中后发 `WAKE`，固件匹配四字节后 `ToggleChatState()`；加了字节级看门狗（`ASR UART rx N byte(s)`）。

### 53.4 已知缺口

1. 没有语音关闭词（只能 BOOT 或静默超时）。
2. 我们的 16 态表情/灯带/舵机没接进小智固件（它有自己的表情协议）。
3. 控制台角色/模型仍是默认值，需在网页里改。
4. 自研固件 12-07 之后的改动尚未提交（HEAD 停在 `3198ffe`）。

### 53.5 结论

两条路线都已"能对话"：自研版首响 2.04 s、可完全掌控表情与灯效；小智版成熟稳定、但外观层要重新接。下一步按用户选择在两者之间收敛。

## 54. 小智固件接回灯带与舵机（2026-12-08，已验证初始化）

### 54.1 思路

小智只给 `Led` 一个 `OnStateChanged()` 钩子，没有"每帧"回调。做法是自己维护动画：

- `main/led/companion_strip.cc`：`CompanionStrip : Led`，RMT(`led_strip` 组件) 驱动 GPIO18 上的 7 颗 WS2812B，40 ms 周期 esp_timer，三角波做呼吸、半周期翻转做闪烁。
- `main/motion/companion_motion.cc`：`CompanionMotion` 单例，LEDC 50 Hz / 14 bit 驱动 GPIO10(pan)、GPIO11(nod)，40 Hz 任务按当前状态算目标角，3°/tick 限速逼近。
- 两者共用同一个状态源：`CompanionStrip::OnStateChanged()` 里先 `CompanionMotion::GetInstance().OnStateChanged(state)`，再切颜色——保证灯和舵机永远同步。
- 板级构造函数里 `CompanionMotion::GetInstance().Init(GPIO_NUM_10, GPIO_NUM_11)`；`GetLed()` 返回静态 `CompanionStrip(GPIO_NUM_18, 7)`。
- `main/CMakeLists.txt` 的 SRCS 增加 `led/companion_strip.cc`、`motion/companion_motion.cc`。

### 54.2 构建与启动证据

- `xiaozhi.bin` = `0x265290`（2,504,320 B），app 分区余 39%，`Hash of data verified`。
- 启动日志：
  ```
  I (338) CompanionMotion: servos ready: pan=GPIO10 nod=GPIO11 (50 Hz, 14 bit)
  I (2018) CompanionStrip: WS2812B ready: 7 LED(s) on GPIO18
  ```

### 54.3 未验证

- 舵机的**实际观感**（摆动幅度、是否会抖、供电是否够）：需要目视。
- 说话时的点头与语音是否同步：目前是按状态定时，不跟随音量包络。

## 55. 2026-12-09 冷启动“花屏 + 全外设卡死”的根因：LVGL flush_ready 缺失（已修，已验证常态）

现象：电池冷上电后 20–24 秒才“全部正常”；中途 OLED 花屏且持续刷新，灯带/舵机/语音全无响应。

分阶段取证（BootRec 写 NVS，每次启动打印上一次的时间线）：
- 卡点先从 `stage 5 → stage 6`（20.9 s）移到 `stage 6 → stage 7`（16.6 s），说明阻塞点在“发 I2C 的那一步”；
- 面板由独立电池供电，冷上电时比 MCU 晚十几秒才应答；`esp_lcd_panel_io_i2c` 的事务是**无限等待**，任何一次早发的 I2C 都会把调用者挂死。

用“不触发复位的附着方式”（`tools/catch_cold_boot.py`，DTR/RTS 全程拉低）抓到真实日志：

```
E task_wdt:  - IDLE1 (CPU 1)
E task_wdt:  CPU 1: taskLVGL
Backtrace: lv_refr.c:1462 wait_for_flushing
E Display: Failed to lock display
```

**根因**：面板未就绪时差异层把整帧丢弃，却没有调用 `lv_display_flush_ready()`；LVGL 在 `wait_for_flushing` 里死等，占满 CPU 1 → IDLE1 饿死 → 每 10 s 任务看门狗 → 其它任务全被拖死，屏幕被反复重画成花屏。

修复（`port/xiaozhi-companion-s3/companion_s3.cc`）：
1. `NotifyFlushDone()`：所有没真正发 I2C 的分支（面板未就绪 / 整帧无变化 / 写失败）补一次 `lv_display_flush_ready()`；
2. 启动顺序改为“先建总线与面板对象、套差异层、建显示对象（都不发 I2C）”，`PanelReady()` 探测通过才 reset/init/画脸，否则直接返回；
3. 后台任务每 500 ms 探一次（最长 60 s），面板应答后自动点亮 + 全量重画；
4. 差异层转发（init/reset/息屏等）也加 `g_panel_ready` 闸门，避免后台任务偷偷卡总线。

验证：修复后连续运行 8 分多钟，`task_wdt=0`、`wait_for_flushing=0`，画面静止时 `display load 0.0 flush/s`（完全不写 I2C）；用户确认灯带/舵机/唤醒/屏幕表情均正常。

未验证：真正的“断电冷启动”全流程复验——面板独立电池，预计屏幕仍要等它自己上电 15–20 s 才亮（但那期间系统已可用）。

## 57. 2026-12-09 冷启动 OLED 要 20 多秒：定位到面板自身

**现象**：断电冷启动（电池 / 5V / 3.3V 供电都试过），整机 3 秒可用，OLED 要 **约 23 秒**才亮；按一下 RST 立刻正常。

**取证**：

- 冷启动串口日志（`F:\dsh-cache\tmp\poweron.log`）显示面板 502 ms 就 ACK、705 ms 整帧写完 → I2C 与固件路径没有卡点；
- 诊断版 `0x266620` 开机后 30 秒内**每秒强制 reset + init + 画脸**，屏幕仍然 23 秒才亮 → 面板在这 23 秒里根本不接受初始化，属面板自身起振，与固件无关；
- 该 23 秒与供电电压（3.3V / 5V）、与是否用电池都无关。

**已做（`0x266550`，已烧录）**：

- 按卖家资料补写 CH1116 初始化寄存器：`0xD9=0xF1`、`0xDA=0x12`、`0xDB=0x30`、`0x8D=0x94`（电荷泵 8.5 V，ESP-IDF 默认 7.5 V）；
- 开机后 2 / 5 / 10 / 20 / 40 秒各强制整屏重画一次，面板多晚亮都会被正确内容覆盖；
- 探测失败打印错误码；去掉启动路径与重试任务造成的重复初始化（原来会多闪一次白）。
- 资料出处：卖家 `1.3寸OLED.zip`（含 SH1106 与 CH1116 两套代码与规格书）。

**待验证（硬件）**：换同款模块 / 面板独立 5V 供电 / 用 GPIO + PMOS 给面板做受控上电，看 23 秒是否消失。

## 58. 换新 OLED（亿阳 G1030OLEDMK-4P-W）：按规格书改 CH1116 初始化 + 总线自检

**触发**：旧屏冷启动 23 s（§57 判定为屏体过热退化），用户换了新模块。

**改了什么**（`port/xiaozhi-companion-s3/companion_s3.cc` → `BringUpPanel()`）：

- 原来补的是上一家卖家的 CH1116 零散寄存器（0xD9/0xDA/0xDB/0x8D）；新模块规格书 p.8 上电流程是 **0xAD 0x8A 开电荷泵 + 0x33 设 VPP**，与 SH1106 的 0x8D 不同。现按规格书整段下发：
  `0xAE → 0xD3 0x00 → 0x40 → 0xAD 0x8A → 0xA1 → 0xC8 → 0xDA 0x12 → 0xA6 → 0x33 → 0xA8 0x3F → 0xD5 0x80 → 0x81 0xFF → 0xD9 0x1F → 0xDB 0x40 → 0xAF`，随后 `vTaskDelay(100 ms)` 再写显示数据（规格书要求）。
- 探测失败时**扫一遍 I2C 总线**（0x08–0x77，前三次），把"没接好 / 地址不对 / 没供电"区分开。

**构建/烧录**：`xiaozhi.bin` = **0x266630 = 2,516,528 B**，分区余量 39%；`idf.py -p COM25 -b 921600 flash` 五段哈希全部 verified。

**实测（2026-12-11 15:19，未接新屏）**：

```
W (638)  panel probe at 473 ms: no answer (ESP_ERR_NOT_FOUND)
W (648)  i2c scan: no device on the bus      ← 上电瞬间总线上什么都没有
W (5678) i2c scan: 0x28 0x2D                 ← 5.5 s 后出现随机地址
W (10688) i2c scan: 0x74                     ← 10.5 s 又变
```

随机地址、且每次不同 = 典型**悬空总线**（模块未接/未供电/线序不对），不是真设备。等新屏接好后应看到 `i2c scan: 0x3C` + `timing: panel_init done`。

**待验证**：新屏冷启动三次，确认 1–3 s 内亮脸（不闪花屏）。

## 59. OLED 显示链路打通（2026-12-14）

**结论：4 针 1.3" OLED（卖家标注 SH1106 兼容）已正常显示，花屏/乱码由四个独立问题叠加造成。**

### 59.1 问题一：初始化表不匹配（花屏、隔行、位置错乱）

这批屏自带的 51 例程 `Initial_LY096BG30()`（`1.3寸OLED 1106（51系列I2C）/iic.c`）用的是：

| 寄存器 | 卖家值 | 说明 |
|---|---|---|
| `0x20` | `0x10` | 页寻址模式 |
| `0xC8` | — | COM 反向扫描 |
| `0x02` + `0x10` | — | 列地址从第 2 列开始（132 列 RAM）|
| `0xA8` | `0x3F` | 1/64 多路复用 |
| `0xD9` | `0x22` | 预充电 |
| `0xDA` | `0x12` | COM 引脚配置 |
| `0xDB` | `0x20` | VCOMH |
| `0x8D` | `0x14` | 电荷泵开（SH1106 式）|

之前误按 CH1116 下发 `0xAD 0x8A`（电荷泵）、`0xD9 0xF1`、`0xDB 0x30`，导致行扫描与预充电不匹配——现象是 16×8 的实心块只亮 4 行横杠。

**修复**：新增 `PanelVendorInit()`，逐条照抄卖家 18 条命令（100 ms 后 `0xAF`），不再调用驱动默认 `esp_lcd_panel_init`。

### 59.2 问题二：数据被转置了两次（乱码主因）

`esp_lvgl_port` 对 I1 屏会先做一次转换（`managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port_disp.c:572` `_lvgl_port_transform_monochrome()`）：

```c
chroma_color = src[(hor_res>>3)*y + (x>>3)] & (1 << (7 - x%8));   // 读：横向位、MSB 在左
outbuf = *color_map + res*(out_y>>3) + out_x;                      // 写：页格式、纵向位
```

也就是说 flush 回调拿到的 `oled_buffer` **已经是页格式（纵向位）**，而我在 `diff_draw_bitmap()` 里又转置了一次 → 图像被拧成乱码。

**修复**：直接按 `src[page*128 + x]` 读页格式，不再转置。

### 59.3 问题三：极性反了（白底黑字）

`esp_lvgl_port` 的 `oled_buffer` 中 `1 = 亮`，与我们写面板的口径一致，**不需要取反**。之前加了 `~row[x]` 导致白底黑字。

### 59.4 问题四：“按 RST 才显示正确画面”

开机图只画一次，LVGL 首帧几毫秒内就会覆盖它；我重写 `diff_draw_bitmap()` 时把原来"12 秒内拒绝 LVGL 覆盖"的保护窗口一起删掉了，于是只有按 RST 的瞬间能看到正确画面。

（最终方案：开机不再画标定图，屏幕保持黑，直接交给 LVGL；标定图/卖家位图只是调试用的临时手段，已从代码移除。）

### 59.5 验证证据

```
W (788) CompanionS3: vendor init sequence sent
W (788) timing: panel_init done at 621 ms (took 148 ms)
W (788) timing: disp_on done at 721 ms
W (788) timing: page 0 at 734 ms (took 11 ms)
W (988) timing: frame flushed at 824 ms (bring-up took 352 ms)
I (6188) display load: 10.1 flush/s, 22.4 pages/s
I (20498) display load: 0.2 flush/s, 0.1 pages/s
```

- 固件：`xiaozhi.bin = 0x2664B0`（app 分区余量 39%）
- 现场照片：白底黑字 → 去掉取反后黑底亮字正确（见对话记录）
- I2C 地址确认为 `0x3C`（`i2c_master_probe(...,0x3C,100)` 通过），SDA/SCL 未接反（反了不会 ACK）

### 59.6 教训

1. **一次只改一个变量**：这轮曾同时改初始化表 + 数据布局，结果无法归因，白烧两版。
2. **先读依赖库源码，再猜**：`esp_lvgl_port` 的 monochrome 转换决定了 flush 收到的数据格式，读 30 行代码胜过三轮试错。
3. **保留一个"已知良好"参照物**：把卖家例程的 `show1[]` 位图原样打进固件当标定图，一次就分清了"面板/写入链路"与"LVGL 转换"的责任边界。



## 60. 播报卡顿的真正原因：显示把 I2C 总线吃满了（2026-12-14）

### 60.1 症状与取证

用户反馈"播报有点卡，一顿一顿的"。抓 60 s 日志（`F:\dsh-cache\tmp\20261214-155700-stutter\serial.log`）后看到两类证据：

```
I (11038) CompanionS3: display load: 23.0 flush/s, 45.9 pages/s
I (16038) CompanionS3: display load: 24.8 flush/s, 49.6 pages/s     ← 空闲也在 25 fps

W (45588) MQTT: Received audio packet with wrong sequence: 5, expected: 4
W (45758) MQTT: Received audio packet with wrong sequence: 8, expected: 7
W (46118) MQTT: Received audio packet with wrong sequence: 14, expected: 13
```

一段播报里丢了 30+ 个音频包，间隔约 180 ms —— 与"一顿一顿"的听感完全对得上。

### 60.2 根因

- 显示层是 `esp_lvgl_port` 的 LVGL 任务在跑，情绪表情是 25 fps 动画；
- 每帧 diff 后仍有约 2 页需要写，而 I2C 只有 **100 kHz**，单页 128 字节 ≈ 11 ms；
- 25 fps × 2 页 × 11 ms ≈ **550 ms/s**，超过一半的时间占着总线与 CPU，UDP 收包被挤掉，缓冲满即丢包。

### 60.3 修复（`main/boards/companion-s3/companion_s3.cc`）

| 改动 | 之前 | 之后 |
|---|---|---|
| I2C 时钟 | `scl_speed_hz = 100 * 1000` | `400 * 1000` |
| 刷新上限 | 无（25 fps） | `diff_draw_bitmap()` 里 80 ms 节流 ≈ **12 fps** |
| 遗留调试 | 2/5/10/20/40 s 各强制整屏重画 | 删除 |

### 60.4 验证（真实对话，`20261214-162111-perf4`）

```
I (10648) CompanionS3: ASR wake word detected, starting a turn
I (17708) Application: >> 给我讲一个长一点的笑话，分三半说。
I (17738) CompanionS3: display load: 0.3 flush/s, 0.8 pages/s
I (28038) CompanionS3: display load: 6.6 flush/s, 13.1 pages/s
I (43638) CompanionS3: display load: 4.3 flush/s, 8.6 pages/s
```

- `wrong sequence` 从 **30+ 条降到 1 条**；
- 播报期间刷新率 0.3–10.7 fps（限帧生效），空闲 **0 fps**；
- 用户主观："说完了，现在流畅多了。"

### 60.5 顺带发现（待处理）

同一段日志里模型把提示词模板念了出来：

```
I (21678) Application: << % get_random_jokes...
```

这是控制台"角色介绍"里那行占位符被 LLM 当成正文。需要在控制台人设里删掉该行，或改成明确的说明文字（不是交给模型的指令）。

### 60.6 教训

- 显示刷新必须设预算：25 fps 的"顺手动画"在 100 kHz I2C 上就是 55% 的总线占用。
- 可量化的中间指标（`wrong sequence` 条数、`flush/s`）比"听起来卡不卡"更容易定位，也更容易证明修复有效。
- 改 I2C 频率属于"一改就见效、风险低"的调优，应该优先于任何音频侧的重编码方案。

### 60.7 同步

`port/xiaozhi-companion-s3/` 已同步 `companion_s3.cc`(B43A9B4D)、`config.h`、`companion_strip.*`、`companion_motion.*`、`sdkconfig.defaults.companion`，与构建目录 SHA-256 前 8 位逐一核对一致。
