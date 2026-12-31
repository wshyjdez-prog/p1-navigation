# LinuxVoiceAdapter 设计说明（第 3 次作业 · 1 号）

最后更新：2027-01-01（Asia/Shanghai）。负责人：1 号。关联：`DEC-20261231-1-voice-asr-01`（识别引擎由 Vosk 换成 **sherpa-onnx + X-ASR + SenseVoice**）、`DEC-20261226-1-voice-asr-01`（多候选、词表与读音容错）、`DEC-20261123-1-voice-backend-01`（播报选定 **Piper**）、`NAVIT-20261123-1-voice-01`（Navit 对标）、X09（G10 语音：G10 未提供接口，按组员 1 要求以开源本地语音代替）。

## 1. 任务要求与实现范围

任务书第 3 次作业要求：`speak()` 调用本地 TTS、`listen()` 调用本地 ASR，设置中文语言环境，语音回调通过 FFI 传回核心层，注意语音服务生命周期；声明 MICROPHONE 权限，离线数据包随应用分发。

| 要求 | 实现 | 证据 |
| --- | --- | --- |
| speak() 本地 TTS | `p1_voice_speak()` → Piper（VITS 神经网络，onnxruntime，常驻子进程）中文音色 zh_CN-huayan-medium | `voice-adapter` 测试 `[tts piper]` |
| listen() 本地 ASR | `p1_voice_listen()` → sherpa-onnx 2.0.4：说话时由 X-ASR 中英流式模型出字幕并判断是否说完，说完后由 SenseVoice-Small 识别整句 | `voice-adapter` 测试 `[asr sherpa-onnx]` |
| 中文语言环境 | 只接受 `zh*` 语言；普通话音色与普通话识别模型 | `p1_voice_create` 拒绝 `en-US` |
| 回调经 FFI 传回核心层 | 纯 C ABI `include/contracts/VoiceFfi.h`，`libp1_voice.so` 只导出 11 个 `p1_voice_*` 符号；纯 C 程序可直接使用 | `voice-ffi-c-smoke`（C99 程序）；`nm -D` |
| 服务生命周期 | 异步初始化、按子系统报告就绪/失败、排队/打断/取消、destroy 回收线程与服务连接、销毁后不回调 | `[destroy while speaking *]`、`[destroy in callback]` |
| MICROPHONE 权限 | 运行时探测音频服务与默认输入源；拒绝/无设备时以错误事件结束；应用内首次使用征得同意；Flatpak 声明 `--socket=pulseaudio` | `[microphone permission/device]`；`packaging/flatpak/` |
| 离线数据包随应用分发 | 语音模型/音色安装到 `share/p1-navigation/voice`，适配器按 `<exe>/../share/...` 查找；`tools/fetch-voice-deps.sh` 按 SHA256 复现 | `cmake --install` 检查（见第 7 节） |

导航引导与语音控制经 `VoiceNavigationBridge` 只连接 4 号 `NavigationController` 公共契约。4 号状态机尚未实现，因此本次用只实现契约的 `FakeController` 验证（`voice-bridge` 测试）；**接入真实状态机属于 4 号交付后的集成项**。

## 2. 结构

```text
导航核心 / Qt 应用                     libp1_voice.so（C ABI）
┌─────────────────────────────┐        ┌──────────────────────────────────────────┐
│ VoiceNavigationBridge        │        │ p1_voice_create/speak/listen/cancel/...   │
│  引导→播报文本、指令→契约命令 │        │  ┌ tts 线程：PiperTts（常驻 piper 子进程）  │
│ VoiceService（QObject）       │──C ABI─▶│  ├ asr 线程：SherpaAsr（两个识别模型）     │
│  回调→QueuedConnection→主线程 │◀─回调──│  └ dispatch 线程：唯一调用回调的线程      │
│ VoicePage（路由 "voice"）     │        │ AudioIo：PulseAudio 播放/采集、WAV 读写   │
└─────────────────────────────┘        └──────────────────────────────────────────┘
```

| 路径 | 作用 |
| --- | --- |
| `include/contracts/VoiceFfi.h` | FFI 契约：错误码、事件、配置、10 个函数、线程/所有权/生命周期规则 |
| `src/pal/linux/voice/LinuxVoiceAdapter.cpp` | C ABI 实现：三线程、请求队列、打断/取消、初始化与销毁顺序 |
| `src/pal/linux/voice/AudioIo.*` | libpulse-simple 播放/录音、麦克风探测（libpulse introspect）、WAV、16 kHz 重采样 |
| `src/pal/linux/voice/backends/PiperTts.cpp`、`SherpaAsr.cpp` | 选定的两个引擎（试验过的 espeak-ng、speech-dispatcher、whisper.cpp 和原来的 Vosk 已删除） |
| `src/pal/linux/voice/tools/VoiceBench.cpp` | 经 C ABI 的基准程序 |
| `src/app/voice/VoiceService.*` | Qt 封装：按需启动、代际号丢弃旧实例残留信号 |
| `src/app/voice/VoiceNavigationBridge.*` | 引导播报去重、紧急打断、指令解析与分派 |
| `src/app/voice/VoicePage.*` | 语音助手页面 |

## 3. FFI 契约要点

- **线程**：所有函数线程安全、不阻塞在合成/识别上（`p1_voice_destroy` 除外）。回调只在适配器内部分发线程上串行调用，绝不在 `p1_voice_*` 调用栈内同步回调，所以调用方可以持锁调用 API。
- **回调内可做的事**：可以再次 speak/listen/cancel；不能 destroy（返回 `P1_VOICE_ERR_IN_CALLBACK`，不做任何事）。
- **所有权**：配置字符串与 speak 文本在调用期间复制；事件结构与 `text` 由适配器拥有，仅在回调期间有效。
- **初始化**：`create` 立即返回，TTS、ASR 在各自线程加载；每个子系统各发一次 `SERVICE_READY` 或 `SERVICE_ERROR`（`text` 以 `tts=`/`asr=` 开头）。一侧失败不影响另一侧（如识别模型缺失时仍可播报）。初始化前提交的 speak 会排队；listen 立即开始录音，等模型载入后再识别已录到的声音，所以 `LISTEN_STARTED` 可能早于 `asr=` 的 `SERVICE_READY`。
- **打断与取消**：`P1_VOICE_SPEAK_INTERRUPT` 取消当前播报并清空队列（偏航、到达等紧急提示使用）；`p1_voice_cancel(id)` 取消指定请求，`id=0` 取消全部。
- **销毁顺序**：标记关闭 → 取消排队/在途请求（排队的立即产生 `*_CANCELLED`）→ 停止并 join tts/asr 线程（关闭 TTS 服务连接/子进程、释放模型）→ 送完已排队事件 → join 分发线程 → 释放。返回后保证无回调，`user_data` 可释放。
- **子进程所有权**：每个适配器拥有自己的 Piper 子进程（`posix_spawn`，stdin 写一行文本、stdout 读回 WAV 路径，模型只加载一次）。tts 线程屏蔽 SIGPIPE，子进程意外退出时播报以错误事件结束而不终止应用；销毁时关闭 stdin、等待退出（2 s 后 SIGKILL）并删除临时目录。

Qt 侧 `VoiceService` 在分发线程上只复制数据，再用 `QMetaObject::invokeMethod(self, …, Qt::QueuedConnection)` 交给主线程；每次 start/stop 增加代际号，旧实例迟到的信号被丢弃。

## 4. 识别流程

一次 `listen()` 打开输入（麦克风 16 kHz 单声道，或测试 WAV 自动重采样）→ 每 100 ms 送入流式识别 → 有新的中间结果时发 `LISTEN_PARTIAL` → 最后一个字之后静音 0.8 秒算说完（或 `stop_listening()`、超时、WAV 结束）→ 关闭麦克风，识别整句 → `LISTEN_RESULT`（`candidates` 为各个候选，以换行分隔，第一个与 `text` 相同）。没有文本时以 `NO_SPEECH`/`TIMEOUT` 错误结束。`stop_listening()` 用于按住说话松开，`timeout_ms` 默认 10 s。

模型在单独的线程中载入，需要 2 到 3 秒。这期间已经在录音，所以启动后马上说的话不会丢，也可以取消。

### 4.1 候选与词表（2027-01-01 起）

同一段声音得到最多 3 个候选，按可信程度排列：

1. **整句**：说完后由 SenseVoice-Small 识别全部声音。它最准，但不支持热词。
2. **带热词**：X-ASR 流式识别，偏向 `p1_voice_set_vocabulary(adapter, phrases, places)` 给出的固定短句和附近 3,000 个地名，用来写对地名。含模型不认识的字的地名会跳过。
3. **自由**：X-ASR 流式识别，不加热词。实时字幕和是否说完由它判断；它没有听到话时，不采用其他候选，以免从噪声里凑出一句。

是否说完不能由带热词的一路判断：热词会让它提前认定一个字，其后的空白被误当成说完，整句只剩一个字。

候选会去掉标点、中文之间的空格，以及首尾的语气词（呃、嗯、啊等）。

固定参数：搜索路径 8 条（默认的 4 条太少，热词不起作用）、热词分值 1.5、句末静音 0.8 秒（更短时真人的停顿会被当成说完）、录音突然结束时补 1.5 秒静音（否则丢最后几个字）。取值依据见 `DEC-20261231-1-voice-asr-01`。

之后由 `VoiceInterpreter` 选择：先取听得懂、并且地图上有同名地点的候选；没有时按读音查找（`VoiceSound.*`：cpp-pinyin 转成不带声调的拼音，rapidfuzz-cpp 比较，相似度至少 88）。听到的与找到的读音不同，就先问用户。

安卓端 `SherpaEars.kt` 用同样的模型和做法，识别整句用 4 个线程（Linux 用 2 个）。

## 5. 导航桥接

| 输入 | 行为 |
| --- | --- |
| `guidanceUpdated` | 同一 `index` 只播一次；暂停时不播；文本为空时按动作类型和距离生成（如“前方300米右转”，距离按 10/50 米取整，1 km 以上用公里） |
| `OffRouteDetected` / `Arrived` / `NavigationAborted` / `NavigationPaused` | 打断式播报 |
| `RouteUpdated` | 播“已为您重新规划路线”，并重置引导序号（新路线序号重新开始） |
| `NavigationStopped` | 取消全部播报 |
| 识别“暂停/继续/停止导航” | 直接调用契约 `pause()`/`resume()`/`stop()` |
| 识别“开始导航/重新规划/导航到某地/放大缩小” | 发信号交给应用层，桥接不越权构造规划请求 |
| 识别“还有多远” | 读 `snapshot().remainingDistanceM/DurationSec` 回答 |

**地图页模拟导航的引导播报（2026-12-02）**：应用内尚无 `NavigationController` 实例，地图页导航由 `SimulatedDrive` 驱动，其引导播报不经 `guidanceUpdated`，而是由 `src/app/guidance/`（`RouteGuidance` 生成机动点与限速区间，`GuidanceAnnouncer` 按匹配位置调度，`DEC-20261202-1-guidance-maneuver-01` 方案 B）产生句子，经 `SimulatedDrive::announcement` → `MainWindow` → `VoiceNavigationBridge::announce()` 送入本适配器（受“关闭语音播报”控制，紧急句打断）。规则见 design.md“导航语音引导（v1.6）”。

**指令解析**（`VoiceCommands.cpp`，2027-01-01 扩充）：

1. 繁体转简体，去掉标点和空格，再去掉句首的客套话（“你能不能帮我”）和句尾的语气词（“吧”“呀”）。“酒吧”的“吧”、“好又多超市”的“好”不去掉。
2. 从上到下看规则表，先匹配的生效。顺序从具体到一般，“关闭语音播报”不会被当成“停止导航”。
3. 取出地名后，去掉前后的虚词（“一个”“那边”）。“去…”“…在哪”这类闲聊里也常见的句式，还要检查像不像地名，“去上班”“最近天气”就不算。“导航到…”“终点设为…”不检查。

“去…怎么走”“…有多远”只规划路线，不开始导航。规则表导出为 `resources/voice/command-rules.json` 给安卓用，格式见 [接口文档第 8.2 节](server-api.md)。检查结果见 [指令理解的检查](verification/voice-commands/README.md)。

## 6. 麦克风/定位权限与分发声明

任务书中的 LOCATION/MICROPHONE 不是 Linux 通用配置键，按分发方式分别落实：

| 分发方式 | MICROPHONE | LOCATION（4 号主责，1 号汇总） | 状态 |
| --- | --- | --- | --- |
| 原生安装（CMake install / 压缩包） | 无系统级逐应用授权；应用内首次“开始说话”时征得同意（本次会话有效），运行时 `p1_voice_check_microphone()` 探测音频服务与默认输入源（监视源判为“无真实麦克风”） | GeoClue2 按 desktop id `p1-navigation` 由桌面代理授权；已安装 `share/applications/p1-navigation.desktop` | 已实现并测试 |
| Flatpak | `--socket=pulseaudio`；未授予时连接失败 → `PERMISSION_DENIED`/`DEVICE` 错误事件 | `--system-talk-name=org.freedesktop.GeoClue2` | 清单模板 `packaging/flatpak/cn.p1.Navigation.yml`，**未验证**（环境无 flatpak-builder） |

拒绝/不可用的行为已测：音频服务不可达（`PULSE_SERVER` 指向不存在的 socket，模拟沙箱未授予）时 `listen()` 以 `DEVICE`/`PERMISSION_DENIED` 错误事件结束，不崩溃、不挂起。

## 7. 依赖、构建与离线资源

`tools/fetch-voice-deps.sh` 下载并按 SHA256 校验 sherpa-onnx 2.0.4（Linux 库与安卓 aar）、X-ASR 480 ms int8 模型、SenseVoice-Small int8 模型、Piper 2023.11.14-2 与 zh_CN-huayan-medium。内容放在 `third_party/voice/`（已 gitignore，不进 Git）。系统包只需 `libpulse-dev`（以及解压用的 `bzip2`）。

缺少 sherpa-onnx 库时 CMake 配置报错；缺少离线资源时给出警告（运行时报告 `MODEL_MISSING`）。`cmake --install` 安装 `bin/p1-navigation`、`lib/libp1_voice.so*`、`lib/libsherpa-onnx-c-api.so`、`lib/libonnxruntime.so`、`share/p1-navigation/voice/`（离线资源）、`share/applications/p1-navigation.desktop` 与 `include/p1-navigation/VoiceFfi.h`；可执行程序 RPATH 为 `$ORIGIN/../lib`。资源查找顺序：配置 `resource_dir` → 环境变量 `P1_VOICE_RESOURCE_DIR` → `<exe>/../share/p1-navigation/voice` → 源码树 `third_party/voice/resources`（开发构建）。

许可：sherpa-onnx 与 X-ASR 模型 Apache-2.0，其中的 onnxruntime MIT；SenseVoice-Small 用 FunASR 模型开源协议 1.1，允许分发，但须注明出处和作者并保留模型名，已写入 `packaging/linux/third-party.txt` 和安卓的“开源说明”。Piper MIT（其包内的 espeak-ng 为 GPL-3.0、onnxruntime MIT，作为独立进程使用，不链接进本组程序）；zh_CN-huayan 音色许可未核实，正式发布前须查阅 rhasspy/piper-voices 的 MODEL_CARD。安装体积约 540 MiB（SenseVoice 229 + X-ASR 162 + sherpa-onnx 库 33 + Piper 52 + 音色 61）。内存：载入后约 500 MiB，载入时峰值约 610 MiB；第一次使用语音时才载入，停止语音服务后归还。

## 8. 测试

| CTest | 内容 |
| --- | --- |
| `voice-ffi-c-smoke` | C99 程序经 FFI 创建→Piper 播报→等待回调→销毁 |
| `voice-adapter` | 135 项检查：多候选、词表；模型载入期间就开始录音和取消；播报/初始化前排队/打断/排队取消/参数；识别/静音/忙/取消；识别模型缺失时降级（播报仍可用）；回调内销毁被拒；播报中销毁（约 20 ms，销毁后零回调）；两实例并存；未知后端；音频服务不可达；在识别结果回调中立即再次 listen（3 次，回归测试） |
| `voice-bridge` | 949 条例句解析、规则文件与正则表达式检查、多候选选择、同音字纠正、按读音找地名、否定的话、播报文本格式、引导去重/暂停/偏航打断/重算重置/关闭播报、“暂停/停止导航”语音经识别后驱动控制器、剩余距离回答、服务 stop/restart、默认后端 |

**限制**：统一虚拟机（Hyper-V）没有声卡，PipeWire 只有 `auto_null` 输出与其监视源。播放实际送到空设备（按实时推进），但**真实扬声器听感与真实麦克风识别未验证**；识别质量用公开的真人录音和合成语音测得，没有车内噪声和方言；真实麦克风需在有麦克风的机器上补测。

## 9. 方案对比结果

三种候选组合（A espeak-ng+Vosk、B speech-dispatcher+Vosk、C Piper+whisper.cpp）在同一 C ABI、同一 20 句、同一虚拟机下实测：espeak-ng 普通话音色的可懂度代理很差（用其合成语音做识别 CER > 100%），Piper 为 8–11%；Vosk 的 CER 8.0%、句末延迟 58 ms，whisper.cpp base 为 10.7%、859 ms。组员 1 选定由两者组成的 **Piper + Vosk**，未选后端已删除。详见 `decision_log.md` 的 `DEC-20261123-1-voice-backend-01` 与 `docs/benchmarks/navit/NAVIT-20261123-1-voice-01.md`。

2026-12-31 至 2027-01-01 重新比较识别引擎（`DEC-20261231-1-voice-asr-01`）。上一轮只用合成语音；这次用 10 人 240 句真人录音，Vosk 的字错误率为 18.4%，X-ASR 流式为 9.9%，X-ASR 加 SenseVoice 整句为 **7.0%**。组员 1 选定最后一种，Vosk 已删除。代价是说完到出结果的中位时间由 0.7 秒增加到 1.7 秒，内存和安装包更大。见 [试验结果](benchmarks/trials/DEC-20261231-1-voice-asr-01/results.txt)。
