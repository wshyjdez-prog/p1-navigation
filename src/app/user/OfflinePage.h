#pragma once
// 1 号：“离线地图”页面（原“离线数据”页）：从 p1-map-server 或本地目录下载、更新地图，
// 打开已下载的地图导航，校验和删除。服务端关闭后已下载的地图照常使用。
//
// 只经 2 号公共契约与 AsyncStorageService 工作：
//   - 列表 / 增量计划：OfflineStore::listPackages()/planUpdate() 放到 QtConcurrent 工作线程；
//   - 安装 / 下载更新 / 校验 / 删除：AsyncStorageService（2 号后台串行队列，Qt 排队信号回 GUI）；
//   - 来源：HttpPackageSource（本组服务端，X07 方案 B）或 LocalMirrorPackageSource（本地目录或 file://）。
// 契约约束“读取接口与 removePackage()/updateFromSource() 不可并发”：任务进行中禁用刷新与再次提交，
// 任务结束后再重新列目录。页面不读写存储内部文件或表。
//
// 替换或删除正在使用的地图：页面不知道地图页的状态，通过 setMapUsageQuery() 询问；
// 可以替换时发出 mapReleasing()，由主窗口先关闭地图。导航中的地图不能删除；
// 更新会先下载完，等导航停止后再启用。
#include "app/ImportTypes.h"
#include "contracts/StorageAdapter.h"

#include <QFutureWatcher>
#include <QPointF>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;

namespace p1::storage { class AsyncStorageService; }
namespace p1::remote { class ApiClient; class HttpPackageSource; }
namespace p1::protocol { struct DatasetOffer; }
namespace p1::ui { class Theme; }

namespace p1::app {

class OfflinePage final : public QWidget {
    Q_OBJECT
public:
    OfflinePage(ui::Theme& theme, contracts::StorageAdapter* storage, QWidget* parent = nullptr);
    ~OfflinePage() override;

    bool busy() const { return taskId_ != 0 || listing_ != nullptr || planning_ != nullptr; }

    struct MapUsage {
        bool inUse = false;  // 地图页正在显示
        QString blocked;     // 非空：现在不能关闭这张地图的原因，例如正在导航
    };
    void setMapUsageQuery(std::function<MapUsage(const ImportResult& map)> query) { usage_ = std::move(query); }
    // 上次成功连接的服务器；只填入输入框，不自动联网。
    void setServerAddress(const QString& address);
    int packageCount() const { return int(installed_.size()); }
    int candidateCount() const { return int(candidates_.size()); }

public slots:
    void refresh();
    // 打开所选的已下载地图。
    void openSelectedMap();
    // 连接服务器，或打开本地镜像目录（或 file:// URL），并比较候选包与本地版本。
    void openSource(const QString& location);
    void installFromDirectory(const QString& directory);
    void verifySelected();
    void removeSelected();
    void updateSelectedCandidate();
    // 不下载，直接在线查看所选地图。
    void openSelectedOnline();
    void cancelTask();

signals:
    void taskCompleted(const QString& kind, bool ok, const QString& message);
    // showMap 为 false 时只重新载入（更新后），不切换页面。
    void openMapRequested(const p1::app::ImportResult& map, const QString& name, std::optional<QPointF> center, bool showMap);
    // 旧文件仍在，即将被替换或删除：接收者应关闭这张地图。
    void mapReleasing(const p1::app::ImportResult& map);
    // 替换或删除已结束；removed 表示文件已不存在。
    void mapReleased(const p1::app::ImportResult& map, bool removed);
    void serverConnected(const QString& address);
    void openOnlineRequested(const std::shared_ptr<p1::remote::ApiClient>& client, const p1::protocol::DatasetOffer& offer);

private:
    struct CandidateRow {
        contracts::OfflinePackageInfo info;
        contracts::PackageUpdatePlan plan;
        bool planned = false;
        QString planError;
    };
    struct InstalledRow {
        contracts::OfflinePackageInfo info;
        std::optional<ImportResult> map;  // 能在地图页打开的数据
        QString problem;                  // 是地图但打不开的原因
    };
    struct Listing { QVector<InstalledRow> rows; QStringList problems; };
    struct SourceListing { QVector<CandidateRow> rows; QStringList problems; QString error; };
    // 工作线程与界面线程之间的“可以替换旧地图了吗”。
    struct ReleaseGate { std::atomic_bool requested{false}, ready{false}; };
    void showInstalled(const Listing& listing);
    void showCandidates();
    void startTask(qint64 id, const QString& kind);
    void finishTask(bool ok, const QString& message);
    void updateActions();
    QString selectedInstalledId() const;
    int selectedCandidate() const;
    const InstalledRow* installedRow(const QString& id) const;
    MapUsage usageOf(const InstalledRow* row) const;
    void releaseMap(const InstalledRow& row);
    void checkReleaseGate();

    ui::Theme& theme_;
    contracts::StorageAdapter* storage_;
    storage::AsyncStorageService* tasks_ = nullptr;
    std::shared_ptr<contracts::PackageSourceReader> source_;
    std::shared_ptr<remote::HttpPackageSource> server_;      // source_ 是服务器时与它相同
    std::shared_ptr<remote::HttpPackageSource> connecting_;  // 正在获取列表的服务器，用于取消
    QString sourceLocation_;
    QStringList sourceProblems_;
    QVector<InstalledRow> installed_;
    QVector<CandidateRow> candidates_;
    qint64 taskId_ = 0;
    QString taskKind_, taskPackageId_;
    std::function<MapUsage(const ImportResult&)> usage_;
    std::shared_ptr<ReleaseGate> gate_;
    QTimer gateTimer_;
    std::optional<ImportResult> released_;  // 本次任务中已请求关闭的地图
    bool removing_ = false;
    QString reopenId_;                      // 任务结束后重新打开的地图
    QFutureWatcher<Listing>* listing_ = nullptr;
    QFutureWatcher<SourceListing>* planning_ = nullptr;

    QListWidget* packages_ = nullptr;
    QListWidget* sourceList_ = nullptr;
    QLabel* summary_ = nullptr;
    QLabel* sourceLabel_ = nullptr;
    QLabel* stage_ = nullptr;
    QLabel* paths_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLineEdit *sourceInput_ = nullptr, *tokenInput_ = nullptr;
    QPushButton *open_ = nullptr, *refresh_ = nullptr, *verify_ = nullptr, *remove_ = nullptr, *install_ = nullptr;
    QPushButton *openSource_ = nullptr, *browseSource_ = nullptr, *update_ = nullptr, *online_ = nullptr, *cancel_ = nullptr;
};

}  // namespace p1::app
