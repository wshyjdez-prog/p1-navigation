// 1 号：需要地图、起终点或收藏的语音指令。只在构建含语音时编译（见 CMakeLists.txt）。
//
// 一条指令的过程：
//   1. 固定指令（主题、总览、收藏、定位等，见 runsOnClient）直接在本机执行；
//   2. 其余交给当前地图理解（MapDataSource::understand）：离线地图在本机，在线地图在服务端，
//      两者用同一个函数，返回要说的话和要做的操作；收藏名只在本机查，不发给服务端；
//   3. 更换目的地或清除路线时先显示确认条，回答“确认”后才执行。
// 识别的词表（固定短句和附近的地名）在开始听时检查，地图或位置变了就在工作线程重新取，见 refreshVoiceNames()。
// 理解在工作线程进行；新指令使旧的作废。理解或确认期间起终点、导航或地图变了，就不再执行。
// 参照位置：导航中为车辆位置，否则为最近一次系统定位，都没有时用起点。
#include "app/MainWindow.h"

#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "app/user/UserDataService.h"
#include "app/voice/VoiceInterpreter.h"
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoiceService.h"
#include "protocol/MapProtocol.h"
#include "ui/common/Theme.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFutureWatcher>
#include <QTimer>
#include <QtConcurrent/QtConcurrent>

#include <utility>

namespace p1::app {
using protocol::VoiceActionType;

namespace {
constexpr int kQuestionMs = 30000;
constexpr double kNamesMovedM = 3000;  // 离开这么远才换一批地名

bool callBool(QObject* o, const char* method) {
    bool ok = false;
    QMetaObject::invokeMethod(o, method, Q_RETURN_ARG(bool, ok));
    return ok;
}
std::optional<QPointF> callPoint(QObject* o, const char* method) {
    QVariant v;
    QMetaObject::invokeMethod(o, method, Q_RETURN_ARG(QVariant, v));
    if (!v.isValid()) return std::nullopt;
    return v.toPointF();
}
void showStatus(QObject* map, const QString& text) { QMetaObject::invokeMethod(map, "showVoiceStatus", Q_ARG(QString, text)); }

// 用“我的位置”代替收藏名去查询之后，把回答里的名称换回来。
void renameHere(protocol::VoiceReply* r, const QString& name) {
    const QString here = QStringLiteral("我的位置");
    for (auto& c : r->candidates) if (c.name == here) { c.name = name; c.kindLabel = QStringLiteral("收藏"); }
    r->confirmationPrompt.replace(here, name);
    for (auto* speech : {&r->speech, &r->speechOnConfirm}) if (*speech) (*speech)->text.replace(here, name);
}

struct Understood {
    protocol::VoiceReply reply;
    QString error;
};
}  // namespace

struct MainWindow::VoiceBasis {
    quint64 map = 0;
    bool navigating = false;
    std::optional<QPointF> start, destination;
    bool operator==(const VoiceBasis& o) const { return map == o.map && navigating == o.navigating && start == o.start && destination == o.destination; }
};
struct MainWindow::VoiceQuestion {
    protocol::VoiceReply reply;
    VoiceBasis basis;
};

void MainWindow::connectVoiceCommands() {
    connect(voiceBridge_, &VoiceNavigationBridge::applicationCommandRequested, this, &MainWindow::handleVoiceAppCommand);
    connect(voiceBridge_, &VoiceNavigationBridge::answered, this, &MainWindow::answerVoiceQuestion);
    connect(voiceBridge_, &VoiceNavigationBridge::commandRecognized, this, [this](const VoiceCommand& c) {
        if (c.kind != VoiceCommandKind::None) closeVoiceQuestion();  // 说了别的指令：之前的问题作废
    });
    connect(map_, SIGNAL(confirmationAnswered(bool)), this, SLOT(answerVoiceQuestion(bool)));
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {  // 退出时不等网络
        for (const auto& running : {voicePlaceCancel_, voiceNamesCancel_}) if (running) running->store(true);
    });
    auto* voice = findChild<VoiceService*>("voiceService");
    voice->setVocabulary(voicePhrases(), {});
    connect(voice, &VoiceService::listeningChanged, this, [this](bool on) { if (on) refreshVoiceNames(); });
    connect(workflow_, &NavigationWorkflow::changed, this, [this] {
        if (voiceQuestion_ && !(voiceQuestion_->basis == voiceBasis())) closeVoiceQuestion();
    });
}

void MainWindow::voiceReply(const QString& text, bool urgent) {
    if (voiceBridge_) voiceBridge_->announce(text, urgent);
    showStatus(map_, voiceHeard_.isEmpty() ? text : QStringLiteral("“%1” · %2").arg(voiceHeard_, text));
    notify(text);
}

VoiceSituation MainWindow::voiceSituation() const {
    VoiceSituation s;
    s.mapOpen = workflow_->map() != nullptr;
    s.navigating = callBool(map_, "navigationActive");
    s.paused = callBool(map_, "navigationPaused");
    QMetaObject::invokeMethod(map_, "navigationHandle", Q_RETURN_ARG(QString, s.navigationHandle));
    s.driving = isDriving(workflow_->routeMode());
    s.position = callPoint(map_, "currentPosition");
    s.start = workflow_->startPoint();
    s.destination = workflow_->endPoint();
    s.viewCenter = callPoint(map_, "viewCenter");
    return s;
}

void MainWindow::refreshVoiceNames() {
    const auto map = workflow_->map();
    const auto s = voiceSituation();
    const auto origin = s.position ? s.position : s.start ? s.start : s.viewCenter;
    if (!map || !origin) return;
    const std::pair key(quint64(workflow_->datasetRevision()), *origin);
    if (voiceNames_ && voiceNames_->first == key.first &&
        data::poiDistanceMeters(voiceNames_->second.y(), voiceNames_->second.x(), origin->y(), origin->x()) < kNamesMovedM) return;
    if (voiceNamesCancel_) voiceNamesCancel_->store(true);
    const auto token = voiceNamesCancel_ = std::make_shared<std::atomic_bool>(false);
    voiceNames_ = key;
    auto* watcher = new QFutureWatcher<std::optional<QStringList>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        const auto names = watcher->result();
        watcher->deleteLater();
        if (token->load()) return;
        if (names) findChild<VoiceService*>("voiceService")->setVocabulary(voicePhrases(), *names);
        else voiceNames_.reset();  // 没有地名也能识别，下次再取
    });
    watcher->setFuture(QtConcurrent::run([map, at = *origin, token]() -> std::optional<QStringList> {
        try { return map->placeNames(at, protocol::kMaxPlaceNames, token); }
        catch (const std::exception&) { return std::nullopt; }
    }));
}

MainWindow::VoiceBasis MainWindow::voiceBasis() const {
    return {workflow_->datasetRevision(), callBool(map_, "navigationActive"), workflow_->startPoint(), workflow_->endPoint()};
}

void MainWindow::handleVoiceAppCommand(const VoiceCommand& c) {
    if (!map_) return;
    if (c.kind == VoiceCommandKind::None && voiceQuestion_) {
        const QString text = QStringLiteral("没有听懂“%1”，请说“确认”或“取消”").arg(c.heard.trimmed());
        showStatus(map_, text);
        notify(text);
        return;
    }
    voiceHeard_ = c.heard.trimmed();
    if (c.kind == VoiceCommandKind::StartNavigation || c.kind == VoiceCommandKind::Reroute) setCurrentPage("map");
    if (runsOnClient(c.kind)) runVoiceOnClient(c);
    else understandVoice(c);
}

void MainWindow::understandVoice(const VoiceCommand& c) {
    if (voicePlaceCancel_) voicePlaceCancel_->store(true);
    auto token = std::make_shared<std::atomic_bool>(false);
    voicePlaceCancel_ = token;
    auto situation = voiceSituation();
    const auto basis = voiceBasis();
    const auto saved = [this](const QString& name) -> std::optional<protocol::VoiceCandidate> {
        const auto found = meansHere(name) ? std::nullopt : userData_->findFavorite(name.trimmed());
        return found ? std::optional(protocol::VoiceCandidate{found->name, QStringLiteral("收藏"), QPointF(found->lon, found->lat), {}}) : std::nullopt;
    };
    const auto map = workflow_->map();
    const auto favorite = mayNameFavorite(c.kind) ? saved(c.argument) : std::nullopt;
    if (favorite || !map) return receiveVoiceReply(interpretVoiceCommand(c, situation, favorite), basis);  // 不需要查地图
    QStringList heard{c.heard};
    QString hereMeans;
    if (c.kind == VoiceCommandKind::RouteBetween) {
        // 两端都知道时直接回答；只知道一端时把它当作“这里”，只查另一端。
        const auto from = saved(c.argument), to = saved(c.destination);
        const bool fromHere = meansHere(c.argument);
        if (to && (from || fromHere)) {
            if (from) situation.position = from->at;
            auto reply = interpretVoiceCommand({c.kind, QStringLiteral("这里"), c.heard, c.destination}, situation, to);
            if (from) renameHere(&reply, from->name);
            return receiveVoiceReply(reply, basis);
        }
        if (from) heard = QStringList{QStringLiteral("从这里到") + c.destination};
        if (to) heard = QStringList{QStringLiteral("从%1到这里").arg(c.argument)};
        if (const auto& known = from ? from : to) { situation.position = known->at; hereMeans = known->name; }
    } else {
        for (const auto& text : c.candidates) {
            const auto other = parseVoiceCommand(text);
            if (text != c.heard && !(mayNameFavorite(other.kind) && saved(other.argument))) heard.append(text);
        }
        // 保持候选原来的顺序：排在前面、但听不懂的那些也有用。
        std::stable_sort(heard.begin(), heard.end(), [&](const QString& a, const QString& b) { return c.candidates.indexOf(a) < c.candidates.indexOf(b); });
    }
    showStatus(map_, c.argument.isEmpty() ? QStringLiteral("正在处理“%1”…").arg(c.heard.trimmed()) : QStringLiteral("正在查找%1…").arg(c.argument));
    auto* watcher = new QFutureWatcher<Understood>(this);
    connect(watcher, &QFutureWatcher<Understood>::finished, this, [this, watcher, token, basis, hereMeans] {
        Understood r = watcher->result();
        if (!hereMeans.isEmpty()) renameHere(&r.reply, hereMeans);
        watcher->deleteLater();
        if (token->load()) return;
        if (r.error.isEmpty()) receiveVoiceReply(r.reply, basis);
        else voiceReply(QStringLiteral("无法处理这条指令：%1").arg(r.error), true);
    });
    watcher->setFuture(QtConcurrent::run([map, heard, situation, token]() -> Understood {
        try { return {map->understand(heard, situation, token), {}}; }
        catch (const std::exception& e) { return {{}, QString::fromUtf8(e.what())}; }
    }));
}

void MainWindow::receiveVoiceReply(const protocol::VoiceReply& reply, const VoiceBasis& basis) {
    if (!reply.understood) {  // 只显示，不出声：可能只是周围有人说话
        const QString text = reply.speech ? reply.speech->text : QStringLiteral("没有听懂");
        showStatus(map_, text);
        notify(text);
        return;
    }
    if (reply.actions.isEmpty()) {
        if (reply.speech) voiceReply(reply.speech->text, reply.speech->urgent);
        return;
    }
    if (!(basis == voiceBasis())) return voiceReply(QStringLiteral("地图或导航状态刚刚改变了，请再说一遍"), true);
    if (!reply.needsConfirmation) return performVoiceActions(reply, false);
    voiceQuestion_ = std::make_shared<VoiceQuestion>(VoiceQuestion{reply, basis});
    setCurrentPage("map");
    voiceBridge_->awaitAnswer(true);
    voiceReply(reply.speech ? reply.speech->text : reply.confirmationPrompt, true);
    QMetaObject::invokeMethod(map_, "askConfirmation", Q_ARG(QString, reply.confirmationPrompt));
    QTimer::singleShot(kQuestionMs, this, [this, asked = std::weak_ptr<VoiceQuestion>(voiceQuestion_)] {
        if (!voiceQuestion_ || asked.lock() != voiceQuestion_) return;
        closeVoiceQuestion();
        showStatus(map_, QStringLiteral("没有收到回答，已取消"));
    });
}

void MainWindow::closeVoiceQuestion() {
    if (!voiceQuestion_) return;
    voiceQuestion_.reset();
    voiceBridge_->awaitAnswer(false);
    QMetaObject::invokeMethod(map_, "closeConfirmation");
}

void MainWindow::answerVoiceQuestion(bool yes) {
    const auto question = voiceQuestion_;
    closeVoiceQuestion();
    if (!question) return;
    if (!yes) voiceReply(QStringLiteral("已取消"), true);
    else if (!(question->basis == voiceBasis())) voiceReply(QStringLiteral("地图或导航状态刚刚改变了，请再说一遍"), true);
    else performVoiceActions(question->reply, true);
}

void MainWindow::performVoiceActions(const protocol::VoiceReply& reply, bool confirmed) {
    setCurrentPage("map");
    // 改端点会先停止导航，之后就读不到车辆位置了：换目的地要从车辆现在的位置出发。
    const auto vehicle = callBool(map_, "navigationActive") ? callPoint(map_, "currentPosition") : std::nullopt;
    const auto client = [this](VoiceCommandKind kind, const QString& argument = {}) { runVoiceOnClient({kind, argument, {}}); };
    QString destination, failed;
    for (const auto& a : reply.actions) {
        const auto* at = a.candidateIndex >= 0 && a.candidateIndex < reply.candidates.size() ? &reply.candidates[a.candidateIndex] : nullptr;
        switch (a.type) {
        case VoiceActionType::SetStart:
            if (!at) break;
            workflow_->setEndpoint(true, at->at);
            nameEndpoint(true, at->at, at->name);
            break;
        case VoiceActionType::SetDestination:
            if (!at) break;
            if (vehicle) {
                workflow_->setEndpoint(true, *vehicle);
                nameEndpoint(true, *vehicle, QStringLiteral("我的位置"));
            }
            workflow_->setEndpoint(false, at->at);
            nameEndpoint(false, at->at, at->name);
            destination = at->name;
            break;
        case VoiceActionType::PlanRoute: if (!callBool(map_, "planNow")) failed = QStringLiteral("规划路线"); break;
        case VoiceActionType::StartNavigation: if (!callBool(map_, "navigateNow")) failed = QStringLiteral("开始导航"); break;
        case VoiceActionType::NavigationAction:
            if (a.text == QLatin1String("reroute")) {
                lastRecorded_.reset();
                if (!callBool(map_, "rerouteNow")) failed = QStringLiteral("重新规划");
            } else if (a.text == QLatin1String("pause")) voiceBridge_->control(VoiceCommandKind::PauseNavigation);
            else if (a.text == QLatin1String("resume")) voiceBridge_->control(VoiceCommandKind::ResumeNavigation);
            else if (a.text == QLatin1String("stop")) voiceBridge_->control(VoiceCommandKind::StopNavigation);
            break;
        case VoiceActionType::ClearRoute:
            workflow_->clearEndpoints();
            startName_.reset();
            endName_.reset();
            break;
        case VoiceActionType::SetRouteMode: QMetaObject::invokeMethod(map_, "applyRouteMode", Q_ARG(bool, a.on)); break;
        // 以下由各自的函数回答，不再播报 speech。
        case VoiceActionType::LocateMe: return client(VoiceCommandKind::SetStartToMyLocation);
        case VoiceActionType::SaveFavorite: return client(VoiceCommandKind::SaveFavorite, a.text);
        case VoiceActionType::ShowRouteOverview: return client(VoiceCommandKind::RouteOverview);
        case VoiceActionType::SetTheme: return client(a.on ? VoiceCommandKind::DarkTheme : VoiceCommandKind::LightTheme);
        case VoiceActionType::SpeakRemaining: return voiceBridge_->control(VoiceCommandKind::AskRemaining);
        case VoiceActionType::Zoom: emit voiceBridge_->zoomRequested(a.on); break;
        case VoiceActionType::SetVoiceGuidance: voiceBridge_->handleRecognized(a.on ? QStringLiteral("打开语音播报") : QStringLiteral("关闭语音播报")); return;
        }
    }
    const auto& speech = confirmed ? reply.speechOnConfirm : reply.speech;
    if (!failed.isEmpty())
        voiceReply(destination.isEmpty() ? QStringLiteral("当前无法%1").arg(failed) : QStringLiteral("已将%1设为终点，但当前无法%2").arg(destination, failed), true);
    else if (speech) voiceReply(speech->text, speech->urgent);
}

// 固定指令中由应用层执行的部分；暂停、停止、缩放、播报开关等在 VoiceNavigationBridge 中执行。
void MainWindow::runVoiceOnClient(const VoiceCommand& c) {
    switch (c.kind) {
    case VoiceCommandKind::SetStartToMyLocation: {
        setCurrentPage("map");
        if (callBool(map_, "navigationActive")) { voiceReply(QStringLiteral("导航中，车辆位置就是当前出发点")); break; }
        voiceLocatePending_ = true;
        bool ok = false;
        QMetaObject::invokeMethod(map_, "locateMeNow", Q_RETURN_ARG(bool, ok), Q_ARG(bool, true));
        if (!ok) { voiceLocatePending_ = false; voiceReply(QStringLiteral("请先加载地图，再定位你的位置"), true); }
        else if (voiceLocatePending_) showStatus(map_, QStringLiteral("正在定位你的位置…"));
        break;
    }
    case VoiceCommandKind::SaveFavorite: {
        std::optional<QPointF> here = callPoint(map_, "currentPosition");
        if (!here) here = workflow_->startPoint();
        if (!here) { voiceReply(QStringLiteral("还没有可以收藏的位置，请先定位或设置起点"), true); break; }
        QString name = c.argument.trimmed();
        if (name.isEmpty()) name = QStringLiteral("我的位置 ") + QDateTime::currentDateTime().toString(QStringLiteral("MM-dd HH:mm"));
        if (userData_->addFavorite(name, *here) > 0) voiceReply(QStringLiteral("已收藏为%1").arg(name));
        else voiceReply(QStringLiteral("收藏失败：") + userData_->lastError(), true);
        break;
    }
    case VoiceCommandKind::RouteOverview:
        setCurrentPage("map");
        voiceReply(callBool(map_, "showRoute") ? QStringLiteral("已显示全程路线") : QStringLiteral("当前没有路线"));
        break;
    case VoiceCommandKind::DarkTheme:
    case VoiceCommandKind::LightTheme:
        theme_.setDark(c.kind == VoiceCommandKind::DarkTheme);
        voiceReply(c.kind == VoiceCommandKind::DarkTheme ? QStringLiteral("已切换到深色主题") : QStringLiteral("已切换到浅色主题"));
        break;
    default: break;
    }
}

}  // namespace p1::app
