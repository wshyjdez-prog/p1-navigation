#pragma once
// 按读音理解识别出的文字：识别常把字听错，但读音相近（DEC-20261226-1-voice-asr-01）。
// 拼音由 third_party/cpp-pinyin 给出，相似程度由 third_party/rapidfuzz-cpp 计算。可在任意线程调用。
#include "app/voice/VoicePlaces.h"

#include <QHash>
#include <QStringList>

#include <string>
#include <vector>

namespace p1::app {

// 不带声调的拼音，非汉字忽略。merged：平翘舌、前后鼻音、n/l 写成同一个，容忍常见口音和误听。
std::string soundOf(const QString& text, bool merged);
// 读音相同（按 merged 比较），例如“重点”和“终点”。
bool soundsSame(const QString& a, const QString& b);
QString simplifiedChinese(const QString& text);
// 句式的读音对、字不对时换成正确的字：“重点设为黄鹤楼”→“终点设为黄鹤楼”。其他文字原样返回。
QString repairHeard(const QString& text);
// 读音最接近的固定短句；都不够接近时为空。
std::optional<QString> closestPhrase(const QString& text);

// 一份导入数据里的全部地点名称。第一次使用时建立，之后共用；内容不变，可被多个线程同时使用。
class PlaceNames {
public:
    static std::shared_ptr<const PlaceNames> of(const QString& cachePath, const std::shared_ptr<std::atomic_bool>& cancel = {});
    // 名称与说法完全相同（不分繁简）的地点中最近的；只有公交、地铁站叫这个名字时才给出车站。
    std::optional<PlaceHit> exact(const QString& spoken, QPointF origin, double maxKm) const;
    // 读音最接近的地点，同样接近时取最近的；都不够接近时为空。
    std::optional<PlaceHit> similar(const QString& spoken, QPointF origin, double maxKm, double* similarity = nullptr) const;
    // 由近到远的名称，简体、互不相同，只含 2 到 10 个汉字的，不含公交站台；用作识别的词表。
    QStringList nearest(QPointF origin, int limit) const;

private:
    struct Place { QPointF at; int kind = 0; bool stop = false; };
    struct Name { QString shown, simplified; std::string sound, merged; std::vector<Place> places; };
    std::optional<PlaceHit> closest(const Name& name, QPointF origin, double maxKm, bool stops) const;
    std::vector<Name> names_;
    QStringList kinds_;
    QHash<QString, int> bySimplified_;
};

}  // namespace p1::app
