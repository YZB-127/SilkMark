# SilkMark（Win11 满血版）版本代码演进与全量代码行数统计

> 统计基准版本：**`v5.3`**（2026-12-01）  
> 统计范围：`c:\Users\17821\Desktop\AGY\SilkMark（win11）`（排除 `build/` 编译中间产物）

---

## 一、当前代码规模总览（v5.3）

| 统计维度 | 数量 |
| --- | ---: |
| 源码与构建文件总数（`.cpp` / `.h` / `.hlsl` / `.rc` / `.bat`） | **37 个** |
| **总代码行数（含空行/注释）** | **19,225 行** |
| **有效非空行数** | **17,029 行** |
| 源码总字节数 | **800,261 B（781.5 KB）** |
| 项目文档（`README.md` + `CHANGELOG.md`） | **2 个 / 557 行（66.2 KB）** |
| 最终单文件可执行程序（`SilkMark.exe`） | **1,089.5 KB（1,115,648 B）** |

### 按文件类型分布

| 文件类型 | 文件数 | 总行数 | 占比 |
| --- | ---: | ---: | ---: |
| C++ 源文件（`.cpp`） | 17 | 16,407 | 85.34% |
| C++ 头文件（`.h`，含 `resource.h`） | 17 | 2,510 | 13.06% |
| HLSL 着色器（`.hlsl`） | 1 | 266 | 1.38% |
| 构建脚本（`.bat`） | 1 | 39 | 0.20% |
| 资源脚本（`.rc`） | 1 | 3 | 0.02% |
| **合计** | **37** | **19,225** | **100.00%** |

### 按功能模块分布

| 功能模块 | 文件数 | 总行数 | 非空行数 | 占比 |
| --- | ---: | ---: | ---: | ---: |
| 工作台 UI 与 GPU HLSL 液态玻璃引擎 | 7 | 6,857 | 6,092 | 35.67% |
| 截屏、贴图与 DeepSeek 流式翻译模块 | 10 | 4,257 | 3,759 | 22.14% |
| 屏幕演示（缩放 · 标注 · 聚光灯 · 按键 · Toast） | 8 | 3,712 | 3,242 | 19.31% |
| 智点 AI 自动化引擎（连点 · OCR · 工作流） | 6 | 2,671 | 2,402 | 13.89% |
| 核心调度、共享状态与主题配置 | 3 | 1,682 | 1,496 | 8.75% |
| 构建与资源脚本 | 3 | 46 | 38 | 0.24% |
| **合计** | **37** | **19,225** | **17,029** | **100.00%** |

---

## 二、全量源码文件行数明细（共 37 个文件）

### 1. 核心调度与配置（3 个文件，1,682 行）

| 文件路径 | 总行数 | 非空行数 | 体积 (KB) | 职责说明 |
| --- | ---: | ---: | ---: | --- |
| `src/main.cpp` | 1,037 | 930 | 39.5 | 入口、全局鼠标钩子 `WH_MOUSE_LL`、全局热键、托盘菜单与消息总控 |
| `src/app_state.h` | 494 | 430 | 22.9 | 跨线程共享原子状态、热键绑定打包、INI 读写与默认配置 |
| `src/theme.h` | 151 | 136 | 4.8 | 6 套全局主题调色板定义与颜色辅助函数 |

### 2. 屏幕演示模块（8 个文件，3,712 行）

| 文件路径 | 总行数 | 非空行数 | 体积 (KB) | 职责说明 |
| --- | ---: | ---: | ---: | --- |
| `src/overlay_engine.cpp` | 1,307 | 1,146 | 45.4 | D3D11/D2D/DComp 屏幕标注引擎、矢量画笔/PPT 橡皮擦光标与整笔擦除 |
| `src/overlay_engine.h` | 147 | 126 | 4.6 | `OverlayEngine` 接口、命令队列与笔画/光标状态定义 |
| `src/presenter_overlay.cpp` | 903 | 793 | 34.3 | 满帧 VSync D3D11 鼠标聚光灯 + KeyCast 按键回显浮层 |
| `src/presenter_overlay.h` | 115 | 95 | 3.7 | `SpotlightOverlay` 与 `KeycastOverlay` 接口定义 |
| `src/toast_overlay.cpp` | 633 | 561 | 25.5 | 右下角自绘毛玻璃 HUD 悬浮提示（多屏跟随、主题联动、零闲置重绘） |
| `src/toast_overlay.h` | 78 | 66 | 2.4 | `ToastOverlay` 接口定义 |
| `src/zoom_engine.cpp` | 473 | 410 | 18.9 | Magnification API + `DwmFlush()` 锁锚缩放、固定/移动双模式与 `ClipCursor` |
| `src/zoom_engine.h` | 56 | 45 | 1.6 | `ZoomEngine` 接口定义 |

### 3. 截屏、贴图与 DeepSeek 流式翻译模块（10 个文件，4,257 行）

| 文件路径 | 总行数 | 非空行数 | 体积 (KB) | 职责说明 |
| --- | ---: | ---: | ---: | --- |
| `src/translation_popup.cpp` | 1,266 | 1,130 | 49.9 | Direct2D 流式翻译弹窗、字号实时缩放、全主题同步与 `ShowPreview` |
| `src/translation_popup.h` | 159 | 139 | 4.7 | `TranslationPopup` 接口定义 |
| `src/capture_overlay.cpp` | 974 | 859 | 39.6 | `Alt+A` 预暗化双缓冲四合一截屏覆盖层（捕获/贴图/识字/翻译） |
| `src/capture_overlay.h` | 145 | 123 | 4.8 | `CaptureOverlay` 接口与裁剪载荷定义 |
| `src/deepseek_translator.cpp` | 648 | 581 | 24.2 | WinHTTP + WIC 内存 PNG 编码 + SSE 流式翻译客户端 |
| `src/deepseek_translator.h` | 74 | 60 | 2.7 | `DeepSeekTranslator` 接口定义 |
| `src/snap_config.cpp` | 484 | 436 | 19.6 | DeepSeek/OpenAI API 原生配置弹窗与 `deepseek.ini` 持久化 |
| `src/snap_config.h` | 44 | 32 | 1.6 | `DeepSeekConfig` 数据结构与接口声明 |
| `src/pin_overlay.cpp` | 410 | 356 | 13.3 | Snipaste 风格桌面置顶悬浮贴图（缩放/透明/右键 OCR） |
| `src/pin_overlay.h` | 53 | 43 | 1.6 | `PinManager` 接口定义 |

### 4. 智点 AI 自动化引擎（6 个文件，2,671 行）

| 文件路径 | 总行数 | 非空行数 | 体积 (KB) | 职责说明 |
| --- | ---: | ---: | ---: | --- |
| `src/ai_workflow.cpp` | 1,045 | 964 | 40.3 | 零依赖 JSON 解析、离线中文 NLP 规划器、LLM 调度与多步执行器 |
| `src/ai_workflow.h` | 91 | 74 | 2.6 | 工作流步骤与 `WorkflowExecutor` 定义 |
| `src/ocr_vision.cpp` | 707 | 639 | 25.2 | Windows WinRT 离线 OCR（常驻 ABI 缓存 + WIC 1.5× 超分 + 多屏捕获） |
| `src/ocr_vision.h` | 130 | 110 | 4.1 | `VisionEngine` 与识别框预览结构 |
| `src/smart_clicker.cpp` | 597 | 531 | 20.6 | `SendInput` 智能连点、截断正态拟人抖动与三重安全急停 |
| `src/smart_clicker.h` | 101 | 84 | 3.4 | `ClickerConfig` 与 `SmartClickerEngine` 定义 |

### 5. 工作台 UI 与 GPU HLSL 液态玻璃引擎（7 个文件，6,857 行）

| 文件路径 | 总行数 | 非空行数 | 体积 (KB) | 职责说明 |
| --- | ---: | ---: | ---: | --- |
| `src/workbench_window.cpp` | 3,315 | 2,948 | 159.9 | 2×6 部门主工作台、全屏/窗口 `DwmFlush` 动画、快捷键录制与外观工坊 |
| `src/workbench_window.h` | 496 | 460 | 18.5 | `WorkbenchWindow` 控件枚举、布局指标与类成员声明 |
| `src/workbench_clicker.cpp` | 1,301 | 1,169 | 65.5 | 智点 AI 五子页 UI（连点/找字/一句话脚本/互动靶场/运行日志） |
| `src/liquid_glass_renderer.cpp` | 861 | 754 | 32.8 | D3D11 + DXGI 翻转交换链 + 异步桌面采集与双轮高斯模糊渲染管线 |
| `src/liquid_glass_renderer.h` | 172 | 145 | 7.2 | `LiquidGlassRenderer` 接口与卡片描述符 |
| `src/workbench_presenter.cpp` | 446 | 389 | 23.0 | 屏幕演示页聚光灯/按键回显卡片 + 截屏与贴图中心页 UI |
| `src/shaders/liquid_glass.hlsl` | 266 | 227 | 11.2 | HLSL SM5.0 顶点、5-tap 双线性模糊与 SDF 斯涅尔折射色散着色器 |

### 6. 构建、资源与项目文档

| 文件路径 | 类型 | 总行数 | 非空行数 | 体积 (KB) | 说明 |
| --- | --- | ---: | ---: | ---: | --- |
| `build.bat` | 构建 | 39 | 33 | 1.6 | FXC 着色器预编译 + RC 资源编译 + MSVC `/O2 /GL /MT /W4 /LTCG` |
| `resources/resource.h` | 资源 | 4 | 3 | 0.1 | 应用图标资源 ID 定义 |
| `resources/silkmark.rc` | 资源 | 3 | 2 | 0.1 | 内嵌 7 档高清 `silkmark.ico` |
| `CHANGELOG.md` | 文档 | 506 | 400 | 60.1 | `v1.0` ~ `v5.3` 完整版本更新日志（不计入源码行数） |
| `README.md` | 文档 | 51 | 36 | 6.1 | 项目说明文档（不计入源码行数） |

---

## 三、所有版本更新代码增减演进（v1.0 → v5.3）

> **说明**：本项目目录未初始化 `.git` 仓库，因此 **`v1.0 ~ v5.2`** 无历史提交级精确 `git diff --stat` 行号存档；下表依据 `CHANGELOG.md` 完整记录逐版还原**模块/文件级新增、替换与删减明细**以及单文件 **`SilkMark.exe` 编译体积逐版净变化**（在 `/O2 /GL /LTCG /MT` 静态编译下直接反映功能与代码量演进）；**`v5.3`** 附带本次会话实测的**逐文件精确行级增减数据**。

### 1. 全版本演进总表（共 26 个版本）

| 版本 | 日期 | `SilkMark.exe` 体积 | 相对上版体积增减 | 核心代码与模块增减情况 |
| --- | --- | ---: | ---: | --- |
| **v1.0** | 2026-11-26 | `159.0 KB` | —（初版） | **新增核心 4 模块**：`main.cpp`、`app_state.h`、`zoom_engine.h/.cpp`、`overlay_engine.h/.cpp`、`build.bat`（三线程架构：鼠标钩子 + Magnification 缩放 + DComp 红线标注） |
| **v1.1** | 2026-11-26 | `169.0 KB` | `+10.0 KB` | **修改**：修复 `main.cpp` 侧键长按漏连线（移除 `GetAsyncKeyState` 误判）；重构 `zoom_engine.cpp` 为零滞后锁锚映射与 280ms 锚点防抖 |
| **v1.2** | 2026-11-26 | `177.0 KB` | `+8.0 KB` | **新增模块**：`toast_overlay.h/.cpp`（自绘 D2D 右下角悬浮提示）；**修改**：`zoom_engine.cpp` / `main.cpp` 新增固定/移动双模式切换 |
| **v1.3** | 2026-11-26 | `178.0 KB` | `+1.0 KB` | **修改**：`zoom_engine.cpp` / `main.cpp` 新增固定模式 `ClipCursor` 光标围栏与自愈保护；`toast_overlay.cpp` 预热 DWrite 字体管线 |
| **v1.4** | 2026-11-26 | `182.0 KB` | `+4.0 KB` | **重构**：全面重绘 `toast_overlay.cpp`（12 层柔光阴影、矢量挂锁/平移图标、三段缓动动画） |
| **v2.0** | 2026-11-26 | `261.0 KB` | **`+79.0 KB`** | **新增两大模块**：`workbench_window.h/.cpp`（原生 D2D 暗色工作台）、`screenshot_overlay.h/.cpp`（`Alt+A` 仅复制区域截屏）；`app_state.h` 新增 `config.ini` 持久化与 5 色板 |
| **v2.1** | 2026-11-26 | `261.5 KB` | `+0.5 KB` | **修改**：`overlay_engine.h/.cpp` 新增 `UndoLastStroke()`；`main.cpp` 新增后侧键智能撤回（无线条自动放行浏览器后退）；工作台联动分段切换 |
| **v2.2** | 2026-11-26 | `409.5 KB` | `+148.0 KB` | **新增资源**：`resources/silkmark.ico`（7 档分辨率）、`logo_128.png`、`silkmark.rc`、`resource.h`；工作台与托盘全链路接入内嵌品牌 LOGO（增量主要为高清图标资源） |
| **v2.3** | 2026-11-27 | `428.5 KB` | `+19.0 KB` | **修改**：`app_state.h` / `main.cpp` / `workbench_window.cpp` 新增「快捷键」第二标签页、7 项键鼠混合自定义录制引擎与系统热键冲突检测 |
| **v2.4** | 2026-11-27 | `448.0 KB` | `+19.5 KB` | **新增文件**：`theme.h`（6 套全局主题调色板）；**修改**：`workbench_window.cpp` / `toast_overlay.cpp` 新增「主题」第三标签页、DWM Acrylic 液态玻璃与 Toast 主题联动 |
| **v2.5** | 2026-11-27 | `474.0 KB` | `+26.0 KB` | **新增 GPU 引擎**：`liquid_glass_renderer.h/.cpp`、`shaders/liquid_glass.hlsl`（自研 D3D11 + HLSL SM5.0 真光学液态玻璃：双轮模糊、SDF 斯涅尔折射、RGB 色散与菲涅尔高光） |
| **v2.6** | 2026-11-27 | `478.0 KB` | `+4.0 KB` | **重构优化**：`liquid_glass_renderer.cpp` 新增全桌面预模糊缓存 + 异步采集线程 + UI 图层缓存（拖动降耗 250×）；`workbench_window.cpp` 改用无模态手动拖拽 |
| **v2.7** | 2026-11-27 | `479.0 KB` | `+1.0 KB` | **重构修复**：统一 6 套主题全走 DXGI Flip-Model SwapChain，新增 `DeactivateGlassMode` 热切换（换肤 1.5~3.9 ms） |
| **v2.8** | 2026-11-27 | `463.5 KB` | **`-15.5 KB`** | **大幅精简与优化**：`build.bat` 改用 `fxc /O3` 构建期预编译着色器（**移除** `d3dcompiler_47.dll` 依赖）；**删除**冗余 `ID2D1HwndRenderTarget` 与重复 `logo_128.png`；5-tap 模糊 + 解析 SDF 法线 + 单画刷复用 + 单次 `WriteFile` 保存配置 + 多色独立标注 |
| **v2.9** | 2026-11-27 | `465.5 KB` | `+2.0 KB` | **修改**：`screenshot_overlay.h/.cpp` 新增实时物理像素坐标 HUD 胶囊与屏幕边缘避让 |
| **v3.0** | 2026-11-27 | `477.5 KB` | `+12.0 KB` | **架构大改**：`workbench_window.h/.cpp` 升级为默认全屏工作台 + 左侧可扩展液态玻璃导航栏 + 垂直滚轮滚动引擎；`liquid_glass.hlsl` 卡片上限翻倍至 `cards[16]` |
| **v3.1** | 2026-11-27 | `481.0 KB` | `+3.5 KB` | **修改**：`workbench_window.cpp` 新增 190ms 全屏/窗口形变动画、任务栏原生最小化；**删减**底栏冗余「最小化到托盘」按钮 |
| **v3.2** | 2026-11-27 | `482.5 KB` | `+1.5 KB` | **重构**：动画改用 `DwmFlush()` 满帧 VSync + 零中途 `ResizeBuffers` 硬件拉伸形变；窗口样式解锁 Windows 11 DWM 原生最小化/还原动画 |
| **v3.3** | 2026-11-27 | `672.0 KB` | **`+189.5 KB`** | **重大融合（替换 + 新增 8 文件）**：**删除**旧版 `screenshot_overlay.h/.cpp`；**新增** `capture_overlay.h/.cpp`、`translation_popup.h/.cpp`、`deepseek_translator.h/.cpp`、`snap_config.h/.cpp`；工作台新增第 4 页「截屏翻译」 |
| **v3.4** | 2026-11-27 | `690.5 KB` | `+18.5 KB` | **修改**：`translation_popup.h/.cpp` / `snap_config.h/.cpp` 新增顶栏 `[A- \| 16 \| A+]` 实时字号调节、自适应窗口扩容与 `PopupFontSize` 持久化 |
| **v4.0** | 2026-11-29 | `965.0 KB` | **`+274.5 KB`** | **重大融合（新增 7 文件）**：原生 C++20 重构融合 SmartClicker AI，**新增** `smart_clicker.h/.cpp`、`ocr_vision.h/.cpp`、`ai_workflow.h/.cpp`、`workbench_clicker.cpp`；工作台新增第 5 页「智点 AI」（5 子页 + WinRT OCR + 离线 NLP） |
| **v4.1** | 2026-11-29 | `1,019.0 KB` | **`+54.0 KB`** | **新增 5 文件**：`pin_overlay.h/.cpp`（悬浮贴图）、`presenter_overlay.h/.cpp`（聚光灯 + KeyCast）、`workbench_presenter.cpp`；`capture_overlay.cpp` 升级四合一动作条（捕获/贴图/识字/翻译） |
| **v5.0** | 2026-11-30 | `1,034.5 KB` | `+15.5 KB` | **全面重组**：工作台重构为「核心能力 × 全局配置」2×6 部门架构（新增独立「AI 引擎」中心）；全软件 4 类悬浮组件全面接入全局主题联动 |
| **v5.1** | 2026-11-30 | `1,059.0 KB` | `+24.5 KB` | **增强**：`workbench_window.cpp` 打造 2×2 悬浮组件所见即所得实时预览工坊 + 独立皮肤混搭；`translation_popup.cpp` 新增零联网 `ShowPreview()` |
| **v5.2** | 2026-11-30 | `1,066.0 KB` | `+7.0 KB` | **深度重构与审计**：`presenter_overlay.cpp` 聚光灯重构为 D3D11 + DComp 满帧 VSync；`ocr_vision.cpp` 缓存 WinRT 引擎提速 11×；`capture_overlay.cpp` 预暗化双缓冲提速 4~6×；全库清理 `.detach()` 裸线程与重入/溢出缺陷 |
| **v5.3** | 2026-12-01 | `1,089.5 KB` | `+23.5 KB` | **屏幕标注交互重构**（精确行级 diff 见下方）：`overlay_engine.h/.cpp` 新增 D2D+WIC 矢量画笔/PPT 橡皮擦光标与整笔碰撞擦除；`main.cpp` / `app_state.h` / `workbench_window.cpp` 全面切换为点按切画笔/橡皮 + 键盘/鼠标自由录制 |

---

### 2. 最新版本 `v5.2 → v5.3` 精确逐文件代码增减明细

| 文件路径 | v5.2 行数 | v5.3 行数 | 新增 (+) | 删除 (-) | 净增减 | 变更摘要 |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| `src/overlay_engine.cpp` | 674 | 1,307 | +678 | -45 | **+633** | 新增 `CreateVectorCursor` / `BuildPenCursor` / `BuildEraserCursor`、AABB + 线段距离整笔擦除、`ApplyToolMode` 穿透切换与交互 `WndProc` |
| `src/main.cpp` | 972 | 1,037 | +124 | -59 | **+65** | 新增 `SetAnnotateTool` / `TriggerTogglePen` / `TriggerToggleEraser`、动态 `ESC` 退出热键、托盘菜单项与右键退出消息同步；移除旧长按画线/撤回逻辑 |
| `src/overlay_engine.h` | 119 | 147 | +31 | -3 | **+28** | 新增 `SetToolMode` 命令、笔画包围盒、光标句柄与本地绘制/擦除成员声明 |
| `src/app_state.h` | 477 | 494 | +27 | -10 | **+17** | 新增 `AnnotateTool`、`SLOT_ERASER_BTN`、`bindEraserBtn`、托盘/热键常量、`EraserBtn*` 配置持久化（兼容旧 `UndoStroke*`）与 `v5.3` 版本号 |
| `src/workbench_window.cpp` | 3,312 | 3,315 | +17 | -14 | **+3** | 屏幕标注卡改为「前画笔/后橡皮」分段与提示；快捷键页改为画笔/橡皮槽位并放开键盘录制限制 |
| **源码变更合计（5 文件）** | **5,554** | **6,300** | **+877** | **-131** | **+746** | **净增 +746 行源码** |
| `CHANGELOG.md`（文档） | 488 | 506 | +18 | -0 | +18 | 新增 `v5.3` 更新日志 |
| `README.md`（文档） | 51 | 51 | +3 | -3 | 0 | 同步 `v5.3` 标题、画笔/橡皮说明与成品体积 |
