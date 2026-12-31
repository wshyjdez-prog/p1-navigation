#include "ui/common/Dialogs.h"

#include "ui/common/Components.h"
#include "ui/common/Icons.h"
#include "ui/common/Panel.h"
#include "ui/common/Theme.h"

#include <QLineEdit>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QWindow>

namespace p1::ui {
namespace {
constexpr int S = kPanelShadow, kInset = 24, kWidth = 440;

QColor faded(QColor color, double alpha) { color.setAlphaF(alpha); return color; }

// 对话框打开时盖在主窗口上的暗色，随主窗口改变大小。
class Shade final : public QWidget {
public:
    explicit Shade(QWidget* window) : QWidget(window) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        window->installEventFilter(this);
        setGeometry(window->rect());
        raise();
        show();
    }

protected:
    bool eventFilter(QObject* window, QEvent* e) override {
        if (e->type() == QEvent::Resize) setGeometry(static_cast<QWidget*>(window)->rect());
        return false;
    }
    void paintEvent(QPaintEvent*) override { QPainter(this).fillRect(rect(), QColor(8, 18, 32, themeIsDark() ? 130 : 84)); }
};

class Emblem final : public QWidget {
public:
    Emblem(const QString& icon, bool danger) : icon_(icon), danger_(danger) { setFixedSize(46, 46); }

protected:
    void paintEvent(QPaintEvent*) override {
        const auto& c = themeColors();
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient fill(r.topLeft(), r.bottomRight());
        fill.setColorAt(0, danger_ ? faded(QColor(c.error), .16) : QColor(c.actionFrom));
        fill.setColorAt(1, danger_ ? faded(QColor(c.error), .3) : QColor(c.actionTo));
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawPath(shapePath(r, inside(kSheet, 14)));
        paintIcon(p, icon_, QRectF(r.center().x() - 12, r.center().y() - 12, 24, 24), QColor(danger_ ? c.error : c.onAction), 2);
    }

private:
    QString icon_;
    bool danger_;
};
}

Dialog::Dialog(const QString& icon, const QString& title, QWidget* parent, bool danger) : QDialog(parent), body_(new QVBoxLayout), buttons_(new QHBoxLayout), danger_(danger) {
    setWindowTitle(title);  // 供任务栏和读屏软件使用
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowModality(Qt::WindowModal);
    setFixedWidth(kWidth + 2 * S);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(S + kInset, S + kInset, S + kInset, S + kInset - 3);  // 按钮下方自带 3 的投影
    column->setSpacing(18);
    auto* head = new QHBoxLayout;
    head->setSpacing(14);
    head->addWidget(new Emblem(icon, danger), 0, Qt::AlignTop);
    auto* name = label(title, "sectionTitle");
    name->setObjectName("dialogTitle");
    head->addWidget(name, 1, Qt::AlignVCenter);
    column->addLayout(head);
    body_->setSpacing(10);
    column->addLayout(body_);
    buttons_->setSpacing(10);
    buttons_->addStretch();
    column->addLayout(buttons_);
}
QLabel* Dialog::addText(const QString& text, const char* role) {
    auto* result = label(text, role);
    body_->addWidget(result);
    text_.append(text);
    return result;
}
QPushButton* Dialog::addButton(const QString& text, const char* variant, DialogCode result) {
    auto* b = new ActionButton(text);
    b->setProperty("variant", variant);
    b->setMinimumWidth(96);
    b->setObjectName(result == Accepted ? "dialogAccept" : "dialogCancel");
    connect(b, &QPushButton::clicked, this, [this, result] { done(result); });
    buttons_->addWidget(b);
    return b;
}
void Dialog::setVisible(bool visible) {
    if (visible && !isVisible()) {
        // 文字会换行，高度要按固定的宽度计算。
        ensurePolished();
        layout()->activate();
        setFixedHeight(layout()->totalHeightForWidth(width()));
        if (parentWidget()) shade_ = new Shade(parentWidget()->window());
    } else if (!visible) {
        delete shade_;
        shade_ = nullptr;
    }
    QDialog::setVisible(visible);
}
void Dialog::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    const QRectF r = QRectF(rect()).adjusted(S, S, -S, -S);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    paintPanelShadow(p, r, kSheet, true);
    const auto path = shapePath(r, kSheet);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(c.raised));
    p.drawPath(path);
    // 上缘一段淡淡的渐变，说明是普通询问还是不能撤销的操作。
    const QColor tint(danger_ ? c.error : c.primary);
    QLinearGradient glow(r.topLeft(), QPointF(r.left(), r.top() + 110));
    glow.setColorAt(0, faded(tint, themeIsDark() ? .2 : .12));
    glow.setColorAt(1, faded(tint, 0));
    p.setBrush(glow);
    p.setPen(QPen(QColor(c.border), 1));
    p.drawPath(path);
}
void Dialog::mousePressEvent(QMouseEvent* e) {
    // 没有标题栏，按住空白处即可移动。
    if (e->button() == Qt::LeftButton && windowHandle()) windowHandle()->startSystemMove();
}

namespace {
Dialog* compose(QWidget* parent, const Question& q) {
    auto* dialog = new Dialog(q.icon, q.title, parent, q.danger);
    dialog->setObjectName(q.name);
    dialog->addText(q.text);
    if (!q.detail.isEmpty()) dialog->addText(q.detail, "secondary");
    QPushButton* first;
    if (q.action.isEmpty()) {
        first = dialog->addButton(QStringLiteral("知道了"), "primary", QDialog::Accepted);
    } else {
        auto* cancel = dialog->addButton(q.refuse, "", QDialog::Rejected);
        auto* action = dialog->addButton(q.action, q.danger ? "danger" : "primary", QDialog::Accepted);
        first = q.danger ? cancel : action;
    }
    first->setDefault(true);
    first->setFocus();
    return dialog;
}
}

Dialog* ask(QWidget* parent, const Question& question, std::function<void()> confirmed) {
    auto* dialog = compose(parent, question);
    if (confirmed) QObject::connect(dialog, &QDialog::accepted, parent, std::move(confirmed));
    dialog->open();
    return dialog;
}

bool confirm(QWidget* parent, const Question& question) {
    auto* dialog = compose(parent, question);
    dialog->setAttribute(Qt::WA_DeleteOnClose, false);
    const QPointer<Dialog> alive(dialog);  // 等待期间主窗口可能已关闭
    const bool yes = dialog->exec() == QDialog::Accepted;
    delete alive;
    return yes;
}

Dialog* askForText(QWidget* parent, const char* name, const QString& icon, const QString& title, const QString& text, const QString& value, std::function<void(const QString&)> done) {
    auto* dialog = new Dialog(icon, title, parent);
    dialog->setObjectName(name);
    dialog->addText(text, "secondary");
    auto* input = new QLineEdit(value);
    input->setObjectName("dialogInput");
    input->setAccessibleName(title);
    dialog->body()->addWidget(input);
    dialog->addButton(QStringLiteral("取消"), "", QDialog::Rejected);
    auto* save = dialog->addButton(QStringLiteral("保存"), "primary", QDialog::Accepted);
    save->setDefault(true);
    const auto check = [save, input] { save->setEnabled(!input->text().trimmed().isEmpty()); };
    QObject::connect(input, &QLineEdit::textChanged, save, check);
    check();
    QObject::connect(dialog, &QDialog::accepted, parent, [input, done = std::move(done)] { done(input->text().trimmed()); });
    dialog->open();
    input->selectAll();
    input->setFocus();
    return dialog;
}
}
