# 文档索引

先读哪一篇，取决于你要做什么。

| 你的目的 | 读这个 |
|---|---|
| 快速弄清项目现在做到哪、参数是多少、有哪些坑 | [../PROJECT_MEMORY.md](../PROJECT_MEMORY.md) |
| 改代码前了解分层、任务、DSP 前端与状态机 | [architecture.md](architecture.md) |
| 接线、选物料、排查供电问题 | [hardware.md](hardware.md) |
| 看云端三段怎么调、时延怎么分配、花多少钱 | [cloud-protocol.md](cloud-protocol.md) |
| 遇到具体故障（没有声音 / OLED 黑 / 灯带不亮 / 连不上网） | [troubleshooting.md](troubleshooting.md) |
| 看进度与后续计划 | [why-xiaozhi-feels-fluid.md](why-xiaozhi-feels-fluid.md) | 为什么小智的对话更顺：源码级对照与我们的差距 |
| [roadmap.md](roadmap.md) |
| 追某次实验的原始日志与结论 | [history/PROJECT_CONTEXT.md](history/PROJECT_CONTEXT.md) |
| 看 2026-11-13 的交接快照（历史） | [history/HANDOFF.md](history/HANDOFF.md) |
| 看旧版 README 的状态流水账（历史） | [history/README-legacy.md](history/README-legacy.md) |

## 插图

| 文件 | 说明 |
|---|---|
| [images/wiring.png](images/wiring.png) | 硬件接线总览（由 `tools/make_docs_images.py` 生成） |
| [images/state-machine.png](images/state-machine.png) | 会话状态机与表情联动 |
| [images/oled-preview.png](images/oled-preview.png) | OLED 四行布局预览（由 `tools/preview_font.py` 生成） |
| [images/face-states.png](images/face-states.png) | 表情屏 16 种状态预览（由 `tools/preview_face.py` 生成） |
| [images/face-gaze.png](images/face-gaze.png) | 瞳孔飘移范围九宫格（±5 px，由 `tools/preview_gaze.py` 生成） |

所有插图都由仓库内脚本生成，不含第三方版权素材；改动后重跑脚本即可更新。

## 维护规则

- 每次改动同步更新 `PROJECT_MEMORY.md`（§7 进度、§8 当前步骤、§9 待办、§10 问题表）。
- 新的技术结论追加到 `history/PROJECT_CONTEXT.md` 的新一节，写清证据路径。
- `docs/` 下的专题文档只写"当前有效"的内容，历史过程留给 history。
