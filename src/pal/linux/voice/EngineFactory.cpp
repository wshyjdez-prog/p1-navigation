// 引擎工厂。播报为 Piper（DEC-20261123-1-voice-backend-01），识别为 sherpa-onnx（DEC-20261231-1-voice-asr-01）。
// 名称 "none" 等未知后端返回空指针，对应子系统报告 BACKEND_UNAVAILABLE（只用一侧时使用）。
#include "pal/linux/voice/VoiceEngine.h"

namespace p1::voice {

std::unique_ptr<TtsEngine> makePiperTts();
std::unique_ptr<AsrEngine> makeSherpaAsr();

std::unique_ptr<TtsEngine> createTtsEngine(const std::string& b) {
    return b == "piper" ? makePiperTts() : nullptr;
}

std::unique_ptr<AsrEngine> createAsrEngine(const std::string& b) {
    return b == "sherpa-onnx" ? makeSherpaAsr() : nullptr;
}

const char* compiledBackends() { return "tts=piper,;asr=sherpa-onnx,"; }
const char* defaultTtsBackend() { return "piper"; }
const char* defaultAsrBackend() { return "sherpa-onnx"; }

}  // namespace p1::voice
