#include "app/user/UserPage.h"
#include "app/RoutingProfile.h"

#include "app/user/UserDataService.h"
#include "ui/common/Components.h"
#include "ui/common/Theme.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace p1::app {

using namespace ui;

namespace {
constexpr int kIdRole = Qt::UserRole;
constexpr int kStartRole = Qt::UserRole + 1;
constexpr int kEndRole = Qt::UserRole + 2;
constexpr int kNameRole = Qt::UserRole + 3;
constexpr int kStartNameRole = Qt::UserRole + 4;

QString when(qint64 ms) {
    const auto t = QDateTime::fromMSecsSinceEpoch(ms);
    const auto today = QDate::currentDate();
    if (t.date() == today) return QStringLiteral("今天 ") + t.toString("HH:mm");
    if (t.date() == today.addDays(-1)) return QStringLiteral("昨天 ") + t.toString("HH:mm");
    return t.toString("yyyy-MM-dd HH:mm");
}

QString distanceText(double m) {
    if (m <= 0) return {};
    return m >= 1000 ? QStringLiteral("%1 km").arg(m / 1000.0, 0, 'f', 1) : QStringLiteral("%1 m").arg(qRound(m));
}

QString modeText(const QString& key) { return routeModeTitle(routeModeFromKey(key)); }

// 页面上缘：筛选框与存储状态。
QLineEdit* addToolbar(QVBoxLayout* outer, UserDataService* data, const QString& id, const QString& hint) {
    auto* top = new QHBoxLayout;
    top->setSpacing(16);
    auto* filter = new QLineEdit;
    filter->setObjectName(id + "Filter");
    filter->setPlaceholderText(hint);
    filter->setAccessibleName(hint);
    filter->setClearButtonEnabled(true);
    top->addWidget(filter, 1);
    auto* status = badge(data->available() ? QStringLiteral("保存在本机，重启后仍在") : data->lastError(), data->available() ? "success" : "error");
    status->setObjectName(id + "StorageStatus");
    top->addWidget(status);
    outer->addLayout(top);
    QObject::connect(data, &UserDataService::storageError, status, [status](const QString& message) {
        status->setText(message);
        status->setProperty("badge", "error");
        status->style()->unpolish(status);
        status->style()->polish(status);
    });
    return filter;
}
QListWidget* rowList(const QString& id, const QString& name) {
    auto* list = new QListWidget;
    list->setObjectName(id);
    list->setAccessibleName(name);
    list->setMinimumHeight(200);
    list->setItemDelegate(new RowDelegate(list));
    list->setMouseTracking(true);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    return list;
}
QPushButton* action(QHBoxLayout* row, const QString& id, const QString& text, const char* icon, const char* variant = "") {
    auto* b = new CutButton(text);
    b->setObjectName(id);
    b->setIconName(icon);
    if (*variant) b->setProperty("variant", variant);
    row->addWidget(b);
    return b;
}
qint64 idOf(const QListWidget* list) { const auto* item = list->currentItem(); return item ? item->data(kIdRole).toLongLong() : 0; }
bool chosen(const QListWidget* list) { return list->currentItem() && list->currentItem()->isSelected(); }
}  // namespace

FavoritesPage::FavoritesPage(Theme& theme, UserDataService* data, QWidget* parent) : QWidget(parent), data_(data) {
    setObjectName("favoritesPage");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(16);
    filter_ = addToolbar(outer, data_, "favorite", QStringLiteral("搜索收藏"));
    auto* card = new Card(theme);
    list_ = rowList("favoriteList", QStringLiteral("收藏地点列表"));
    card->body()->addWidget(list_, 1);
    empty_ = label({}, "secondary");
    empty_->setObjectName("favoriteEmpty");
    card->body()->addWidget(empty_);
    auto* row = new QHBoxLayout;
    row->setSpacing(10);
    go_ = action(row, "favoriteNavigate", QStringLiteral("导航到这里"), "navigate", "primary");
    start_ = action(row, "favoriteSetStart", QStringLiteral("设为起点"), "locate");
    rename_ = action(row, "favoriteRename", QStringLiteral("重命名"), "sliders");
    remove_ = action(row, "favoriteRemove", QStringLiteral("删除收藏"), "close", "danger");
    row->addStretch();
    addEnd_ = action(row, "favoriteAddEnd", QStringLiteral("收藏当前终点"), "star", "link");
    addStart_ = action(row, "favoriteAddStart", QStringLiteral("收藏当前起点"), "star", "link");
    card->body()->addLayout(row);
    outer->addWidget(card, 1);

    connect(filter_, &QLineEdit::textChanged, this, &FavoritesPage::reload);
    connect(list_, &QListWidget::itemSelectionChanged, this, &FavoritesPage::updateActions);
    connect(data_, &UserDataService::favoritesChanged, this, &FavoritesPage::reload);
    const auto open = [this](QListWidgetItem* item) { if (item) emit navigateToRequested(item->data(kEndRole).toPointF(), item->data(kNameRole).toString()); };
    connect(go_, &QPushButton::clicked, this, [this, open] { open(list_->currentItem()); });
    connect(list_, &QListWidget::itemActivated, this, open);
    connect(start_, &QPushButton::clicked, this, [this] {
        if (const auto* item = list_->currentItem()) emit setStartRequested(item->data(kEndRole).toPointF(), item->data(kNameRole).toString());
    });
    connect(rename_, &QPushButton::clicked, this, [this] {
        const qint64 id = selected();
        if (id <= 0) return;
        auto* dialog = new QInputDialog(this);
        dialog->setObjectName("favoriteRenameDialog");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QStringLiteral("重命名收藏"));
        dialog->setLabelText(QStringLiteral("收藏名称"));
        dialog->setTextValue(list_->currentItem()->data(kNameRole).toString());
        connect(dialog, &QInputDialog::textValueSelected, this, [this, id](const QString& name) {
            if (!name.trimmed().isEmpty()) data_->renameFavorite(id, name);
        });
        dialog->open();
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const qint64 id = selected();
        if (id <= 0) return;
        const QString name = list_->currentItem()->data(kNameRole).toString();
        auto* box = new QMessageBox(QMessageBox::Warning, QStringLiteral("删除收藏"),
                                    QStringLiteral("删除收藏“%1”？此操作不能撤销。").arg(name), QMessageBox::Cancel, this);
        box->setObjectName("favoriteRemoveConfirm");
        box->setAttribute(Qt::WA_DeleteOnClose);
        auto* confirm = box->addButton(QStringLiteral("删除"), QMessageBox::DestructiveRole);
        connect(confirm, &QPushButton::clicked, this, [this, id] { data_->removeFavorite(id); });
        box->open();
    });
    connect(addEnd_, &QPushButton::clicked, this, [this] { if (endPoint_) requestAddFavorite(*endPoint_, QStringLiteral("终点")); });
    connect(addStart_, &QPushButton::clicked, this, [this] { if (startPoint_) requestAddFavorite(*startPoint_, QStringLiteral("起点")); });
    reload();
}

void FavoritesPage::setCurrentEndpoints(std::optional<QPointF> start, std::optional<QPointF> end) {
    startPoint_ = start;
    endPoint_ = end;
    updateActions();
}

void FavoritesPage::requestAddFavorite(QPointF geo, const QString& suggestedName) {
    if (!data_->available()) return;
    auto* dialog = new QInputDialog(window());
    dialog->setObjectName("favoriteAddDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("收藏地点"));
    dialog->setLabelText(QStringLiteral("名称（%1）").arg(UserDataService::formatPoint(geo)));
    dialog->setTextValue(suggestedName.trimmed().isEmpty() ? QStringLiteral("收藏地点 %1").arg(list_->count() + 1)
                                                           : suggestedName.trimmed());
    connect(dialog, &QInputDialog::textValueSelected, this, [this, geo](const QString& name) {
        if (!name.trimmed().isEmpty()) data_->addFavorite(name, geo);
    });
    dialog->open();
}

void FavoritesPage::reload() {
    const QString filter = filter_->text().trimmed();
    const qint64 keep = selected();
    list_->clear();
    for (const auto& f : data_->favorites()) {
        const QString coord = UserDataService::formatPoint(QPointF(f.lon, f.lat));
        if (!filter.isEmpty() && !f.name.contains(filter, Qt::CaseInsensitive) && !f.address.contains(filter, Qt::CaseInsensitive))
            continue;
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(f.name, f.address.isEmpty() ? coord : f.address + QStringLiteral(" · ") + coord));
        item->setData(kIdRole, f.id);
        item->setData(kEndRole, QPointF(f.lon, f.lat));
        item->setData(kNameRole, f.name);
        item->setData(RowDelegate::kIconRole, QStringLiteral("starFilled"));
        list_->addItem(item);
        if (f.id == keep) list_->setCurrentItem(item);
    }
    empty_->setVisible(list_->count() == 0);
    empty_->setText(filter.isEmpty() ? QStringLiteral("还没有收藏。在地图上选好目的地后点星标，或右键任意位置选“收藏此地点”。收藏后可以说“导航到”加收藏名称。")
                                     : QStringLiteral("没有名称包含“%1”的收藏。").arg(filter));
    updateActions();
}

void FavoritesPage::updateActions() {
    const bool ok = data_->available(), on = ok && chosen(list_);
    for (auto* b : {go_, start_, rename_, remove_}) b->setEnabled(on);
    addEnd_->setEnabled(ok && endPoint_.has_value());
    addStart_->setEnabled(ok && startPoint_.has_value());
    addEnd_->setToolTip(endPoint_ ? UserDataService::formatPoint(*endPoint_) : QStringLiteral("先在地图上选择目的地"));
    addStart_->setToolTip(startPoint_ ? UserDataService::formatPoint(*startPoint_) : QStringLiteral("先在地图上右键设置起点"));
}

qint64 FavoritesPage::selected() const { return idOf(list_); }

HistoryPage::HistoryPage(Theme& theme, UserDataService* data, QWidget* parent) : QWidget(parent), data_(data) {
    setObjectName("historyPage");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(16);
    filter_ = addToolbar(outer, data_, "history", QStringLiteral("搜索历史路线"));
    auto* card = new Card(theme);
    list_ = rowList("historyList", QStringLiteral("历史路线列表"));
    card->body()->addWidget(list_, 1);
    empty_ = label({}, "secondary");
    empty_->setObjectName("historyEmpty");
    card->body()->addWidget(empty_);
    auto* row = new QHBoxLayout;
    row->setSpacing(10);
    again_ = action(row, "historyRouteAgain", QStringLiteral("再次导航"), "navigate", "primary");
    remove_ = action(row, "historyRemove", QStringLiteral("删除记录"), "close");
    row->addStretch();
    clear_ = action(row, "historyClear", QStringLiteral("清空历史"), "close", "danger");
    card->body()->addLayout(row);
    outer->addWidget(card, 1);

    connect(filter_, &QLineEdit::textChanged, this, &HistoryPage::reload);
    connect(list_, &QListWidget::itemSelectionChanged, this, &HistoryPage::updateActions);
    connect(data_, &UserDataService::historyChanged, this, &HistoryPage::reload);
    const auto again = [this](QListWidgetItem* item) {
        if (item) emit routeAgainRequested(item->data(kStartRole).toPointF(), item->data(kEndRole).toPointF(),
                                           item->data(kStartNameRole).toString(), item->data(kNameRole).toString());
    };
    connect(again_, &QPushButton::clicked, this, [this, again] { again(list_->currentItem()); });
    connect(list_, &QListWidget::itemActivated, this, again);
    connect(remove_, &QPushButton::clicked, this, [this] { if (const qint64 id = selected(); id > 0) data_->removeHistory(id); });
    connect(clear_, &QPushButton::clicked, this, [this] {
        auto* box = new QMessageBox(QMessageBox::Warning, QStringLiteral("清空历史"),
                                    QStringLiteral("清空全部 %1 条路线历史？此操作不能撤销。").arg(list_->count()),
                                    QMessageBox::Cancel, this);
        box->setObjectName("historyClearConfirm");
        box->setAttribute(Qt::WA_DeleteOnClose);
        auto* confirm = box->addButton(QStringLiteral("清空"), QMessageBox::DestructiveRole);
        connect(confirm, &QPushButton::clicked, this, [this] { data_->clearHistory(); });
        box->open();
    });
    reload();
}

void HistoryPage::reload() {
    const QString filter = filter_->text().trimmed();
    const qint64 keep = selected();
    list_->clear();
    for (const auto& r : data_->routeHistory(data_->historyLimit())) {
        if (!filter.isEmpty() && !r.label.contains(filter, Qt::CaseInsensitive)) continue;
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2 · %3").arg(r.label, when(r.occurredAtMs), modeText(r.mode)));
        item->setData(kIdRole, r.id);
        item->setData(kStartRole, r.start);
        item->setData(kEndRole, r.end);
        item->setData(kStartNameRole, r.startName);
        item->setData(kNameRole, r.endName);
        item->setData(RowDelegate::kIconRole, QStringLiteral("route"));
        item->setData(RowDelegate::kMetaRole, distanceText(r.distanceM));
        list_->addItem(item);
        if (r.id == keep) list_->setCurrentItem(item);
    }
    empty_->setVisible(list_->count() == 0);
    empty_->setText(filter.isEmpty() ? QStringLiteral("暂无历史。规划过的路线会出现在这里；保留条数可在“设置”中调整。")
                                     : QStringLiteral("没有包含“%1”的历史路线。").arg(filter));
    updateActions();
}

void HistoryPage::updateActions() {
    const bool ok = data_->available(), on = ok && chosen(list_);
    again_->setEnabled(on);
    remove_->setEnabled(on);
    clear_->setEnabled(ok && list_->count() > 0);
}

qint64 HistoryPage::selected() const { return idOf(list_); }

}  // namespace p1::app
