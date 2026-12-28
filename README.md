<p align="center"><img src="app/logo.png" width="76" alt="译伴图标"></p>

<h1 align="center">译伴 · YiBan</h1>

<p align="center">在 Windows 上看英文视频、读英文网页。双语字幕和框选翻译都在电脑上运行。</p>

<p align="center"><a href="https://github.com/FelixSolomonLiu/YiBan/releases/latest"><strong>下载 Windows x64 版</strong></a>　·　<a href="#从源码构建">从源码构建</a>　·　<a href="https://github.com/FelixSolomonLiu/YiBan/issues">反馈问题</a></p>

<p align="center"><img src="docs/main.png" width="550" alt="视频声音模式的主界面与字幕样式预览"></p>

## 开始使用

从 [Releases](https://github.com/FelixSolomonLiu/YiBan/releases/latest) 下载文件名以 `Windows-x64-Setup.exe` 结尾的安装包。它包含语音模型、翻译模型和运行环境。安装后打开**译伴**，不用注册账号、填写 API 密钥或安装 Python。

| 快捷键 | 操作 |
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

也可以直接在**文本翻译**页输入或手动粘贴英文。程序不会后台监听剪贴板。

## 译文来自哪里

| 步骤 | 本机组件 | 对应代码 |
| --- | --- | --- |
| 英文转简体中文 | [Helsinki-NLP 的 OPUS-MT](https://github.com/Helsinki-NLP/Opus-MT)，使用 [Argos Translate](https://github.com/argosopentech/argospm-index) 的英中 1.9 模型包，由 SentencePiece 分词、CTranslate2 推理。常见网页按钮另有内置词表。 | [translate.py](app/translate.py) |
| 声音转英文 | WASAPI 播放回环、Silero VAD 和 [OpenAI Whisper](https://github.com/openai/whisper)。快速与精细模式使用 SYSTRAN 转换的 [base.en](https://huggingface.co/Systran/faster-whisper-base.en) 和 [small.en](https://huggingface.co/Systran/faster-whisper-small.en)。 | [listen.py](app/listen.py) |
| 画面转英文 | Windows OCR，使用系统的英语识别组件 | [reader.py](app/reader.py) |

## 隐私与使用边界

- 语音、屏幕文字和译文在本地处理。应用不调用在线翻译服务，不打开麦克风，也不把录音和截图写入文件。
- 历史列表保留本次运行中最近的 120 条记录。退出后清空。字号、播放设备等偏好保存在 `%LOCALAPPDATA%\YiBanLive\settings.json`。
- 按播放设备采集混合声音，其他应用也可能被听到。切换耳机后请重新选择设备并开始翻译。
- 框选模式固定读取屏幕坐标，不修改网页结构。切换到其他应用前可暂停。两种实时模式一次运行一种。
- 支持英语到简体中文。噪声、口音、专有名词、多栏排版和小字号都可能带来错误。部分受保护内容无法采集。独占全屏可能遮挡浮窗。

## 从源码构建

在 Windows x64 上使用 **64 位 Python 3.12**、pip 和系统的 .NET Framework 4.x C# 编译器。生成安装包还需要 [Inno Setup 6](https://jrsoftware.org/isdl.php)。运行环境建议使用 Windows 11，网页模式需要系统已安装英语 OCR。

```powershell
git clone https://github.com/FelixSolomonLiu/YiBan.git
Set-Location YiBan
py -3.12 tools/build.py
& ".\build\YiBan\译伴.exe"
```

首次构建需联网。脚本校验 [依赖的版本和 SHA-256](requirements.txt) 以及 [模型和 Python 运行时的 SHA-256](tools/artifacts.json)，再到临时目录安装依赖。下载缓存位于 `.cache`，模型不会提交到 Git。发布目录为 `build\YiBan`，移动时请保留整个目录。重新构建前先将旧发布目录移走。

若需要同时生成安装包，首次构建时把构建命令改为 `py -3.12 tools/build.py --installer`。已有构建目录时，可以直接使用 Inno Setup 编译 [tools/setup.iss](tools/setup.iss)，输出位于 `dist`。

### 测试

```powershell
py -3.12 -m unittest discover -s tests
& ".\build\YiBan\runtime\python.exe" -B -X utf8 tests/smoke.py
```

第一条命令测试英文分句、标题分离、长行处理和取消行为。第二条使用构建出的运行环境，验证本地翻译、内存图片 OCR、语音活动检测和两套语音模型加载。可以向第二条命令附加一段 16 kHz 单声道、16 位 PCM 的英文 WAV 路径来测试识别与翻译。

## 许可

本项目原创代码以 [MIT](LICENSE) 发布。第三方软件、模型及其许可独立保留。英中模型来自 OPUS-MT，原模型按 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) 许可使用。作者为 Jörg Tiedemann 和 Santhosh Thottingal。模型包未包含无需使用的 Stanza 分句数据，程序使用自己的分句逻辑。

[feature_extractor.py](app/feature_extractor.py) 来自 SYSTRAN 的 [faster-whisper 1.2.1](https://github.com/SYSTRAN/faster-whisper)，保留[上游 MIT 许可](licenses/faster-whisper.txt)。详见[第三方组件与模型说明](licenses/组件说明.txt)和 [licenses](licenses) 目录。
