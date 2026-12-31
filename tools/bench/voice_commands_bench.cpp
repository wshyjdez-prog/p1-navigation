// 语音指令的完整过程测试：WAV → LinuxVoiceAdapter 识别 → 与正式程序相同的理解和地点查找 → 与预期比较。
//   p1-voice-commands-bench <地图.sqlite> <清单.tsv> <结果.tsv> <第几份> <共几份> <WAV 目录...>
//   p1-voice-commands-bench summary <结果.tsv...>
// 清单每行：编号、集合、类别、预期指令、预期地点、原话（制表符分隔）；录音为 <目录>/<编号>.wav，每个目录是一种条件。
// 类别：place 口述地名，command 固定指令，nearby “最近的…”，absent 地图上没有的地名，other 不是指令的话。
// 设置 P1_REALTIME=<录音末尾的静音毫秒数> 时按实际速度送入，另外记录说完到出结果的时间；最后打印内存峰值。
// 参照位置固定为武汉市中心。可以分几份同时运行，最后用 summary 合计。
#include "app/voice/VoiceInterpreter.h"
#include "app/voice/VoiceService.h"
#include "app/voice/VoiceSound.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>

#include <algorithm>

using namespace p1::app;

namespace {
const QPointF kCentre(114.305, 30.593);
struct Said { QString id, kind, intent, place, text; };

QVector<QStringList> rows(const QString& path) {
    QFile f(path);
    QVector<QStringList> out;
    if (!f.open(QIODevice::ReadOnly)) { qWarning() << "无法读取" << path; std::exit(1); }
    for (const auto& line : QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts)) out.append(line.split('\t'));
    return out;
}

// 对：直接做对；问对：先问，问的是对的；问错：先问，问的不对，用户说“取消”即可；错：直接做错；无：没有做。
QString judge(const Said& said, const p1::protocol::VoiceReply& r) {
    const QString name = r.candidates.isEmpty() ? QString() : simplifiedChinese(r.candidates[0].name);
    const bool asked = r.needsConfirmation;
    const auto done = [&](bool right) { return right ? (asked ? "问对" : "对") : asked ? "问错" : "错"; };
    if (said.kind == "absent" || said.kind == "other") return r.actions.isEmpty() ? "对" : done(false);
    if (said.kind == "place") return r.intent == said.intent && name == simplifiedChinese(said.place) ? done(true) : r.actions.isEmpty() ? "无" : done(false);
    if (said.kind == "nearby") {
        const auto wanted = placeCategoryFor(said.place), got = placeCategoryFor(r.argument);
        return r.intent == said.intent && wanted && got && wanted->label == got->label ? done(true) : r.actions.isEmpty() ? "无" : done(false);
    }
    return r.intent == said.intent ? "对" : r.understood ? "错" : "无";
}

int summary(const QStringList& files) {
    QMap<QString, QMap<QString, int>> all;
    QVector<double> lookup, waits;
    for (const auto& f : files) for (const auto& p : rows(f)) {
        for (const auto& group : {"类别 " + p[2], "条件 " + p[0], QStringLiteral("合计")}) { ++all[group][p[5]]; ++all[group]["共"]; }
        lookup.append(p[6].toDouble());
        if (!p.value(9).isEmpty()) waits.append(p[9].toDouble());
    }
    QTextStream out(stdout);
    for (auto it = all.cbegin(); it != all.cend(); ++it) {
        const auto& n = *it;
        out << QStringLiteral("%1\t做对 %2/%3 = %4%（其中先问 %5）\t直接做错 %6\t问错 %7\t没有做 %8\n").arg(it.key()).arg(n["对"] + n["问对"]).arg(n["共"])
                   .arg(100.0 * (n["对"] + n["问对"]) / n["共"], 0, 'f', 1).arg(n["问对"]).arg(n["错"]).arg(n["问错"]).arg(n["无"]);
    }
    std::sort(lookup.begin(), lookup.end());
    if (!lookup.isEmpty()) out << QStringLiteral("理解耗时 中位 %1 P95 %2 最慢 %3 ms\n").arg(lookup[lookup.size() / 2]).arg(lookup[int(lookup.size() * .95)]).arg(lookup.last());
    std::sort(waits.begin(), waits.end());
    if (!waits.isEmpty()) out << QStringLiteral("说完到出结果 中位 %1 P95 %2 最慢 %3 ms（%4 句）\n").arg(waits[waits.size() / 2]).arg(waits[int((waits.size() - 1) * .95)]).arg(waits.last()).arg(waits.size());
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto arg = app.arguments();
    if (arg.value(1) == "summary") return summary(arg.mid(2));
    if (arg.size() < 7) { qWarning() << "参数见源文件开头"; return 1; }
    const QString map = arg[1];
    const int part = arg[4].toInt(), parts = arg[5].toInt();
    QFile file(arg[3]);
    if (!file.open(QIODevice::WriteOnly)) return 1;

    QElapsedTimer timer;
    timer.start();
    const auto names = PlaceNames::of(map);
    const double indexMs = double(timer.nsecsElapsed()) / 1e6;
    timer.restart();
    const auto near = names->nearest(kCentre, 3000);
    qInfo().noquote() << QStringLiteral("读音索引 %1 ms，取 %2 个附近地名 %3 ms").arg(indexMs, 0, 'f', 0).arg(near.size()).arg(double(timer.nsecsElapsed()) / 1e6, 0, 'f', 0);

    // 适配器每次 listen 都重新打开输入文件，所以换掉链接的目标就能连续识别许多录音。
    QTemporaryDir folder;
    const QString input = folder.filePath("input.wav");
    VoiceService voice;
    VoiceOptions options;
    options.ttsBackend = "none";
    options.asrBackend = "sherpa-onnx";
    options.inputWavPath = input;
    options.inputRealtime = qEnvironmentVariableIsSet("P1_REALTIME");
    voice.setVocabulary(voicePhrases(), near);
    VoiceSituation situation;
    situation.position = kCentre;
    const auto places = placesIn(map, {});
    int index = 0;
    for (const auto& dir : arg.mid(6)) for (const auto& p : rows(arg[2])) {
        if (index++ % parts != part) continue;
        const Said said{p[0], p[2], p[3], p.value(4), p.value(5)};
        const QString wav = QDir(dir).absoluteFilePath(said.id + ".wav");
        if (!QFile::exists(wav)) { qWarning() << "没有录音" << wav; return 1; }
        QFile::remove(input);
        QFile::link(wav, input);
        if (!voice.running() && !voice.start(options)) return 1;
        QStringList heard;
        QEventLoop wait;
        QElapsedTimer spoken;
        const auto c = QObject::connect(&voice, &VoiceService::listenStarted, &wait, [&] { spoken.start(); });
        const auto a = QObject::connect(&voice, &VoiceService::listenResult, &wait, [&](std::uint64_t, const QString&, float, const QStringList& all) { heard = all; wait.quit(); });
        const auto b = QObject::connect(&voice, &VoiceService::errorOccurred, &wait, [&](std::uint64_t id, int, const QString&) { if (id) wait.quit(); });
        QTimer::singleShot(60000, &wait, [&] { qWarning() << "超时" << wav; wait.quit(); });
        voice.listen(60000);
        wait.exec();
        QObject::disconnect(a);
        QObject::disconnect(b);
        QObject::disconnect(c);
        // 16 kHz 单声道 16 位：每毫秒 32 字节。
        const QString waited = options.inputRealtime && !heard.isEmpty() ? QString::number(spoken.elapsed() - (QFileInfo(wav).size() - 44) / 32 + qEnvironmentVariableIntValue("P1_REALTIME")) : QString();
        timer.restart();
        const auto reply = interpretHeard(heard.isEmpty() ? QStringList{QString()} : heard, situation, places);
        const double took = double(timer.nsecsElapsed()) / 1e6;
        file.write((QStringList{QDir(dir).dirName(), said.id, said.kind, said.text, heard.join(" / "), judge(said, reply), QString::number(took, 'f', 2), reply.intent,
                                reply.candidates.isEmpty() ? QString() : reply.candidates[0].name, waited}.join('\t') + '\n').toUtf8());
    }
    QFile status("/proc/self/status");
    if (status.open(QIODevice::ReadOnly)) for (const auto& line : QString::fromUtf8(status.readAll()).split('\n')) if (line.startsWith("VmHWM")) qInfo().noquote() << line;
    return 0;
}
