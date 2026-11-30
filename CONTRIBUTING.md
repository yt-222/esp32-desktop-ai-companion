# 贡献指南

这是一个毕业设计项目，欢迎提 issue 讨论；如果只是想复刻，按下面步骤即可跑起来。

## 先读什么

1. [PROJECT_MEMORY.md](PROJECT_MEMORY.md) — 项目当前状态与参数
2. [AGENTS.md](AGENTS.md) — 构建环境、实机验证协议、提交规则（对人和 AI 同样适用）
3. [docs/architecture.md](docs/architecture.md) — 代码结构

## 本地跑起来

```powershell
git clone https://github.com/yt-222/esp32-desktop-ai-companion.git
cd esp32-desktop-ai-companion
idf.py set-target esp32s3
idf.py menuconfig       # Companion robot -> Wi-Fi / 云端凭证
idf.py -p COM25 build flash monitor
```

没有硬件也能验证一半：`tools/cloud_probe.py`、`tools/llm_probe.py` 可以只测云端三段是否可用（需要自己的 API Key）。

## 改代码

- 只动 `main/`、`components/`、`tools/`、`docs/`；`sdkconfig`、`_work/` 是本地状态，不进仓库。
- 格式：`clang-format -i main/*.c main/*.h`（配置见 `.clang-format`）。
- 中文文件请用 UTF-8 读写（Windows 上别用 PowerShell 的 `Get-Content`/`Set-Content` 往返）。
- 新增配置项放 `main/Kconfig.projbuild`；**默认值不允许出现真实 SSID、密码、API Key**。

## 提交

```
feat: 一句话说清新功能
fix: 修了什么现象、根因是什么
docs: 文档
chore: 构建/脚本
```

提交前必须：

```powershell
python tools/check_secrets.py --all     # 必须 clean
```

提交信息用中文或英文都可以，但请写清"现象 → 根因 → 做法"。

## 实机改动请附证据

涉及硬件的改动，PR/commit 里请附：串口关键日志（含时间戳）、采集文件路径、以及"已验证 / 未验证 / 无有效样本"的明确结论。空监听不算验证。
