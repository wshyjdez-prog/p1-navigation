#pragma once
#include <QMainWindow>
#include <QMap>
#include <QPointF>
#include <QVector>

#include <functional>

#include <optional>
#include <atomic>
#include <memory>

class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;
namespace p1::ui { class IconButton; class NavBar; class Theme; class Toast; }
namespace p1::protocol { struct VoiceReply; }
namespace p1::app {
class MapDataSource;
class NavigationWorkflow;
class UserDataService;
class FavoritesPage;
class OfflinePage;
class OnlinePage;
struct ImportResult;
class VoiceNavigationBridge;
struct VoiceCommand;
struct VoiceSituation;
// 按保存的偏好恢复主题；建窗前调用一次，窗口不会先用默认主题绘制。
void restoreTheme(ui::Theme& theme, const UserDataService& saved);
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    // userData: 1 号用户系统服务（收藏/历史/偏好，经 2 号 StorageAdapter）。为空时窗口自建一个
    // 使用默认存储路径（P1_STORAGE_DATA_DIR 或 QStandardPaths）的实例并持有。
    explicit MainWindow(ui::Theme& theme, QWidget* parent = nullptr, const QString& importCacheDirectory = {},
                        UserDataService* userData = nullptr);
    ~MainWindow() override;
    // GUI thread only. On success, transfers ownership to this window; on failure,
    // ownership stays unchanged. One widget may belong to only one route.
    // Replacement keeps the current route; re-registering the same widget updates metadata.
    // Intended for independently built module QWidget factories, not database access.
    bool registerPage(const QString& id, const QString& title,
                      const QString& description, QWidget* page);
    // 首次打开时才调用 factory 创建的页面（启动优化：非默认、构造较重的页面延后创建）。
    // 导航按钮立即可用；之后对同一 id 的 registerPage() 取代尚未创建的工厂。GUI 线程。
    bool registerLazyPage(const QString& id, const QString& title, const QString& description,
                          std::function<QWidget*()> factory);
    bool setCurrentPage(const QString& id);
    QString currentPageId() const { return currentId_; }
    bool isCompact() const { return compact_; }
    UserDataService* userData() const { return userData_; }
    // 构造各阶段耗时（毫秒），供 --startup-report 输出。
    const QVector<QPair<QString, double>>& constructionTrace() const { return constructionTrace_; }
    NavigationWorkflow* workflow() const { return workflow_; }
    // 启动恢复：偏好开启且上次地图仍在导入缓存中时，后台读取摘要后加载上次区域并打开地图页。
    // 返回 true 表示已开始恢复（结果经 restoreFinished 报告）。
    bool restoreLastMap();
    // 收藏/历史/语音的统一入口：设置终点（及可选起点）后打开地图页并开始导航。
    bool navigateTo(QPointF destination, const QString& name, std::optional<QPointF> start = std::nullopt,
                    const QString& startName = {});
signals:
    void restoreFinished(bool ok, const QString& message);
    // 地图页每发布一帧转发一次（启动计时与自动化用；帧内容见地图画布的诊断属性）。
    void mapFramePublished();
public slots:
    void toggleMapOnly();
    void openPage(const QString& id) { setCurrentPage(id); }
    // 地图页语音按钮：开始/结束一次语音输入（构建不含语音时为空操作）。
    void toggleMapVoiceControl();
private slots:
    // 地图页开始或结束导航：导航时行程条代替底部导航栏。
    void mapNavigatingChanged(bool navigating);
    // 地图上选定了有名称的端点（搜索结果），供历史记录使用。
    void mapEndpointNamed(bool start, QPointF geo, const QString& name);
    // 地图页 locateMeNow(true) 的结果（语音“定位我的位置”）。
    void voiceLocationFound(QPointF geo, bool startSet, bool approximate);
    void voiceLocationFailed(const QString& reason);
    // 语音确认条的回答（按钮或“确认/取消”）。
    void answerVoiceQuestion(bool yes);
    // 地图菜单“GPU 渲染”切换后保存偏好。
    void saveMapGpu(bool on);
protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    struct Page { QString title, description; QWidget* widget; };
    QWidget* makeGallery();
    QWidget* makeSettings();
    // primary：底部导航栏的入口；其余放在设置页的“数据与工具”里。
    QPushButton* addNavigation(const QString& id, const QString& text, const QString& icon, bool enabled, bool primary);
    void nameEndpoint(bool start, QPointF geo, const QString& name);
    void placeNotice();
    void refreshNavigation();
    void showHelp();
    void applyMapLayout();
    void wireUserSystem(QWidget* map);
    void recordRouteHistory();
    void notify(const QString& message);
    void connectDatasetRemoval();
    void connectOfflineMaps(OfflinePage* page);
    void connectOnlineMaps(OnlinePage* page);
    // 地图页是否正在使用这份数据；blocked 非空时说明现在不能删除或替换的原因。
    struct DatasetUse { bool inUse = false; QString blocked; };
    DatasetUse datasetUse(const QString& cachePath) const;
    // 打开一份标准 OSM 数据。依次尝试 preferred、武汉演示点、fallback，都没有道路时按道路分布取中心。
    void openDataset(const ImportResult& dataset, std::optional<QPointF> preferred, std::optional<QPointF> fallback, bool showMap);
    void rememberTileCache(const ImportResult& dataset);
    void forgetDataset(const ImportResult& dataset, bool removed);
    // 需要地图、起终点或收藏的语音指令（MainWindowVoice.cpp，构建含语音时定义）。
    struct VoiceBasis;     // 理解指令时依据的状态；执行前已经改变则不执行
    struct VoiceQuestion;  // 等待用户确认的操作
    void connectVoiceCommands();
    void handleVoiceAppCommand(const VoiceCommand& command);
    void runVoiceOnClient(const VoiceCommand& command);
    void understandVoice(const VoiceCommand& command);
    void refreshVoiceNames();
    VoiceSituation voiceSituation() const;
    VoiceBasis voiceBasis() const;
    void receiveVoiceReply(const protocol::VoiceReply& reply, const VoiceBasis& basis);
    void performVoiceActions(const protocol::VoiceReply& reply, bool confirmed);
    void closeVoiceQuestion();
    void voiceReply(const QString& text, bool urgent = false);
    ui::Theme& theme_;
    QWidget* header_;
    QVBoxLayout* content_;  // 页面四周的留白，地图页为 0
    ui::NavBar* bar_;
    ui::IconButton* back_;
    ui::IconButton* themeButton_;
    ui::Toast* toast_;      // 应用层提示，显示在窗口上缘
    QStackedWidget* pages_;
    QLabel* title_;
    QMap<QString, Page> registry_;
    struct LazyPage { QString title, description; std::function<QWidget*()> factory; };
    QMap<QString, LazyPage> lazy_;
    QMap<QString, QPushButton*> buttons_;
    QString currentId_;
    quint64 mapListenId_ = 0;  // 地图语音按钮发起的最近一次 listen
    VoiceNavigationBridge* voiceBridge_ = nullptr;
    std::optional<std::pair<quint64, QPointF>> voiceNames_;  // 识别词表里的地名来自哪张地图、哪个位置附近
    std::shared_ptr<std::atomic_bool> voiceNamesCancel_;
    std::shared_ptr<std::atomic_bool> voicePlaceCancel_;  // 最近一次语音地点查找；新请求使旧结果作废
    bool voiceLocatePending_ = false;
    std::shared_ptr<VoiceQuestion> voiceQuestion_;
    QString voiceHeard_;  // 最近一条指令的识别文字，与回答一起显示在地图上
    UserDataService* userData_ = nullptr;  // 由 main（QApplication）或本窗口持有，存活期不短于窗口
    NavigationWorkflow* workflow_ = nullptr;
    std::weak_ptr<const MapDataSource> shownMap_;  // 导航栏左侧显示的地图
    QWidget* map_ = nullptr;
    FavoritesPage* favorites_ = nullptr;
    QLabel* notice_ = nullptr;
    // 应用层给端点起的名称（收藏/历史/兴趣点）；端点被改到别处后失效。
    std::optional<std::pair<QPointF, QString>> startName_, endName_;
    std::optional<std::pair<QPointF, QPointF>> lastRecorded_;
    quint64 lastSavedDataset_ = 0;
    bool restoring_ = false;
    QString removedTileCache_;  // 正在删除或替换的数据集的瓦片缓存目录
    QVector<QPair<QString, double>> constructionTrace_;
    QStringList primary_;   // 底部导航栏里的页面
    bool compact_ = false;
    bool mapOnly_ = false;
    bool navigating_ = false;
};
}
