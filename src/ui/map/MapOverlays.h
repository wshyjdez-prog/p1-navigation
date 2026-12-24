#pragma once
// 地图页的浮层控件：标志、搜索、目的地卡片、路线方案、转向卡、车速与限速、车道、行程条等。
// 只负责显示和发出按钮信号；内容由 MapPage 给出，没有数据的部分不显示。
#include "app/guidance/RouteGuidance.h"
#include "ui/common/Components.h"
#include "ui/common/Panel.h"

#include <QPainter>
#include <QTimer>

class QBoxLayout;
class QComboBox;
class QLineEdit;
class QListWidget;

namespace p1::ui {
// 可见部分的尺寸与边距（逻辑像素）。
namespace overlay {
inline constexpr int kLeft = 27, kTop = 21, kGap = 15, kColumn = 360, kGuidance = 396;
}
QString distanceText(double metres);        // "160 m"、"3.2 km"
QString minutesText(double seconds);        // "9 分钟"、"1 小时 05 分"
QLabel* overlayText(const QString& text, int pixels, bool bold, const char* tone = "", QWidget* parent = nullptr);
// 转向与车道箭头。
void paintTurn(QPainter& painter, contracts::GuidanceKind kind, const QRectF& rect, const QColor& ink, double stroke = 3);
void paintLane(QPainter& painter, const QString& directions, const QRectF& rect, const QColor& ink, double stroke = 2.6);

// 应用名、时间、定位状态。
class BrandChip final : public Panel {
public:
    explicit BrandChip(QWidget* parent);
    // bars：0–4 格；0 表示还没有位置。
    void setSource(const QString& text, int bars);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel* source_;
    QTimer clock_;
    int bars_ = 0;
};

class SearchBox final : public Panel {
public:
    explicit SearchBox(QWidget* parent);
    QLineEdit* input;
    IconButton *voice, *clear;
    // 有文字时显示清除按钮，否则显示语音按钮（构建含语音时）。
    void refresh();
    void setVoiceShown(bool shown) { voiceShown_ = shown; refresh(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool voiceShown_ = false;
};

class ResultsPanel final : public Panel {
public:
    explicit ResultsPanel(QWidget* parent);
    QListWidget* list;
    // 说明列表按离哪里的远近排列；没有结果时 empty 显示在列表的位置。
    void setSummary(const QString& order, const QString& empty = {});
    int heightFor(int room) const;

private:
    QLabel *order_, *empty_;
};

class PlaceCard final : public Panel {
public:
    explicit PlaceCard(QWidget* parent);
    QPushButton *adjust, *plan;
    IconButton* star;
    void setPlace(const QString& name, const QString& address, const QString& distance);
    void setAdjusting(bool on);
    void setFavorite(bool on);
    void setPlanning(bool busy);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel *title_, *name_, *address_, *distance_;
};

struct RouteChoice {
    QString title, via, note, detail;  // via：经过的道路；note、detail：右侧说明，后者与 via 同一行
    QColor colour;
    double seconds = 0, metres = 0;
    bool recommended = false;
};
class RouteCard final : public QPushButton {
public:
    explicit RouteCard(QWidget* parent = nullptr);
    void setChoice(const RouteChoice& choice);
    void setCompact(bool on);           // 路线较多时降低高度
    QSize sizeHint() const override { return {334, height()}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    RouteChoice choice_;
};
class RoutePanel final : public Panel {
public:
    explicit RoutePanel(QWidget* parent);
    IconButton* back;
    QPushButton* start;
    QComboBox* source;
    static constexpr int kCards = 4;
    RouteCard* cards[kCards];           // 时间最短、少红绿灯、路程最短、一般路线
    void setEndpoints(const QString& from, const QString& to);
    // 估算方法等说明，以及缺少某种路线的原因（可为空，另起一行）。
    void setNote(const QString& text, const QString& missing = {});

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel *from_, *to_, *note_, *missing_;
};

class GuidanceCard final : public Panel {
public:
    explicit GuidanceCard(QWidget* parent);
    // 状态说明；warn 时代替进度显示在卡片下缘。
    void setState(const QString& text, bool warn);
    // metres 为空时只显示 text（等待定位、已到达）。progress：本段已走的比例。
    void setGuidance(contracts::GuidanceKind kind, std::optional<double> metres, const QString& text, double progress);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QLabel* state_;
    contracts::GuidanceKind kind_ = contracts::GuidanceKind::Unknown;
    std::optional<double> metres_;
    QString text_;
    double progress_ = 0;
};

class SpeedCard final : public Panel {
public:
    explicit SpeedCard(QWidget* parent);
    void setSpeed(std::optional<double> kmh, int limit);  // limit 0 = 未标注
    int widthNeeded() const { return limit_ > 0 ? 210 : 104; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::optional<double> kmh_;
    int limit_ = 0;
};

class LanePanel final : public Panel {
public:
    explicit LanePanel(QWidget* parent);
    void setLanes(const QStringList& lanes, contracts::GuidanceKind kind);
    int widthNeeded() const { return 20 + 60 * int(lanes_.size()); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QStringList lanes_;
    contracts::GuidanceKind kind_ = contracts::GuidanceKind::Unknown;
};

class RoadChip final : public Panel {
public:
    explicit RoadChip(QWidget* parent);
    void setRoad(const QString& name);
    int widthNeeded() const;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString name_;
};

class Toast final : public Panel {
public:
    explicit Toast(QWidget* parent);
    void setMessage(const QString& icon, const QString& text);
    // 最宽 room，放不下时换行。
    QSize sizeFor(int room) const;
    QLabel* label() const { return text_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString icon_;
    QLabel* text_;
};

class CompassButton final : public QPushButton {
public:
    explicit CompassButton(QWidget* parent);
    void setBearing(double degrees) { if (bearing_ != degrees) { bearing_ = degrees; update(); } }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    double bearing_ = 0;
};

// 一列图标按钮。
class ToolPanel final : public Panel {
public:
    explicit ToolPanel(QWidget* parent);
    IconButton* add(const QString& icon, const QString& name);
    QSize sizeNeeded() const { return {57, 57 * count_}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVBoxLayout* layout_;
    int count_ = 0;
};

// 导航时代替底部导航栏。
class TripBar final : public QWidget {
public:
    explicit TripBar(QWidget* parent = nullptr);
    IconButton *pause, *speed, *sound, *mic, *overview;
    QPushButton* stop;
    void setDestination(const QString& name);
    // 空值显示 "--"。
    void setProgress(std::optional<double> metres, std::optional<double> seconds, double done);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    struct Figure { QLabel *value, *unit; };
    QLabel* name_;
    Figure distance_, time_, arrival_;
    double done_ = 0;
};

class ConfirmBar final : public Panel {
public:
    explicit ConfirmBar(QWidget* parent);
    QPushButton *no, *yes;
    void ask(const QString& question);
    void fit(int room);
    QString question() const { return question_; }

private:
    QLabel* text_;
    QString question_;
};

// 还没有打开地图时的说明。
class EmptyMapCard final : public Panel {
public:
    explicit EmptyMapCard(QWidget* parent);
    QPushButton *download, *import, *choose;
};
}  // namespace p1::ui
