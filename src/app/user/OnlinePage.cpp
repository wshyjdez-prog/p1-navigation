#include "app/user/OnlinePage.h"

#include "app/RoutingProfile.h"
#include "protocol/Protocol.h"
#include "remote/HttpPackageSource.h"
#include "ui/common/Components.h"
#include "ui/common/Theme.h"

#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <utility>

namespace p1::app {
using namespace ui;

struct OnlinePage::Listing {
    QVector<protocol::DatasetOffer> offers;
    QStringList problems;
    QString error;
};

namespace {
QString nameOf(const contracts::OfflinePackageInfo& p) { return p.name.isEmpty() ? p.id : p.name; }

// 第二行写这张地图在线时能做什么。
QString featuresOf(const protocol::DatasetOffer& offer) {
    if (!offer.tiles) return QStringLiteral("该服务器不支持在线地图，可以下载为离线地图");
    QStringList text{offer.vectorTiles ? QStringLiteral("平面地图和 3D 城市") : QStringLiteral("只有平面地图，服务器需要更新后才能显示 3D 城市")};
    QStringList modes;
    for (const auto mode : kRouteModes) if (offer.routeModes.contains(routeModeKey(mode))) modes.append(routeModeTitle(mode));
    if (!modes.isEmpty()) text.append(QStringLiteral("路线：") + modes.join(QStringLiteral("、")));
    return text.join(QStringLiteral(" · "));
}
}  // namespace

OnlinePage::OnlinePage(Theme& theme, QWidget* parent) : QWidget(parent) {
    setObjectName("onlinePage");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 0, 6, 12);
    auto* card = new Card(theme);
    outer->addWidget(card, 1);

    card->body()->addWidget(label(QStringLiteral("地图服务器"), "sectionTitle"));
    auto* row = new QHBoxLayout;
    address_ = new QLineEdit;
    address_->setObjectName("onlineServer");
    address_->setPlaceholderText(QStringLiteral("服务器地址"));
    address_->setAccessibleName(QStringLiteral("服务器地址"));
    token_ = new QLineEdit;
    token_->setObjectName("onlineToken");
    token_->setEchoMode(QLineEdit::Password);
    token_->setPlaceholderText(QStringLiteral("访问令牌（可选）"));
    token_->setToolTip(QStringLiteral("服务器要求时填写，不会保存"));
    token_->setAccessibleName(QStringLiteral("服务器访问令牌"));
    token_->setText(QString::fromLatin1(qgetenv("P1_SERVER_TOKEN")));
    connect_ = button(QStringLiteral("连接"), true);
    connect_->setObjectName("onlineConnect");
    row->addWidget(address_, 3);
    row->addWidget(token_, 2);
    row->addWidget(connect_);
    card->body()->addLayout(row);
    status_ = label({}, "caption");
    status_->setObjectName("onlineStatus");
    status_->hide();
    card->body()->addWidget(status_);

    card->body()->addWidget(label(QStringLiteral("可在线使用的地图"), "sectionTitle"));
    maps_ = new QListWidget;
    maps_->setObjectName("onlineMapList");
    maps_->setAccessibleName(QStringLiteral("可在线使用的地图"));
    maps_->setMinimumHeight(120);
    card->body()->addWidget(maps_, 1);
    auto* actions = new QHBoxLayout;
    open_ = button(QStringLiteral("在线打开"), true);
    open_->setObjectName("onlineOpen");
    actions->addWidget(open_);
    actions->addStretch();
    card->body()->addLayout(actions);

    connect(connect_, &QPushButton::clicked, this, [this] {
        if (connecting_) connecting_->cancelRequests();
        else connectServer();
    });
    connect(address_, &QLineEdit::returnPressed, this, &OnlinePage::connectServer);
    connect(token_, &QLineEdit::returnPressed, this, &OnlinePage::connectServer);
    connect(open_, &QPushButton::clicked, this, &OnlinePage::openSelected);
    connect(maps_, &QListWidget::itemDoubleClicked, this, &OnlinePage::openSelected);
    connect(maps_, &QListWidget::itemSelectionChanged, this, &OnlinePage::updateActions);
    updateActions();
}

OnlinePage::~OnlinePage() {
    if (connecting_) connecting_->cancelRequests();  // 不等无响应的服务器超时
    for (auto* watcher : findChildren<QFutureWatcherBase*>()) watcher->waitForFinished();
}

void OnlinePage::setServer(const QString& address, const QString& token) {
    if (address_->text().trimmed().isEmpty()) address_->setText(address);
    if (address_->text().trimmed() == address && !token.isEmpty()) token_->setText(token);
}

void OnlinePage::connectServer() {
    if (connecting_) return;
    const QString address = address_->text().trimmed(), token = token_->text().trimmed();
    server_.reset();
    offers_.clear();
    maps_->clear();
    status_->show();
    contracts::StorageError error;
    const auto server = address.isEmpty() ? nullptr : remote::HttpPackageSource::fromAddress(address, token.toUtf8(), &error);
    if (!server) {
        status_->setText(address.isEmpty() ? QStringLiteral("请先填写服务器地址。") : QStringLiteral("无法连接：%1").arg(error.message));
        updateActions();
        return;
    }
    connecting_ = server;
    status_->setText(QStringLiteral("正在连接 %1 …").arg(server->address()));
    updateActions();
    auto* watcher = new QFutureWatcher<Listing>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, server, token] {
        const Listing listing = watcher->result();
        watcher->deleteLater();
        connecting_.reset();
        if (listing.error.isEmpty()) server_ = server;
        showMaps(listing);
        if (server_) emit serverConnected(server->address(), token);
    });
    watcher->setFuture(QtConcurrent::run([server] {
        Listing listing;
        contracts::StorageError error;
        for (const auto& info : server->listPackages(&listing.problems, &error))
            if (const auto offer = server->offer(info.id)) listing.offers.append(*offer);
        if (!error.isOk()) listing.error = error.message;
        return listing;
    }));
}

void OnlinePage::showMaps(const Listing& listing) {
    if (!listing.error.isEmpty()) {
        status_->setText(QStringLiteral("无法连接：%1。已下载的地图可以在“离线地图”中打开。").arg(listing.error));
        updateActions();
        return;
    }
    offers_ = listing.offers;
    int first = -1;
    for (int i = 0; i < offers_.size(); ++i) {
        const auto& p = offers_[i].package;
        auto* item = new QListWidgetItem(QStringLiteral("%1（%2） v%3\n%4").arg(nameOf(p), p.id, p.version, featuresOf(offers_[i])));
        item->setSizeHint(QSize(0, 64));
        item->setToolTip(item->text());
        maps_->addItem(item);
        if (first < 0 && offers_[i].tiles) first = i;
    }
    if (first >= 0) maps_->setCurrentRow(first);
    QString text = offers_.isEmpty() ? QStringLiteral("已连接，服务器上没有地图。") : QStringLiteral("已连接：%1 张地图。").arg(offers_.size());
    if (!listing.problems.isEmpty()) text += QStringLiteral("\n已跳过 %1 个无法识别的条目：%2").arg(listing.problems.size()).arg(listing.problems.first());
    if (server_->sendsTokenInClear()) text += QStringLiteral("\n注意：令牌未加密传输，同一网络中的人可能看到；建议使用 https 地址。");
    status_->setText(text);
    updateActions();
    if (open_->isEnabled() && isVisible()) open_->setFocus();
}

void OnlinePage::openSelected() {
    const int i = selected();
    if (server_ && i >= 0 && offers_[i].tiles) emit openRequested(server_->client(), offers_[i]);
}

int OnlinePage::selected() const {
    const auto* item = maps_->currentItem();
    return item && item->isSelected() ? maps_->row(item) : -1;
}

void OnlinePage::updateActions() {
    const int i = selected();
    address_->setEnabled(!connecting_);
    token_->setEnabled(!connecting_);
    connect_->setText(connecting_ ? QStringLiteral("取消") : QStringLiteral("连接"));
    open_->setEnabled(server_ && i >= 0 && offers_[i].tiles);
    open_->setToolTip(!server_ ? QStringLiteral("连接服务器后可用")
                      : i < 0 ? QStringLiteral("请先在列表中选择一张地图")
                      : offers_[i].tiles ? QStringLiteral("不下载，直接在线使用（需要保持联网）") : QStringLiteral("该服务器不支持在线地图"));
}

}  // namespace p1::app
