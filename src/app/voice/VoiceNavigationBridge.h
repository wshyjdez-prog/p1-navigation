#pragma once
// 1 号：语音与导航核心的桥接（第 3 次作业：语音回调经 FFI 传回核心层）。
//  - 播报：订阅 4 号 NavigationController 契约的引导/事件信号，生成中文播报文本调用 speak()；
//    同一 guidance index 不重复播报，偏航/到达等紧急提示打断当前播报。
//  - 控制：ASR 结果（FFI 回调 → VoiceService 主线程信号）解析为语音指令，
//    暂停/继续/停止直接调用 NavigationController 契约命令；需要地图和起终点的指令
//    以信号交给应用层处理（MainWindowVoice.cpp），不越权构造请求。
// 只依赖 include/contracts 中的公共契约，不读取 4 号状态机内部状态。
#include "app/voice/VoiceCommands.h"
#include "contracts/NavigationTypes.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>

namespace p1::contracts { class NavigationController; }

namespace p1::app {

class VoiceService;

class VoiceNavigationBridge final : public QObject {
    Q_OBJECT
public:
    explicit VoiceNavigationBridge(VoiceService* voice, QObject* parent = nullptr);
    void attach(p1::contracts::NavigationController* controller);
    void detach();
    bool guidanceEnabled() const { return guidanceEnabled_; }
    void setGuidanceEnabled(bool enabled);
    // 应用层的一次性提示（受“关闭语音播报”控制）。
    void announce(const QString& text, bool urgent) { say(text, urgent); }
    // 处理一条识别文本（也供界面手动输入调试）。
    VoiceCommand handleRecognized(const QString& text) { return handleRecognized(QStringList{text}); }
    // heard：识别给出的各个候选，按可信程度排列。
    VoiceCommand handleRecognized(const QStringList& heard);
    // 正在等用户回答“要……吗？”：“确认”“取消”这类词经 answered() 发出，不当作指令。
    void awaitAnswer(bool waiting) { awaitingAnswer_ = waiting; }
    // 执行与语音“暂停/继续/停止导航”“还有多远”相同的操作（服务端返回这些动作时使用）。
    void control(VoiceCommandKind kind);

signals:
    void commandRecognized(const p1::app::VoiceCommand& command);
    void zoomRequested(bool zoomIn);
    // 需要地图、起终点或收藏的指令，以及听不懂的话（kind 为 None），由应用层处理。
    void applicationCommandRequested(const p1::app::VoiceCommand& command);
    void answered(bool yes);
    void announcement(const QString& text);

private:
    void onGuidance(const p1::contracts::GuidanceInstruction& instruction);
    void onEvent(const p1::contracts::NavigationEvent& event);
    void say(const QString& text, bool urgent);
    void answerRemaining();

    VoiceService* voice_;
    QPointer<p1::contracts::NavigationController> controller_;
    std::optional<std::uint32_t> lastGuidanceIndex_;
    std::uint64_t lastNavigationId_ = 0;
    bool guidanceEnabled_ = true, awaitingAnswer_ = false;
};

}  // namespace p1::app
