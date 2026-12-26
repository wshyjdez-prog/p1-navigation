#include "app/user/OfflinePage.h"

#include "contracts/ImportedDataset.h"
#include "data/import/DatasetRelease.h"
#include "pal/linux/storage/AsyncStorageService.h"
#include "pal/linux/storage/PackageSource.h"
#include "protocol/Protocol.h"
#include "remote/HttpPackageSource.h"
#include "ui/common/Components.h"
#include "ui/common/Theme.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <chrono>
#include <thread>
#include <utility>

namespace p1::app {

using namespace p1::contracts;
using namespace ui;

namespace {
QString bytesText(qint64 bytes) { return QLocale(QLocale::Chinese).formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat); }

QString sourceText(PackageSource source) {
    switch (source) {
    case PackageSource::Bundled: return QStringLiteral("随应用分发（只读）");
    case PackageSource::Installed: return QStringLiteral("已下载到本机");
    case PackageSource::Remote: return QStringLiteral("来源候选");
    }
    return {};
}

bool isMap(const OfflinePackageInfo& p) { return p.format == QLatin1String(protocol::kDatasetFormat); }

// 较早导入的数据缺少后来增加的内容；说明缺什么，不阻止使用。
QString missingFeatures(const OfflinePackageInfo& p) {
    if (!isMap(p) || p.features.isEmpty()) return {};
    static const std::pair<const char*, QString> known[] = {
        {"turnRestrictions", QStringLiteral("转向限制")}, {"nodeAccess", QStringLiteral("门禁")}, {"trafficSignals", QStringLiteral("红绿灯")},
        {"railways", QStringLiteral("铁路")}, {"buildingHeights", QStringLiteral("建筑高度")}};
    QStringList missing;
    for (const auto& [feature, name] : known) if (!p.features.contains(QLatin1String(feature))) missing.append(name);
    return missing.isEmpty() ? QString() : QStringLiteral("不含") + missing.join(QStringLiteral("、"));
}

QString packageText(const OfflinePackageInfo& p) {
    QStringList meta{bytesText(p.totalBytes), sourceText(p.source)};
    if (!isMap(p)) meta.append(QStringLiteral("示例数据，不能在地图上打开"));
    if (const auto missing = missingFeatures(p); !missing.isEmpty()) meta.append(missing);
    return QStringLiteral("%1（%2） v%3\n%4").arg(p.name.isEmpty() ? p.id : p.name, p.id, p.version, meta.join(QStringLiteral(" · ")));
}

// 地图只有一个文件，不需要逐文件的摘要；其他离线包沿用 PackageUpdatePlan::summary()。
QString updateText(const OfflinePackageInfo& candidate, const PackageUpdatePlan& plan) {
    if (!isMap(candidate)) return plan.summary();
    switch (plan.action) {
    case PackageUpdateAction::Install: return QStringLiteral("未下载");
    case PackageUpdateAction::Update: return QStringLiteral("可更新，本机为 v%1，需下载 %2").arg(plan.installedVersion, bytesText(plan.transferBytes()));
    case PackageUpdateAction::Reinstall: return QStringLiteral("版本相同但内容不同，可重新下载");
    case PackageUpdateAction::UpToDate: return QStringLiteral("已是最新");
    case PackageUpdateAction::Downgrade:
    case PackageUpdateAction::Blocked: return QStringLiteral("比本机的 v%1 旧，不下载").arg(plan.installedVersion);
    }
    return {};
}

// 下载前：格式版本比本程序新就不下载。旧清单没有写版本（0），留给下载后的检查。
bool supportedCandidate(const OfflinePackageInfo& p, QString* problem) {
    if (!isMap(p) || p.formatVersion == 0 || p.formatVersion == data::supportedDatasetFormat()) return true;
    if (problem)
        *problem = QStringLiteral("数据格式版本 %1 与本程序支持的 %2 不同，%3").arg(p.formatVersion).arg(data::supportedDatasetFormat())
                       .arg(p.formatVersion > data::supportedDatasetFormat() ? QStringLiteral("请更新程序") : QStringLiteral("请等待服务器更新数据"));
    return false;
}
// 启用前：真正打开一次，确认文件内的格式版本。
bool acceptContent(const OfflinePackageInfo& staged, QString* problem) {
    if (!isMap(staged)) return true;
    for (const auto& file : staged.files) {
        if (file.role != QLatin1String("map")) continue;
        const QString reason = data::datasetProblem(staged.rootPath + QLatin1Char('/') + file.path);
        if (reason.isEmpty()) continue;
        if (problem) *problem = reason;
        return false;
    }
    return true;
}
}  // namespace

OfflinePage::OfflinePage(Theme& theme, StorageAdapter* storage, QWidget* parent)
    : QWidget(parent), theme_(theme), storage_(storage) {
    setObjectName("offlinePage");
    qRegisterMetaType<p1::contracts::StorageError>("p1::contracts::StorageError");
    qRegisterMetaType<p1::contracts::PackageUpdatePlan>("p1::contracts::PackageUpdatePlan");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 0, 6, 12);
    outer->setSpacing(24);

    auto* columns = new QHBoxLayout;
    columns->setSpacing(24);

    // ---- 本机离线包 ----
    auto* local = new Card(theme_);
    local->body()->addWidget(label(QStringLiteral("已下载的地图"), "sectionTitle"));
    summary_ = label(QStringLiteral("正在读取…"), "secondary");
    summary_->setObjectName("offlineSummary");
    local->body()->addWidget(summary_);
    packages_ = new QListWidget;
    packages_->setObjectName("offlinePackageList");
    packages_->setAccessibleName(QStringLiteral("已下载的地图列表"));
    packages_->setMinimumHeight(120);  // 1024×720 的窗口也要放得下两行按钮
    local->body()->addWidget(packages_, 1);
    auto* mapActions = new QHBoxLayout;
    auto* localActions = new QHBoxLayout;
    open_ = button(QStringLiteral("打开地图"), true);
    open_->setObjectName("offlineOpen");
    install_ = button(QStringLiteral("从目录安装…"));
    install_->setObjectName("offlineInstall");
    verify_ = button(QStringLiteral("校验完整性"));
    verify_->setObjectName("offlineVerify");
    refresh_ = button(QStringLiteral("刷新"));
    refresh_->setObjectName("offlineRefresh");
    remove_ = button(QStringLiteral("删除"));
    remove_->setObjectName("offlineRemove");
    remove_->setProperty("variant", "danger");
    mapActions->addWidget(open_);
    mapActions->addWidget(verify_);
    mapActions->addStretch();
    mapActions->addWidget(remove_);
    localActions->addWidget(install_);
    localActions->addWidget(refresh_);
    localActions->addStretch();
    local->body()->addLayout(mapActions);
    local->body()->addLayout(localActions);
    paths_ = label({}, "caption");
    paths_->setObjectName("offlinePaths");
    paths_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (storage_) {
        const auto& p = storage_->paths();
        paths_->setText(QStringLiteral("保存位置：%1").arg(p.userPackageRoot));
        paths_->setToolTip(QStringLiteral("随应用分发的数据：\n%1").arg(p.bundledPackageRoots.join(QLatin1Char('\n'))));
    }
    local->body()->addWidget(paths_);
    columns->addWidget(local, 1);

    // ---- 下载 / 更新 ----
    auto* remote = new Card(theme_);
    remote->body()->addWidget(label(QStringLiteral("下载与更新"), "sectionTitle"));
    remote->body()->addWidget(label(QStringLiteral("填写地图服务器地址，也可以选择 U 盘等本地目录。可以下载后离线使用，也可以直接在线打开。"), "secondary"));
    auto* sourceRow = new QHBoxLayout;
    sourceInput_ = new QLineEdit;
    sourceInput_->setObjectName("offlineSourceInput");
    sourceInput_->setPlaceholderText(QStringLiteral("例如 http://127.0.0.1:%1").arg(protocol::kDefaultPort));
    sourceInput_->setAccessibleName(QStringLiteral("服务器地址或本地目录"));
    tokenInput_ = new QLineEdit;
    tokenInput_->setObjectName("offlineToken");
    tokenInput_->setEchoMode(QLineEdit::Password);
    tokenInput_->setPlaceholderText(QStringLiteral("访问令牌（服务器要求时填写，不会保存）"));
    tokenInput_->setAccessibleName(QStringLiteral("服务器访问令牌"));
    tokenInput_->setText(QString::fromLatin1(qgetenv("P1_SERVER_TOKEN")));
    browseSource_ = button(QStringLiteral("浏览…"));
    browseSource_->setObjectName("offlineBrowseSource");
    openSource_ = button(QStringLiteral("检查更新"), true);
    openSource_->setObjectName("offlineCheckUpdates");
    sourceRow->addWidget(sourceInput_, 1);
    sourceRow->addWidget(browseSource_);
    sourceRow->addWidget(openSource_);
    remote->body()->addLayout(sourceRow);
    remote->body()->addWidget(tokenInput_);
    sourceLabel_ = label(QStringLiteral("尚未连接。"), "caption");
    sourceLabel_->setObjectName("offlineSourceLabel");
    remote->body()->addWidget(sourceLabel_);
    sourceList_ = new QListWidget;
    sourceList_->setObjectName("offlineCandidateList");
    sourceList_->setAccessibleName(QStringLiteral("可下载的地图"));
    sourceList_->setMinimumHeight(110);
    remote->body()->addWidget(sourceList_, 1);
    update_ = button(QStringLiteral("下载 / 更新所选"));
    update_->setObjectName("offlineUpdate");
    auto* remoteActions = new QHBoxLayout;
    online_ = button(QStringLiteral("在线打开"));
    online_->setObjectName("offlineOpenOnline");
    remoteActions->addWidget(update_);
    remoteActions->addWidget(online_);
    remoteActions->addStretch();
    remote->body()->addLayout(remoteActions);
    columns->addWidget(remote, 1);
    outer->addLayout(columns, 1);

    // ---- 任务进度（条外显示阶段与取消，design.md 进度条规则） ----
    auto* progressRow = new QHBoxLayout;
    stage_ = label(QStringLiteral("空闲"), "secondary");
    stage_->setObjectName("offlineStage");
    progress_ = new QProgressBar;
    progress_->setObjectName("offlineProgress");
    progress_->setTextVisible(false);
    progress_->setRange(0, 100);
    progress_->setValue(0);
    progress_->setAccessibleName(QStringLiteral("离线地图任务进度"));
    cancel_ = button(QStringLiteral("取消任务"));
    cancel_->setObjectName("offlineCancel");
    progressRow->addWidget(stage_, 1);
    progressRow->addWidget(progress_, 2);
    progressRow->addWidget(cancel_);
    outer->addLayout(progressRow);

    if (storage_ && storage_->isOpen()) {
        tasks_ = new storage::AsyncStorageService(storage_, this);
        connect(tasks_, &storage::AsyncStorageService::taskProgress, this, [this](qint64 id, int percent, const QString& stage) {
            if (id != taskId_) return;
            progress_->setRange(0, 100);
            progress_->setValue(percent);
            stage_->setText(QStringLiteral("%1：%2").arg(taskKind_, stage));
        });
        connect(tasks_, &storage::AsyncStorageService::taskPlanned, this, [this](qint64 id, const PackageUpdatePlan& plan) {
            if (id == taskId_) stage_->setText(QStringLiteral("%1：%2").arg(taskKind_, plan.summary()));
        });
        connect(tasks_, &storage::AsyncStorageService::taskFinished, this, [this](qint64 id, bool ok, const StorageError& error) {
            if (id != taskId_) return;
            finishTask(ok, ok ? QString() : error.message);
        });
    }

    gateTimer_.setInterval(200);
    connect(&gateTimer_, &QTimer::timeout, this, &OfflinePage::checkReleaseGate);
    connect(open_, &QPushButton::clicked, this, &OfflinePage::openSelectedMap);
    connect(packages_, &QListWidget::itemDoubleClicked, this, &OfflinePage::openSelectedMap);
    connect(refresh_, &QPushButton::clicked, this, &OfflinePage::refresh);
    connect(verify_, &QPushButton::clicked, this, &OfflinePage::verifySelected);
    connect(remove_, &QPushButton::clicked, this, [this] {
        const auto* row = installedRow(selectedInstalledId());
        if (!row) return;
        const MapUsage usage = usageOf(row);
        if (!usage.blocked.isEmpty()) {
            auto* box = new QMessageBox(QMessageBox::Information, QStringLiteral("暂时不能删除"), usage.blocked, QMessageBox::Ok, this);
            box->setObjectName("offlineRemoveBlocked");
            box->button(QMessageBox::Ok)->setText(QStringLiteral("知道了"));
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->open();
            return;
        }
        auto* box = new QMessageBox(QMessageBox::Warning, QStringLiteral("删除离线地图"),
                                    QStringLiteral("删除“%1”（%2）？删除后需要重新下载。").arg(row->info.name, bytesText(row->info.totalBytes)),
                                    QMessageBox::Cancel, this);
        box->setObjectName("offlineRemoveConfirm");
        box->setTextFormat(Qt::PlainText);
        if (usage.inUse) box->setInformativeText(QStringLiteral("地图页正在使用这张地图，删除后地图、起终点和路线会清空。"));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setDefaultButton(QMessageBox::Cancel);
        box->button(QMessageBox::Cancel)->setText(QStringLiteral("取消"));
        auto* confirm = box->addButton(QStringLiteral("删除"), QMessageBox::DestructiveRole);
        connect(confirm, &QPushButton::clicked, this, &OfflinePage::removeSelected);
        box->open();
    });
    connect(install_, &QPushButton::clicked, this, [this] {
        auto* dialog = new QFileDialog(this, QStringLiteral("选择含 manifest.json 的离线包目录"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(QFileDialog::Directory);
        dialog->setOption(QFileDialog::ShowDirsOnly);
        connect(dialog, &QFileDialog::fileSelected, this, &OfflinePage::installFromDirectory);
        dialog->open();
    });
    connect(browseSource_, &QPushButton::clicked, this, [this] {
        auto* dialog = new QFileDialog(this, QStringLiteral("选择离线包仓库目录"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(QFileDialog::Directory);
        dialog->setOption(QFileDialog::ShowDirsOnly);
        connect(dialog, &QFileDialog::fileSelected, this, [this](const QString& dir) {
            sourceInput_->setText(dir);
            openSource(dir);
        });
        dialog->open();
    });
    connect(openSource_, &QPushButton::clicked, this, [this] { openSource(sourceInput_->text().trimmed()); });
    connect(sourceInput_, &QLineEdit::returnPressed, this, [this] { openSource(sourceInput_->text().trimmed()); });
    connect(tokenInput_, &QLineEdit::returnPressed, this, [this] { openSource(sourceInput_->text().trimmed()); });
    connect(update_, &QPushButton::clicked, this, &OfflinePage::updateSelectedCandidate);
    connect(online_, &QPushButton::clicked, this, &OfflinePage::openSelectedOnline);
    connect(cancel_, &QPushButton::clicked, this, &OfflinePage::cancelTask);
    connect(packages_, &QListWidget::itemSelectionChanged, this, &OfflinePage::updateActions);
    connect(sourceList_, &QListWidget::itemSelectionChanged, this, &OfflinePage::updateActions);

    if (!storage_ || !storage_->isOpen()) {
        summary_->setText(QStringLiteral("本地存储不可用，无法管理离线包。"));
        updateActions();
        return;
    }
    refresh();
}

OfflinePage::~OfflinePage() {
    gateTimer_.stop();
    if (connecting_) connecting_->cancelRequests();  // 不等无响应的服务器超时
    // 先停后台任务队列（等待正在执行的 IO 结束），再等列表/计划工作线程。
    delete tasks_;
    tasks_ = nullptr;
    if (listing_) listing_->waitForFinished();
    if (planning_) planning_->waitForFinished();
}

void OfflinePage::setServerAddress(const QString& address) {
    if (sourceInput_->text().isEmpty()) sourceInput_->setText(address);
}

const OfflinePage::InstalledRow* OfflinePage::installedRow(const QString& id) const {
    for (const auto& row : installed_) if (row.info.id == id) return &row;
    return nullptr;
}

OfflinePage::MapUsage OfflinePage::usageOf(const InstalledRow* row) const {
    return row && row->map && usage_ ? usage_(*row->map) : MapUsage{};
}

void OfflinePage::refresh() {
    if (!storage_ || !storage_->isOpen() || taskId_ != 0 || listing_) return;
    summary_->setText(QStringLiteral("正在读取…"));
    auto* watcher = new QFutureWatcher<Listing>(this);
    listing_ = watcher;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const Listing listing = watcher->result();
        listing_ = nullptr;
        watcher->deleteLater();
        showInstalled(listing);
    });
    auto* storage = storage_;
    watcher->setFuture(QtConcurrent::run([storage] {
        Listing listing;
        StorageError error;
        for (const auto& info : storage->offline().listPackages(&listing.problems, &error)) {
            InstalledRow row;
            row.info = info;
            if (isMap(info) && !info.files.isEmpty()) {
                StorageError pathError;
                const QString path = storage->offline().resourcePath(info.id, info.files.first().path, &pathError);
                if (path.isEmpty()) row.problem = pathError.message;
                else {
                    try { row.map = data::ImportedDataset(path).summary(); }
                    catch (const std::exception& e) { row.problem = QString::fromUtf8(e.what()); }
                }
            }
            listing.rows.append(row);
        }
        if (!error.isOk()) listing.problems.prepend(error.toString());
        return listing;
    }));
    updateActions();
}

void OfflinePage::showInstalled(const Listing& listing) {
    const QString keep = selectedInstalledId();
    installed_ = listing.rows;
    packages_->clear();
    qint64 total = 0;
    int maps = 0;
    for (const auto& row : installed_) {
        total += row.info.totalBytes;
        maps += row.map ? 1 : 0;
        QString text = packageText(row.info);
        if (!row.problem.isEmpty()) text += QStringLiteral(" · 无法打开：") + row.problem;
        auto* item = new QListWidgetItem(text);
        item->setData(Qt::UserRole, row.info.id);
        item->setSizeHint(QSize(0, 64));
        item->setToolTip(text);
        packages_->addItem(item);
        if (row.info.id == keep) packages_->setCurrentItem(item);
    }
    QString text = maps == 0 ? QStringLiteral("还没有下载地图。请在右侧连接服务器后下载，或从目录安装。")
                             : QStringLiteral("%1 张地图，共 %2。选中后可直接打开导航，不需要联网。").arg(maps).arg(bytesText(total));
    if (!listing.problems.isEmpty()) text += QStringLiteral("\n已跳过 %1 个损坏条目：%2").arg(listing.problems.size()).arg(listing.problems.first());
    summary_->setText(text);
    updateActions();
    if (!reopenId_.isEmpty()) {
        const auto* row = installedRow(std::exchange(reopenId_, QString()));
        if (row && row->map)
            emit openMapRequested(*row->map, row->info.name, std::nullopt, false);
    }
}

void OfflinePage::openSelectedMap() {
    const auto* row = installedRow(selectedInstalledId());
    if (!row || !row->map || row->info.id == taskPackageId_) return;
    emit openMapRequested(*row->map, row->info.name,
                          row->info.hasCenter ? std::optional(QPointF(row->info.centerLon, row->info.centerLat)) : std::nullopt, true);
}

void OfflinePage::openSource(const QString& location) {
    if (!storage_ || !storage_->isOpen() || taskId_ != 0 || planning_) return;
    if (location.isEmpty()) {
        sourceLabel_->setText(QStringLiteral("请先填写服务器地址，或选择本地目录。"));
        return;
    }
    StorageError error;
    std::shared_ptr<PackageSourceReader> source;
    std::shared_ptr<remote::HttpPackageSource> server;
    if (remote::HttpPackageSource::isServerAddress(location))
        source = server = remote::HttpPackageSource::fromAddress(location, tokenInput_->text().trimmed().toUtf8(), &error);
    else source = storage::LocalMirrorPackageSource::fromLocation(location, &error);
    source_.reset();
    server_.reset();
    candidates_.clear();
    sourceProblems_.clear();
    showCandidates();
    if (!source) {
        sourceLabel_->setText(QStringLiteral("无法打开：%1").arg(error.message));
        return;
    }
    source_ = source;
    connecting_ = server_ = server;
    sourceLocation_ = location;
    sourceLabel_->setText(server ? QStringLiteral("正在连接 %1 …").arg(server->address()) : QStringLiteral("正在比较 %1 …").arg(location));
    auto* watcher = new QFutureWatcher<SourceListing>(this);
    planning_ = watcher;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, server] {
        const SourceListing listing = watcher->result();
        planning_ = nullptr;
        connecting_.reset();
        watcher->deleteLater();
        candidates_ = listing.rows;
        sourceProblems_ = listing.problems;
        if (!listing.error.isEmpty()) {
            source_.reset();
            server_.reset();
            showCandidates();
            sourceLabel_->setText(QStringLiteral("无法连接：%1。已下载的地图仍可使用。").arg(listing.error));
            return;
        }
        showCandidates();
        if (server) {
            if (server->sendsTokenInClear())
                sourceLabel_->setText(sourceLabel_->text() + QStringLiteral("\n注意：令牌未加密传输，同一网络中的人可能看到；建议使用 https 地址。"));
            emit serverConnected(server->address());
        }
    });
    auto* storage = storage_;
    watcher->setFuture(QtConcurrent::run([storage, source] {
        SourceListing listing;
        StorageError error;
        for (const auto& info : source->listPackages(&listing.problems, &error)) {
            CandidateRow row;
            row.info = info;
            StorageError planError;
            row.planned = supportedCandidate(info, &row.planError) &&
                          storage->offline().planUpdate(*source, info.id, PackageUpdateOptions(), &row.plan, &planError);
            if (!row.planned && row.planError.isEmpty()) row.planError = planError.message;
            listing.rows.append(row);
        }
        if (!error.isOk()) listing.error = error.message;
        return listing;
    }));
    updateActions();
}

void OfflinePage::showCandidates() {
    const int keep = selectedCandidate();
    sourceList_->clear();
    int actionable = 0;
    for (int i = 0; i < candidates_.size(); ++i) {
        const auto& row = candidates_[i];
        QStringList state{bytesText(row.info.totalBytes)};
        if (!row.planned) state.append(QStringLiteral("不能下载：") + row.planError);
        else if (row.plan.action == PackageUpdateAction::UpToDate) state.append(QStringLiteral("已是最新"));
        else {
            state.append(updateText(row.info, row.plan));
            if (row.plan.action != PackageUpdateAction::Blocked) ++actionable;
        }
        if (const auto missing = missingFeatures(row.info); !missing.isEmpty()) state.append(missing);
        auto* item = new QListWidgetItem(QStringLiteral("%1（%2） v%3\n%4").arg(row.info.name.isEmpty() ? row.info.id : row.info.name, row.info.id, row.info.version,
                                                                               state.join(QStringLiteral(" · "))));
        item->setData(Qt::UserRole, i);
        item->setSizeHint(QSize(0, 64));
        item->setToolTip(item->text());
        sourceList_->addItem(item);
        if (i == keep) sourceList_->setCurrentItem(item);
    }
    if (source_) {
        QString text = candidates_.isEmpty() ? QStringLiteral("已连接，没有可下载的地图。")
                                             : QStringLiteral("已连接：%1 张地图，%2 张可下载或更新。").arg(candidates_.size()).arg(actionable);
        if (!sourceProblems_.isEmpty()) text += QStringLiteral("\n已跳过 %1 个无法识别的条目：%2").arg(sourceProblems_.size()).arg(sourceProblems_.first());
        sourceLabel_->setText(text);
    }
    updateActions();
}

void OfflinePage::installFromDirectory(const QString& directory) {
    if (!tasks_ || busy() || directory.isEmpty()) return;
    PackageInstallOptions options;
    options.acceptContent = acceptContent;
    startTask(tasks_->installPackage(directory, options), QStringLiteral("安装"));
}

void OfflinePage::verifySelected() {
    const auto* row = installedRow(selectedInstalledId());
    if (!tasks_ || busy() || !row) return;
    startTask(tasks_->verifyPackage(row->info.id), QStringLiteral("校验 ") + row->info.name);
}

void OfflinePage::removeSelected() {
    const auto* row = installedRow(selectedInstalledId());
    if (!tasks_ || busy() || !row) return;
    if (const MapUsage usage = usageOf(row); !usage.blocked.isEmpty()) {
        stage_->setText(usage.blocked);
        return;
    }
    const auto info = row->info;
    if (row->map) releaseMap(*row);
    removing_ = true;
    taskPackageId_ = info.id;
    startTask(tasks_->removePackage(info.id), QStringLiteral("删除 ") + info.name);
}

void OfflinePage::releaseMap(const InstalledRow& row) {
    released_ = *row.map;
    emit mapReleasing(*row.map);
}

void OfflinePage::updateSelectedCandidate() {
    const int i = selectedCandidate();
    if (!tasks_ || busy() || !source_ || i < 0 || i >= candidates_.size()) return;
    const auto& info = candidates_[i].info;
    PackageUpdateOptions options;
    options.acceptCandidate = supportedCandidate;
    options.acceptContent = acceptContent;
    // 正在使用的旧地图：下载、校验都完成后才关闭并替换；导航中则等待导航停止。
    if (const auto* row = installedRow(info.id); row && row->map) {
        gate_ = std::make_shared<ReleaseGate>();
        options.readyToPublish = [gate = gate_](const std::function<bool()>& cancelled) {
            gate->requested = true;
            while (!gate->ready) {
                if (cancelled()) return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            return true;
        };
        gateTimer_.start();
    }
    taskPackageId_ = info.id;
    // source_ 在任务结束前保持存活（AsyncStorageService 不拥有来源读取器）。
    startTask(tasks_->updateFromSource(source_.get(), info.id, options), QStringLiteral("下载 ") + info.name);
}

void OfflinePage::openSelectedOnline() {
    const int i = selectedCandidate();
    if (!server_ || i < 0 || i >= candidates_.size()) return;
    const auto offer = server_->offer(candidates_[i].info.id);
    if (offer && offer->tiles) emit openOnlineRequested(server_->client(), *offer);
}

void OfflinePage::checkReleaseGate() {
    if (!gate_ || !gate_->requested || gate_->ready) return;
    const auto* row = installedRow(taskPackageId_);
    const MapUsage usage = usageOf(row);
    if (!usage.blocked.isEmpty()) {
        stage_->setText(QStringLiteral("%1：已下载完成，停止导航后自动启用新版本").arg(taskKind_));
        return;
    }
    if (row && row->map) {
        if (usage.inUse) reopenId_ = row->info.id;
        releaseMap(*row);
    }
    gateTimer_.stop();
    gate_->ready = true;
}

void OfflinePage::cancelTask() {
    if (connecting_) connecting_->cancelRequests();
    if (tasks_ && taskId_ != 0 && tasks_->cancel(taskId_)) stage_->setText(QStringLiteral("%1：正在取消…").arg(taskKind_));
}

void OfflinePage::startTask(qint64 id, const QString& kind) {
    if (id <= 0) {
        stage_->setText(QStringLiteral("%1：无法提交任务").arg(kind));
        return;
    }
    taskId_ = id;
    taskKind_ = kind;
    progress_->setRange(0, 0);  // 总量未知，等首个进度
    stage_->setText(QStringLiteral("%1：排队中…").arg(kind));
    updateActions();
}

void OfflinePage::finishTask(bool ok, const QString& message) {
    const QString kind = taskKind_;
    taskId_ = 0;
    taskKind_.clear();
    taskPackageId_.clear();
    gateTimer_.stop();
    gate_.reset();
    progress_->setRange(0, 100);
    progress_->setValue(ok ? 100 : 0);
    stage_->setText(ok ? QStringLiteral("%1：完成").arg(kind) : QStringLiteral("%1：未完成 · %2").arg(kind, message));
    const bool removed = std::exchange(removing_, false) && ok;
    if (const auto map = std::exchange(released_, std::nullopt)) emit mapReleased(*map, removed);
    emit taskCompleted(kind, ok, message);
    refresh();
    if (source_) openSource(sourceLocation_);
    updateActions();
}

void OfflinePage::updateActions() {
    const bool ready = tasks_ != nullptr;
    const bool idle = ready && !busy();
    const QString id = selectedInstalledId();
    const auto* row = installedRow(id);
    const bool bundled = !row || row->info.source == PackageSource::Bundled;
    open_->setEnabled(row && row->map && id != taskPackageId_);
    open_->setToolTip(!row ? QStringLiteral("请先在列表中选择一张地图")
                      : !row->problem.isEmpty() ? row->problem
                      : !row->map ? QStringLiteral("这份示例数据不能在地图上打开")
                                  : QStringLiteral("在地图页打开，可搜索、规划和导航"));
    refresh_->setEnabled(idle);
    install_->setEnabled(idle);
    verify_->setEnabled(idle && !id.isEmpty());
    remove_->setEnabled(idle && !id.isEmpty() && !bundled);
    remove_->setToolTip(bundled ? QStringLiteral("随应用分发的数据只读，不能删除") : QStringLiteral("从本机删除，之后可重新下载"));
    openSource_->setEnabled(idle);
    browseSource_->setEnabled(idle);
    const int c = selectedCandidate();
    bool actionable = false;
    if (c >= 0 && c < candidates_.size()) {
        const auto& candidate = candidates_[c];
        actionable = candidate.planned && candidate.plan.action != PackageUpdateAction::UpToDate && candidate.plan.action != PackageUpdateAction::Blocked;
    }
    update_->setEnabled(idle && actionable);
    const auto offer = server_ && !connecting_ && c >= 0 && c < candidates_.size() ? server_->offer(candidates_[c].info.id) : std::nullopt;
    online_->setEnabled(offer && offer->tiles);
    online_->setToolTip(!server_ ? QStringLiteral("连接服务器后可用") : c < 0 ? QStringLiteral("请先在列表中选择一张地图")
                        : online_->isEnabled() ? QStringLiteral("不下载，直接在线看图、搜索和规划路线（需要保持联网）") : QStringLiteral("该服务器不支持在线地图"));
    cancel_->setEnabled(taskId_ != 0 || connecting_);
}

QString OfflinePage::selectedInstalledId() const {
    auto* item = packages_ ? packages_->currentItem() : nullptr;
    return item && item->isSelected() ? item->data(Qt::UserRole).toString() : QString();
}

int OfflinePage::selectedCandidate() const {
    auto* item = sourceList_ ? sourceList_->currentItem() : nullptr;
    return item && item->isSelected() ? item->data(Qt::UserRole).toInt() : -1;
}

}  // namespace p1::app
