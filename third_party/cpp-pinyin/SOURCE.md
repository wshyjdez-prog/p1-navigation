# cpp-pinyin

- 来源：<https://github.com/wolfgitpr/cpp-pinyin>，提交 `4a76acccee32290fadf319ff01682a07db12683d`（2026-12-26 下载），版本 2.0.0。
- 许可：代码 Apache-2.0，见 [LICENSE](LICENSE)；普通话词典数据来自 CC-CEDICT，**CC BY-SA 4.0**，见 [License.txt](data/dialects/mandarin/License.txt)，分发时须一并保留。
- 只保留编译库和普通话词典需要的文件，源码和词典未修改；`CMakeLists.txt` 由本项目重写。粤语词典、测试、示例和其他语言接口没有复制。
- 用途：把识别出的文字和地名转成拼音，由 `src/app/voice/VoiceSound.cpp` 调用。词典在编译时放进程序，运行时不读文件。
