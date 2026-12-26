// ASR：Vosk（Kaldi）C API + vosk-model-small-cn-0.22 普通话小模型。
// 流式识别：每 100 ms 送入音频，可给出中间结果；accept_waveform 返回 1 表示 Kaldi 端点检测判定句末。
// 同一个模型有两个识别器同时听（DEC-20261226-1-voice-asr-01）：一个什么都能识别，给出多个候选；
// 另一个只认识 setVocabulary() 给出的话，结果排在第二位。安卓端 VoskInput.kt 的做法相同。
#include "pal/linux/voice/VoiceEngine.h"
#include "pal/linux/voice/VoiceText.h"

#include "contracts/VoiceFfi.h"

#include <vosk_api.h>

#include <algorithm>
#include <filesystem>
#include <mutex>

namespace p1::voice {
namespace {
constexpr float kRate = 16000.0f;
constexpr int kCandidates = 5, kLongestWord = 6, kPhrasesPerPlace = 2;

class VoskAsr final : public AsrEngine {
public:
    ~VoskAsr() override {
        if (limited_) vosk_recognizer_free(limited_);
        if (free_) vosk_recognizer_free(free_);
        if (model_) vosk_model_free(model_);
    }
    const char* name() const override { return "vosk"; }

    EngineStatus init(const VoiceSettings& s) override {
        const std::filesystem::path dir = std::filesystem::path(s.resourceDir) / "vosk-model-small-cn-0.22";
        if (!std::filesystem::exists(dir / "am" / "final.mdl"))
            return {P1_VOICE_ERR_MODEL_MISSING, "缺少 Vosk 中文模型: " + dir.string()};
        static std::once_flag logOnce;
        std::call_once(logOnce, [] { vosk_set_log_level(-1); });
        model_ = vosk_model_new(dir.c_str());
        if (!model_) return {P1_VOICE_ERR_MODEL_MISSING, "Vosk 模型加载失败: " + dir.string()};
        free_ = vosk_recognizer_new(model_, kRate);
        if (!free_) return {P1_VOICE_ERR_INTERNAL, "Vosk 识别器创建失败"};
        vosk_recognizer_set_max_alternatives(free_, kCandidates);
        return {};
    }

    EngineStatus setVocabulary(const Vocabulary& v) override {
        if (limited_) vosk_recognizer_free(limited_);
        limited_ = nullptr;
        std::string list;
        std::vector<std::pair<std::string, std::string>> around;  // 地名前后的词
        for (const auto& p : v.phrases) {
            if (const auto at = p.find("{}"); at != std::string::npos) around.emplace_back(words(p.substr(0, at)), words(p.substr(at + 2)));
            else if (const auto w = words(p); !w.empty()) list += "\"" + w + "\", ";
        }
        std::size_t turn = 0;
        for (const auto& p : v.places) {
            const auto w = words(p);
            if (w.empty()) continue;
            // 每个地名只配几种说法：词与词之间的搭配由 Vosk 合并，不必全部列出。
            for (std::size_t i = 0; i < std::min<std::size_t>(kPhrasesPerPlace, around.size()); ++i) {
                const auto& [before, after] = around[turn++ % around.size()];
                list += "\"" + (before.empty() ? "" : before + " ") + w + (after.empty() ? "" : " " + after) + "\", ";
            }
        }
        if (list.empty()) return {};
        limited_ = vosk_recognizer_new_grm(model_, kRate, ("[" + list + "\"[unk]\"]").c_str());
        return limited_ ? EngineStatus{} : EngineStatus{P1_VOICE_ERR_INTERNAL, "Vosk 词表识别器创建失败"};
    }

    EngineStatus begin() override {
        vosk_recognizer_reset(free_);
        if (limited_) vosk_recognizer_reset(limited_);
        lastPartial_.clear();
        candidates_.clear();
        limitedText_.clear();
        ended_ = false;
        return {};
    }

    EngineStatus feed(const int16_t* pcm, std::size_t n, std::string& partial, bool& endpoint) override {
        if (limited_ && vosk_recognizer_accept_waveform_s(limited_, pcm, static_cast<int>(n)) == 1) takeLimited(vosk_recognizer_result(limited_));
        const int r = vosk_recognizer_accept_waveform_s(free_, pcm, static_cast<int>(n));
        if (r < 0) return {P1_VOICE_ERR_INTERNAL, "Vosk 处理音频失败"};
        if (r == 1) {
            take(vosk_recognizer_result(free_));
            endpoint = ended_ = !candidates_.empty();  // 空的端点（开头静音）继续等
            return {};
        }
        const std::string p = joinChinese(jsonStringField(vosk_recognizer_partial_result(free_), "partial"));
        if (!p.empty() && p != lastPartial_) { lastPartial_ = p; partial = p; }
        return {};
    }

    EngineStatus finish(std::vector<std::string>& candidates, float& confidence) override {
        if (!ended_) take(vosk_recognizer_final_result(free_));
        if (limited_ && limitedText_.empty()) takeLimited(vosk_recognizer_final_result(limited_));
        // 没有听到别的时不采用词表的结果：它总想从噪声里凑出一句。
        if (!limitedText_.empty() && !candidates_.empty()) add(limitedText_, 1);
        candidates = candidates_;
        confidence = -1.0f;  // 未启用逐词置信度
        return {};
    }

private:
    // 按词典做最长匹配，返回以空格分开的词；有不认识的字时为空。
    std::string words(const std::string& text) const {
        const auto points = utf8Codepoints(text);
        std::string out;
        for (std::size_t i = 0; i < points.size();) {
            std::size_t length = std::min<std::size_t>(kLongestWord, points.size() - i);
            std::string word;
            for (; length > 0; --length) {
                word.clear();
                for (std::size_t k = 0; k < length; ++k) appendUtf8(word, points[i + k]);
                if (vosk_model_find_word(model_, word.c_str()) >= 0) break;
            }
            if (length == 0) return {};
            out += (out.empty() ? "" : " ") + word;
            i += length;
        }
        return out;
    }
    void add(const std::string& text, std::size_t at) {
        if (!text.empty() && std::find(candidates_.begin(), candidates_.end(), text) == candidates_.end())
            candidates_.insert(candidates_.begin() + std::min(at, candidates_.size()), text);
    }
    void take(const std::string& json) {  // {"alternatives":[{"confidence":…,"text":"…"},…]}
        for (std::size_t at = 0; (at = json.find("\"text\"", at)) != std::string::npos; ++at) add(joinChinese(jsonStringField(json.substr(at), "text")), candidates_.size());
    }
    void takeLimited(const std::string& json) {
        const auto text = jsonStringField(json, "text");
        if (limitedText_.empty() && text.find("[unk]") == std::string::npos) limitedText_ = joinChinese(text);
    }

    VoskModel* model_ = nullptr;
    VoskRecognizer *free_ = nullptr, *limited_ = nullptr;
    std::string lastPartial_, limitedText_;
    std::vector<std::string> candidates_;
    bool ended_ = false;
};

}  // namespace

std::unique_ptr<AsrEngine> makeVoskAsr() { return std::make_unique<VoskAsr>(); }

}  // namespace p1::voice
