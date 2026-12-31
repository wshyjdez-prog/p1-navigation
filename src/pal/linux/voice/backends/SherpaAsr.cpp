// ASR：sherpa-onnx C API，两个离线模型（DEC-20261231-1-voice-asr-01），安卓端 SherpaEars.kt 的做法相同：
//   说话时用 X-ASR 中英流式模型（Zipformer transducer，每块 480 ms，int8）同时听两路：
//     自由的一路给出实时字幕，并判断是否说完；
//     带热词的一路偏向 setVocabulary() 给出的短句和地名，用来写对地名；
//   说完后由 SenseVoice-Small（int8）识别整句。它最准，结果排在最前，其次是带热词的、自由的。
// 不能由带热词的一路判断是否说完：热词会让搜索提前认定一个字，其后的空白会被误当成说完，整句只剩一个字。
#include "pal/linux/voice/VoiceEngine.h"
#include "pal/linux/voice/VoiceText.h"

#include "contracts/VoiceFfi.h"

#include <malloc.h>
#include <sherpa-onnx/c-api/c-api.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <future>
#include <set>
#include <string_view>

namespace p1::voice {
namespace {
constexpr int kRate = 16000;
constexpr int kPaths = 8;               // 默认的 4 条路径太少，罕见地名的字进不了候选，热词不起作用
constexpr float kHotwordScore = 1.5f;
constexpr float kEndSilence = 0.8f;     // 最后一个字之后静音多少秒算说完；更短时真人的停顿会被当成说完
constexpr float kNever = 1e6f;
constexpr double kTail = 1.5;           // 没有等到句末时补的静音，模型看到后面一段才给出最后几个字

// 去掉标点、中文之间的空格和首尾的语气词（“呃，导航到黄鹤楼啊”）：地名和指令不以这些字开头或结尾，留着会听不懂指令。
std::string tidy(const char* heard) {
    static const std::string first = "呃嗯啊哎唉诶欸哦噢喔", last = first + "呀";
    constexpr std::size_t kChar = 3;  // 这些字的 UTF-8 长度
    std::string kept;
    for (const auto c : utf8Codepoints(heard ? heard : ""))
        if (std::u32string_view(U"，。！？、；：,.!?;:").find(char32_t(c)) == std::u32string_view::npos) appendUtf8(kept, c);
    const std::string text = joinChinese(kept);
    std::size_t a = 0, b = text.size();
    while (b - a >= kChar && first.find(text.substr(a, kChar)) != std::string::npos) a += kChar;
    while (b - a >= kChar && last.find(text.substr(b - kChar, kChar)) != std::string::npos) b -= kChar;
    return text.substr(a, b - a);
}

class SherpaAsr final : public AsrEngine {
public:
    ~SherpaAsr() override {
        close();
        SherpaOnnxDestroyOnlineRecognizer(recognizer_);
        SherpaOnnxDestroyOfflineRecognizer(whole_);
        malloc_trim(0);
    }
    const char* name() const override { return "sherpa-onnx"; }

    EngineStatus init(const VoiceSettings& s) override {
        const std::filesystem::path root = s.resourceDir, streaming = root / "x-asr-zh-en-480ms", whole = root / "sense-voice-small";
        const std::string encoder = streaming / "encoder.int8.onnx", decoder = streaming / "decoder.onnx", joiner = streaming / "joiner.int8.onnx",
                          tokens = streaming / "tokens.txt", model = whole / "model.int8.onnx", wholeTokens = whole / "tokens.txt";
        for (const auto& file : {encoder, decoder, joiner, tokens, model, wholeTokens})
            if (!std::filesystem::exists(file)) return {P1_VOICE_ERR_MODEL_MISSING, "缺少语音识别模型: " + file};

        // 两个模型同时载入。文件损坏时返回空指针。
        auto loading = std::async(std::launch::async, [&] {
            SherpaOnnxOfflineRecognizerConfig c{};
            c.feat_config = {kRate, 80};
            c.model_config.sense_voice = {model.c_str(), "zh", 0};
            c.model_config.tokens = wholeTokens.c_str();
            c.model_config.num_threads = 2;
            c.model_config.provider = "cpu";
            c.decoding_method = "greedy_search";
            return SherpaOnnxCreateOfflineRecognizer(&c);
        });
        SherpaOnnxOnlineRecognizerConfig c{};
        c.feat_config = {kRate, 80};
        c.model_config.transducer = {encoder.c_str(), decoder.c_str(), joiner.c_str()};
        c.model_config.tokens = tokens.c_str();
        c.model_config.num_threads = 1;
        c.model_config.provider = "cpu";
        c.model_config.modeling_unit = "cjkchar";
        c.decoding_method = "modified_beam_search";  // 热词需要
        c.max_active_paths = kPaths;
        c.hotwords_score = kHotwordScore;
        c.enable_endpoint = 1;
        c.rule1_min_trailing_silence = kNever;  // 开头的静音不算说完
        c.rule2_min_trailing_silence = kEndSilence;
        c.rule3_min_utterance_length = kNever;
        recognizer_ = SherpaOnnxCreateOnlineRecognizer(&c);
        whole_ = loading.get();
        malloc_trim(0);  // 载入用的缓冲约 100 MB，glibc 自己不会还给系统；重新启动语音时会越积越多
        if (!recognizer_ || !whole_) return {P1_VOICE_ERR_MODEL_MISSING, "语音识别模型载入失败: " + root.string()};
        std::ifstream file(tokens);
        for (std::string token, id; file >> token >> id;) tokens_.insert(token);
        return {};
    }

    EngineStatus setVocabulary(const Vocabulary& v) override {
        hotwords_.clear();
        std::set<std::string> around;  // “导航到{}”等句式中地名前后的话
        for (const auto& p : v.phrases) {
            const auto at = p.find("{}");
            if (at == std::string::npos) addHotword(p);
            else for (const auto& part : {p.substr(0, at), p.substr(at + 2)}) if (utf8Codepoints(part).size() > 1) around.insert(part);
        }
        for (const auto& p : around) addHotword(p);
        for (const auto& p : v.places) addHotword(p);
        return {};
    }

    EngineStatus begin() override {
        close();
        free_ = SherpaOnnxCreateOnlineStream(recognizer_);
        if (!hotwords_.empty()) biased_ = SherpaOnnxCreateOnlineStreamWithHotwords(recognizer_, hotwords_.c_str());
        sound_.clear();
        lastPartial_.clear();
        ended_ = false;
        return free_ ? EngineStatus{} : EngineStatus{P1_VOICE_ERR_INTERNAL, "语音识别流创建失败"};
    }

    EngineStatus feed(const int16_t* pcm, std::size_t n, std::string& partial, bool& endpoint) override {
        const auto at = sound_.size();
        sound_.resize(at + n);
        std::transform(pcm, pcm + n, sound_.begin() + std::ptrdiff_t(at), [](int16_t v) { return float(v) / 32768.0f; });
        hear(sound_.data() + at, n);
        const auto now = textOf(free_);
        if (!now.empty() && now != lastPartial_) partial = lastPartial_ = now;
        endpoint = ended_ = !now.empty() && SherpaOnnxOnlineStreamIsEndpoint(recognizer_, free_);
        return {};
    }

    EngineStatus finish(std::vector<std::string>& candidates, float& confidence) override {
        if (!ended_) {
            const std::vector<float> tail(std::size_t(kTail * kRate));
            hear(tail.data(), tail.size());
        }
        candidates.clear();
        // 自由的一路没有听到话时，不采用其他结果：它们可能从噪声里凑出一句。
        const auto plain = textOf(free_);
        if (!plain.empty())
            for (const auto& text : {wholeSentence(), biased_ ? textOf(biased_) : std::string(), plain})
                if (!text.empty() && std::find(candidates.begin(), candidates.end(), text) == candidates.end()) candidates.push_back(text);
        confidence = -1.0f;
        close();
        return {};
    }

private:
    // 词表里每个汉字都带词首标记“▁”，热词按同样的写法给出；含有模型不认识的字时跳过。
    void addHotword(const std::string& text) {
        std::string line;
        for (const auto c : utf8Codepoints(text)) {
            std::string token = "▁";
            appendUtf8(token, c);
            if (!tokens_.count(token)) return;
            line += (line.empty() ? "" : " ") + token;
        }
        if (!line.empty()) hotwords_ += (hotwords_.empty() ? "" : "/") + line;
    }
    void hear(const float* sound, std::size_t n) {
        for (const auto* s : {free_, biased_}) {
            if (!s) continue;
            SherpaOnnxOnlineStreamAcceptWaveform(s, kRate, sound, static_cast<int>(n));
            while (SherpaOnnxIsOnlineStreamReady(recognizer_, s)) SherpaOnnxDecodeOnlineStream(recognizer_, s);
        }
    }
    std::string textOf(const SherpaOnnxOnlineStream* s) const {
        const auto* r = SherpaOnnxGetOnlineStreamResult(recognizer_, s);
        const std::string text = tidy(r ? r->text : nullptr);
        SherpaOnnxDestroyOnlineRecognizerResult(r);
        return text;
    }
    std::string wholeSentence() const {
        const auto* s = SherpaOnnxCreateOfflineStream(whole_);
        if (!s) return {};
        SherpaOnnxAcceptWaveformOffline(s, kRate, sound_.data(), static_cast<int>(sound_.size()));
        SherpaOnnxDecodeOfflineStream(whole_, s);
        const auto* r = SherpaOnnxGetOfflineStreamResult(s);
        const std::string text = tidy(r ? r->text : nullptr);
        SherpaOnnxDestroyOfflineRecognizerResult(r);
        SherpaOnnxDestroyOfflineStream(s);
        return text;
    }
    void close() {
        for (const auto** s : {&free_, &biased_}) {
            if (*s) SherpaOnnxDestroyOnlineStream(*s);
            *s = nullptr;
        }
    }

    const SherpaOnnxOnlineRecognizer* recognizer_ = nullptr;
    const SherpaOnnxOfflineRecognizer* whole_ = nullptr;
    const SherpaOnnxOnlineStream *free_ = nullptr, *biased_ = nullptr;
    std::set<std::string> tokens_;
    std::vector<float> sound_;  // 本句的全部声音，说完后识别整句用
    std::string hotwords_, lastPartial_;
    bool ended_ = false;
};

}  // namespace

std::unique_ptr<AsrEngine> makeSherpaAsr() { return std::make_unique<SherpaAsr>(); }

}  // namespace p1::voice
