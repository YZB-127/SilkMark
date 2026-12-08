# SilkMark 更新日志 (Changelog)

记录 SilkMark 每次功能新增、问题修复与性能优化详情。

---

## v5.4 — 2026-12-04

### 六大核心能力全量实装：画圈即问（原生 2D 数学公式引擎）/ 全局划词朗读 / 防共享隐身 / 激光笔与图形吸附 / 实时毛玻璃隐私打码块 / 任意窗口幽灵穿透
- **画圈即问（Circle to Ask，`Alt + Q`）+ 原生 Direct2D Markdown & 2D LaTeX 数学排版引擎 + 浮窗交互增强（[rich_math_renderer.h](src/rich_math_renderer.h) / [rich_math_renderer.cpp](src/rich_math_renderer.cpp) / [overlay_engine.cpp](src/overlay_engine.cpp) / [deepseek_translator.cpp](src/deepseek_translator.cpp) / [translation_popup.h](src/translation_popup.h) / [translation_popup.cpp](src/translation_popup.cpp) / [main.cpp](src/main.cpp)）**：
  - 使用屏幕画笔在屏幕上随手圈出任意代码报错、数学公式、外文段落、图表或界面区域后，按下 **`Alt + Q`**（或点击托盘「画圈即问」），覆盖层瞬时隐藏 `1 ms` 并通过 `DwmFlush()` 同步后截取干净无红线的包围盒区域，直接交给 DeepSeek 多模态流式引擎弹出「画圈即问」专属中文解答浮窗。
  - **纯原生 C++20 Direct2D + DirectWrite + Cambria Math 富文本与 2D 数学公式引擎（零 WebView2 / 零 JS 依赖）**：内置递归下降 LaTeX 解析器与 TeX 盒子模型，原生渲染 `#/##/###` 分节标题、加粗高亮、行内代码胶囊、序号步骤徽章、绿色高亮结论引用卡（`>`）、代码块（```` ``` ````）以及真正 2D 数学公式（斜体变量、真上下标 $e^{-t}$/$x_1(0)$、横线上下分式 `\frac`、大积分/求和上下限 `\int_0^t`/`\sum`、矢量根号 `\sqrt`、自动拉伸括号 `\left...\right` 与 `cases`/矩阵环境），通过 DirectWrite `IDWriteInlineObject` 与中文段落自然混排对齐基线。
  - **小窗实用工具全面升级**：新增 **8 向边缘拖拽缩放**（右下角微缩纹理提示）与顶栏一键 **`宽屏`** 切换；底栏升级为 **`复制文本`**（自动转美观 Unicode 纯文本）、**`复制 MD`**（保留原始 Markdown + `$LaTeX$` 直贴 Obsidian/Notion/Typora）、**`复制图`**、**`重截`**、**`深度详析`**（一键开启思考模式 + 教材/考研压轴级超全推导重算）与 **`重试`**；新增 `PgUp`/`PgDn`/`↑`/`↓`/`Home`/`End` 键盘滚动与 `Ctrl+Shift+C` 复制源码。
  - **金牌助教级 Prompt 重构**：强制要求 DeepSeek **先完整验算再下结论**（杜绝抢答自相矛盾）、严格按「核心判定依据 → 分步详细推导 → 最终结论与避坑点」结构化讲解，并强制输出标准 `$...$` / `$$...$$` LaTeX 公式（彻底告别 `e^(-t)`、`∫₀ᵗ` 等机器混排）。
- **防共享 / 防录屏隐身模式（Stealth Mode，`WDA_EXCLUDEFROMCAPTURE`）（[pin_overlay.h](src/pin_overlay.h) / [pin_overlay.cpp](src/pin_overlay.cpp) / [translation_popup.cpp](src/translation_popup.cpp) / [main.cpp](src/main.cpp)）**：
  - 为 **悬浮贴图（`PinManager`）** 与 **AI 翻译 / 画圈即问弹窗（`TranslationPopup`）** 原生接入 Windows `SetWindowDisplayAffinity(..., WDA_EXCLUDEFROMCAPTURE)` 硬件级隐身：本机肉眼清晰可见，而 OBS 录屏、腾讯会议 / Zoom / Teams 共享屏幕与系统截屏画面中完全隐身不穿帮。
  - 支持全局开关（工作台「截屏与贴图」页 / 托盘菜单）与单窗独立切换（翻译窗顶栏新增 **`隐身`** 按钮；贴图右键菜单新增 **`防录屏 / 防共享隐身 (S)`** 及 **`S`** 快捷键，开启时以青色高亮边框明确标识）。
- **激光笔残影（1.2s 霓虹渐隐）+ 手绘一笔成形图形吸附（[overlay_engine.h](src/overlay_engine.h) / [overlay_engine.cpp](src/overlay_engine.cpp)）**：
  - **激光笔模式**：开启后所画笔画呈现白炽高亮芯 + 扩散霓虹外晕效果，抬笔后在 `1.2 秒` 内以二次方曲线丝滑淡出消散；淡出完毕后自动销毁笔画、隐藏覆盖层并回归 `MsgWaitForMultipleObjects(..., INFINITE)` 零功耗休眠。
  - **手绘图形吸附（Smart Shape Snap）**：纯解析几何实时识别并自动规整三类高频演示图形——**直线拉直**（弦长比与垂直偏差判定）、**正圆 / 椭圆闭合**（中心与半轴标准差判定，近圆自动锁正圆）、**矩形规整**（四边贴合度与边命中判定）。
- **实时毛玻璃隐私打码块（`Ctrl + Shift + B`）（[glass_toys.h](src/glass_toys.h) / [glass_toys.cpp](src/glass_toys.cpp)）**：
  - 按 **`Ctrl + Shift + B`** 在光标旁生成可自由拖拽、8 向边缘缩放的实时隐私遮挡块——默认调用 Windows 11 `SetWindowCompositionAttribute(ACCENT_ENABLE_ACRYLICBLURBEHIND)` 由 DWM 硬件原生实时模糊底层动态窗口（`0.00 ms` CPU），支持**双击**或右键一键切换为**不透明防还原马赛克块**、右键关闭单个或全部；**刻意不设置 `WDA_EXCLUDEFROMCAPTURE`**，确保会议共享与 OBS 录屏完整遮挡敏感信息。
- **任意窗口幽灵穿透（Ghost Window Manager，`Ctrl + Shift + T`）（[glass_toys.h](src/glass_toys.h) / [glass_toys.cpp](src/glass_toys.cpp) / [main.cpp](src/main.cpp)）**：
  - 鼠标指向任意第三方顶层窗口按下 **`Ctrl + Shift + T`**，立即赋予其 `HWND_TOPMOST + WS_EX_LAYERED + WS_EX_TRANSPARENT`（半透明度支持 `25% ~ 85%` 自定义，默认 `55%`），鼠标点击直接穿透至底层窗口操作；对同一幽灵窗口再按 **`Ctrl + Shift + T`** 即可通过坐标命中表精确还原原始样式与 Z 序。
  - 内置托盘/工作台一键**「还原全部幽灵窗」**，并在程序正常退出与 `WM_ENDSESSION` 系统注销/关机时强制自动还原所有被幽灵化的第三方窗口，绝不留残影。
- **全局划词朗读（`Alt + R`）与双引擎原生语音合成（[tts_engine.h](src/tts_engine.h) / [tts_engine.cpp](src/tts_engine.cpp) / [main.cpp](src/main.cpp) / [translation_popup.cpp](src/translation_popup.cpp)）**：
  - **全局无损划词朗读（`Alt + R`）**：在浏览器、PDF、Word、VS Code、聊天窗等任意软件中鼠标选中文字后按 **`Alt + R`**，SilkMark 自动备份原剪贴板、抓取选中文本并立即无损还原原剪贴板，随即开口朗读；朗读中再按 **`Alt + R`** 即可在 `< 5 ms` 内立即静音打断；同步支持在翻译 / 画圈即问小窗顶栏点击 **`朗读` / `停止`** 一键朗读回答（自动清洗 Markdown 并将常见数学符号转口语读法）。
  - **100% 官方 Windows API 双引擎架构（零第三方 DLL、零临时文件）**：默认直调 Windows 11 官方 WinRT `Windows.Media.SpeechSynthesis.SpeechSynthesizer`（完整解锁系统 OneCore 多音色——瑶瑶 / 康康 / 慧慧 / Zira / Mark，并自动优先选用用户已安装的 Win11 官方自然语音包，中英文智能切换，SAPI5 兜底），内存直出 WAV 经 `waveOutWrite` 播放；同时原生支持在 `%APPDATA%\SilkMark\tts.ini` 配置任意官方 OpenAI 兼容 `POST /v1/audio/speech` 云端神经语音（经 Media Foundation 内存解码播放）。
- **工作台 UI 与系统配置全量同步（[app_state.h](src/app_state.h) / [workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp) / [workbench_presenter.cpp](src/workbench_presenter.cpp)）**：
  - **屏幕演示页**：屏幕标注卡新增 **`✦ 激光笔残影`** 与 **`◇ 图形吸附`** 快捷胶囊；底部新增第三行对称双卡——左卡 **「实时毛玻璃隐私打码块」**（生成/清除打码块），右卡 **「任意窗口幽灵穿透」**（不透明度滑条 + 一键还原全部幽灵窗）。
  - **截屏与贴图页**：新增 **`防共享 / 防录屏隐身`** 总开关，同步标注 **`Alt + Q · 画圈即问`**，并在第二行新增通栏 **「全局划词朗读（`Alt + R`）」** 配置卡（6 组音色胶囊 + `0.8× ~ 1.8×` 语速滑条 + 一键试听/停止）。
  - **快捷键与系统页**：全局扩展快捷键一览卡由 6 项扩展至 **10 项**（含 `Alt + R` 全局划词朗读）；所有新增偏好项完整持久化至 `config.ini`。

### 性能与验证指标
- 可执行文件体积：**`1,305.0 KB`**（`1,336,320` 字节，单文件静态编译 `/O2 /GL /LTCG /MT`，0 HLSL / C++ `/W4` 警告，零第三方 DLL 依赖）
- 实机 Win32 验证：原生 Direct2D Markdown & 2D LaTeX 数学排版引擎实图验收通过；WinRT 官方 OneCore 离线朗读实机合成中英文 WAV 验证通过（`Microsoft Yaoyao` `196 KB` / `Microsoft Zira` `123 KB`）；隐私打码块开启后 `Visible=True` 且 `WDA=0x0`（OBS / 录屏完整生效），关闭后 100% 销毁；激光笔笔画在 `1.2s` 淡出结束后自动隐藏覆盖层回归休眠；防录屏隐身开关持久化读写正常；后台静默 CPU **`0.00 ms`**，托盘退出 `ExitCode=0`。

---

## v5.3 — 2026-12-01

### 屏幕标注交互重构：PPT 风格「点按切画笔 / 整笔橡皮擦」与关联设置全面同步
- **告别反人类的「长按侧键画线」，全面升级为直观的点按切换工具流（[overlay_engine.h](src/overlay_engine.h) / [overlay_engine.cpp](src/overlay_engine.cpp) / [main.cpp](src/main.cpp)）**：
  - **画笔标注模式（默认点按前侧键 `XButton2`）**：按一下后光标即时变为 **Direct2D + WIC 原生渲染的 DPI 自适应矢量画笔**（笔环与笔尖圆点实时同步当前选中的 5 色墨水，带白底黑边高对比描边，亮/暗屏均清晰锐利），此时**长按鼠标左键**即可在任意屏幕画面平滑划线。
  - **PPT 风格整笔橡皮擦（默认点按后侧键 `XButton1`）**：按一下后光标即时变为 **倾斜粉白块状立体橡皮擦**，**点击或按住鼠标左键划过**即可整笔擦除触碰到的线条；底层采用 **AABB 包围盒快速裁剪 + 线段到线段精确距离**碰撞检测，高速横扫也不会漏擦。
  - **零污染光标接管与多入口秒退**：激活画笔/橡皮期间仅动态切换 DirectComposition 覆盖层的 `WS_EX_TRANSPARENT` 样式接管左键与 `WM_SETCURSOR`（绝不修改系统全局光标表，异常退出零残留）；再按当前热键、点击**鼠标右键**或按 **`Esc`**（仅在工具激活期动态注册，闲置 `0` 额外钩子）即可立即退出恢复正常鼠标，已画线条保持置顶穿透，所有线条被擦空或清空后自动隐藏窗口并回收显存；触发 `Alt + A` 截屏时自动退回穿透态以完整保留屏幕标注供截取。
- **全量关联设置、快捷键录制与托盘菜单同步升级（[app_state.h](src/app_state.h) / [workbench_window.cpp](src/workbench_window.cpp) / [main.cpp](src/main.cpp)）**：
  - **屏幕演示 → 屏幕标注卡**：底部分段切换升级为 **`前画笔 / 后橡皮` ↔ `后画笔 / 前橡皮`**，卡片徽章与底部操作提示同步更新。
  - **快捷键与系统页**：槽位更新为 **`切换画笔模式`** 与 **`切换橡皮擦模式`**，解除旧版画线热键「仅限鼠标侧键」限制——现两者均同时支持录制**鼠标侧键/中键**或**任意键盘组合键**；同步更新 `ESC` 全局急停说明，并在配置加载时自动向后兼容旧版 `UndoStroke*` 键值迁移至 `EraserBtn*`。
  - **系统托盘与提示联动**：托盘右键菜单新增**「画笔标注模式」**与**「橡皮擦模式」**勾选切换入口，切入/退出联动全局主题 Toast 反馈。

### 性能与验证指标
- 可执行文件体积：**`1,089.5 KB`**（单文件静态编译 `/O2 /GL /LTCG /MT`，0 HLSL / C++ `/W4` 警告，零第三方 DLL 依赖）
- 实机状态机与能耗验证：闲置静默 CPU **`0.00 ms`**（私有内存 **`8.70 MB`**）；画笔/橡皮激活态自动接管全屏命中测试（`HitOv=True`），画线退出后保持穿透显示，擦除全部笔画并退出后自动隐藏回收

---

## v5.2 — 2026-11-30

### 鼠标聚光灯满帧 VSync GPU 重构 & 全代码库深度审计优化
- **修复「鼠标聚光灯」帧率偏低问题，重构为 Direct3D 11 + Direct2D + DirectComposition 硬件 VSync 管线（[presenter_overlay.h](src/presenter_overlay.h) / [presenter_overlay.cpp](src/presenter_overlay.cpp) / [main.cpp](src/main.cpp)）**：
  - **原卡顿根因**：① 旧版使用 `SetTimer(..., 16)`，受 Windows 默认 `15.625 ms` 时钟片取整限制，实际帧率仅 **~32 FPS**；② 每帧调用 `UpdateLayeredWindow` 将整张全屏 CPU GDI 位图（1080p ~`8.3 MB`、4K ~`33.2 MB`）通过内核拷贝上传至 DWM，单帧阻塞高达 `8 ~ 22 ms`；③ CPU 标量 `sqrt` 逐像素渲染且参数脏检测漏判主题环颜色变更。
  - **全新满帧架构**：
    - 采用 `WS_EX_NOREDIRECTIONBITMAP` + `SwapChainForComposition`（`DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL` + `IDXGIDevice1::SetMaximumFrameLatency(1)`）+ `DirectComposition`，彻底消除 GDI 重定向与大内存上传。
    - 由 `LowLevelMouseProc`（`WM_MOUSEMOVE`）直接事件唤醒专属渲染线程（响应延迟 `< 1 μs`），利用 `D2D1_PRIMITIVE_BLEND_COPY` + 缓存式 `ID2D1RadialGradientBrush` **单次 GPU 椭圆绘制**完成镂空光圈、发光主题环与羽化过渡，由硬件 `Present(1, 0)` 原生跑满 **60 / 120 / 144 / 165 / 240 Hz** 刷新率（实测连续 100 次移动渲染进程总 CPU 占用 **`0.00 ms`**）。
    - **静止即休眠、关闭即零显存**：鼠标停下瞬间立即退回 `MsgWaitForMultipleObjects(..., INFINITE)`（聚光灯常开静止态实测 CPU **`0.00 ms`**）；关闭聚光灯时工作线程立即退出并 100% 释放全部 D3D11/DXGI/DComp 显存资源，同时原生支持 `WM_DISPLAYCHANGE` 多屏分辨率热切换。
- **全代码库遍历审计：修复潜在缺陷与多模块深度提速**：
  - **工作台异步线程生命周期与并发安全修复（[workbench_window.h](src/workbench_window.h) / [workbench_clicker.cpp](src/workbench_clicker.cpp) / [main.cpp](src/main.cpp)）**：将 `RunSingleOcrPreviewAsync`、`GenerateWorkflowAsync` 与全局离线识字中的 `.detach()` 裸线程全部升级为受控可 `join()` 线程，并将并发状态位升级为 `std::atomic<bool>`，彻底消除在 OCR 扫描或 LLM 网络请求进行中退出软件可能触发的悬空指针（Use-After-Free）与数据竞争；修正 `main.cpp` 启动时 `syncGlobalOverlayThemes()` 早于聚光灯/按键回显实例化的顺序问题。
  - **按键回显（KeyCast）多屏 DPI、零分配缓存与临时资源回收（[presenter_overlay.h](src/presenter_overlay.h) / [presenter_overlay.cpp](src/presenter_overlay.cpp)）**：修复跨不同缩放比显示器时仍沿用主屏 DPI 导致字体失配的问题；在 `KeyPill` 中缓存 `IDWriteTextLayout` 宽度结果（动画期间每帧 **0 次 COM 分配**）；定时器由 `16 ms` 优化至 `10 ms`（避免系统取整掉至 32 FPS）；未开启全局回显时点击「试弹按键」淡出后自动彻底销毁临时窗口与 GDI 缓冲。
  - **离线 OCR 引擎常驻缓存与多显示器支持（[ocr_vision.h](src/ocr_vision.h) / [ocr_vision.cpp](src/ocr_vision.cpp)）**：在 `VisionEngine` 内缓存 WinRT `OcrEngine` ABI 实例（析构时确定性释放），避免每次扫描重复加载语言模型（连续识别开销由 `18.4 ms` 降至 **`1.6 ms`**，提速 **11×**）；截屏升级为自动捕获鼠标所在活动显示器（完整支持副屏视觉找字）。
  - **极速截屏覆盖层预暗化双缓冲加速（[capture_overlay.h](src/capture_overlay.h) / [capture_overlay.cpp](src/capture_overlay.cpp)）**：`Alt + A` 启动时一次性以 32 位位运算预生成暗化桌面缓冲 `dimBmp_`，框选拖拽与光标移动期间以纯 `BitBlt` 取代全屏 Direct2D 软件半透明混合，2K/4K 拖拽重绘提速 **4× ~ 6×**。
  - **贴图菜单重入防护与模态框 `WM_QUIT` 透传（[pin_overlay.cpp](src/pin_overlay.cpp) / [smart_clicker.cpp](src/smart_clicker.cpp) / [snap_config.cpp](src/snap_config.cpp) / [ai_workflow.cpp](src/ai_workflow.cpp)）**：`PinManager` 右键菜单返回后校验贴图存活状态（防止外部一键清空贴图引发悬空访问），100% 原尺寸贴图改用 `COLORONCOLOR` 直拷加速；修复两处模态输入窗吞掉 `WM_QUIT` 的问题，并为自然语言坐标解析补齐超长整数溢出保护。

### 性能与验证指标
- 可执行文件体积：**`1,066.0 KB`**（`1,091,584` 字节，单文件静态编译 `/O2 /GL /LTCG /MT`，0 HLSL / C++ `/W4` 警告，`dumpbin /dependents` 确认 100% 仅依赖 Windows 内置系统 DLL）
- 基准实测：鼠标聚光灯连续 100 次移动 + 实时换肤总 CPU **`0.00 ms`**，常开静止 2 秒 CPU **`0.00 ms`**，关闭后窗口与 GPU 资源 100% 销毁；WinRT OCR 缓存二次调用仅 **`1.6 ms`**

---

## v5.1 — 2026-11-30

### 「外观与皮肤」升级为悬浮组件实时可视化预览工坊 & 独立皮肤定制
- **彻底取代纯开关列表，打造 2×2「悬浮组件独立皮肤与实时预览」可视化画布（[workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp) / [workbench_presenter.cpp](src/workbench_presenter.cpp)）**：
  - 在「外观与皮肤」页 6 套全局主题下方新增 4 张所见即所得（WYSIWYG）悬浮组件预览卡，每张卡片内置微缩桌面场景并随皮肤毫秒级动态重绘：
    1. **AI 翻译弹窗**：完整还原顶栏状态点、模型标签、`A- 16 A+` 字号控件、置顶徽章、中英译文及三键底栏与 DWM 发光边框；点击右上角 **`实景预览`** 可直接在桌面上弹出零联网交互式真实预览窗（支持实时换肤与 `A-/A+` 调字号）。
    2. **右下角 Toast 提示**：模拟桌面任务栏与右下角浮窗卡片，真实呈现渐变背景、环境光晕、图标徽章及静音隐藏状态；右上角提供 **`试弹提示`** 实景触发，分区顶栏保留右下角 Toast 总开关。
    3. **截屏条与悬浮贴图**：同屏实时预览选区框（含 `860 × 520` 尺寸标、四角锚点与 `[捕获] [贴图] [识字] [翻译]` 四色浮动操作条）以及 Snipaste 风格 `置顶贴图` 发光边框；支持 **`体验截屏`** 一键启动。
    4. **聚光灯与按键回显**：同屏实时呈现压暗背景、主题色发光光圈、矢量箭头光标与悬浮磨砂 `Ctrl + Shift + K` 键帽胶囊；支持 **`试弹按键`** 实景试弹。
- **全组件支持独立皮肤混搭与实时生效（[app_state.h](src/app_state.h) / [translation_popup.h](src/translation_popup.h) / [translation_popup.cpp](src/translation_popup.cpp) / [toast_overlay.cpp](src/toast_overlay.cpp) / [presenter_overlay.cpp](src/presenter_overlay.cpp) / [main.cpp](src/main.cpp)）**：
  - 每张预览卡底部均配备 **`[跟随全局]`** 胶囊 + **6 枚双色主题圆点**，支持为 `AI 翻译弹窗`、`右下角 Toast`、`截屏条与贴图`、`聚光灯与按键回显` 分别指定独立皮肤（如深色工作台搭配浅色冰川翻译窗），配置自动持久化至 `config.ini`（`ToastThemeIndex` / `PopupThemeIndex` / `CaptureThemeIndex` / `PresenterThemeIndex`）。
  - `TranslationPopup` 新增零联网、零定时器 `ShowPreview()` 交互式实景预览模式（静态展示 `0% CPU`）。

### 性能与验证指标
- 可执行文件体积：**`1,059.0 KB`**（`1,084,416` 字节，单文件静态编译 `/O2 /GL /LTCG /MT`，0 HLSL / C++ `/W4` 警告，`dumpbin /dependents` 确认 100% 仅依赖 Windows 内置系统 DLL）
- 视觉验收：Page 4 混合独立皮肤（星云霓虹工作台 + 冰川翻译窗 + 星云 Toast + 翠影截屏贴图 + 晨雾聚光灯/键帽）、全浅色主题及真实 `TranslationPopup::ShowPreview` 冰川/星云双主题截图 **100% 人工核验通过**

---

## v5.0 — 2026-11-30

### 工作台信息架构全面大修 & 全组件全局换肤联动
- **彻底重构左侧导航为「核心能力 + 全局配置」两大分组、6 大高内聚部门（[workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp) / [workbench_presenter.cpp](src/workbench_presenter.cpp) / [workbench_clicker.cpp](src/workbench_clicker.cpp)）**：
  - **第一组「核心能力」**：
    1. **`屏幕演示`（Page 0）**：将原本割裂的「常规设置」与「演示增强」合二为一——上排为**丝滑缩放** + **屏幕标注**（顶栏自带快捷 `重置缩放` / `清除线条`），下排为**鼠标聚光灯（Spotlight）** + **按键实时回显（KeyCast）**，成为一站式演示与录屏讲解工具箱。
    2. **`截屏与贴图`（Page 1）**：专注截屏工作流本身——左侧提供四合一操作速查（`C/Enter` 捕获、`P` 悬浮贴图、`O` WinRT 离线识字、`T` AI 翻译）及桌面活跃贴图计数与一键关闭全部贴图；右侧新增**翻译小窗默认正文字号滑块（`12 ~ 28 px`）**（与小窗顶栏 `A-/A+` 双向同步至 `deepseek.ini`）、共享 AI 引擎实时状态摘要及快捷跳转入口。
    3. **`智点 AI`（Page 2）**：保留 5 分段子页（`智能连点` / `视觉找字` / `一句话脚本` / `互动靶场` / `运行日志`），「一句话脚本」内的 `⚙ API 设置` 按钮现直接跳转至统一「AI 引擎」中心。
  - **第二组「全局配置」**：
    4. **`AI 引擎`（Page 3 — 全新独立中心）**：彻底解决原「截屏翻译」与「智点 AI」共用 DeepSeek API Key 却只能钻进截屏页配置的痛点；左侧集中管理 DeepSeek / OpenAI 兼容 API Key、Base URL、默认模型与深度思考开关；右侧以服务卡片直观展示全部接入模块（**截屏 AI 流式翻译**、**智点 AI 一句话脚本**、**Windows 原生离线识字 OCR**）及双向快捷跳转。
    5. **`外观与皮肤`（Page 4 — 全组件全局换肤中心）**：保留 6 套精选主题（全部统一走 DXGI Flip-Model SwapChain + 预编译 HLSL 液态玻璃管线），底部升级为 2×2 **`全组件外观与提示联动`** Bento 控制卡，支持细粒度独立控制：Toast 同步、AI 翻译弹窗同步、截屏操作条 / 贴图 / 聚光灯 / 按键回显同步，以及右下角 Toast 总开关；侧边栏底部「全局状态」卡同步展示 AI 引擎就绪状态与 `0% CPU` 守护状态。
    6. **`快捷键与系统`（Page 5 — 全量热键与后台中心）**：将原本分散在各处的快捷键与后台行为全部收口——卡片 1 为 7 项可自定义录制热键，卡片 2 新增 **`扩展模块全局热键一览`**（集中呈现 `F6` / `F7` / `Ctrl+Shift+L` / `Ctrl+Shift+K` / `ESC` / `F11`），卡片 3 新增 **`系统与后台行为`**（开机自动静默启动至托盘 + 工作台默认全屏展开切换）。
- **全软件悬浮弹窗与演示浮层全面接入全局主题联动（[app_state.h](src/app_state.h) / [translation_popup.h](src/translation_popup.h) / [translation_popup.cpp](src/translation_popup.cpp) / [capture_overlay.h](src/capture_overlay.h) / [capture_overlay.cpp](src/capture_overlay.cpp) / [pin_overlay.h](src/pin_overlay.h) / [pin_overlay.cpp](src/pin_overlay.cpp) / [presenter_overlay.cpp](src/presenter_overlay.cpp) / [main.cpp](src/main.cpp)）**：
  - **AI 翻译小窗（`TranslationPopup`）**：新增 `SetThemeIndex(int)` 实时换肤接口与全 6 套深/浅色自适应配色表（顶栏、模型胶囊、字号控件、正文与底栏按钮以及 DWM 窗口边框色实时联动），切换工作台皮肤时已打开的翻译小窗毫秒级同步换肤。
  - **四合一截屏覆盖层（`CaptureOverlay`）**：选区边框、拖拽角点与 4 键动作胶囊栏全面适配深/浅色全局主题强调色。
  - **桌面悬浮贴图（`PinManager`）**：新增 `SetBorderAccent(uint32_t)`，实时刷新当前与后续所有桌面贴图的 `DWMWA_BORDER_COLOR` 与 1px 发光边框。
  - **鼠标聚光灯与按键实时回显（`SpotlightOverlay` / `KeycastOverlay`）**：全面遵循 `OverlaySyncTheme` 开关，实时同步工作台当前主题的高亮环、背景调性与键帽胶囊色系。
  - 新增 `PopupSyncTheme` 与 `OverlaySyncTheme` 持久化配置项至 `config.ini`。

### 性能与验证指标
- 可执行文件体积：**`1,034.5 KB`**（`1,059,328` 字节，单文件静态编译 `/O2 /GL /LTCG /MT`，0 HLSL / C++ `/W4` 警告，`dumpbin /dependents` 验证 100% 仅依赖 Windows 内置系统 DLL）
- 重组后全部 6 个部门页面 + 全 6 套主题（6/6 独立校验）及 `TranslationPopup` 深/浅双主题像素截图验收：**100% 通过**（零重叠、零截断）
- 实机运行时校验：冷启动托盘静默内存 **`8.05 MB`**、3 秒 CPU **`0.00 ms (0%)`**；打开工作台→关闭隐藏至托盘立即释放 ~`39 MB` GPU 显存与缓冲区资源，正常退出码 **`0`**

---

## v4.1 — 2026-11-29

### 新增两大高频效率模块：截屏贴图 & 离线识字 + 演示聚光灯 & 按键回显
- **截屏引擎全面升级为四合一悬浮动作条（[capture_overlay.h](src/capture_overlay.h) / [capture_overlay.cpp](src/capture_overlay.cpp) / [pin_overlay.h](src/pin_overlay.h) / [pin_overlay.cpp](src/pin_overlay.cpp)）**：
  - 框选松手后在光标右上角弹出 **`[捕获] [贴图] [识字] [翻译]`** 四枚彩色矢量动作胶囊（对应快捷键 `C/Enter`、`P`、`O`、`T`）：
    - **📌 悬浮贴图（Snipaste 风格 `PinManager`）**：将截屏变为可置顶拖拽的圆角悬浮图（最多同时 24 张），支持**滚轮 `25% ~ 400%` 缩放**、**`Ctrl/Shift + 滚轮` 调透明度（`25% ~ 100%`）**、**双击 / 中键 / `Esc` 关闭**，以及右键菜单（复制图片、对贴图直接**离线 OCR 识字**、重置 100%、不透明度档位、关闭全部）；贴图态零定时器、严格 `0% CPU`。
    - **🔍 离线 OCR 一键识字（`O`）**：直接复用 Windows 10/11 内置 WinRT 离线中英文 OCR 引擎（零网络、零 API 额度），后台线程识别并自动将提取文本写入剪贴板，同步弹出主题联动 `ToastOverlay` 提示识别字数与耗时。
- **录屏与演示套件：鼠标聚光灯 + 按键实时回显（[presenter_overlay.h](src/presenter_overlay.h) / [presenter_overlay.cpp](src/presenter_overlay.cpp)）**：
  - **鼠标聚光灯（Spotlight，`Ctrl + Shift + L`）**：全虚拟桌面鼠标穿透分层遮罩，采用**差分脏矩形径向光圈渲染**（仅刷新旧/新光圈局部区域，光标静止零重绘），支持实时调节光圈半径（`80 ~ 320 px`）与背景暗度（`35% ~ 85%`），关闭即销毁窗口并释放全部内存（`0% CPU`）。
  - **按键实时回显（KeyCast，`Ctrl + Shift + K`）**：仅在开启时动态安装 `WH_KEYBOARD_LL`（关闭立即卸载，零钩子 `0% CPU`），采用主题联动 Direct2D 磨砂键帽胶囊展示组合键与功能键，内置连按自动合并（如 `Backspace ×3`）、**隐私保护开关（仅显示组合键与功能键，隐藏普通打字）**以及底部居左/居中/居右 3 档定位；胶囊淡出后自动停止渲染定时器保持 `0% CPU`。
- **工作台新增第 6 个侧边栏模块「演示增强」（[workbench_presenter.cpp](src/workbench_presenter.cpp) / [workbench_window.cpp](src/workbench_window.cpp) / [main.cpp](src/main.cpp) / [toast_overlay.cpp](src/toast_overlay.cpp)）**：
  - 左侧液态玻璃导航栏新增洋红色项 **`演示增强 · 聚光灯 · 按键回显 · 贴图`**，提供聚光灯开关/半径/暗度、KeyCast 开关/隐私过滤/位置/一键预览测试、桌面活跃贴图计数与一键清空全部贴图；系统托盘右键菜单同步新增聚光灯、按键回显勾选开关与关闭全部贴图入口；全部参数自动持久化至 `config.ini`。

### 性能与验证指标
- 可执行文件体积：**`1,019.0 KB`（`0.995 MiB`，仍不足 1 MiB）**，0 警告编译，`dumpbin /dependents` 确认 100% 仅依赖 Windows 内置系统 DLL
- 第 6 页「演示增强」全屏 `1920×1032` 全部 6 套主题像素回读校验：**6/6 100% 通过**（深/浅液态玻璃截图均无错位）
- 实机运行时校验：聚光灯与按键回显动态启停均准确创建与彻底销毁窗口，关闭后 3 秒静默 CPU 保持 **`0.00 ms (0%)`**，正常退出码 **`0`**

---

## v4.0 — 2026-11-29

### 重大功能整合：原生 C++20 彻底重构并融合 SmartClicker AI（智点）
- **零外部依赖原生 C++20 引擎重构（取代原 Python + OpenCV + RapidOCR + ONNXRuntime + CustomTkinter 技术栈）**：
  - **智能连点与拟人化引擎（[smart_clicker.h](src/smart_clicker.h) / [smart_clicker.cpp](src/smart_clicker.cpp)）**：基于 Win32 `SendInput` 实现跟随鼠标 / 固定坐标（`F7` 全局一键拾取）、左/右键、单/双击、可调间隔（`25 ~ 1500 ms`）与次数上限；内置**截断正态分布（Gaussian）时间波动与坐标微抖动**算法及实时滑动窗口 CPS 统计；配备**三重安全防护**（`ESC` 全链路急停、左上角甩鼠标 Fail-Safe 急停、前台窗口锁定防误触）。
  - **原生 Windows WinRT 离线 OCR 视觉找字引擎（[ocr_vision.h](src/ocr_vision.h) / [ocr_vision.cpp](src/ocr_vision.cpp)）**：直接调用 Windows 10/11 系统内置 `Windows.Media.Ocr.OcrEngine`（优先 `zh-Hans-CN` 简体中文并兼容英文）+ Win32 GDI 高速截屏，彻底摆脱 Python/ONNX/OpenCV 数百 MB 依赖；内置 **WIC `Cubic` 1.5× SIMD 智能超分**（显著提升 1080p/2K 小号中文 UI 识别率）与**词级子串精确定位算法**（自动消除中文 WinRT OCR 词间空格，仅合并命中关键词对应词框的精确中心点），支持多关键词监控、停止词自动终止以及 Direct2D 实时绿框/橙框+靶心预览。
  - **AI 一句话自动化流程规划与执行器（[ai_workflow.h](src/ai_workflow.h) / [ai_workflow.cpp](src/ai_workflow.cpp)）**：内置零依赖 UTF-8 JSON 解析/序列化器与**离线中文自然语言解析器**（支持重复轮数、间隔秒/毫秒、停止词、引号目标文字、坐标 `(x, y)`、每秒点击频次、右键/双击等语法），同时无缝复用 SilkMark 已配置的 DeepSeek / OpenAI 兼容 API（纯 WinHTTP 请求，未配置 Key 或网络异常时自动无感降级离线解析）；支持 JSON 脚本弹窗编辑与多步顺序执行（`wait` / `click_text` / `click_pos` / `click_here`）。
- **工作台新增第 5 个侧边栏模块「智点 AI」（[workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp) / [workbench_clicker.cpp](src/workbench_clicker.cpp) / [main.cpp](src/main.cpp)）**：
  - 左侧可扩展液态玻璃导航栏新增青色模块 **`智点 AI · 连点 · 找字 · 流程脚本`**，全部 6 套主题严格统一走现有 DXGI Flip-Model SwapChain + HLSL 液态玻璃管线；系统托盘右键菜单同步新增快捷入口，注册全局热键 **`F6`**（启停智能连点）与 **`F7`**（拾取物理坐标，录制快捷键时自动挂起防冲突）。
  - 模块内设 5 个分段子页：**`智能连点`**、**`视觉找字`**、**`一句话脚本`**、**`互动靶场`**（内置拟人化落点散射热力靶心 + 每次点击随机瞬移的「点我领取」高对比度 AI 追字移动靶）与 **`运行日志`**（时间戳日志查看 + 原生 `GetSaveFileNameW` 一键导出 UTF-8 `.txt` 实践证据）。

### 性能与验证指标
- 可执行文件体积：**`965.0 KB`**（`< 1 MB` 单文件静态编译 `/O2 /GL /LTCG /MT`，`dumpbin /dependents` 验证 100% 仅依赖 Windows 内置系统 DLL，零 Python / ONNX / OpenCV / `d3dcompiler_47.dll` 与任何第三方运行库）
- 第 5 页「智点 AI」全部 6 套全屏 `1920×1032` 主题像素回读校验：**6/6 100% 通过**；离线中文 NLP + JSON 往返 **3/3 通过**；Windows WinRT 离线 OCR 实测 **`170.7 ms`** 识别全屏 29 行文字并精准定位互动靶场「点我领取」按钮中心 `(1407, 468)`
- 实机运行时校验：冷启动托盘静默内存 **`7.95 MB`**、3 秒 CPU **`0.00 ms (0%)`**，关闭工作台隐藏至托盘后 GPU 资源完全释放、私有内存迅速回落至 **`16.47 MB`**，正常退出码 **`0`**

---

## v3.4 — 2026-11-27

### 翻译小窗阅读体验升级
- **翻译小窗顶栏新增实时字号调节胶囊（[translation_popup.h](src/translation_popup.h) / [translation_popup.cpp](src/translation_popup.cpp) / [snap_config.h](src/snap_config.h) / [snap_config.cpp](src/snap_config.cpp)）**：
  - 译文默认字号由 `14.5` 提升至更易读的 **`16`**（行距同步优化至 `1.42x`），并将弹窗默认宽度放宽至 `516 DIP`，阅读观感更舒展。
  - 在小窗顶栏「置顶」按钮左侧新增一体式分段字号控件 **`[ A- | 16 | A+ ]`**（范围 **`12 ~ 28`**，步进 `1`），点击 `A-` / `A+` 即时缩放正文字号，点击中间字号数字一键还原默认 `16`；同时支持 **`Ctrl + 鼠标滚轮`** 与 **`Ctrl + + / - / 0`** 快捷缩放。
  - **智能自适应窗口尺寸与防越界**：增大字号时，弹窗宽度（`492 ~ 680 DIP`，不超过屏幕工作区 85%）与高度自动联动扩容并保持相对滚动位置，同时双向贴边防溢出屏幕。
  - **字号持久化**：调节后自动写入 `%APPDATA%\SilkMark\deepseek.ini` 的 `PopupFontSize`，下次翻译直接沿用；同步修复工作台切换「深度思考模式」时重载配置避免覆盖已调字号（[workbench_window.cpp](src/workbench_window.cpp)），并补齐翻译窗 `WM_MOUSELEAVE` 悬停自动清除。

### 性能指标
- 可执行文件体积：**`690.5 KB`**（静态链接单文件，零外部依赖）

---

## v3.3 — 2026-11-27

### 重大功能整合：无缝融合 SilkSnap 二段截屏与 DeepSeek 流式英语学习翻译
- **完整整合 SilkSnap 四大核心原生模块（[capture_overlay.h](src/capture_overlay.h) / [capture_overlay.cpp](src/capture_overlay.cpp) / [translation_popup.h](src/translation_popup.h) / [translation_popup.cpp](src/translation_popup.cpp) / [deepseek_translator.h](src/deepseek_translator.h) / [deepseek_translator.cpp](src/deepseek_translator.cpp) / [snap_config.h](src/snap_config.h) / [snap_config.cpp](src/snap_config.cpp)）**：
  - **二段极速截屏引擎（取代旧版 `screenshot_overlay`）**：按截屏快捷键（默认 `Alt + A`）单次整屏拷贝冻结画面（支持连同红线标注一并截取），实时跟随显示等宽物理像素坐标（`X / Y`）与选区尺寸（`W × H`）；左键框选松手后保留选区并在光标右上角弹出悬浮 **`[捕获]` / `[翻译]`** 操作条，支持框内拖动微调位置、框外直接重画、`Enter / C` 一键捕获（仅复制 `CF_DIB` 到剪贴板不落盘，并联动 SilkMark 主题同步悬浮提示 `ToastOverlay`）、`T` 一键翻译以及右上角 `⚙ API设置` 快捷入口。
  - **DeepSeek-V4.1-Flash-1017 英语学习流式翻译弹窗**：点击 `[翻译]` 或按 `T` 立即释放全屏截图缓存并弹出轻量级 Direct2D 软件 DC 流式译文窗（零 D3D11 显存常驻），纯 WinHTTP + WIC 内存 PNG 编码 + SSE 流式输出（零 libcurl / OpenSSL / Python / WebView2 依赖），提供地道的中文翻译、核心词汇/词组解析与语境语法点拨；支持窗口置顶、顶栏拖拽、滚轮阅读、一键复制译文 / 截屏位图、重新截屏、失败重试及内联 API 配置。
  - **统一配置与自动迁移**：DeepSeek 配置统一保存至 `%APPDATA%\SilkMark\deepseek.ini`（保留同目录便携 `silksnap.ini` 优先），首次启动自动向下兼容读取已有 `%APPDATA%\SilkSnap\config.ini` 与 `DEEPSEEK_API_KEY` 环境变量，零重复配置。
  - **放大态光标限域与托盘集成（[main.cpp](src/main.cpp) / [app_state.h](src/app_state.h)）**：截屏启动自动释放固定模式 `ClipCursor` 并在捕获/翻译/取消结束后经 `WM_APP_CAPTURE_ENDED` 精准恢复；系统托盘右键菜单新增「`DeepSeek 翻译 API 设置...`」快捷项。
- **工作台新增第 4 个侧边栏模块「截屏翻译」（[workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp)）**：
  - 左侧可扩展液态玻璃导航栏新增琥珀色主题项 **`截屏翻译 · 捕获 · DeepSeek 翻译`**，全部 6 套主题严格统一走现有 DXGI Flip-Model SwapChain + HLSL 液态玻璃管线。
  - 左侧 Bento 卡片实时展示 DeepSeek API 配置状态徽章（`已配置` / `未配置`）、脱敏 API Key、Base URL、当前模型名称，支持直接切换「`开启深度思考模式`」并一键打开原生设置弹窗；右侧 Bento 卡片提供二段截屏与翻译操作键帽速查、`立即截屏 / 翻译` 及 `修改截屏快捷键 →` 跳转入口。

### 性能与验证指标
- 可执行文件体积：**`672.0 KB`**（`688,128` 字节，单文件静态编译 `/O2 /GL /LTCG /MT`，`dumpbin /dependents` 验证 100% 仅依赖 Windows 内置系统 DLL，含 `WINHTTP.dll` / `OLEAUT32.dll`，零 `d3dcompiler_47.dll` 与第三方运行库）
- 全屏 `1920×1032` 第 4 页「截屏翻译」6 套主题像素回读校验：**6/6 100% 通过**，热切换渲染耗时 **`1.44 ~ 2.31 ms`**
- 实机运行时校验：冷启动托盘静默内存 **`8.04 MB`**、3 秒 CPU **`0.00 ms (0%)`**；截屏开启→取消后即刻销毁覆盖层、2 秒 CPU **`0.00 ms (0%)`**；工作台关闭隐藏至托盘后 3 秒 CPU **`0.00 ms (0%)`**，正常退出码 **`0`**

---

## v3.2 — 2026-11-27

### 动画帧率与系统级过渡升级
- **最大化 / 还原动画升级至满帧 VSync（零中途 `ResizeBuffers` / 零重绘，支持 120/144/240 Hz）**：
  - **问题根因**：v3.1 使用 Win32 `SetTimer(..., 8)`（受系统默认 `15.625 ms` 时钟片限制最高 ~64 FPS），且动画每帧都调用 `IDXGISwapChain::ResizeBuffers` 与整页 Direct2D 文本重绘，导致动画实际帧率偏低。
  - **满帧重构（[workbench_window.cpp](src/workbench_window.cpp)）**：
    - 动画步进由 `SetTimer` 全面切换为 **`DwmFlush()` 垂直同步锁帧**，自动跑满显示器原生刷新率（60 / 120 / 144 / 165 / 240 Hz），配合 **`210 ms` 五次缓出（Ease-Out Quintic）** 曲线。
    - **零中途 `ResizeBuffers` 硬件缩放形变**：展开时仅在首帧前一次性调整交换链至目标分辨率并绘制一次 UI；收缩时保持高分交换链直至末帧一次性落定；动画中途零缓冲区重建、零 Direct2D 文本重绘，由 DXGI `DXGI_SCALING_STRETCH` + DWM 硬件双线性缩放同步驱动（液态玻璃态每帧仅需 ~`0.17 ms` 更新实时偏移折射），彻底消除掉帧感。
- **解锁原生 Windows 11 DWM 最小化 / 还原丝滑过渡动画（[workbench_window.cpp](src/workbench_window.cpp)）**：
  - 工作台窗口升级为 `WS_POPUP | WS_CAPTION | WS_MINIMIZEBOX | WS_SYSMENU` + `WM_NCCALCSIZE(return 0)` / `WM_NCACTIVATE` / `WM_NCPAINT`，在保持 **100% 像素级无边框**（实测 `WinSize == ClientSize`）的同时解锁 Windows 原生 DWM 最小化入任务栏与点击任务栏还原的满帧缩放淡入淡出动画。
  - 点击右上角 `—` 改发 `WM_SYSCOMMAND (SC_MINIMIZE)`，并在任务栏最小化态保留 SwapChain（避免黑屏闪烁且支持任务栏实时预览缩略图），仅暂停后台采集线程使其 `INFINITE` 休眠（实测任务栏最小化 2 秒 CPU 仍为 `0.00 ms`）。
  - 点击右上角 `×` 或按 `Esc` 隐藏至系统托盘时仍严格释放 100% GPU / D3D11 资源并保持 **`0.00 ms (0%)` CPU**。

### 性能指标
- 可执行文件体积：**`482.5 KB`**（静态链接单文件，零外部依赖）
- 任务栏最小化态 / 关闭隐藏至托盘态实测：静默 CPU 均为 **`0.00 ms (0%)`**，隐藏至托盘后私有内存迅速回落至 `16.39 MB`

---

## v3.1 — 2026-11-27

### 体验打磨与交互升级
- **丝滑全屏 / 还原形变动画（[workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp)）**：
  - 点击顶栏 `□ / ❐` 按钮、按 `F11` 或双击顶栏切换全屏与 `1080×700` 悬浮窗口时，新增 **`190 ms` 四次缓出（Ease-Out Quartic）高频形变动画**（`8 ms` 步进），动画期间自动暂停后台采集避免带宽争抢、借助 `IDXGISwapChain::ResizeBuffers` 与液态玻璃实时重绘实现无撕裂丝滑缩放，结束即刻销毁定时器恢复零后台开销。
- **最小化（`—`）回归标准任务栏驻留，同时保持 0% CPU & 全量显存释放**：
  - 点击右上角 `—` 改为原生 `SW_MINIMIZE` 最小化到 Windows 任务栏（保留任务栏图标，一键点击即刻恢复，无需再去右下角托盘寻找）；`WM_SIZE (SIZE_MINIMIZED)` 触发 `OnMinimizedToTaskbar()` 依然彻底停止采集线程并释放全部 GPU / D3D11 资源，实测任务栏最小化态 3 秒 CPU **`0.00 ms (0%)`**。
  - 点击右上角 `×` 或按 `Esc` 仍保持隐藏至右下角系统托盘并释放全部 GPU 资源（`0.00 ms` CPU）。
- **精简底栏按钮**：移除右下角与右上角 `×` 功能重复的「最小化到托盘」按钮，底栏右侧仅保留「彻底退出」按钮，视觉更干净利落。

### 性能指标
- 可执行文件体积：**`481.0 KB`**（静态链接单文件，零外部依赖）
- 任务栏最小化态 / 关闭隐藏至托盘态实测：3 秒静默 CPU 占用均为 **`0.00 ms (0%)`**

---

## v3.0 — 2026-11-27

### 重大架构升级
- **全屏可扩展控制台架构（[workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp) / [app_state.h](src/app_state.h)）**：
  - **默认全屏工作区启动**：工作台默认铺满当前光标所在显示器的完整工作区（`mi.rcWork`，保留任务栏便于切换），并支持通过顶栏标准顺序按钮（`—` 最小化 / `❐ · □` 全屏还原 / `×` 关闭）、按 **`F11`**、双击顶栏空白处或**拖拽全屏顶栏自动脱离**无缝切换全屏与 `1080×700` 悬浮窗口态（状态持久化至 `config.ini` 的 `WorkbenchFullscreen`）；窗口态继续完整保留 1× 与 1.5×~8× 放大态丝滑无模态手动拖拽。
  - **左侧独立液态玻璃导航栏（`232 DIP`）**：从旧版顶部狭窄三标签升级为纵向可扩展模块导航栏（`常规设置` / `快捷键` / `外观主题`）+ 底部实时运行状态监控卡片（当前缩放模式、画笔颜色粗细、托盘 0% CPU 状态），预留充足纵向空间，后续新增任意功能模块只需挂载新导航项。
  - **右侧响应式居中画布 + 垂直滚轮滚动引擎**：自适应 `1080p / 2K / 4K` 与任意 DPI 缩放比（内容区优雅限宽 `1280 DIP` 居中排布，卡片空间全面扩容），内置 `WM_MOUSEWHEEL` 平滑滚动、视口裁剪与纤细滚动条，后续单页扩展更多卡片亦可流畅浏览。
- **GPU 液态玻璃管线全屏扩容与 DPI 像素级校准（[liquid_glass.hlsl](src/shaders/liquid_glass.hlsl) / [liquid_glass_renderer.cpp](src/liquid_glass_renderer.cpp)）**：
  - 悬浮液态玻璃透镜上限由 `8` 张翻倍至 **`16` 张**（`cards[16]`），全屏态自动切换直角边缘（`DWMWCP_DONOTROUND` + `winCornerRad = 0`），窗口态自动恢复圆角折射。
  - `CompositeUILayer` 改为物理像素 `1:1` 精确合成（`D2D1_UNIT_MODE_PIXELS` + 自动 DPI 同步），彻底杜绝 125%/150%/200% 高分屏下 UI 层与 HLSL 玻璃卡片错位。

### 性能指标
- 全屏 `1920×1032` 液态玻璃 120 帧渲染实测：**`0.172 ms / 帧`**（总耗时 `20.64 ms`）
- 全屏 `1920×1032` 6 套主题互切耗时实测：**`1.35 ~ 2.08 ms`**（全部 6 套像素回读与视觉截图 100% 校验通过）
- 可执行文件体积：**`477.5 KB`**（静态链接单文件，零外部依赖）
- 全屏打开后关闭回退托盘实测：显存与 GPU 管线立即完全释放，3 秒静默 CPU 占用 **`0.00 ms (0%)`**

---

## v2.9 — 2026-11-27

### 新增
- **极速截屏新增实时鼠标坐标 HUD 悬浮胶囊（[screenshot_overlay.h](src/screenshot_overlay.h) / [screenshot_overlay.cpp](src/screenshot_overlay.cpp)）**：
  - 按下截屏快捷键（默认 `Alt + A`）冻结屏幕后，无论在**拖动选框前（瞄准起点）**还是**拖动框选过程中**，鼠标十字准星旁均实时显示等宽字体物理像素坐标（`X: ...  Y: ...`，支持多显示器虚拟桌面坐标）。
  - 自带屏幕边缘智能翻转与防遮挡避让逻辑：靠近屏幕右下边缘自动翻转至左/上方，拖动框选时自动避让左上角 `宽 × 高` 尺寸胶囊，绝不遮挡准星或截屏区域。
  - 截屏结束或取消后立即随覆盖层一并释放全部字体与显存资源，保持后台 0% CPU 占用。

### 性能指标
- 可执行文件体积：`465.5 KB`（静态链接单文件，零外部依赖）
- 截屏取消/完成后实测静默 CPU 占用：`0.00 ms (0%)`

---

## v2.8 — 2026-11-27

### 全面架构与性能优化
- **构建期预编译 HLSL 着色器，彻底移除 `d3dcompiler_47.dll` 运行时依赖（[liquid_glass.hlsl](src/shaders/liquid_glass.hlsl) / [build.bat](build.bat) / [liquid_glass_renderer.cpp](src/liquid_glass_renderer.cpp)）**：
  - 使用 `fxc.exe /O3` 在编译期将顶点、模糊与液态玻璃着色器预编译为 Shader Model 5.0 DXBC 字节码头文件内嵌进 `SilkMark.exe`，消除每次从托盘打开工作台的 `D3DCompile` 编译卡顿与 `d3dcompiler_47.dll` 内存开销。
- **GPU 液态玻璃着色器与异步采集管线深度提速（拖动耗时再降 2.83 倍至 `0.066 ms / 帧`）**：
  - **5-tap 硬件双线性高斯模糊**：利用线性采样合并权重点，在保持与原 9-tap 高斯完全等价画质的前提下减少 44% 纹理采样次数（`1000×700` 四遍模糊仅需 `0.93 ms`）。
  - **折射着色器平坦区快路径 + 解析 SDF 法线 + 卡片 AABB 剔除**：窗口与卡片平坦内部（~85% 像素）自动跳过冗余 RGB 三通道重复采样，4 次差分法线替换为零采样解析梯度，非重叠卡片内部提前 `break`。
  - **背后桌面变化检测**：异步采集线程通过高速粗细双层 64-bit 哈希判断桌面是否变化，桌面静止时直接跳过 8~33 MB 拷贝、GPU 上传与 4 遍模糊，工作台开启静置实测 `2s CPU = 0.00 ms`。
  - **暂停态真零唤醒**：采集线程在纯色主题或拖动暂停时切换至 `INFINITE` 阻塞等待（0 次/秒唤醒）；`Resize()` 改为 `IDXGISwapChain::ResizeBuffers` 无缝缩放并补齐 `DXGI_ERROR_DEVICE_REMOVED` / `D2DERR_RECREATE_TARGET` 自动恢复。
- **工作台渲染重构、多屏 DPI 适配与死代码清理（[workbench_window.h](src/workbench_window.h) / [workbench_window.cpp](src/workbench_window.cpp)）**：
  - **彻底移除残留 `ID2D1HwndRenderTarget` 与重复 `ID2D1Factory`**：全部 6 套主题严格统一走 DXGI Flip-Model SwapChain + Direct2D DeviceContext。
  - **零分配画刷复用与布局缓存**：以单个可改色 `scratchBrush_` 替代每次重绘 ~100+ 次临时 COM 画刷分配；统一三页布局计算公式并缓存 `HitRect` 与 `GlassCardDesc`，消除拖动期堆分配；缓存自启注册表状态与光标句柄，修正 `TrackMouseEvent` 重复注册；6 套主题热切换实测降至 **`1.01 ~ 1.57 ms`**。
  - **新增 `WM_DPICHANGED` 跨屏动态缩放支持**，并直接从内嵌 `IDI_APP_ICON` 提取 128px PNG 作为品牌图标，移除 `silkmark.rc` 中重复的 `logo_128.png` 同时无损重压 `silkmark.ico`，单文件体积瘦身至 **`463.5 KB`**。
- **全模块性能与体验细节优化**：
  - **配置单次原子写入（[app_state.h](src/app_state.h)）**：`SaveConfig()` 由 22 次 `WritePrivateProfileStringW` 磁盘读写合并为单次 `WriteFile`（实测 `0.45 ms`），并缓存配置路径。
  - **多色独立标注与设备重置保线（[overlay_engine.cpp](src/overlay_engine.cpp)）**：每条标注线独立记录颜色（切换画笔色不再改变历史线条）；显示器切换或设备重置仅重建 GPU 对象而不清空已画线条。
  - **极速截屏优化（[screenshot_overlay.cpp](src/screenshot_overlay.cpp)）**：移除按 `Alt+A` 时的整屏 CPU Alpha 遍历（仅在裁剪复制区补 Alpha），并将 `WM_MOUSEMOVE` 直接绘制改为 `InvalidateRect` 自动合帧，大幅降低高回报率鼠标在 4K 屏框选时的 GPU 负载。
  - **悬浮提示停留期零无效重绘 + 多屏跟随（[toast_overlay.cpp](src/toast_overlay.cpp)）**：1.25s 静态停留期由 78 次 `16ms` 定时器重绘优化为单次定时等待，阴影循环复用单个画刷，并根据光标所在显示器自动定位。
  - **低延迟线程启动与钩子加固（[main.cpp](src/main.cpp) / [zoom_engine.cpp](src/zoom_engine.cpp)）**：`ZoomEngine` / `OverlayEngine` 启动同步升级为 C++20 `std::atomic::wait`（消除 `Sleep(5)` 轮询）；`swallowedMouseUpMask` 升级为位掩码防多侧键重叠漏放；滚轮钩子按需短路检测修饰键；缩放对齐上限动态读取 `state_.maxZoom`。

### 隐蔽 Bug 修复
- **修复纯色主题拖动工作台松手后误唤醒后台液态玻璃采集线程的问题**（[workbench_window.cpp](src/workbench_window.cpp)）。
- **修复放大固定模式下取消截屏（Esc / 右键）后未恢复 `ClipCursor` 光标限域的问题**（[screenshot_overlay.cpp](src/screenshot_overlay.cpp) / [main.cpp](src/main.cpp)）。

### 性能指标
- 液态玻璃拖动单帧渲染实测：`0.066 ms / 帧`（120 帧总耗时 `7.91 ms`，较 v2.7 提速 **2.83×**）
- 6 套主题互切渲染耗时实测：`1.01 ~ 1.57 ms`（全部 6 套像素回读 100% 独立验证通过）
- 可执行文件体积：`463.5 KB`（较 v2.7 缩减 `15.5 KB`，彻底移除 `d3dcompiler_47.dll` 依赖）
- 最小化驻留托盘静默私有内存：`8.09 MB`，静默 CPU 占用：`0.00 ms (0%)`（打开再隐藏后同样严格 `0.00 ms`）

---

## v2.7 — 2026-11-27

### 彻底修复
- **修复切换主题卡顿及纯色主题（暗夜黑曜 / 星云霓虹 / 翠影森岚 / 晨雾极简）点击无反应的根因**：
  - **问题根因**：
    1. **DXGI 交换链冲突导致 4 套纯色主题失效**：工作台在液态玻璃模式下创建了 `DXGI_SWAP_EFFECT_FLIP_DISCARD` 翻转交换链；切换至纯色主题时销毁该交换链并改用传统 `ID2D1HwndRenderTarget`（旧式 BitBlt 呈现模型）画在同一 `HWND` 上，触发 Windows DXGI 混用限制导致纯色主题无法刷新（表现为点击无反应）。
    2. **反复销毁重建 GPU 管线导致换肤卡顿**：旧版每次在液态玻璃与纯色间切换都会彻底销毁整个 D3D11 设备、重新编译全部 HLSL 着色器并阻塞等待采集线程退出，造成数百毫秒卡顿。
  - **统一渲染管线方案（[workbench_window.cpp](src/workbench_window.cpp) / [liquid_glass_renderer.cpp](src/liquid_glass_renderer.cpp)）**：
    - **全部 6 套主题统一使用同一套 DXGI Flip-Model SwapChain + Direct2D DeviceContext**：彻底消除交换链冲突，**6 套主题 100% 即时可用**。
    - **热切换零重建（`DeactivateGlassMode`）**：切换至纯色主题时仅原子暂停后台采集并释放桌面背景纹理，保留 D3D11 设备、SwapChain 与已编译 HLSL 着色器直至最小化到托盘；实测全部 6 套主题间任意互切耗时仅 **`1.5 ~ 3.9 ms`**，秒切无卡顿。
    - **消除纯色→液态玻璃首帧残影**：仅在 `WDA_EXCLUDEFROMCAPTURE` 刚开启时执行一次 `DwmFlush()`，确保首次采样背后桌面干净无残影。

### 性能指标
- 6 套主题互切渲染耗时实测：`1.49 ~ 3.90 ms`（全部 6 套像素回读 100% 验证通过）
- 可执行文件体积：`479.0 KB`（静态链接单文件，零外部依赖）
- 最小化驻留托盘静默私有内存：`8.10 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v2.6 — 2026-11-27

### 重大性能优化与修复
- **彻底根除液态玻璃拖动卡顿（耗时降低 ~250 倍，同时占用更低）**：
  - **问题根因**：v2.5 在每次 `WM_MOVING` 与 `WM_MOVE` 上同步调用两次 GDI `BitBlt(screenDC)`（每次阻塞 DWM 约 20~35 ms），并重复执行 CPU→GPU 上传、4 遍模糊与 ~80 个 Direct2D 画刷重建，导致拖动时帧率跌至 ~15 FPS。
  - **全新零阻塞架构（[liquid_glass_renderer.cpp](src/liquid_glass_renderer.cpp)）**：
    - **全桌面 GPU 预模糊缓存 + 零拷贝 UV 实时平移**：提前将背后桌面（虚拟屏幕 / 当前显示器）采集到 GPU 纹理并一次性完成半分辨率双轮高斯模糊；拖动窗口期间 **零 `BitBlt`、零 CPU→GPU 上传、零模糊 Pass**，仅更新 2 个窗口坐标浮点偏移（`winOffset`）即可实时折射整个桌面。
    - **异步后台采集线程**：工作台可见时由独立低优先级后台线程每 `180 ms` 静默更新桌面背景（拖动期间自动暂停避免争抢带宽，松手瞬间立即刷新），UI 主线程永不卡顿；最小化到托盘后立即停止线程并释放全部显存。
    - **Direct2D 透明 UI 图层缓存（`uiLayerBitmap_`）**：控件层仅在交互状态改变时重绘一次；拖动与鼠标追光高光时仅执行 1 次 HLSL 折射 Pass + 1 次 UI 纹理合成 + 三重缓冲 `FLIP_DISCARD` 呈现，实测单帧平均耗时 **`0.187 ms`**。
    - **高回报率鼠标节流保护**：拖动位置更新平滑限频在 `3.5 ms`（兼容 60/120/144/165/240 Hz 屏幕，同时防止 1000 Hz 游戏鼠标刷爆 DWM）。
- **彻底修复放大模式下无法拖动工作台的问题（[workbench_window.cpp](src/workbench_window.cpp)）**：
  - **问题根因**：原先依赖 `WM_NCHITTEST -> HTCAPTION` 触发 Windows 系统模态拖拽循环（`SC_MOVE`），在 `MagSetFullscreenTransform` 全屏放大 + 固定模式 `ClipCursor` 环境下系统模态循环会发生坐标/限域冲突导致无法拖动，且仅顶部 `56 px` 标题栏可拖。
  - **修复方案**：全面替换为原生无模态手动拖拽（`WM_LBUTTONDOWN` + `SetCapture` + `GetCursorPos` + `SetWindowPos`），并支持按住标题栏或**工作台任意空白区域**直接拖拽，在 1× 正常桌面与 1.5×~8× 放大视野下均 1:1 丝滑跟手。

### 性能指标
- 液态玻璃拖动单帧渲染实测：`0.187 ms / 帧`（120 帧总耗时 `22.43 ms`）
- 可执行文件体积：`478.0 KB`（静态链接单文件，零外部依赖）
- 最小化驻留托盘静默私有内存：`8.55 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v2.5 — 2026-11-27

### 重大升级
- **真·苹果 iOS 26 / macOS Tahoe 级 GPU 光学液态玻璃引擎（`LiquidGlassRenderer`）**：
  - 彻底弃用普通扁平的 Windows Acrylic 毛玻璃，自研原生 **Direct3D 11 + HLSL Shader Model 5.0 + Direct2D 共享 SwapChain** 实时光学液态玻璃渲染管线。
  - **背后桌面实时捕获与边缘扩展折射**：通过 `SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE)` 在隐藏自身的同时实时采集工作台背后及四周 `32 px` 外扩区域的真实桌面画面，确保窗口外边缘也能正确折射周围背景色彩。
  - **多遍 GPU 光学着色器管线**：
    - **双轮可分离高斯磨砂模糊**（9-tap 半分辨率水平 + 垂直模糊 Pass）：呈现丝绸般柔和、无色带断层的背景散景。
    - **有符号距离场（SDF）曲面透镜 + 斯涅尔定律折射（Snell's Law Refraction）**：依据窗口超圆角 SDF 构造 3D 玻璃穹顶法线，窗口边缘产生真实的曲面放大弯折折射效果。
    - **RGB 三波长光学色散（Chromatic Dispersion）**：以 `IOR = 1.43 / 1.50 / 1.58` 分别采样红、绿、蓝三通道折射路径，在玻璃倒角边缘呈现出细腻的苹果棱镜虹彩微光。
    - **动态菲涅尔镜面边缘高光（Fresnel Specular Rim）**：随鼠标光标移动实时追踪反光角度，叠加苹果级色彩鲜活度提升（Vibrancy Chroma Boost）。
    - **独立悬浮玻璃卡片（Secondary Floating Glass Lenses）**：工作台内各 Bento 卡片与导航胶囊作为独立二次光学透镜浮于主玻璃之上，各自拥有独立曲面倒角折射、棱镜边缘与顶部月牙高光。
  - **零闲置开销守护**：支持在窗口拖拽移动（`WM_MOVE` / `WM_MOVING`）时实时流畅重算折射；一旦最小化/关闭到托盘或切换至纯色主题，立即彻底释放全部 D3D11 纹理、Shader 与 SwapChain 显存，静默驻留 CPU 仍严格保持 `0.00 ms`。
  - **高分屏 1:1 像素对齐**：修复 `ID2D1DeviceContext` 在 150%/200% DPI 下与 D3D11 物理像素着色器坐标对齐，确保 UI 文字与每张悬浮液态玻璃卡片严丝合缝。

### 性能指标
- 可执行文件体积：`474.0 KB`（静态链接单文件，内含自研 HLSL 液态玻璃着色器与高清图标，零外部依赖）
- 最小化驻留托盘静默私有内存：`8.16 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v2.4 — 2026-11-27

### 新增
- **工作台新增「主题」第三界面（原生液态玻璃 + 6 套精选主题）**：
  - 顶栏升级为 **`常规设置` | `快捷键` | `主题`** 三标签页导航。
  - **真·实时液态玻璃材质（Windows 11 DWM Acrylic + Direct2D 折射高光）**：
    - 通过 `DwmExtendFrameIntoClientArea` + `DWMWA_SYSTEMBACKDROP_TYPE (Acrylic)` + `Direct2D Premultiplied Alpha` 实现真实窗口背后的实时动态毛玻璃模糊。
    - 叠加 Apple 液态玻璃风格对角高光折射描边与顶部柔光镜面层，桌面壁纸与底层窗口的色彩会自然透出并柔化。
  - **内置 6 套可视化实时预览主题卡片**（一键即时切换并自动持久化）：
    1. **液态玻璃 · 深空**（默认，暗色实时毛玻璃 + 冰蓝折射高光）
    2. **液态玻璃 · 冰川**（浅色晶透实时毛玻璃 + 宝石蓝/翠绿点缀）
    3. **暗夜黑曜**（经典深邃高对比极简暗色）
    4. **星云霓虹**（赛博紫青微光）
    5. **翠影森岚**（护眼墨绿森系）
    6. **晨雾极简**（纯净纸感日间浅色）
  - **右下角悬浮提示联动换肤**：底部支持一键开关「将主题风格同步应用到右下角悬浮提示」，切换浅色 / 液态玻璃 / 霓虹等主题时提示卡片自动同步配色与高光质感。

### 性能指标
- 可执行文件体积：`448.0 KB`（静态链接单文件，零外部依赖）
- 最小化驻留托盘静默私有内存：`8.08 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v2.3 — 2026-11-27

### 新增
- **工作台新增「快捷键」第二界面（实时录制与自定义改键）**：
  - 顶栏新增 **`常规设置` | `快捷键`** 双标签页切换，常规页「快捷键与后台」卡片亦新增 **`修改快捷键 →`** 一键直达按钮。
  - **支持 7 项核心快捷键全量自定义**（统一支持键盘组合键、鼠标前/后侧键与中键）：
    1. 缩放修饰键（默认 `Ctrl + Alt + 滚轮`）
    2. 重置缩放 100%（默认 `Ctrl + Alt + 0`）
    3. **固定 / 移动模式切换（默认已改为 `Ctrl + Space`，可自由改回任意键或侧键）**
    4. 屏幕画线标注（默认 `前侧键`）
    5. 撤回上一条线条（默认 `后侧键`）
    6. 清除全部线条（默认 `Shift + 前侧键`）
    7. 极速区域截屏（默认 `Alt + A`）
  - **无冲突录制引擎**：录制期间自动挂起全局热键与鼠标钩子（避免录制 `Alt + A` 等热键时误触功能或系统提示音），按 `Esc` 取消，支持系统热键冲突自动检测（冲突项显示橙色 `被占用` 标签）与一键 **`恢复默认`**。
  - 所有自定义快捷键自动持久化保存至 `%APPDATA%\SilkMark\config.ini` 的 `[Shortcuts]` 节，并在常规页与托盘菜单实时联动刷新。

### 性能指标
- 可执行文件体积：`428.5 KB`（静态链接单文件）
- 最小化驻留托盘静默私有内存：`8.16 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v2.2 — 2026-11-26

### 优化
- **全新高质感品牌 LOGO 全链路实装**：
  - 全新设计暗色玻璃超椭圆（Squircle）应用图标：深蓝黑玻璃底座 + 金属细高光内环 + 冰蓝磨砂光学放大镜 + 绯红丝绸笔触绸带（同时呼应“丝滑放大”与“红线标注”两大核心功能）。
  - 通过超采样连续超椭圆透明遮罩制作了包含 `16 / 24 / 32 / 48 / 64 / 128 / 256 px` 7 档分辨率的 [silkmark.ico](resources/silkmark.ico) 与高清内嵌 [logo_128.png](resources/logo_128.png)，通过 [silkmark.rc](resources/silkmark.rc) 直接编译进单文件 `SilkMark.exe`。
  - **资源管理器文件图标、桌面快捷方式、任务栏、`Alt+Tab`、高分屏右下角系统托盘图标以及工作台左上角品牌图标** 全部统一替换为全新高清 LOGO。

### 性能指标
- 可执行文件体积：`409.5 KB`（含 7 档高清 `.ico` 与内嵌 PNG，仍保持单文件零依赖）
- 最小化驻留托盘静默私有内存：`7.89 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v2.1 — 2026-11-26

### 新增
- **鼠标后侧键智能撤回上一条线条**：
  - 屏幕上存在标注线条时，按一下**鼠标后侧键**（若绘图键切换为后侧键，则自动使用前侧键）立即逐条撤回最近画出的那一笔，并自动拦截浏览器的“后退”行为；撤回至最后一条时自动隐藏绘图浮层并触发闲置显存回收。
  - **无干扰智能放行**：当屏幕上没有任何线条时，不拦截后侧键，浏览器与资源管理器的正常“后退”功能完全不受影响。
  - 工作台「屏幕标注」卡片同步更新为 `前画线 / 后撤回` 与 `后画线 / 前撤回` 动态映射开关，右上角徽章与快捷键速查表均随切换实时联动更新。

### 性能指标
- 可执行文件体积：`261.5 KB`（静态链接单文件）
- 最小化驻留托盘静默私有内存：`7.82 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v2.0 — 2026-11-26

### 新增
- **全新原生暗色玻璃工作台界面（`WorkbenchWindow`）**：
  - 采用纯原生 **Direct2D + DirectWrite + Windows 11 DWM 圆角** 绘制现代暗黑 Bento 卡片控制台，无需 Electron / WebView2，无额外 DLL，保持单文件极简运行。
  - **最小化驻留为核心**：关闭（`×`）、最小化（`—`）或按 `Esc` 均自动隐藏到右下角托盘并立即释放工作台渲染目标显存；单击托盘图标或再次双击 `SilkMark.exe` 可瞬间唤出工作台；开机自启默认携带 `--minimized` 静默驻留托盘。
  - **可视化设置与实时预览**：
    - **丝滑缩放卡片**：固定 / 移动模式分段切换、滚轮缩放灵敏度滑动条（`1.08× ~ 1.32×`）、固定模式光标限域开关。
    - **屏幕标注卡片**：5 种预设荧光色板（默认经典红）+ **实时贝塞尔曲线预览**、线条粗细滑动条（`2.0 ~ 8.0 px`）、触发侧键切换（前侧键 X2 / 后侧键 X1）。
    - **极速截屏与操作卡片**：立即截屏、重置缩放、清除线条快捷按钮，以及右下角 HUD 提示开关。
    - **快捷键速查与后台卡片**：按键帽风格速查表 + 开机自动静默启动开关。
  - **配置自动持久化**：所有设置自动保存至 `%APPDATA%\SilkMark\config.ini`，重启后自动恢复。
- **极速区域截屏（`Alt + A`，仅复制不保存）**：
  - 全局快捷键 `Alt + A`（或工作台/托盘按钮）立即冻结当前画面（支持同时截下已画的红线标注），GPU 加速渲染 50% 暗色遮罩、冰蓝发光选框、四角定位标与实时 `宽 × 高` 尺寸胶囊。
  - 左键松开即刻将选区写入剪贴板（标准 `CF_DIB`，兼容微信 / QQ / Office / 浏览器等所有软件），**绝不写入本地文件**，立即销毁截图缓存并在右下角弹出紫色剪贴板对勾悬浮提示（`截屏已复制 · W × H`）；右键或 `Esc` 一键取消。

### 性能指标
- 可执行文件体积：`261.0 KB`（静态链接单文件）
- 最小化驻留托盘静默私有内存：`7.75 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v1.4 — 2026-11-26

### 优化
- **全面重绘右下角悬浮提示 UI（暗色玻璃拟态 HUD 风格）**：
  - 采用紧凑精致的圆角卡片比例（`188 × 54 DIP`），搭配深色垂直渐变玻璃底色、顶部高光细边与微弱环境径向辉光。
  - 新增 **12 层平滑高斯柔光阴影**，无论在纯白网页还是深色 IDE 上都自然悬浮、无色带断层。
  - 左侧改为**纤细圆角胶囊指示条 + 磨砂圆角图标徽章**，并用 Direct2D 纯矢量绘制专属图标：
    - **固定模式**（冰蓝 `#38BDF8`）：简约挂锁矢量图标 + `画面锁定 · 光标限域`
    - **移动模式**（翠绿 `#22C55E`）：四向平移箭头矢量图标 + `边缘触控 · 自由平移`
  - 动效升级为**轻盈上滑淡入（150ms 三次缓出）→ 停留（1.25s）→ 柔和下沉淡出（220ms）**，依旧零额外线程、隐藏后 0% CPU。

### 性能指标
- 可执行文件体积：`182.0 KB`（静态链接单文件）
- 后台静默私有内存：`7.62 MB`，静默 CPU 占用：`0.00 ms (0%)`

---

## v1.3 — 2026-11-26

### 新增
- **固定模式鼠标光标防逃逸围栏（`ClipCursor` + 自愈边界保护）**：
  - 在「固定模式」下放大后，自动按当前可见放大视野调用系统级 `ClipCursor`，将光标严格限制在当前放大窗口内部，不会再跑出屏幕可视区。
  - 在 `WH_MOUSE_LL` 中增加轻量级自愈检查：即使切换窗口或按 `Alt+Tab` 导致系统临时清空 `ClipCursor`，光标触达边缘瞬间也会自动重新锁定。
  - 缩放倍率变化时围栏实时同步缩放；切换至「移动模式」、复位至 `100%` 或程序退出 / 注销时立刻调用 `ClipCursor(nullptr)` 解锁全屏光标。

### 修复
- **修复并加固 `Ctrl + 鼠标前侧键` 切换与右下角悬浮提示**：
  - 同时检测 `VK_CONTROL` / `VK_LCONTROL` / `VK_RCONTROL`（以及左右 Shift / Alt），兼容各类键盘与鼠标驱动映射。
  - 在 `ToastOverlay::Initialize()` 阶段（挂载 `WH_MOUSE_LL` 之前）预热 Direct2D / DirectWrite 字体管线，消除首次触发提示时在钩子线程加载中文字体可能导致的阻塞或钩子超时风险。
  - 简化左侧彩色竖条渲染为零额外图层分配的 `PushAxisAlignedClip`，并优化 `SetWindowPos` + `UpdateLayeredWindow` 显示顺序（首帧即以非零透明度提交），确保提示每次必现且顺滑淡入淡出。
  - 切换模式时立刻通知 `ZoomEngine::OnPanModeChanged()` 实时生效光标锁定/解锁。

### 性能指标
- 可执行文件体积：`178.0 KB`（静态链接单文件）
- 后台静默私有内存：`7.20 MB`（含启动预热的 DirectWrite 字体管线，换取首次弹窗 `<0.5ms` 零延迟）
- 后台静默 CPU 占用：`0.00 ms (0%)`

---

## v1.2 — 2026-11-26

### 新增
- **放大视角双模式切换（`Ctrl + 鼠标前侧键`）**：
  - **固定模式（默认）**：放大后画面完全锁定不动，鼠标移至屏幕边界也不会移动画面；且移动鼠标时不唤醒缩放线程，保持 0% CPU 占用。
  - **移动模式**：鼠标在画面中央 68% 舒适区内保持画面静止，推向四周 16% 边缘时平滑平移视野。
  - 右键托盘菜单新增 **放大视角模式** 子菜单，支持查看当前状态与手动切换。
- **自绘深色右下角悬浮提示（`ToastOverlay`）**：
  - 不使用 Windows 系统通知（无提示音、不进通知中心），基于 `Direct2D + DirectWrite + UpdateLayeredWindow` 自绘深炭黑圆角卡片 + 左侧彩色竖条（固定模式科技蓝 / 移动模式翠绿色）。
  - 支持平滑淡入、停留约 1.35 秒、平滑淡出；完全鼠标穿透且不抢占窗口焦点。
  - 自动适配当前放大倍率与视野偏移，即使在放大状态下切换模式，提示依然精准显示在物理屏幕右下角。

### 性能指标
- 可执行文件体积：`177.0 KB`（静态链接单文件）
- 后台静默私有内存：`2.26 MB`
- 后台静默 CPU 占用：`0.00 ms (0%)`

---

## v1.1 — 2026-11-26

### 修复
- **修复鼠标前侧键长按只能画一个点、无法连线的问题**：
  - 根因：`WH_MOUSE_LL` 拦截 `WM_XBUTTONDOWN` 后 Windows 按键状态表不会更新，`WM_MOUSEMOVE` 中的 `GetAsyncKeyState` 误判按键已松开导致立刻收笔。
  - 修复：移除 `WM_MOUSEMOVE` 中的 `GetAsyncKeyState` 误判逻辑，完全由 `WM_XBUTTONDOWN` / `WM_XBUTTONUP` 精确控制起笔与收笔。
- **消除放大时的镜头抖动问题**：
  - 重构缩放核心算法：由双阻尼滞后改为**零滞后锁锚数学映射**，消除“先漂移再拉回”的晃动感。
  - 连续滚轮缩放（280ms 内）自动锁定缩放锚点，屏蔽滚轮操作时手部微小晃动。
  - 对 `MagSetFullscreenTransform` 的整数偏移量做主轴微对齐，消除跨整数像素边界时的锯齿跳动。
  - 引入三脚架稳像舒适区平移机制，避免微动鼠标引起画面晃动。

### 性能指标
- 可执行文件体积：`169.0 KB`
- 后台静默私有内存：`2.09 MB`
- 后台静默 CPU 占用：`0.00 ms (0%)`

---

## v1.0 — 2026-11-26

### 初始版本
- 采用 **原生 C++20 + Win32 API** 实现单文件绿色后台工具（MSVC `/O2 /GL /LTCG /MT` 编译，无第三方运行时依赖）。
- **三线程事件驱动低占用架构**：
  - 主线程：极速 `WH_MOUSE_LL` 鼠标钩子 + 自绘矢量托盘图标与右键菜单 + `RegisterHotKey` 快捷缩放（零键盘钩子开销）。
  - 缩放线程：基于 Windows DWM 硬件加速 `Magnification API` + `DwmFlush()` 垂直同步，实现 `Ctrl + Alt + 滚轮`（1x ~ 8x）与 `Ctrl + Alt + 中键/0` 复位。
  - 绘图线程：基于 `Direct3D11 + Direct2D + DirectComposition` GPU 渲染二次贝塞尔平滑红线与轻微外发光；采用 `WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP` 实现跨进程完全鼠标穿透与不抢焦点；清屏后自动隐藏窗口并在空闲 15 秒后调用 `IDXGIDevice3::Trim()` 主动回收显存。
- 支持 **按住鼠标前侧键画红线**、**`Shift + 前侧键` 清除线条**、线条粗细切换、绘图侧键切换（XButton2 / XButton1）及开机自动启动。
- 实测首版体积 `159.0 KB`，后台静默私有内存 `2.09 MB`，静默 CPU `0.00 ms`。
