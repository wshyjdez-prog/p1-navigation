#pragma once
// 1 号（第 4 次作业）：“收藏”与“历史”两个页面（本地 SQLite，经 2 号 StorageAdapter）。
// 页面只发出意图信号（导航到、再次导航、设为起点），由 MainWindow 交给 NavigationWorkflow / 地图页，
// 不直接操作导航或存储内部状态。只在 GUI 线程创建和使用。
#include <QPointF>
#include <QWidget>

#include <optional>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace p1::ui { class Theme; }

namespace p1::app {

class UserDataService;

class FavoritesPage final : public QWidget {
    Q_OBJECT
public:
    FavoritesPage(ui::Theme& theme, UserDataService* data, QWidget* parent = nullptr);

    // 地图上的当前起终点（x=经度, y=纬度），决定“收藏当前终点/起点”是否可用。
    void setCurrentEndpoints(std::optional<QPointF> start, std::optional<QPointF> end);

signals:
    void navigateToRequested(QPointF destination, const QString& name);
    void setStartRequested(QPointF start, const QString& name);

public slots:
    void reload();
    // 打开命名对话框后收藏（地图右键“收藏此地点”、目的地卡片的星标也走这里）。
    void requestAddFavorite(QPointF geo, const QString& suggestedName);

private:
    void updateActions();
    qint64 selected() const;

    UserDataService* data_;
    QLineEdit* filter_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* empty_ = nullptr;
    QPushButton *go_ = nullptr, *start_ = nullptr, *rename_ = nullptr, *remove_ = nullptr, *addEnd_ = nullptr, *addStart_ = nullptr;
    std::optional<QPointF> startPoint_, endPoint_;
};

class HistoryPage final : public QWidget {
    Q_OBJECT
public:
    HistoryPage(ui::Theme& theme, UserDataService* data, QWidget* parent = nullptr);

signals:
    void routeAgainRequested(QPointF start, QPointF end, const QString& startName, const QString& endName);

public slots:
    void reload();

private:
    void updateActions();
    qint64 selected() const;

    UserDataService* data_;
    QLineEdit* filter_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* empty_ = nullptr;
    QPushButton *again_ = nullptr, *remove_ = nullptr, *clear_ = nullptr;
};

}  // namespace p1::app
