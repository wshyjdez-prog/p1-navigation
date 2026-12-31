#pragma once
// 项目自己的对话框。不用 QMessageBox 和 QInputDialog：它们带系统标题栏和系统图标，按钮是英文，与界面不一致。
// 选择文件仍用系统的文件对话框。
#include <QDialog>
#include <QVBoxLayout>

#include <functional>

class QLabel;

namespace p1::ui {
class Dialog : public QDialog {
public:
    // danger 用于不能撤销的操作，图标和上缘的渐变为红色。
    Dialog(const QString& icon, const QString& title, QWidget* parent, bool danger = false);
    // 标题与按钮之间的内容。
    QVBoxLayout* body() const { return body_; }
    QLabel* addText(const QString& text, const char* role = "body");
    // 从左到右排列；result 为关闭时的返回值。
    QPushButton* addButton(const QString& text, const char* variant, DialogCode result);
    // 全部说明文字，每段一行。
    QString text() const { return text_.join('\n'); }
    void setVisible(bool visible) override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    QVBoxLayout* body_;
    QHBoxLayout* buttons_;
    QWidget* shade_ = nullptr;
    QStringList text_;
    bool danger_;
};

struct Question {
    const char* name;         // objectName
    QString icon, title, text;
    QString detail = {};      // 小一号的补充说明，可以为空
    QString action = {};      // 执行按钮；为空时只有“知道了”
    QString refuse = QStringLiteral("取消");
    bool danger = false;      // 默认焦点放在“取消”上
};
// ask()、askForText() 打开后立即返回；对话框关闭时自动删除。
Dialog* ask(QWidget* parent, const Question& question, std::function<void()> confirmed = {});
// 等到用户回答才返回，用于后面的步骤取决于回答的情况。
bool confirm(QWidget* parent, const Question& question);
Dialog* askForText(QWidget* parent, const char* name, const QString& icon, const QString& title, const QString& label, const QString& value, std::function<void(const QString&)> done);
}
