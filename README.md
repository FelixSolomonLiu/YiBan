<p align="center"><img src="assets/logo.png" width="76" alt="译伴图标"></p>

<h1 align="center">译伴 · YiBan 3.0.0</h1>

<p align="center">C++20 原生 Windows 应用。统一字幕状态机 + 16 项真实同步配置 + 协议 2 多站整轨预译扩展 + Media Foundation 本地播放器/预解码 + 可控直播 <code>YLV1</code> 音画同步 + 可选本地 Qwen2.5（按需启动自动休眠）。</p>

<p align="center"><a href="https://github.com/FelixSolomonLiu/YiBan/releases/latest"><strong>下载 Windows x64 版</strong></a>　·　<a href="#从源码构建">从源码构建</a>　·　<a href="https://github.com/FelixSolomonLiu/YiBan/issues">反馈问题</a></p>

<p align="center"><img src="docs/main.png" width="550" alt="视频声音模式的主界面与字幕样式预览"></p>

## 3.0.0 新特性与架构升级

- **统一字幕状态机（`src/subtitle_state.{h,cpp}`）**：基于 `sessionId / sourceId / mediaId / epoch / unitId / revision / stage` 严格单调防乱序，实时语音开口即滚动次行（`BEGIN`），迟到旧句定稿仅修正次行与历史；逐词独立计数的 `KeyTokenGuard` 抑制未确认的否定/数字/时间抖动；历史删除与清空具备防复活守卫。
- **16 项真实同步配置与预设（`src/sync_config.{h,cpp}`）**：主面板常驻「自动 / 仅网页 / 仅文件 / 仅声音」来源与「跟读优先 / 均衡 / 稳定优先 / 自定义」预设，设置页新增「同步与预设」完整面板；支持 `sync/schema=1` 幂等迁移与 `.pre-sync-v1.bak` 自动备份；「本次会议」会话开关强制零缓冲零等待而不污染偏好。
- **仅定稿防卡死**：VAD 丢弃短噪声段时发出 `Clip::isCancel`，Whisper 返回空文本时发出 `Clear`，`finalOnly` 模式下保留上一句定稿不再长时间卡在「等待句末定稿…」。
- **协议 2 网页扩展（`extension/` `3.0.0`）**：`/health` 能力协商、`/state` 心跳、带 `sourceId/epoch` 的 `/clear`、快慢分离路由 `/translate-fast` 与 `/translate-batch`，DOM 返回重读消除过期字幕，单次时间轴偏移与 `preparedSec` 实时诊断；扩展支持可选站点授权 (`optional_host_permissions`)。
- **本地视频播放器与滚动预解码（`src/media_player.{h,cpp}`）**：Windows 原生 Media Foundation `IMFMediaEngine` 播放器支持 SRT/WebVTT 自动关联、倍速与偏移暂停即刷；无字幕 MP4 通过 `IMFSourceReader` 独立预解码 16 kHz PCM（实测 `179–191×` 实时速度）；含单次 `MFStartup()`、关窗释放解码器与损坏文件头预检（彻底消除 `mfreadwrite.dll` 句柄泄漏）。
- **可控直播音画同步（`src/live_sync.{h,cpp}`）**：本机 `127.0.0.1:18435` `YLV1` TCP 接收端支持固定/自适应缓冲、共享模式 WASAPI 线性插值音频输出与 `tools/live_sender_ffmpeg.py` 推流脚本；修复停止/重连时的重入空指针崩溃。
- **内存与工程优化**：`local_llm` 改为按需懒启动 + 5 分钟空闲自动休眠回收内存（避免常驻占用 ~3.8 GB）；`bridgeJobs` / `bridgeFastJobs` 支持更短空闲卸载（45–60s）；打包脚本补齐 `qsvg.dll`；核心弹窗逻辑从 `session.cpp` 拆分以降低维护风险。

## 原生版架构

- 用 C++20 重写桌面程序，使用 Qt 6 界面、原生 WASAPI 播放回环和 C++/WinRT 屏幕文字识别。应用不再需要 Python、PySide 或 .NET 启动器。
- 音频采集和模型推理分别运行在后台线程。语音片段按停顿切分，先显示草稿，停顿后校正。跟不上实时速度时优先保留整句，积压过多时会跳过旧片段。
- 默认用 CPU INT8 推理。空闲时不打开音频设备，停止视频翻译后立即关闭回环。推理队列闲置 45 秒后释放模型，下次使用时会重新加载。
- 安装目录、快捷方式和偏好设置与 [1.0 版](https://github.com/FelixSolomonLiu/YiBan/releases/tag/v1.0.0) 分开。两版可以同时保留，请一次运行一个版本，以免争用全局快捷键。

## 2.6.6 低延迟实时流式提速与 GPU 冷启动预热

- 将 `Segmenter` 实时流式窗口收紧：`firstDraft` 从 `832/640ms` 降至 **`448/384ms`**，`stride` 降至 **`448/384ms`**，静音切句缩短至 `160–224ms`，最长强切从 `4.8s` 降至 **`3.84s`**，充分发挥 GPU `small.en` `61–135ms` 吞吐能力，首字出词速度几乎减半。
- 在 `Engine::prepareSpeech()` 加载 CUDA Whisper 时新增 `0.25s` 静音预热，消除第一句约 `875ms` 的 CUDA kernel 冷启动抖动（首句降至 `~70ms` 级）。
- 收紧 Qwen2.5-3B 系统提示词，杜绝 `building blocks` 类普通英文短语残留未译。

## 2.6.5 灵动微核悬停弹性展开 + 单击暂停/长按停止 + 可调静息宽度

- 视频悬浮控制条浓缩为极简「灵动微核」：静息态默认 **`135 × 40px`** 纯 Apple Siri 虹彩流动声波小块（可在「引擎与偏好设置 → 灵动岛宽度」里自由调节 **`80–220 px`**，实时预览并持久化）。
- 鼠标触碰声波胶囊时，`200ms OutCubic` **居中对称弹性展开**至 `idleWidth + 46px × 42px`，仅显现 `···` 控制钮；移开鼠标 `500ms` 后自动缩回（暂停或打开浮卡时锁定展开）。
- 红色停止钮融合进声波交互体：**单击**（`<450ms`）暂停/继续；**长按**（`≥650ms`）触发**样式 A 胶囊外环顺时针绯红描边充能**，满圈干脆停止、松手立即取消。
- `仅定稿` 与 `双语字幕` 全部移入 `···` 二级毛玻璃控制卡（共 4 个 iOS 开关 + 字号步进 + 背景深浅滑块 + 复制/+词表/历史 + 底部手势轻提示）。

## 2.6.4 视频悬浮控制条 · 极简灵动岛重设计（方案 1）

- 按方案 1（极简灵动岛）彻底重构视频悬浮控制条 `#bar`：保留左侧横向 Apple Siri 虹彩流动声波条（修复径向光晕垂直裁边，支持点击暂停/继续），外胶囊 `394 × 44px` 全圆角（`r=22`），内按钮 `30px`（`r=15`）实现 7px 同心圆角留白，表层仅保留 `仅定稿`（带柔紫微光圆点）、`双语/中文`、`···` 与柔和绯红 `■` 停止钮。
- 新增 `IslandPopover` 二级毛玻璃控制卡（点击 `···` 在按钮上方弹出、点外部或穿透时自动收起），收纳 iOS 风开关（`双行滚动`、`鼠标穿透`）、`字号 −/22/+` 步进器、`深浅` 百分比滑块（45%–96% 实时联动）及 `复制 / +词表 / 历史` 三宫格快捷卡片。

## 2.6.3 下拉菜单、右键菜单、气泡提示与提示弹窗全量美化

- 彻底重构所有 `QComboBox` 展开下拉框（主面板播放设备/识别档位/检查间隔 + 设置弹窗 4 处下拉）：采用无框透明容器 + `QStyledItemDelegate` 圆角卡片，消除原生灰白直角双边框，支持宽松行高与柔紫悬停/选中态（浅/深色双适配）。
- 通过 `globalPopupStyle()` 全局统一美化系统托盘右键 `QMenu`、文本框右键菜单、`QToolTip` 悬停气泡与所有 `QScrollBar` 细圆角滚动条。
- 全部 `QMessageBox` 警告/提示弹窗替换为统一的无边框圆角 `showNotice()` 对话框。

## 2.6.2 全弹窗与浮窗视觉精修

- 修复「下载组件」白字白底不可见按钮 bug（改用 `#packCard` 隔离样式，并区分紫色「下载」与翡翠「✓ 已安装 · 重下」状态，新增可用磁盘空间显示）。
- 修复「不透明度滑块气泡」外框泄漏至 `QSlider` 的问题（`#opacityPop`）。
- 重构「引擎设置」弹窗为无边框圆角 **3 分段标签页**（`引擎与模型` / `全局快捷键` 2×2 网格 + 恢复默认 / `API 与插件`），全部下拉框改用矢量箭头 `StyledCombo`，状态横幅去 emoji 化，自定义深浅复选框（`assets/check.svg`）与禁用态 `:disabled` 样式，弹窗高度从 `643px` 降至 `440px`。
- 「自定义词表」升级为无边框圆角弹窗，修复深色提示文字低对比度并新增规则计数徽章与「+ 插入示例」。
- 「本次记录」新增居中空态引导、搜索框放大镜图标、标题栏分割线与温和红「清空」按钮；深色「网页框选」右卡新增清晰描边；视频浮窗切换为磨砂半透明紫徽章并收紧间距；穿透胶囊新增矢量锁图标。

## 2.6.1 UI 精致打磨与深色模式

- 修复 `GPU · qwen2` 截断（改用 `completeBaseName()` 格式化为 `GPU · Qwen2.5 3B`，带就绪/加载状态圆点并可点击直接切换模型或下载组件）。
- 新增 **深空靛蓝深色主题**（标题栏一键 ☀/☾ 切换，主面板、记录窗、设置/词表/下载器弹窗全适配，状态持久化至 `window/darkMode`）。
- 重构标题栏 `2.6.1` 胶囊徽章与 ⚙ 设置入口；统一底部按钮风格并留足右侧安全区，彻底消除与右下角 `QSizeGrip` 的重叠。
- 「字幕样式」三组清晰分隔：`[仅定稿] [双行] [穿透]` ｜ 一体式分段开关 `(双语 | 仅中文)` ｜ `◐ 82%`（点击弹出滑块气泡） + `− 22 +`。
- 预览卡片升级为磨砂玻璃角标 + 内描边 + 拖拽横条，支持点击切换单/双行与滚轮调字号；主按钮新增弥散紫调投影。

## 2.6.0 新特性与优化

- **本地大模型速度与译质全面升级**：
  - **连接复用与启动预热**：`src/online.cpp` 复用 `thread_local QNetworkAccessManager` 长连接，后台监控线程检测到 `llama-server` 就绪后自动预热（启用 `-fa auto -ctk q8_0 -ctv q8_0 --cache-reuse 64` 量化 KV 并复用共享前缀）。
  - **词表与上下文注入**：用户自定义词表 `glossary.txt` 与内置术语同时注入本地大模型 prompt；实时音频翻译携带上一句英中上下文提高代词连贯度，并向 Whisper 注入 `initial_prompt` 减少技术词听错。
  - **真正批量翻译 + 独立队列**：`/translate-batch` 改用单次编号批量 prompt（解析异常自动回退逐句/Argos），并独立运行在 `bridgeJobs` 队列，不再与实时音频/OCR 争抢线程或被 `jobs.cancel()` 中断；空闲卸载拉长至 5 分钟。
  - **可选文本/OCR 大模型润色 & 模型档位切换**：在「引擎设置」可自由选择 `.gguf` 档位（如 `1.5B` / `3B`）并按需开启文本翻译与框选 OCR 大模型润色。
- **多站浏览器插件 `2.6.0`**：新增 **Bilibili 整轨字幕预译** 与 **HTML5 `<track>` WebVTT 整轨预译**，YouTube 自动字幕（ASR）支持碎句合并，预译窗口按视频倍速自适应扩展，弹窗新增实时轨道/预译进度/缓存诊断。
- **安全、热键与分发优化**：
  - 自定义 API Key 改用 **Windows DPAPI** 加密保存（`online/apiKeyEnc`），旧明文自动迁移并清除。
  - 全局热键（默认 `Ctrl + F8..F11`）支持在「引擎设置」自定义并即时重注册。
  - 新增「下载组件」对话框（清华 PyPI 镜像 CUDA 12.1 + ModelScope `Qwen2.5-1.5B/3B`），支持断点续传与 SHA-256 校验；构建脚本自动裁剪 `llm\` 内无关 CLI 工具节省体积；`tools/setup.iss` 支持 `/DLite=1` 生成可直传 GitHub Releases 的轻量版安装包。
  - 修复快捷方式启动时「打开插件目录」与「快速上手」路径依赖工作目录的问题；音频 `hardCut` 支持静音谷底自适应 0 重叠切分。

## 2.5.1 新特性与修复

- **双引擎自动切换（可在「引擎设置」自由选择，不强制）**：
  - **网页字幕 0 延迟直读**：内置本机 `127.0.0.1:18432` 桥接服务（`src/bridge.{h,cpp}`）与 Chrome/Edge 扩展（`extension/`），支持 YouTube / TED / B站 / Coursera / HTML5 `<track>`，直读字幕时间轴并分批预译（`● 同频`），严格校验扩展/本地 `Origin` 防止外部网页伪造。
  - **GPU 加速音频流式**：自动检测 NVIDIA CUDA（`cuda\cublas64_12.dll`）并在 GTX 1660 SUPER 上将 `small.en` 推理提速约 3×（`RTF ≈ 0.07`），无独显自动回退 CPU INT8；默认 `双行 + 仅定稿` 零队列等待，含谷底防碎切、重复幻觉去重与草稿前缀稳定。
- **100% 纯本地 `Qwen2.5-3B` 翻译引擎**：可选在 `llm\` 放置 `llama-server.exe`（Vulkan）与 `.gguf` 模型，随译伴自动启停（Windows Job Object 防僵尸回收显存），口语译文大幅优于轻量 Argos；同时保留 Argos 与可选自定义 OpenAI 兼容 API（仅自定义 API 时 Key 明文存于 `preferences.ini`）。
- **界面与体验**：Apple Siri 风格 60 FPS 动态声纹（`SiriWave`）、穿透安全胶囊、实时联动预览、滑动标签动画、文本页 `.txt`/`.md`/`.srt` 导入与拖拽及宽屏左右双栏（`≥880px`）、无边框圆角记录窗（实时计数、时间戳、精准行映射删除与去重撤销）、自定义词表 `glossary.txt`。
- **2.5.1 稳定性修复**：补全 `build.ps1` / `build.py` / `Run.ps1` 的 `Qt6Network`、`浏览器插件` 与可选 `cuda`/`llm` 拷贝；消除 `Panel::submit()` 跨线程数据竞争；加固本地桥接 `Origin` 校验、路由 `404`、取消兜底 `503` 与 LLM 断连熔断秒回退；扩展批译降为 8 条并限制缓存上限。

## 2.1 修复与使用说明

- 网页保留金额、时间、百分比、编号和单字母值。复制与历史不会再过滤纯数字行。
- 邮箱、URL、编号、负数和货币符号在翻译前保护，恢复后检查数字一致性。无法可靠还原时显示“请核对原文”并保留原句。离线模型仍可能误解一般词义，请对照英文。
- 语音暂译带有明确标记。字幕工具栏的“定”按钮可切换仅看定稿。疑似回声会重识别，耗时可能高于普通短句。
- 文本切页后恢复未完成任务。长文分批追加，减少界面停顿。历史保留最近 120 个句对，暂停同页不再重复入库。
- 高缩放采用紧凑布局，收起预览。小窗口下设置区可滚动，主按钮保持可见。文本编辑框可用 Tab 切到按钮。
- 重复启动只唤回当前会话。历史窗口遮住选区时暂停读取，移开后自动重读。设备失效后重新发现播放设备并提示确认。
- 加入 19 项评估对应的回归用例及额外反例。2.1.0 在 12 组配置下通过 126 项断言。详见 [修复记录](docs/fixes-2.1.md)。

## 开始使用

从 [Releases](https://github.com/FelixSolomonLiu/YiBan/releases/latest) 下载文件名以 `Windows-x64-Setup.exe` 结尾的安装包。它包含语音模型、翻译模型和运行环境。安装后打开**译伴**，不用注册账号、填写 API 密钥或安装 Python。

| 快捷键 | 操作（可在「引擎设置」自定义） |
| --- | --- |
| **Ctrl + F8** | 启动或停止英文视频翻译 |
| **Ctrl + F9** | 框选或重选屏幕上的英文区域，按 Esc 取消框选 |
| **Ctrl + F10** | 暂停或继续当前翻译 |
| **Ctrl + F11** | 停止并返回主窗口 |

### 看视频

先播放英文视频，再按 **Ctrl + F8**。程序读取当前播放设备上的声音，耳机也能用。使用鼠标拖动字幕，滚轮调节字号，移入字幕区域可切换双语、调整底色或复制译文。说话过程中会先显示临时译文，停顿后再校正整句。

<p align="center"><img src="docs/subtitles.png" width="800" alt="测试视频暂停翻译时的中英字幕和工具栏"></p>

### 读网页

按 **Ctrl + F9**，在网页上拖动框选一栏英文。屏幕选区中的内容改变后，浮窗会自动更新。需要慢慢读时，可以按 **Ctrl + F10** 暂停。移动浏览器窗口后请重选区域。

<p align="center"><img src="docs/reader.png" width="440" alt="英文图书馆介绍和对应的中文翻译"></p>

也可以直接在**文本翻译**页输入或手动粘贴英文。程序不会后台监听剪贴板。一次最多处理 24,000 个字符。

## 译文来自哪里

| 步骤 | 本机组件 | 对应代码 |
| --- | --- | --- |
| 英文转简体中文 | [Helsinki-NLP 的 OPUS-MT](https://github.com/Helsinki-NLP/Opus-MT)，使用 [Argos Translate](https://github.com/argosopentech/argospm-index) 的英中 1.9 模型包，由 SentencePiece 分词、CTranslate2 推理。常见网页按钮另有内置词表。 | [engine.cpp](src/engine.cpp) |
| 声音转英文 | WASAPI 播放回环、Silero VAD 和 [OpenAI Whisper](https://github.com/openai/whisper)。快速与精细模式使用 SYSTRAN 转换的 [base.en](https://huggingface.co/Systran/faster-whisper-base.en) 和 [small.en](https://huggingface.co/Systran/faster-whisper-small.en)。 | [audio.cpp](src/audio.cpp) · [segments.cpp](src/segments.cpp) · [engine.cpp](src/engine.cpp) |
| 画面转英文 | Windows OCR，使用系统的英语识别组件 | [reader.cpp](src/reader.cpp) |

## 隐私与使用边界

- 语音、屏幕文字和译文在本地处理。应用不调用在线翻译服务，不打开麦克风，也不把录音和截图写入文件。
- 历史列表保留本次运行中最近的 500 条视频 / 120 条网页 / 120 条文本记录。退出后清空。字号、播放设备、热键等偏好保存在 `%LOCALAPPDATA%\YiBan\preferences.ini`；若启用自定义 API，API Key 经 Windows DPAPI 加密存储。
- 按播放设备采集混合声音，其他应用也可能被听到。切换耳机后请重新选择设备并开始翻译。
- 框选模式固定读取屏幕坐标，不修改网页结构。切换到其他应用前可暂停。两种实时模式一次运行一种。
- 支持英语到简体中文。噪声、口音、专有名词、多栏排版和小字号都可能带来错误。部分受保护内容无法采集。独占全屏可能遮挡浮窗。

## 从源码构建

需要 Windows x64、PowerShell 7.2 以上、Visual Studio 2022 或 Build Tools 的 C++ 桌面开发工作负载（含 MSVC v143、CMake、Ninja 和 Windows 10/11 SDK）。建议使用 Windows 11。网页翻译和 OCR 测试需要系统的英语 OCR 组件。制作安装包还需要 [Inno Setup 6](https://jrsoftware.org/isdl.php)。

```powershell
git clone https://github.com/FelixSolomonLiu/YiBan.git
Set-Location YiBan
pwsh -File .\tools\build.ps1
# 或使用跨版本 Python 3（无需 PowerShell 7）：
python .\tools\build.py
& ".\build\YiBan\译伴.exe"
```

第一次构建会下载并校验 [21 项依赖和模型文件](tools/artifacts.json) 的 SHA-256。下载缓存保存在 `.cache`，本机 SDK 和模型放在 `.deps`。使用 Qt 官方二进制 SDK，静态编译 SentencePiece。CTranslate2、ONNX Runtime 和 Silero 的官方发行包作为归档使用，只读取原生 DLL、模型和许可文件。无需安装 Python 或 pip。

[构建脚本](tools/build.ps1) 运行 CMake、原生测试并生成 `build\YiBan`。移动程序时请保留整个目录。再次打包前请先移走已有的 `build\YiBan`。加 `-SkipPrepare` 可复用已准备好的 SDK。加 `-Installer` 会在 `dist` 生成安装包。Inno Setup 编译器可位于当前用户默认安装目录或 PATH。

制作安装包时，脚本会重新识别编译器并从头编译，以保证安装包内的程序与当前源码一致。

### 测试

```powershell
& ".\build\run\native_tests.exe"
& ".\build\run\desktop_tests.exe"
$wav = (Resolve-Path ".\sample.wav").Path
& ".\build\run\native_tests.exe" $wav
& ".\build\run\native_tests.exe" --precise $wav
```

- 原生测试覆盖分句、按钮词表、网址、短句重复、内存图片英文 OCR、英中翻译、静音检测和模型加载。另可传入一组绝对路径的 16 kHz 单声道、16 位 PCM 英文 WAV 文件，自备音频。计时包含预热后的语音识别和整句翻译，不含等待说话、分段和界面绘制。
- 桌面测试需要已解锁的交互桌面和英语 OCR。它在屏幕上显示程序自己的测试卡片，检查文本输入、历史记录、网页选区、暂停恢复和停止。请先退出正在运行的译伴。也可以给构建脚本加 `-DesktopTest`。
- 验证音频回环时，播放包含清晰英文人声的视频，按 Ctrl + F8，核对字幕及本次记录。Ctrl + F10 暂停后不应继续采集，Ctrl + F11 应关闭浮窗并返回。

## 许可

本项目原创代码以 [MIT](LICENSE) 发布。第三方软件和模型分别适用其原有许可。英中模型是 Jörg Tiedemann 和 Santhosh Thottingal 的 OPUS-MT，按 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 使用。保留模型、分词器和说明，省略未使用的 Stanza 数据，程序自行处理分句与标点。详见[组件与模型说明](licenses/组件说明.txt)和 [licenses](licenses) 目录。Qt 6.9.3 采用 LGPL v3 动态链接，可替换对应 DLL。

### 完整回归

源码构建后，在已解锁桌面运行。测试会显示临时卡片和浮窗。不能与日常译伴同时运行。

```powershell
pwsh -NoProfile -File .\tests\regression\Run.ps1 -Repo . -Suite all
```

测试包含文本任务、原文数字和标识符、两档语音切片、网页、缩放、窗口、错误恢复、长文压力及独立评审反例。脚本返回 2 表示有未通过断言，其他执行错误要先排查运行环境。测试通过不代表所有网页与语音都无误。
