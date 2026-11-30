# AGENTS.md — 协作约定（AI 代理 / 贡献者）

本文件是本仓库的"作业指导书"。任何代理或人在这里改动代码/文档前先读一遍，改动后按 §5 收尾。
更完整的项目状态与参数见 [PROJECT_MEMORY.md](PROJECT_MEMORY.md)。

## 1. 仓库基本事实

| 项 | 值 |
|---|---|
| 固件 | ESP-IDF **v5.2.3**，目标 `esp32s3`，入口 `main/main.c` |
| 板子 | ESP32-S3-N16RA8（16 MB flash / 8 MB PSRAM），串口 `COM25`（USB-Serial-JTAG） |
| 构建目录 | 开发机上是 `F:\espidf\companion-build-src`（与仓库同源，需要手动同步） |
| 真实凭证 | 只在本地 `sdkconfig` 与 `_work/secrets/`，两者都被 gitignore，**永远不要提交** |
| 分区 | `partitions.csv`：factory 3 MB（Wi-Fi + 字库后仍余约 57%） |

## 2. 构建与烧录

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
& "G:\Users\lzz\.espressif\python_env\idf5.2_py3.11_env\Scripts\python.exe" `
  "G:\Users\lzz\esp\v5.2.3\esp-idf\tools\idf.py" -p COM25 -b 460800 build flash
```

已知坑：必须用 `python_env\idf5.2_py3.11_env`（`tools\idf-python\3.11.2` 缺 `click`）；`sdkconfig` 不能带 BOM；改完仓库源码要同步到构建目录，否则烧的是旧代码。

## 3. 实机验证协议（必须遵守）

1. 先起监听脚本（如 `tools/serial_wav_listener.py`、`tools/cloud_log.py`），确认它打印 `LISTENER_READY`；
2. 在对话里**单独**发一句"监听已就绪，现在开始呼叫小诺同学"；
3. 用短窗口（≤180 s）+ 收工条件，及时读结果；
4. 没有 `WAKE`/WAV 的空监听只能记"无有效样本"，**不许写成通过**；
5. 结论必须区分：已验证 / 未验证 / 失败 / 无有效样本，并附证据（日志路径 + 关键行 + 时间戳）。

烧录、复位、开麦监听都属于"动硬件"，**未经用户明确确认不得执行**。

## 4. 代码约定

- 只改 `main/`、`components/`、`tools/`、`docs/`；`sdkconfig` 与 `_work/` 是本地态。
- 含中文的文件一律用 Python `io.open(..., encoding="utf-8")` 读写；**不要**用 PowerShell `Get-Content`/`Set-Content` 往返（会按 GBK 破坏 UTF-8）。
- C 代码保持 ESP-IDF 风格（4 空格缩进、`snake_case`、`ESP_LOGx` 打日志、错误用 `esp_err_t` 返回）。
- 新增可配置项放 `main/Kconfig.projbuild`，默认值不得包含真实凭证。
- 日志前缀统一 `TAG = "companion"`（模块内可用子前缀），关键路径要能靠日志复现时序。

## 5. 每次改动后必须做的事

1. 更新 [PROJECT_MEMORY.md](PROJECT_MEMORY.md)：§7 进度、§8 当前步骤、§9 待办、§10 问题表、顶部"最后更新"；
2. 细节证据追加到 [docs/history/PROJECT_CONTEXT.md](docs/history/PROJECT_CONTEXT.md)（新开一节）；
3. 必要时更新 `docs/` 下对应文档与本 README 的状态段；
4. `python tools/check_secrets.py --all` 必须 clean；
5. 提交并推送，推送后核对 `git ls-remote origin main` 与本地 HEAD 一致。

```powershell
python tools/check_secrets.py --all
git add -A
git -c user.name="yt-222" -c user.email="yt-222@users.noreply.github.com" commit -m "<type>: <summary>"
git push origin main
git ls-remote origin main   # 必须等于 git rev-parse HEAD
```

## 6. 硬件红线

- MAX98357A 的 VIN **必须独立 5V**（≥1 A，并 470 µF + 0.1 µF，与板子共地）；与板子共用 5V 会在大信号时跌落出"沙沙"声。
- WS2812B 数据必须进 **DIN**（不是 DO），否则整条不亮。
- OLED 与 INMP441 只用 3V3；舵机建议独立 5V，避免拉低总线导致复位。
- 改动引脚前先查 [docs/hardware.md](docs/hardware.md) 的占用表（35–37 是 PSRAM、39–42 是 JTAG）。
