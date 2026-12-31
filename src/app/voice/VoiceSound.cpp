#include "app/voice/VoiceSound.h"

#include "app/voice/VoiceCommands.h"
#include "data/import/Sqlite.h"

#include <cpp-pinyin2/core/Engine.h>
#include <cpp-pinyin2/ext/Registry.h>
#include <rapidfuzz/fuzz.hpp>

#include <QFileInfo>
#include <QMutex>
#include <QRegularExpression>

#include <algorithm>

namespace p1::app {
namespace {
namespace pinyin = cpp_pinyin::v2;
constexpr double kSimilar = 88;  // 满分 100；在调参语料上选定
constexpr int kKeptMaps = 4;

const pinyin::Engine& engine() {
    static const pinyin::Engine shared = [] {
        static pinyin::Registry registry;
        auto opened = pinyin::Engine::open(registry, "embedded", "mandarin");  // 词典编译在程序里
        if (!opened) throw std::runtime_error("无法载入拼音词典：" + opened.error().detail);
        return std::move(opened).value();
    }();
    return shared;
}
}  // namespace

std::string soundOf(const QString& text, bool merged) {
    pinyin::EngineConfig config;
    config.style = pinyin::MandarinStyle::NORMAL;
    config.onError = pinyin::ErrorHandling::Drop;
    config.includeCandidates = false;
    const auto result = engine().query(text.toStdString(), config);
    std::string out;
    if (!result) return out;
    for (const auto& syllable : result.value()) {
        std::string p = syllable.rendered;
        if (merged && p.size() > 1) {
            if (p[1] == 'h' && (p[0] == 'z' || p[0] == 'c' || p[0] == 's')) p.erase(1, 1);
            if (p[0] == 'n') p[0] = 'l';
            if (p.size() > 2 && p.back() == 'g')
                if (const char vowel = p[p.size() - 3]; vowel == 'a' || vowel == 'e' || vowel == 'i') p.pop_back();
        }
        out += p;
    }
    return out;
}

bool soundsSame(const QString& a, const QString& b) {
    const auto sound = soundOf(a, true);
    return !sound.empty() && sound == soundOf(b, true);
}

QString simplifiedChinese(const QString& text) {
    QString out;  // 库函数每次只转换第一个字
    for (const char32_t c : text.toUcs4()) {
        const QString one = QString::fromUcs4(&c, 1);
        const auto r = engine().toSimplified(one.toStdString());
        out += r ? QString::fromStdString(r.value()) : one;
    }
    return out;
}

QString repairHeard(const QString& text) {
    struct Pattern { QString before, after; };
    static const QVector<Pattern> patterns{{"导航到", ""}, {"终点设为", ""}, {"起点设为", ""}, {"终点改成", ""}, {"把终点改成", ""}, {"把终点设为", ""}, {"目的地是", ""}, {"我想去", ""}, {"带我去", ""}, {"从", "出发"}, {"", "在哪"}};
    for (const auto& p : patterns) {
        const auto head = text.left(p.before.size()), tail = text.right(p.after.size());
        if (text.size() < p.before.size() + p.after.size() + 2 || (head == p.before && tail == p.after)) continue;
        if (soundOf(head, true) == soundOf(p.before, true) && soundOf(tail, true) == soundOf(p.after, true))
            return p.before + text.mid(p.before.size(), text.size() - p.before.size() - p.after.size()) + p.after;
    }
    return text;
}

std::optional<QString> closestPhrase(const QString& text) {
    struct Phrase { QString text; std::string sound; };
    static const QVector<Phrase> phrases = [] {
        QVector<Phrase> list;
        // 后面几句只用来按读音纠正，不放进识别的词表。
        for (const auto& p : voicePhrases() + QStringList{"关闭夜间模式", "打开夜间模式", "换成夜间模式", "换成白天模式", "接着导航", "先暂停一下", "不导航了", "别导航了"}) if (!p.contains(QLatin1String("{}"))) list.append({p, soundOf(p, true)});
        return list;
    }();
    const auto sound = soundOf(withoutFillers(text), true);
    if (sound.empty()) return std::nullopt;
    const rapidfuzz::fuzz::CachedRatio<char> spoken(sound);
    std::optional<QString> best;
    double top = kSimilar;
    for (const auto& p : phrases) if (const double s = spoken.similarity(p.sound); s >= top) { top = s; best = p.text; }
    return best;
}

std::shared_ptr<const PlaceNames> PlaceNames::of(const QString& cachePath, const std::shared_ptr<std::atomic_bool>& cancel) {
    static QMutex mutex;
    static QVector<QPair<QString, std::shared_ptr<const PlaceNames>>> kept;  // 最近用过的在最后
    const QFileInfo info(cachePath);
    const QString key = QStringLiteral("%1@%2/%3").arg(info.absoluteFilePath()).arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size());
    QMutexLocker lock(&mutex);
    for (int i = 0; i < kept.size(); ++i) if (kept[i].first == key) { kept.append(kept.takeAt(i)); return kept.last().second; }
    auto built = std::make_shared<PlaceNames>();
    QHash<QString, int> kinds;
    data::detail::Db db(cachePath, true);
    data::detail::Statement s(db, "SELECT name,lat,lon,category,kind FROM pois WHERE name<>''");
    for (int row = 0; s.row(); ++row) {
        if (row % 1024 == 0 && cancel && cancel->load()) throw std::runtime_error("cancelled");
        const QString name = s.text(0), category = s.text(3), kind = s.text(4).isEmpty() ? category : category + QLatin1Char('/') + s.text(4);
        const QString simplified = simplifiedChinese(name);
        auto it = built->bySimplified_.find(simplified);
        if (it == built->bySimplified_.end()) {
            it = built->bySimplified_.insert(simplified, int(built->names_.size()));
            built->names_.push_back({name, simplified, soundOf(simplified, false), soundOf(simplified, true), {}});
        }
        auto k = kinds.find(kind);
        if (k == kinds.end()) { k = kinds.insert(kind, int(built->kinds_.size())); built->kinds_.append(kind); }
        built->names_[std::size_t(*it)].places.push_back({QPointF(s.real(2), s.real(1)), *k, category == QLatin1String("public_transport")});
    }
    kept.append({key, built});
    if (kept.size() > kKeptMaps) kept.removeFirst();
    return built;
}

std::optional<PlaceHit> PlaceNames::closest(const Name& name, QPointF origin, double maxKm, bool stops) const {
    std::optional<PlaceHit> best;
    for (const auto& p : name.places) {
        if (p.stop && !stops) continue;
        const double d = data::poiDistanceMeters(origin.y(), origin.x(), p.at.y(), p.at.x());
        if (d <= maxKm * 1000 && (!best || d < best->distanceM)) best = PlaceHit{p.at, name.shown, kinds_[p.kind], d, false};
    }
    return best;
}

std::optional<PlaceHit> PlaceNames::exact(const QString& spoken, QPointF origin, double maxKm) const {
    const auto it = bySimplified_.find(simplifiedChinese(spoken));
    if (it == bySimplified_.end()) return std::nullopt;
    const auto& name = names_[std::size_t(*it)];
    const auto place = closest(name, origin, maxKm, false);
    return place ? place : closest(name, origin, maxKm, true);
}

std::optional<PlaceHit> PlaceNames::similar(const QString& spoken, QPointF origin, double maxKm, double* similarity) const {
    const auto sound = soundOf(spoken, false), merged = soundOf(spoken, true);
    if (sound.empty()) return std::nullopt;
    const rapidfuzz::fuzz::CachedRatio<char> bySound(sound), byMerged(merged);
    std::optional<PlaceHit> best;
    double top = kSimilar;
    for (const auto& n : names_) {
        if (n.sound.empty()) continue;
        const double loose = byMerged.similarity(n.merged, kSimilar);
        if (loose <= 0) continue;
        const double score = (loose + bySound.similarity(n.sound)) / 2;
        if (score < top) continue;
        const auto hit = closest(n, origin, maxKm, true);
        if (!hit || (best && score == top && hit->distanceM >= best->distanceM)) continue;
        best = hit;
        top = score;
    }
    if (best && similarity) *similarity = top;
    return best;
}

QStringList PlaceNames::nearest(QPointF origin, int limit) const {
    static const QRegularExpression speakable(QStringLiteral("^[\\x{4e00}-\\x{9fff}]{2,10}$"));
    std::vector<std::pair<double, const Name*>> order;
    for (const auto& n : names_) {
        if (!speakable.match(n.simplified).hasMatch()) continue;
        if (const auto hit = closest(n, origin, 1e6, false)) order.emplace_back(hit->distanceM, &n);
    }
    const auto end = order.begin() + std::min<std::ptrdiff_t>(limit, std::ptrdiff_t(order.size()));
    std::partial_sort(order.begin(), end, order.end());
    QStringList out;
    for (auto it = order.begin(); it != end; ++it) out.append(it->second->simplified);
    return out;
}

}  // namespace p1::app
