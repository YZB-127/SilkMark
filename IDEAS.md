# SilkMark 新功能灵感池 & 技术路线备忘（v5.4+ / v6.0）

> 记录基于 **SilkMark v5.3（1.08 MB 纯原生 C++20）** 现有技术底座延伸出的脑洞功能、DeepSeek API 创新玩法与 GitHub 开源灵感参考。  
> 现有可零成本复用的核心底座：**D3D11 + 预编译 HLSL SM5.0 + DirectComposition + Magnification API + `1.6 ms` WinRT 离线 OCR + `WDA_EXCLUDEFROMCAPTURE` + `WH_MOUSE_LL` + `SendInput` + WinHTTP SSE**。

---

## 一、原生 Win32 / GPU 鬼才功能（零外部依赖、闲置 0% CPU）

### 1. [ ] 防共享 / 防录屏隐身模式（Stealth Mode）
- **核心玩法**：给**悬浮贴图、翻译小窗、新增透明便签/提词卡**提供一键「防录屏隐身」开关——自己肉眼在屏幕上看得清清楚楚，但在腾讯会议共享屏幕、OBS 录屏、远程协助画面中完全隐身透明。
- **适用场景**：线上演讲看提词卡、面试/答辩看笔记、跨国会议看实时翻译小抄。
- **可复用底座**：`SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE)`（`liquid_glass_renderer.cpp` 已有成熟实践）。
- **实现成本**：极低（约 30~80 行），几乎零体积增量。

### 2. [ ] HLSL 局部玻璃球放大镜（Loupe） & 实时隐私马赛克块
- **核心玩法**：
  - **圆形光学放大镜**：按热键在鼠标周围生成一个带真实边缘折射与色散的圆形液态玻璃放大镜，适合局部细节展示。
  - **实时隐私打码贴片**：录屏/直播前在屏幕上框出若干区域（微信号、API Key、敏感订单号），直接用 HLSL 高斯模糊实时糊掉，并支持绑定指定窗口跟随移动。
- **可复用底座**：`src/shaders/liquid_glass.hlsl`（SDF 曲面透镜 + 斯涅尔折射 + 5-tap 双线性模糊）+ `LiquidGlassRenderer`。
- **实现成本**：中等，与 SilkMark 液态玻璃美学高度统一。

### 3. [ ] 标注工具增强：激光笔残影 + 一笔成形（Smart Shape）
- **核心玩法**：
  - **激光笔（Laser）**：画出的线条自带主题色辉光，松手 `1.2 秒` 后如流星拖尾自动渐隐消散，讲完无需手动擦除。
  - **手绘图形吸附**：画笔划完圆、方框、直线或箭头后停顿 `0.3 秒`，自动拉直吸附为标准矢量图形（类似 GoodNotes）。
  - **左键点击水波纹**：演示/录屏时点击鼠标原地扩散一圈主题色水波纹，让观众一眼捕捉点击位置。
- **可复用底座**：`overlay_engine.cpp`（已有 DComp + D2D VSync 渲染管线与平滑贝塞尔笔画数据结构）。
- **实现成本**：中低，直接增强「屏幕演示」核心卖点。

### 4. [ ] 任意窗口「幽灵穿透化」（Ghost Window / Pin Anything）
- **核心玩法**：鼠标指向任意第三方窗口（视频小窗、计算器、参考文档、摸鱼阅读器），按热键一键设为**置顶 + 半透明 + 鼠标穿透**，隔着它照常操作底层代码/游戏；再按热键立即恢复交互。
- **可复用底座**：Win32 `WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT` + `SetLayeredWindowAttributes`。
- **实现成本**：极低（约 100 行）。

### 5. [ ] 像素级 UI 自动标尺 & 智能取色滴管
- **核心玩法**：按热键冻结画面，光标所指位置自动向四方向扫描相邻像素颜色突变边界，实时标注控件宽高 `W × H` 与边距距离，同时支持 HEX / RGB 色值一键吸取复制。
- **可复用底座**：`capture_overlay.cpp` 现成的全屏 32 位内存像素缓冲与 HUD 胶囊绘制。
- **实现成本**：中低（纯像素扫描算法，零依赖）。

### 6. [ ] 20KB 纯原生 DComp 桌面状态小精灵（极简桌宠）
- **核心玩法**：趴在任务栏边缘的矢量小挂件——平时完全休眠 `0% CPU`；智点 AI 连点时疯狂敲键盘、DeepSeek 深度思考时冒灯泡、监测前台窗口切到摸鱼网站时弹出趣味气泡。
- **可复用底座**：`DirectComposition` 穿透浮层 + `GetForegroundWindow`。
- **实现成本**：中等（纯好玩/极客向）。

---

## 二、以 DeepSeek API 为基石的创新玩法（打通「眼 + 手 + 透明屏」）

### 1. [ ] 「画圈即问」（Circle to Ask）—— 联动 v5.3 画笔
- **核心玩法**：在画笔模式下随手在屏幕上画一个圈（圈住报错栈、数学公式、英文合同、图表或陌生图标），按热键（如 `Alt + Q`），自动读取最后一笔的精确外接矩形 `Stroke::bounds` → 自动截屏该区域 → 发送给 DeepSeek → 直接在圈旁弹出流式解答 / Debug 建议。
- **可复用底座**：`overlay_engine.cpp`（v5.3 已自带 `Stroke::bounds`！）+ `capture_overlay.cpp` + `translation_popup.cpp` + `deepseek_translator.cpp`。
- **实现成本**：低，交互极其直觉惊艳。

### 2. [ ] AR 原位沉浸式屏幕翻译（零弹窗原地贴字）
- **核心玩法**：先用本地 `1.6 ms` WinRT OCR 拿到选区内每段文字的**精确像素坐标框 `(x, y, w, h)`**，仅把纯文本发给 DeepSeek（**省 ~90% Token、首字提速 3~5×、纯文本模型也能跑**），拿到译文后按原坐标框自适应取底色填充并把译文直接覆盖绘制在原图位置上，实现英文论文 / 外服游戏 / 英文软件的「AR 原地汉化」。
- **可复用底座**：`ocr_vision.cpp`（已输出逐行/逐词精确边界框）+ `pin_overlay.cpp` / `overlay_engine.cpp` + `deepseek_translator.cpp`。
- **实现成本**：中等，性价比与差异化极强。

### 3. [ ] 智点 AI 2.0：UI Automation 控件树 + DeepSeek 语义级桌面 Agent
- **核心玩法**：摒弃昂贵且易点偏的纯视觉大模型盲猜坐标——利用 Windows 原生 **`IUIAutomation`（纯 COM，零第三方库）** 提取前台窗口的按钮/输入框/菜单结构化 JSON（辅以本地 WinRT OCR 兜底），交给 DeepSeek 规划操作步骤，先在透明覆盖层上用**发光框 + 箭头预览 AI 即将点击的目标**，再由 `SendInput` 拟人点击或后台窗口消息注入文本。
- **可复用底座**：`ai_workflow.cpp` + `smart_clicker.cpp` + `ocr_vision.cpp` + `overlay_engine.cpp`。
- **实现成本**：中高（适合作为 **`v6.0`** 里程碑大版本）。

### 4. [ ] 截屏 AI 技能轮盘（自定义 Prompt 动作槽）
- **核心玩法**：把 `Alt + A` 四合一动作条里的「翻译」扩展为可切换/自定义的 AI 技能菜单，一键直达：
  - `译文精讲`（现有能力）
  - `报错秒修`（代码/日志诊断）
  - `图片转 Markdown 表格`
  - `公式转 LaTeX`
  - `合同/条款避坑审计`
- **可复用底座**：`capture_overlay.cpp` + `deepseek_translator.cpp` + `translation_popup.cpp`。
- **实现成本**：低，实用价值极高。

### 5. [ ] 零消耗「视觉哨兵」监控（像素哈希 + OCR + DeepSeek 决策）
- **核心玩法**：在屏幕指定区域画一个监控框（CI 打包窗口、客服/群聊消息、游戏事件框、价格/库存变动）；平时仅用 **64-bit 像素哈希差分**低频检测（画面不变 = `0 API 费用`、近乎 `0% CPU`），一旦画面变化立刻本地 OCR 提取增量文本并交给 DeepSeek 判定重要性/生成建议回复，触发 Toast 提示或联动工作流。
- **可复用底座**：`liquid_glass_renderer.cpp` 已有 64-bit 桌面像素哈希算法 + `ocr_vision.cpp` + `toast_overlay.cpp` + `deepseek_translator.cpp`。
- **实现成本**：中等。

---

## 三、GitHub 新奇项目灵感参考

| 项目 | 方向 / 技术特点 | 可借鉴到 SilkMark 的点 |
| --- | --- | --- |
| **[ShaderGlass-Extra](https://github.com/Shituation/ShaderGlass-Extra)** | 在任意 Windows 窗口/视频上方实时叠加 1,200+ RetroArch GPU 着色器（CRT、VHS、超分等） | 复用现有 `fxc` 预编译 HLSL 管线，扩展「局部玻璃球放大镜 / 隐私马赛克 / 护眼滤镜」 |
| **[MouseEffects](https://github.com/ltrudu/MouseEffects)** | DirectX 11 模块化鼠标粒子尾迹与光环特效 | 聚光灯/画笔已走 D3D11/D2D，低成本叠加「点击水波纹」与动态轨迹 |
| **[Smart-Crosshair-Overlay](https://github.com/StachevGleb/Smart-Crosshair-Overlay-V1.0)** | C++ Win32 实时像素亮度检测、动态反色准星 | 给画笔/光标辅助环增加底色亮度感知自动反色，确保亮/暗画面永不隐身 |
| **[Overlayer](https://github.com/PsychedelicShayna/overlayer)** | 一键把任意普通 Windows 软件变为置顶、半透明、鼠标穿透 HUD | 几十行 Win32 样式切换即可内化为「任意窗口幽灵化」 |
| **`PerryLink/dsh-click`** & **`linxsy-code/dsh-plugin-window-input`** | DeepSeek Harness 生态的 Windows GUI 插件：读取 UI Automation 控件树 + 窗口消息后台注字不抢鼠标 | 智点 AI 2.0 的核心演进架构（低成本、高精度、非侵入） |
| **[snow-shot](https://github.com/mg-chao/snow-shot)** & **[shotcraft](https://github.com/mmartinez/shotcraft)** | C++/Qt+Rust 与纯 Rust 开源截屏、贴图、OCR 与隐私打码工具 | 对比可见 SilkMark **1.08 MB 纯原生零框架单文件** 的稀缺优势，继续深挖打码与标注生态 |
| **`StaryMoon/awesome-desktop-pets`** & **`leo9-py/Desktop-Pet`** | AI 编码伴侣桌宠热潮（监听前台窗口/AI 工具状态互动），但 Electron/Tauri 体积大且常踩 `WS_EX_LAYERED` 穿透坑 | SilkMark 原生 DComp 已避开全部穿透坑，可做超轻量 20KB 状态精灵 |

---

## 四、推荐立项组合建议（供挑选）

- **方案 A · 实用生产力拉满（建议 `v5.4`）**：`画圈即问 (Circle to Ask)` + `防共享隐身开关` + `截屏 AI 技能槽` + `激光笔/一笔成形`
- **方案 B · 极客视觉黑科技（建议 `v5.4`）**：`HLSL 局部玻璃球放大镜 & 实时隐私打码块` + `任意窗口幽灵穿透` + `像素自动标尺滴管`
- **方案 C · 跨代王炸升级（建议 `v6.0`）**：`AR 原位沉浸式屏幕翻译` + `智点 AI 2.0（IUIAutomation 控件树 + DeepSeek 语义操控）`
