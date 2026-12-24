# 安卓客户端

负责人：1 号。方案见 [安卓客户端方案](android-plan.md)，接口见 [接口文档](server-api.md)，界面规范见 [design.md 第 9A 节](../design.md)。

应用只做在线功能：底图、搜索、规划、导航都来自 `p1-map-server`；语音识别和播报在手机上完成。

## 1. 构建

需要 JDK 17、Android SDK（平台 37、build-tools 36.0.0），以及仓库里的中文语音模型。模型不在 Git 中，没有时先运行 `tools/fetch-voice-deps.sh`。

1 号的虚拟机把这些工具放在 `~/Android/`，不改动系统：

```bash
export JAVA_HOME=~/Android/jdk-17 ANDROID_HOME=~/Android/Sdk GRADLE_USER_HOME=~/Android/gradle-home
```

```bash
cd android && ./gradlew :app:assembleDebug
```

安装包在 `android/app/build/outputs/apk/debug/`，只支持 64 位 ARM 手机，最低安卓 8。

发布版用 `./gradlew :app:assembleRelease` 构建，不可调试，但用构建电脑的调试密钥签名：换一台电脑构建的版本不能直接覆盖安装，要先卸载旧版。已发布的安装包见 [README](../README.md) 的“下载”。

## 2. 连接手机

手机与电脑在同一 Wi-Fi，安卓 11 或更高版本。

1. 手机：设置 → 关于手机，连续点“版本号”7 次，打开开发者选项。
2. 手机：开发者选项 → 打开“无线调试” → “使用配对码配对设备”，会显示地址、端口和 6 位配对码。
3. 电脑上运行下面的命令（换成手机显示的地址和端口），再输入配对码。只需要配对一次。

```bash
~/Android/Sdk/platform-tools/adb pair 192.168.1.23:37123
```

4. 用“无线调试”主页面上的地址和端口连接。这个端口与配对时的不同。

```bash
~/Android/Sdk/platform-tools/adb connect 192.168.1.23:41234
```

5. 把手机的 8090 端口接到电脑的服务端。手机重新连接后要再运行一次。

```bash
~/Android/Sdk/platform-tools/adb reverse tcp:8090 tcp:8090
```

6. 电脑上启动服务端（见 [部署说明](server-deployment.md) 第 3 节），手机应用用默认地址 `http://127.0.0.1:8090`。

不使用调试通道时，在应用的“设置 → 服务器”填写 `https://` 开头的地址和令牌。除本机地址外，应用拒绝不加密的 HTTP。

用完后请在手机上关闭“无线调试”。

## 3. 使用

| 操作 | 方法 |
| --- | --- |
| 选择城市 | 设置 → 城市 |
| 设置起终点 | 搜索地点，或长按地图；点右侧的定位按钮，把当前位置设为起点 |
| 导航 | 规划后点“开始导航”。打开“模拟行驶”后不使用真实定位，沿路线自动行驶 |
| 演示偏航 | 模拟行驶时长按别处的道路，选“把模拟车辆移到这里” |
| 语音 | 点麦克风，说一句话。24 种指令与 Linux 相同，见 [用户手册第 7.1 节](user-manual.md) |
| 收藏 | 长按地图，或说“把这里收藏为公司” |

按真实定位导航时可以熄屏，通知里显示下一步；到达或停止后，服务自动结束。

## 4. 隐私

- 录音只在内存中识别，不写文件、不上传。
- 会发给服务器的内容：看到的底图范围、起终点、导航时的定位、需要服务器理解的指令文字。收藏的名称和坐标不发送。
- 令牌用系统密钥库加密后保存；应用不参加系统备份。
- 离开应用时停止录音；没有在按真实定位导航时，也停止定位。

## 5. 测试

| 命令（在 `android/` 目录） | 内容 |
| --- | --- |
| `./gradlew :core:test` | 接口、导航会话、语音规则。设置 `P1_BUILD_DIR` 为 CMake 构建目录后，会启动真实的 `p1-map-server`；再设置 `P1_REAL_DATASET_DIR` 为已发布湖北和新加坡的数据目录，会用真实地图各走完一次。没有设置则跳过相应部分 |
| `./gradlew :app:testDebugUnitTest` | 在电脑上渲染真实界面并检查；设置 `P1_CAPTURE_DIR` 时保存截图。不含地图控件。需要约 200 MB 的安卓运行库，网络不稳时可先下载好，用 `P1_ROBOLECTRIC_DIR` 指定目录 |
| `./gradlew :app:connectedDebugAndroidTest` | 在手机上运行：63 条例句、令牌加密；设置 `P1_VOICE_WAVS` 时另外测试语音识别 |
