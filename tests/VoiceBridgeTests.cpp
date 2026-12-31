// 1 号：语音服务 / 导航桥接测试。
// 使用真实 LinuxVoiceAdapter（经 C ABI，Piper + sherpa-onnx）：TTS 写 WAV、ASR 读由 Piper 合成的 WAV，不需要声卡；
// 导航核心用只实现公共契约的 FakeController，验证“识别结果 → FFI 回调 → 主线程 → 核心命令”。
#include "app/voice/VoiceInterpreter.h"
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoicePlaces.h"
#include "app/voice/VoiceService.h"
#include "app/voice/VoiceSound.h"
#include "contracts/NavigationController.h"
#include "contracts/VoiceFfi.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace p1::app;
using namespace p1::contracts;

namespace {

class FakeController final : public NavigationController {
public:
    NavigationStatus status_ = NavigationStatus::Navigating;
    bool paused_ = false;
    std::uint64_t navId = 1;
    int pauses = 0, resumes = 0, stops = 0;
    std::optional<double> remaining;
    NavigationSnapshot snapshot() const override {
        NavigationSnapshot s;
        s.status = status_;
        s.paused = paused_;
        s.navigationId = navId;
        s.remainingDistanceM = remaining;
        if (remaining) s.remainingDurationSec = *remaining / 10.0;
        return s;
    }
    NavigationStatus status() const override { return status_; }
    bool paused() const override { return paused_; }
    std::uint64_t navigationId() const override { return navId; }
    std::uint64_t currentRequestId() const override { return 0; }
    std::uint64_t start(const RoutePlanRequest&) override { return 0; }
    bool pause() override {
        if (paused_ || status_ != NavigationStatus::Navigating) return false;
        paused_ = true;
        ++pauses;
        return true;
    }
    bool resume() override {
        if (!paused_) return false;
        paused_ = false;
        ++resumes;
        return true;
    }
    void stop() override { status_ = NavigationStatus::Idle; paused_ = false; ++stops; }
    void locationUpdated(const PositionSample&) override {}
    std::uint64_t requestReroute(const RerouteRequest&) override { return 0; }
    void routeResultReady(const RoutePlanResult&) override {}
    void routeFailed(std::uint64_t, NavigationErrorCode, const QString&) override {}
    void arrived(std::uint64_t) override {}
    void offRoute(std::uint64_t) override {}
    void emitGuidance(GuidanceKind k, double d, std::uint32_t index) {
        GuidanceInstruction g;
        g.kind = k;
        g.distanceToManeuverM = d;
        g.index = index;
        emit guidanceUpdated(g);
    }
    void emitEvent(NavigationEventKind k) {
        NavigationEvent e;
        e.kind = k;
        emit navigationEventOccurred(e);
    }
};

}  // namespace

class VoiceBridgeTests final : public QObject {
    Q_OBJECT
private slots:
    // 例句与规则都放在 resources/voice，安卓客户端以后用同样的文件检查自己的实现。
    void parsesCommands_data() {
        QTest::addColumn<QString>("heard");
        QTest::addColumn<QString>("intent");
        QTest::addColumn<QString>("argument");
        QTest::addColumn<QString>("destination");
        QFile file(QStringLiteral(P1_VOICE_RESOURCES "/command-examples.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto examples = QJsonDocument::fromJson(file.readAll()).object()["examples"].toArray();
        QVERIFY(examples.size() >= 60);
        for (const auto& value : examples) {
            const auto e = value.toObject();
            QTest::newRow(qPrintable(e["name"].toString())) << e["text"].toString() << e["intent"].toString() << e["argument"].toString() << e["destination"].toString();
        }
    }
    void parsesCommands() {
        QFETCH(QString, heard);
        QFETCH(QString, intent);
        QFETCH(QString, argument);
        QFETCH(QString, destination);
        const VoiceCommand c = parseVoiceCommand(heard);
        QCOMPARE(voiceIntentId(c.kind), intent);
        QCOMPARE(c.argument, argument);
        QCOMPARE(c.destination, destination);
    }

    // 识别给出多个候选时选哪一个。
    void choosesCandidates() {
        const auto choose = [](std::initializer_list<const char*> heard) { QStringList all; for (const char* h : heard) all.append(QString::fromUtf8(h)); return chooseVoiceCommand(all); };
        auto c = choose({"展厅导航", "暂停导航"});
        QCOMPARE(c.kind, VoiceCommandKind::PauseNavigation);
        QCOMPARE(c.heard, QStringLiteral("暂停导航"));
        QCOMPARE(c.candidates.size(), 2);
        QCOMPARE(choose({"放大地图", "停止导航"}).kind, VoiceCommandKind::ZoomIn);       // 可信的在前
        QCOMPARE(choose({"不要停止导航", "停止导航"}).kind, VoiceCommandKind::None);      // 不看其他候选
        QCOMPARE(choose({"重点设为黄鹤楼"}).kind, VoiceCommandKind::SetDestination);      // 句式按读音纠正
        QCOMPARE(choose({"从武汉大学触发"}).argument, QStringLiteral("武汉大学"));
        QCOMPARE(choose({"经音"}).kind, VoiceCommandKind::VoiceGuidanceOff);              // 整句按读音纠正
        for (const char* chat : {"今天天气不错", "晚上一起吃火锅", "嗯", "hello", ""}) QVERIFY2(choose({chat}).kind == VoiceCommandKind::None, chat);
        QCOMPARE(choose({}).kind, VoiceCommandKind::None);
        QVERIFY(soundsSame(QStringLiteral("重点"), QStringLiteral("终点")) && !soundsSame(QStringLiteral("黄鹤楼"), QStringLiteral("黄鹤路")));
        QCOMPARE(simplifiedChinese(QStringLiteral("天門市學校3號 A")), QStringLiteral("天门市学校3号 A"));
        QVERIFY(!soundsSame(QStringLiteral("abc"), QStringLiteral("abc")));  // 没有汉字
    }

    // 发给安卓用的规则文件与程序中的规则一致。规则改动后，用 P1_UPDATE_VOICE_RULES=1 重新生成。
    void rulesFileIsCurrent() {
        QFile file(QStringLiteral(P1_VOICE_RESOURCES "/command-rules.json"));
        if (qEnvironmentVariableIsSet("P1_UPDATE_VOICE_RULES")) {
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(voiceRulesJson()) > 0);
            file.close();
        }
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), voiceRulesJson());
        int client = 0;
        for (const auto& intent : QJsonDocument::fromJson(voiceRulesJson()).object()["intents"].toArray()) client += intent.toObject()["runsOnClient"].toBool();
        QCOMPARE(client, 13);
    }

    // 听成同音字时按读音改回来。
    void repairsHomophones() {
        const auto choose = [](const char* heard) { return chooseVoiceCommand({QString::fromUtf8(heard)}); };
        const auto destination = choose("把重点改成东湖国家湿地公园");
        QCOMPARE(voiceIntentId(destination.kind), QStringLiteral("setDestination"));
        QCOMPARE(destination.argument, QStringLiteral("东湖国家湿地公园"));
        QCOMPARE(choose("区医院怎么走").argument, QStringLiteral("区医院"));  // 不能改成“去医院”
        QCOMPARE(voiceIntentId(choose("关闭夜见模式").kind), QStringLiteral("lightTheme"));
        QCOMPARE(voiceIntentId(choose("帮我换成夜建模式").kind), QStringLiteral("darkTheme"));
        QCOMPARE(voiceIntentId(choose("现暂停一下").kind), QStringLiteral("pauseNavigation"));
        QVERIFY(choose("这篇课文的重点在后面").kind == VoiceCommandKind::None);
    }

    // 写错的正则表达式只会悄悄地永远不匹配，所以逐个检查。
    void rulePatternsAreValid() {
        const auto file = QJsonDocument::fromJson(voiceRulesJson()).object();
        QCOMPARE(file["version"].toInt(), 3);
        QStringList patterns{file["negated"].toString()};
        for (const char* part : {"normalize", "place"})
            for (const auto& v : file[QLatin1String(part)].toObject()) if (v.isString()) patterns.append(v.toString());
        for (const auto& rule : file["rules"].toArray()) {
            const auto o = rule.toObject();
            QVERIFY(o.contains("pattern") || o.contains("anyOf"));
            if (o.contains("pattern")) patterns.append(o["pattern"].toString());
        }
        QVERIFY(patterns.size() > 40);
        for (const auto& pattern : patterns) {
            const QRegularExpression e(pattern);
            QVERIFY2(!pattern.isEmpty() && e.isValid(), qPrintable(pattern + ": " + e.errorString()));
            QVERIFY2(!pattern.contains('<') || !QRegularExpression("<(?![=!])").match(pattern).hasMatch(), qPrintable("没有展开的词组：" + pattern));
        }
    }

    // 去掉“一个”“吧”这些虚词时，不能改坏店名。
    void placeWordsKeepNames() {
        const auto label = [](const char* spoken) { const auto c = placeCategoryFor(QString::fromUtf8(spoken)); return c ? c->label : QString(); };
        for (const char* bar : {"酒吧", "一个酒吧", "酒吧吧"}) QCOMPARE(label(bar), QStringLiteral("酒吧"));
        QCOMPARE(label("网吧"), QStringLiteral("网吧"));
        for (const char* park : {"停车场吧", "一个停车场", "车位"}) QCOMPARE(label(park), QStringLiteral("停车场"));
        QCOMPARE(label("奶茶店"), QStringLiteral("饮品店"));
        QCOMPARE(label("家乐福"), QString());
    }

    void answers() {
        for (const char* yes : {"确定", "确定。", "是 的", "好的", "可以", "对"}) QVERIFY2(parseVoiceAnswer(QString::fromUtf8(yes)) == VoiceAnswer::Yes, yes);
        for (const char* no : {"取消", "不要", "算了", "不 用 了", "不是。"}) QVERIFY2(parseVoiceAnswer(QString::fromUtf8(no)) == VoiceAnswer::No, no);
        for (const char* other : {"取消导航", "确定不了", "是不是", "导航到公司", ""}) QVERIFY2(parseVoiceAnswer(QString::fromUtf8(other)) == VoiceAnswer::None, other);
    }

    void formatsGuidance() {
        QCOMPARE(distanceSpeech(287), QStringLiteral("前方300米"));
        QCOMPARE(distanceSpeech(52), QStringLiteral("前方50米"));
        QCOMPARE(distanceSpeech(1520), QStringLiteral("前方1.5公里"));
        QCOMPARE(distanceSpeech(2000), QStringLiteral("前方2公里"));
        QCOMPARE(distanceSpeech(5), QStringLiteral("即将"));
        GuidanceInstruction g;
        g.kind = GuidanceKind::TurnRight;
        g.distanceToManeuverM = 300;
        QCOMPARE(guidanceSpeech(g), QStringLiteral("前方300米右转"));
        g.text = QStringLiteral("右转进入中山大道");
        QCOMPARE(guidanceSpeech(g), QStringLiteral("前方300米右转进入中山大道"));
        g.kind = GuidanceKind::ArriveDestination;
        g.text.clear();
        QCOMPARE(guidanceSpeech(g), QStringLiteral("您已到达目的地，本次导航结束"));
    }

    // 引导 → 播报：同一 index 只播一次，暂停/关闭播报时不播，偏航打断。
    void speaksGuidanceOncePerIndex() {
        QTemporaryDir dir;
        VoiceService voice;
        VoiceOptions o;
        o.ttsBackend = "piper";
        o.asrBackend = "none";
        o.outputWavPath = dir.filePath("guidance.wav");
        voice.setOptions(o);
        VoiceNavigationBridge bridge(&voice);
        FakeController nav;
        bridge.attach(&nav);
        QSignalSpy said(&bridge, &VoiceNavigationBridge::announcement);
        QSignalSpy finished(&voice, &VoiceService::speakFinished);
        nav.emitGuidance(GuidanceKind::TurnRight, 300, 0);
        nav.emitGuidance(GuidanceKind::TurnRight, 280, 0);  // 同一 index：不重复
        QCOMPARE(said.count(), 1);
        QCOMPARE(said.at(0).at(0).toString(), QStringLiteral("前方300米右转"));
        nav.emitGuidance(GuidanceKind::TurnLeft, 120, 1);
        QCOMPARE(said.count(), 2);
        nav.paused_ = true;
        nav.emitGuidance(GuidanceKind::KeepLeft, 80, 2);  // 暂停：不推进
        QCOMPARE(said.count(), 2);
        nav.paused_ = false;
        nav.emitEvent(NavigationEventKind::OffRouteDetected);
        QCOMPARE(said.count(), 3);
        QCOMPARE(said.at(2).at(0).toString(), QStringLiteral("您已偏离路线，正在重新规划"));
        nav.emitEvent(NavigationEventKind::RouteUpdated);  // 新路线：序号重新开始
        nav.emitGuidance(GuidanceKind::TurnRight, 300, 0);
        QCOMPARE(said.count(), 5);
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 20000);  // 偏航提示打断了之前的播报，之后的仍正常完成
        QVERIFY(voice.ttsReady());
        bridge.setGuidanceEnabled(false);  // 关闭播报同时取消正在播与排队的内容
        nav.emitGuidance(GuidanceKind::TurnLeft, 50, 1);
        QCOMPARE(said.count(), 5);
    }

    // FFI 回调 → 主线程 → 核心层命令：用 Piper 合成指令语音，经本机识别后驱动控制器。
    void recognizedSpeechDrivesController() {
        const char* tts = "piper";
        QTemporaryDir dir;
        const auto synth = [&](const QString& text, const QString& name) {
            VoiceService s;
            VoiceOptions o;
            o.ttsBackend = tts;
            o.asrBackend = "none";
            o.outputWavPath = dir.filePath(name);
            s.setOptions(o);
            QSignalSpy done(&s, &VoiceService::speakFinished);
            s.speak(text);
            return done.wait(60000) ? dir.filePath(name) : QString();
        };
        const QString pauseWav = synth(QStringLiteral("暂停导航"), "pause.wav");
        const QString stopWav = synth(QStringLiteral("停止导航"), "stop.wav");
        QVERIFY(!pauseWav.isEmpty() && !stopWav.isEmpty());

        FakeController nav;
        // 返回识别出的指令；监听状态异常时返回 kind=None 且 heard 写入原因。
        const auto recognize = [&](const QString& wav) {
            VoiceService voice;
            VoiceOptions o;
            o.ttsBackend = "piper";
            o.asrBackend = "sherpa-onnx";
            o.inputWavPath = wav;
            o.outputWavPath = dir.filePath("reply.wav");
            voice.setOptions(o);
            VoiceNavigationBridge bridge(&voice);
            bridge.attach(&nav);
            QSignalSpy cmd(&bridge, &VoiceNavigationBridge::commandRecognized);
            VoiceCommand none;
            if (voice.listen(15000) == 0 || !voice.listening()) { none.heard = "listen rejected"; return none; }
            if (!cmd.wait(60000)) { none.heard = "no command"; return none; }
            if (voice.listening()) { none.heard = "still listening"; return none; }
            return qvariant_cast<VoiceCommand>(cmd.at(0).at(0));
        };
        const VoiceCommand p = recognize(pauseWav);
        qInfo() << "heard:" << p.heard;
        QCOMPARE(int(p.kind), int(VoiceCommandKind::PauseNavigation));
        QCOMPARE(nav.pauses, 1);
        QVERIFY(nav.paused_);
        const VoiceCommand s = recognize(stopWav);
        qInfo() << "heard:" << s.heard;
        QCOMPARE(int(s.kind), int(VoiceCommandKind::StopNavigation));
        QCOMPARE(nav.stops, 1);
        QCOMPARE(nav.status_, NavigationStatus::Idle);
    }

    void answersRemainingDistance() {
        QTemporaryDir dir;
        VoiceService voice;
        VoiceOptions o;
        o.ttsBackend = "piper";
        o.asrBackend = "none";
        o.outputWavPath = dir.filePath("r.wav");
        voice.setOptions(o);
        VoiceNavigationBridge bridge(&voice);
        FakeController nav;
        nav.remaining = 2340;
        bridge.attach(&nav);
        QSignalSpy said(&bridge, &VoiceNavigationBridge::announcement);
        bridge.handleRecognized(QStringLiteral("还有多远"));
        QCOMPARE(said.count(), 1);
        QCOMPARE(said.at(0).at(0).toString(), QStringLiteral("距离目的地还有2.3公里，预计4分钟"));
        bridge.handleRecognized(QStringLiteral("关闭语音播报"));
        QVERIFY(!bridge.guidanceEnabled());
        nav.emitGuidance(GuidanceKind::TurnLeft, 100, 7);
        QCOMPARE(said.count(), 1);  // 关闭后不再播报引导
    }

    // 服务生命周期：播报中 stop() 立即返回，之后不再投递旧实例的信号；restart 后可继续使用。
    void stopDuringSpeechDropsLateSignals() {
        VoiceService voice;
        VoiceOptions o;
        o.ttsBackend = "piper";
        o.asrBackend = "none";
        voice.setOptions(o);  // 实际播放到默认输出（auto_null），按实时推进
        QSignalSpy started(&voice, &VoiceService::speakStarted);
        QSignalSpy any(&voice, &VoiceService::speakCancelled);
        QVERIFY(voice.speak(QStringLiteral("这是一段较长的播报内容，用于验证在播报过程中停止语音服务")) != 0);
        QVERIFY(started.wait(20000));
        QElapsedTimer t;
        t.start();
        voice.stop();
        QVERIFY(t.elapsed() < 3000);
        QVERIFY(!voice.running());
        QTest::qWait(300);
        QCOMPARE(any.count(), 0);  // 旧实例的取消事件属于上一代，已被丢弃
        QVERIFY(voice.restart(o));
        QSignalSpy finished(&voice, &VoiceService::speakFinished);
        voice.speak(QStringLiteral("恢复"));
        QVERIFY(finished.wait(20000));
    }

    void defaultsToSelectedBackends() {
        QCOMPARE(VoiceService::compiledBackends(), QStringLiteral("tts=piper,;asr=sherpa-onnx,"));
    }

    void reportsMicrophoneState() {
        QString name;
        const int r = VoiceService::checkMicrophone(&name);
        QVERIFY(r == P1_VOICE_OK || r == P1_VOICE_ERR_DEVICE || r == P1_VOICE_ERR_PERMISSION_DENIED);
        QVERIFY(!VoiceService::errorText(r).isEmpty());
    }
};

QTEST_GUILESS_MAIN(VoiceBridgeTests)
#include "VoiceBridgeTests.moc"
