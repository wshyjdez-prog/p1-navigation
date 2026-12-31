#include "app/MainWindow.h"
#include "app/ImportPage.h"
#include "ui/common/Components.h"
#include "ui/common/Dialogs.h"
#include "ui/common/NavBar.h"
#include "ui/common/Theme.h"
#include "ui/map/MapOverlays.h"
#include <QApplication>
#include <QCheckBox>
#include <QAbstractItemView>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QListWidget>
#include <QWindow>
#include <QtTest>

#include <cmath>

namespace {
double brightness(const QColor& c) {
    const auto part = [](double v) { return v<=.04045 ? v/12.92 : std::pow((v+.055)/1.055,2.4); };
    return .2126*part(c.redF())+.7152*part(c.greenF())+.0722*part(c.blueF());
}
double contrast(const QColor& a,const QColor& b) {
    const double x = brightness(a), y = brightness(b);
    return (std::max(x,y)+.05)/(std::min(x,y)+.05);
}
// 控件画在指定底色上的样子。
QImage painted(QWidget& widget,const QColor& ground) {
    QImage image(widget.size(),QImage::Format_RGB32);
    image.fill(ground);
    widget.render(&image,{},{},QWidget::DrawChildren);
    return image;
}
}

class UiTests : public QObject {
    Q_OBJECT
private slots:
    void init() {
        theme_ = new p1::ui::Theme(this);
        theme_->apply(*qApp);
        cache_ = new QTemporaryDir;
        // 每个用例独立的本地数据库：偏好（主题、路线模式）不在用例或多次运行之间残留。
        qputenv("P1_STORAGE_DATA_DIR", QDir(cache_->path()).filePath("storage").toUtf8());
        window_ = new p1::app::MainWindow(*theme_,nullptr,cache_->path());
        window_->show();
        QVERIFY(QTest::qWaitForWindowExposed(window_));
    }
    void cleanup() { delete window_; delete theme_; delete cache_; }

    void initialClientFitsAvailableScreen() {
        const auto available = window_->screen()->availableGeometry().size();
        // On undersized test displays the documented minimum remains authoritative.
        QVERIFY(window_->width() <= qMax(1024,available.width()));
        QVERIFY(window_->height() <= qMax(720,available.height()));
    }

    // 启动即地图；底部导航栏只有六个主要页面，工具类页面从“设置”进入并可返回。
    void bottomBarSwitchesPagesAndToolsReturnToSettings() {
        QCOMPARE(window_->currentPageId(),QString("map"));
        QVERIFY(!window_->findChild<QWidget*>("workspaceHeader")->isVisible());
        for (const char* id : {"map","favorites","history","online","offline","settings"}) {
            auto* button = window_->findChild<QPushButton*>(QString("nav_%1").arg(id));
            QVERIFY2(button && button->isVisible() && button->isEnabled(),id);
            QTest::mouseClick(button,Qt::LeftButton);
            QCOMPARE(window_->currentPageId(),QString(id));
            QVERIFY(button->isChecked());
            QVERIFY(!window_->findChild<QWidget*>("pageBack")->isVisible());
        }
        auto* tool = window_->findChild<QPushButton*>("nav_import");
        QVERIFY(tool && tool->isVisible());
        QTest::mouseClick(tool,Qt::LeftButton);
        QCOMPARE(window_->currentPageId(),QString("import"));
        QVERIFY(window_->findChild<QPushButton*>("nav_settings")->isChecked());
        auto* back = window_->findChild<QAbstractButton*>("pageBack");
        QVERIFY(back && back->isVisible());
        QTest::mouseClick(back,Qt::LeftButton);
        QCOMPARE(window_->currentPageId(),QString("settings"));
        QTest::keyClick(window_,Qt::Key_F,Qt::ControlModifier);
        QCOMPARE(window_->currentPageId(),QString("map"));
    }

    void themeAndNavigationPreserveForm() {
        QVERIFY(window_->setCurrentPage("components"));
        auto* input = window_->findChild<QLineEdit*>("demoName");
        input->setText("校园数据");
        auto* progress = window_->findChild<QSpinBox*>("demoProgressValue");
        progress->setValue(63);
        QTest::mouseClick(window_->findChild<QAbstractButton*>("themeButton"),Qt::LeftButton);
        QVERIFY(theme_->isDark());
        QVERIFY(window_->findChild<QPushButton*>("theme_night")->isChecked());
        QCOMPARE(window_->currentPageId(),QString("components"));
        QTest::mouseClick(window_->findChild<QPushButton*>("nav_settings"),Qt::LeftButton);
        QCOMPARE(window_->currentPageId(),QString("settings"));
        QTest::mouseClick(window_->findChild<QPushButton*>("theme_sakura"),Qt::LeftButton);
        QVERIFY(!theme_->isDark());
        QCOMPARE(theme_->current().id,QString("sakura"));
        // 日月按钮在最近用过的浅色和深色主题之间切换。
        auto* toggle = window_->findChild<QAbstractButton*>("themeButton");
        QTest::mouseClick(toggle,Qt::LeftButton);
        QCOMPARE(theme_->current().id,QString("night"));
        theme_->select("ink");
        QTest::mouseClick(toggle,Qt::LeftButton);
        QCOMPARE(theme_->current().id,QString("sakura"));
        QTest::mouseClick(toggle,Qt::LeftButton);
        QCOMPARE(theme_->current().id,QString("ink"));
        theme_->select("unknown");
        QCOMPARE(theme_->current().id,QString("ink"));
        QVERIFY(window_->setCurrentPage("components"));
        QCOMPARE(input->text(),QString("校园数据"));
        QCOMPARE(progress->value(),63);
        QCOMPARE(window_->findChild<QProgressBar*>("demoProgress")->value(),63);
        auto* unknown = window_->findChild<QCheckBox*>("demoIndeterminate");
        unknown->setChecked(true);
        QCOMPARE(window_->findChild<QProgressBar*>("demoProgress")->maximum(),0);
        unknown->setChecked(false);
        QCOMPARE(window_->findChild<QProgressBar*>("demoProgress")->value(),63);
    }

    // 每套主题的文字对比度至少 4.5:1，控件边界和焦点框至少 3:1（design.md 第 3 节）。
    void themesAreReadable() {
        QSet<QString> ids;
        for (const auto& info : p1::ui::themes()) {
            ids.insert(info.id);
            const auto& c = info.colors;
            const auto check = [&](const char* what,double least,const QStringList& inks,const QStringList& grounds) {
                for (const auto& ink : inks) for (const auto& ground : grounds) {
                    const double ratio = contrast(QColor(ink),QColor(ground));
                    QVERIFY2(ratio>=least,qPrintable(QString("%1 %2: %3 on %4 = %5").arg(info.id,what,ink,ground).arg(ratio)));
                }
            };
            const QStringList grounds{c.canvas,c.surface,c.raised,c.panel};
            check("text",4.5,{c.text,c.secondary,c.primary},grounds+QStringList{c.hover,c.selected});
            check("placeholder",4.5,{c.placeholder},{c.raised,c.panel});
            check("status",4.5,{c.info,c.success,c.warning,c.error},{c.canvas,c.surface,c.raised});
            for (const auto& [ink,ground] : {std::pair{c.info,c.infoBg},{c.success,c.successBg},{c.warning,c.warningBg},{c.error,c.errorBg},{c.onPrimary,c.primary}})
                check("badge",4.5,{ink},{ground});
            check("action",4.5,{c.onAction},{c.actionFrom,c.actionTo});
            check("chrome",4.5,{c.chromeText,c.chromeMuted,c.chromeAccent},{c.chromeFrom,c.chromeTo,c.chromeActive});
            check("edge",3,{c.control,c.focus},grounds);
        }
        QCOMPARE(ids.size(),p1::ui::themes().size());
    }

    void cornersAreContinuousAndConcentric() {
        using namespace p1::ui;
        QCOMPARE(inside(kSheet,12).radius,kSheet.radius-12);
        QCOMPARE(inside(kSheet,24).radius,10.);
        const auto worst = [](const QPainterPath& path) {  // 相邻两点之间方向变化的最大值，直角或折角会很大
            double most = 0, before = path.angleAtPercent(0);
            for (int i=1;i<=4000;++i) {
                const double now = path.angleAtPercent(path.percentAtLength(path.length()*std::min(i/4000.,.99999)));
                most = std::max(most,std::abs(std::remainder(now-before,360)));
                before = now;
            }
            return most;
        };
        for (const QSizeF size : {QSizeF(396,153),QSizeF(60,67),QSizeF(80,56),QSizeF(300,40),QSizeF(57,57)}) {
            const QRectF r(QPointF(3,5),size);
            for (const auto& shape : {kSheet,kBlock,kField,kPill}) {
                const auto path = shapePath(r,shape);
                const double radius = std::min(shape.radius,std::min(r.width(),r.height())/2);
                QVERIFY(r.adjusted(-.01,-.01,.01,.01).contains(path.boundingRect()));
                QVERIFY2(worst(path)<6,qPrintable(QString("%1x%2 r%3: %4").arg(r.width()).arg(r.height()).arg(radius).arg(worst(path))));
                // 四个角对称，角平分线上与普通圆角重合。
                const double cut = radius*(1-std::sqrt(.5));
                for (const QPointF way : {QPointF(1,1),QPointF(-1,1),QPointF(1,-1),QPointF(-1,-1)}) {
                    const QPointF corner(way.x()>0?r.left():r.right(),way.y()>0?r.top():r.bottom());
                    QVERIFY(path.contains(corner+way*(cut+.1)));
                    QVERIFY(!path.contains(corner+way*(cut-.1)));
                }
            }
        }
        // 放得下时，曲线从离角 1.6 倍半径处就开始，比普通圆角早。
        const auto panel = shapePath({0,0,396,153},kSheet);
        QCOMPARE(QPointF(panel.elementAt(0)),QPointF(396-1.6*kSheet.radius,0));
    }

    // 选中的页面由底边的灯向上照亮：下窄上宽，越往上越淡；光里的图标和文字仍然清楚。
    void navigationLightRisesFromTheEdge() {
        using namespace p1::ui;
        NavButton button("map",{});
        button.setCheckable(true);
        button.setChecked(true);
        button.resize(150,NavBar::kHeight);
        for (const auto& info : themes()) {
            theme_->select(info.id);
            const QColor ground(info.colors.chromeTo);
            const auto image = painted(button,ground);
            const auto lit = [&](int x,int y) { return brightness(image.pixelColor(x,y))-brightness(ground); };
            const auto width = [&](int y) {
                int count = 0;
                for (int x=0;x<image.width();++x) count += lit(x,y)>lit(image.width()/2,y)/2;
                return count;
            };
            QVERIFY2(width(4)>width(66)*1.4,qPrintable(info.id));
            QVERIFY2(lit(75,70)>3*lit(75,4)&&lit(75,4)>0,qPrintable(info.id));
            QVERIFY2(std::abs(lit(1,60))<.002,qPrintable(info.id));  // 光不铺满整个按钮
            // 图标占 57–82，取它两侧、文字所在的高度。
            for (int y=29;y<=49;++y) for (int x : {50,95}) {
                QVERIFY2(contrast(QColor(info.colors.chromeText),image.pixelColor(x,y))>=4.5,qPrintable(info.id));
                QVERIFY2(contrast(QColor(info.colors.chromeAccent),image.pixelColor(x,y))>=3,qPrintable(info.id));
            }
        }
    }

    // 渐变按钮：上下或左右的颜色不同，文字处的对比度至少 4.5:1。
    void gradientButtonsAreReadable() {
        using namespace p1::ui;
        ActionButton button;
        button.resize(160,44);
        for (const auto& info : themes()) {
            theme_->select(info.id);
            const auto& c = info.colors;
            for (const auto& [kind,ink] : {std::pair{"primary",c.onAction},{"",c.text},{"danger",c.error},{"chrome",c.chromeText}}) {
                button.setProperty("variant",kind);
                const auto image = painted(button,QColor(QString(kind)=="chrome" ? c.chromeTo : c.surface));
                QVERIFY2(image.pixelColor(20,8)!=image.pixelColor(140,34),qPrintable(info.id+kind));
                for (int y=12;y<=30;++y) for (int x=14;x<=146;x+=6)
                    QVERIFY2(contrast(QColor(ink),image.pixelColor(x,y))>=4.5,qPrintable(QString("%1 %2 %3,%4").arg(info.id,kind).arg(x).arg(y)));
            }
        }
    }

    // 弹窗都用项目自己的样式：没有系统标题栏，圆角以外透明，按钮是中文，危险操作默认停在“取消”。
    // 操作说明只在帮助里：每个快捷键都写到，页面上不出现。
    void helpHoldsTheInstructions() {
        for (const char* id : {"favorites","history","online","offline","import","settings","components"}) {
            QVERIFY(window_->setCurrentPage(id));
            for (auto* text : window_->findChildren<QLabel*>()) if (text->isVisible())
                for (const char* words : {"Ctrl+","保存在本机","数据位置","保存位置","还没有收藏","暂无历史","还没有下载"})
                    QVERIFY2(!text->text().contains(QString::fromUtf8(words)),qPrintable(QString("%1：%2").arg(id,text->text())));
        }
        auto* button = window_->findChild<QPushButton*>("helpButton");
        QVERIFY(button->isVisible());
        QTest::mouseClick(button,Qt::LeftButton);
        QPointer<QDialog> help = window_->findChild<QDialog*>("helpDialog");
        QVERIFY(help && help->isVisible());
        QStringList keys;
        for (auto* text : help->findChildren<QLabel*>()) {
            if (text->property("role").toString()=="keycap") keys.append(text->text());
            QVERIFY2(text->height()>=text->heightForWidth(text->width()),qPrintable(text->text()));
        }
        for (const auto* shortcut : window_->findChildren<QShortcut*>()) {
            if (shortcut->context()==Qt::WidgetShortcut) continue;
            const auto key = shortcut->key().toString().replace("Return","Enter");
            QVERIFY2(keys.contains(key),qPrintable(key));
        }
        QTest::keyClick(help,Qt::Key_Escape);
        QTRY_VERIFY(!help);
        QVERIFY(button->isVisible());
    }

    void dialogsAndPopupsFollowTheDesign() {
        using namespace p1::ui;
        int cleared = 0;
        const Question question{"probe","trash",QStringLiteral("清空历史"),QStringLiteral("清空全部 10 条路线历史？此操作不能撤销。"),{},QStringLiteral("清空"),QStringLiteral("取消"),true};
        QPointer<Dialog> dialog = ask(window_,question,[&]{++cleared;});
        QVERIFY(dialog->windowFlags() & Qt::FramelessWindowHint);
        auto* cancel = dialog->findChild<QPushButton*>("dialogCancel");
        auto* accept = dialog->findChild<QPushButton*>("dialogAccept");
        QVERIFY(cancel->isDefault() && !accept->isDefault());
        QCOMPARE(cancel->text(),QStringLiteral("取消"));
        const auto image = dialog->grab().toImage();
        for (const QPoint at : {QPoint(1,1),QPoint(image.width()-2,1),QPoint(1,image.height()-2),QPoint(image.width()-2,image.height()-2)}) QVERIFY(image.pixelColor(at).alpha()<40);
        for (auto* text : dialog->findChildren<QLabel*>()) QVERIFY2(text->height()>=text->heightForWidth(text->width()),qPrintable(text->text()));
        QTest::keyClick(dialog,Qt::Key_Return);
        QTRY_VERIFY(!dialog);
        QCOMPARE(cleared,0);
        dialog = ask(window_,question,[&]{++cleared;});
        dialog->findChild<QPushButton*>("dialogAccept")->click();
        QTRY_VERIFY(!dialog);
        QCOMPARE(cleared,1);

        QString name;
        dialog = askForText(window_,"probe","star",QStringLiteral("收藏地点"),QStringLiteral("名称"),QStringLiteral("  "),[&](const QString& text){name=text;});
        auto* input = dialog->findChild<QLineEdit*>("dialogInput");
        QVERIFY(!dialog->findChild<QPushButton*>("dialogAccept")->isEnabled());  // 名称不能为空
        input->setText(QStringLiteral(" 公司 "));
        QTest::keyClick(input,Qt::Key_Return);
        QTRY_VERIFY(!dialog);
        QCOMPARE(name,QStringLiteral("公司"));

        // Qt 自己弹出的菜单也自动套用。
        QLineEdit field;
        QPointer<QMenu> menu = field.createStandardContextMenu();
        menu->popup({40,40});
        QVERIFY(menu->testAttribute(Qt::WA_TranslucentBackground));
        QCOMPARE(menu->grab().toImage().pixelColor(0,0).alpha(),0);
        delete menu;
    }

    void comboListIsRoundAndCoversItsBox() {
        QWidget host;
        host.resize(600,500);
        QComboBox box(&host);
        box.addItems({"A","B","C"});
        box.setGeometry(60,200,240,42);
        theme_->select("sky");
        host.show();
        // 必须是菜单式弹出：改成列表式时，靠近屏幕底部松开鼠标会误选一项。
        QStyleOptionComboBox option;
        option.initFrom(&box);
        QVERIFY(box.style()->styleHint(QStyle::SH_ComboBox_Popup,&option,&box));
        box.showPopup();
        auto* list = box.view()->window();
        QTRY_VERIFY(list->isVisible());
        const auto image = list->grab().toImage();
        for (const QPoint at : {QPoint(0,0),QPoint(image.width()-1,0),QPoint(0,image.height()-1),QPoint(image.width()-1,image.height()-1)})
            QCOMPARE(image.pixelColor(at).alpha(),0);
        QCOMPARE(image.pixelColor(image.width()/2,image.height()-4),QColor(p1::ui::themeColors().raised));
        box.hidePopup();
    }

    void searchBoxFollowsTheThemeAndItsSize() {
        // 面板的底画好后会留着复用：换主题、获得焦点、改大小后都要重画。
        QWidget host;
        p1::ui::SearchBox box(&host);
        box.place({20,20,360,64});
        const auto at = [&](double x) { return box.grab().toImage().pixelColor(int(box.body().left()+x),box.height()/2); };
        const auto near = [](QColor a,const QString& name) {
            const QColor b(name);
            return std::abs(a.red()-b.red())<12&&std::abs(a.green()-b.green())<12&&std::abs(a.blue()-b.blue())<12;
        };
        for (const auto& info : p1::ui::themes()) {
            theme_->select(info.id);
            QFocusEvent in(QEvent::FocusIn), out(QEvent::FocusOut);
            QCoreApplication::sendEvent(box.input,&out);
            QVERIFY2(!near(at(0),info.colors.focus),qPrintable(info.id));
            QCoreApplication::sendEvent(box.input,&in);
            for (const auto& other : p1::ui::themes()) {
                theme_->select(other.id);
                QVERIFY2(near(at(0),other.colors.focus),qPrintable(info.id+"->"+other.id));
                QVERIFY2(near(at(5),other.colors.panel),qPrintable(info.id+"->"+other.id));
            }
        }
        box.place({20,20,420,64});
        QVERIFY(near(at(box.body().width()-1),p1::ui::themeColors().focus));
    }

    void submenusBelongToTheMenuAbove() {
        // Wayland 要求子菜单的窗口挂在上一级菜单上，否则可能错位或被提前关掉。
        window_->show();
        auto* layers = window_->findChild<QMenu*>("mapLayerMenu");
        auto* more = window_->findChild<QMenu*>("mapMainMenu");
        auto* themes = window_->findChild<QMenu*>("mapThemeMenu");
        auto* maps = window_->findChild<QMenu*>("mapDatasetsMenu");
        QVERIFY(layers && more && themes && maps);
        layers->popup({20,20});
        QCOMPARE(layers->windowHandle()->transientParent(),window_->windowHandle());
        more->popup({60,60});
        QCOMPARE(more->windowHandle()->transientParent(),layers->windowHandle());
        maps->popup({90,90});
        QCOMPARE(maps->windowHandle()->transientParent(),more->windowHandle());
        maps->close();
        themes->popup({90,90});
        QCOMPARE(themes->windowHandle()->transientParent(),more->windowHandle());
        for (auto* menu : {themes,more,layers}) menu->close();
        // “切换地图”也会从底栏单独弹出；在线地图和离线地图各有入口。
        maps->popup({20,20});
        QCOMPARE(maps->windowHandle()->transientParent(),window_->windowHandle());
        maps->close();
        // 弹出菜单不能让地图等控件变成独立的原生窗口：3D 用的 OpenGL 图层会因此变黑或停住。
        for (const auto* widget : window_->findChildren<QWidget*>())
            QVERIFY2(widget->isWindow() || !widget->testAttribute(Qt::WA_NativeWindow),qPrintable(widget->objectName()));
        for (const auto& [action,page] : {std::pair{"mapOnlinePage","online"},{"mapOfflinePage","offline"}}) {
            QVERIFY(window_->setCurrentPage("map"));
            maps->findChild<QAction*>(action)->trigger();
            QCOMPARE(window_->currentPageId(),QString(page));
        }
    }

    // 各种宽度下，导航栏的按钮互不重叠，当前地图的名称和“在线/离线”留有位置。
    void bottomBarFitsEveryWidth() {
        QVERIFY(window_->setCurrentPage("settings"));
        auto* place = window_->findChild<QPushButton*>("currentMap");
        for (int width : {1024,1100,1279,1280,1359,1360,1366,1440}) {
            window_->resize(width,720);
            QTRY_COMPARE(window_->width(),width);
            QCoreApplication::processEvents();
            int right = place->geometry().right();
            QVERIFY2(place->width()>=160,qPrintable(QString("%1: %2").arg(width).arg(place->width())));
            for (const char* id : {"map","favorites","history","online","offline","settings"}) {
                const auto* button = window_->findChild<QPushButton*>(QString("nav_%1").arg(id));
                QVERIFY2(button->x()>right && button->width()>=button->sizeHint().width(),qPrintable(QString("%1 %2").arg(width).arg(id)));
                right = button->geometry().right();
            }
            const auto* voice = window_->findChild<QPushButton*>("voiceAssistant");
            if (voice->isVisible()) { QVERIFY(voice->x()>right); right = voice->geometry().right(); }
            QVERIFY2(right<width,qPrintable(QString::number(width)));
        }
    }

    void disabledRoutesDoNotChangePage() {
        QVERIFY(window_->setCurrentPage("map"));
        QVERIFY(window_->setCurrentPage("algorithms"));
        QVERIFY(!window_->setCurrentPage("unknown"));
        QCOMPARE(window_->currentPageId(),QString("algorithms"));
        QVERIFY(window_->findChild<QPushButton*>("nav_map")->isEnabled());
        QVERIFY(window_->findChild<QPushButton*>("nav_algorithms")->isEnabled());
        QVERIFY(!window_->findChild<QPushButton*>("startImportButton")->isEnabled());
    }

    void mapPagePublishesAsynchronousFrame() {
        QVERIFY(window_->setCurrentPage("map"));
        auto* canvas = window_->findChild<QWidget*>("mapRenderCanvas");
        QVERIFY(canvas);
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("hasFrame").toBool(), 5000);
        QVERIFY(!window_->findChild<QLabel*>("mapRenderStats"));
        // 地图页没有页头；“只显示地图”连底部导航栏和浮动面板一起收起。
        auto* bar = window_->findChild<QWidget*>("navigationBar");
        QVERIFY(bar);
        QVERIFY(!window_->property("mapOnly").toBool());
        QVERIFY(!window_->findChild<QWidget*>("workspaceHeader")->isVisible());
        QVERIFY(bar->isVisible());
        window_->toggleMapOnly();
        QVERIFY(window_->property("mapOnly").toBool());
        QVERIFY(!bar->isVisible());
        QVERIFY(!window_->findChild<QWidget*>("brandChip")->isVisible());
        window_->toggleMapOnly();
        QVERIFY(!window_->property("mapOnly").toBool());
        QVERIFY(bar->isVisible());
        const QString captures = qEnvironmentVariable("P1_UI_CAPTURE_DIR");
        if (!captures.isEmpty()) {
            QVERIFY(QDir().mkpath(captures));
            QVERIFY(window_->grab().save(QDir(captures).filePath("map-light.png")));
            theme_->setDark(true);
            QVERIFY(window_->grab().save(QDir(captures).filePath("map-dark.png")));
        }
    }

    void selectedFileSurvivesThemeAndInvalidSelection() {
        QTemporaryFile file(QDir::tempPath()+"/p1-selected-XXXXXX.osm");
        QVERIFY(file.open()); file.write("unparsed fixture"); file.flush();
        auto* landing = window_->findChild<p1::app::ImportPage*>();
        QVERIFY(landing);
        landing->selectFile(file.fileName());
        QCOMPARE(landing->selectedFile(),file.fileName());
        QVERIFY(window_->findChild<QPushButton*>("startImportButton")->isEnabled());
        theme_->setDark(true);
        window_->setCurrentPage("settings"); window_->setCurrentPage("import");
        QCOMPARE(landing->selectedFile(),file.fileName());
        landing->selectFile(file.fileName()+".missing");
        QCOMPARE(landing->selectedFile(),file.fileName());
        QVERIFY(!window_->findChild<QPushButton*>("startImportButton")->isEnabled());
    }

    void pageReplacementTransfersOwnership() {
        auto* stack = window_->findChild<QStackedWidget*>("pageStack");
        QVERIFY(window_->setCurrentPage("import"));
        QPointer<QWidget> oldPage = stack->currentWidget();
        auto* replacement = new QWidget;
        QVERIFY(window_->registerPage("import","已接入页面","测试模块替换",replacement));
        QCOMPARE(stack->currentWidget(),replacement);
        // 启动即创建：导入、地图、收藏、历史、在线地图、离线地图、设置（+ 语音）；算法与组件预览首次打开时才创建。
#ifdef P1_VOICE_AVAILABLE
        QCOMPARE(stack->count(),8);
#else
        QCOMPARE(stack->count(),7);
#endif
        QVERIFY(!window_->findChild<QWidget*>("algorithmsPage"));
        QVERIFY(window_->setCurrentPage("algorithms"));
        QVERIFY(window_->findChild<QWidget*>("algorithmsPage"));
        QVERIFY(window_->setCurrentPage("import"));
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(oldPage.isNull());
        QVERIFY(window_->registerPage("map","地图模块","测试注册",new QWidget));
        QVERIFY(window_->findChild<QPushButton*>("nav_map")->isEnabled());
        QVERIFY(window_->setCurrentPage("map"));
        QWidget rejected;
        QVERIFY(!window_->registerPage("unknown","","",&rejected));
        QVERIFY(!window_->registerPage("import","","",nullptr));
    }

    void modulePagesRetainStateAcrossNavigationAndReplacement() {
        auto* algorithms = new QLineEdit;
        algorithms->setText("待提交的起终点输入");
        QVERIFY(window_->setCurrentPage("import"));
        QVERIFY(window_->registerPage("algorithms","算法实验","测试工厂页面",algorithms));
        QCOMPARE(window_->currentPageId(),QString("import"));
        QVERIFY(window_->setCurrentPage("algorithms"));
        QPointer<QWidget> oldMap = new QWidget;
        QVERIFY(window_->registerPage("map","地图导航","测试工厂页面",oldMap));
        QVERIFY(window_->setCurrentPage("map"));
        theme_->setDark(true);
        QVERIFY(window_->setCurrentPage("algorithms"));
        QCOMPARE(algorithms->text(),QString("待提交的起终点输入"));
        auto* newMap = new QWidget;
        QVERIFY(window_->registerPage("map","新地图","替换后台页面",newMap));
        QCOMPARE(window_->currentPageId(),QString("algorithms"));
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(oldMap.isNull());
        QVERIFY(window_->setCurrentPage("map"));
        QCOMPARE(window_->findChild<QStackedWidget*>("pageStack")->currentWidget(),newMap);
    }

    void registrationRejectsSharedPagesAndOwnershipCycles() {
        auto* stack = window_->findChild<QStackedWidget*>("pageStack");
        QVERIFY(window_->setCurrentPage("import"));
        auto* importPage = stack->currentWidget();
        const int count = stack->count();
        QVERIFY(!window_->registerPage("map","错误复用","",importPage));
        QVERIFY(!window_->registerPage("import","错误容器","",stack));
        QVERIFY(!window_->registerPage("import","错误窗口","",window_));
        auto* child = new QWidget(importPage);
        QVERIFY(!window_->registerPage("map","错误子页","",child));
        QVERIFY(!window_->registerPage("import","错误子页","",child));
        QCOMPARE(child->parentWidget(),importPage);
        QCOMPARE(stack->count(),count);
        QCOMPARE(stack->currentWidget(),importPage);
        QVERIFY(window_->findChild<QPushButton*>("nav_map")->isEnabled());
    }

    void samePageRegistrationRefreshesMetadataWithoutDeletingPage() {
        auto* stack = window_->findChild<QStackedWidget*>("pageStack");
        QVERIFY(window_->setCurrentPage("import"));
        QPointer<QWidget> page = stack->currentWidget();
        const int count = stack->count();
        QVERIFY(window_->registerPage("import","更新后的标题","更新后的说明",page));
        QCOMPARE(window_->findChild<QLabel*>("pageTitle")->text(),QString("更新后的标题"));
        QVERIFY(window_->findChild<QPushButton*>("nav_import")->isEnabled());
        QCOMPARE(stack->count(),count);
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QVERIFY(page);
        QCOMPARE(stack->currentWidget(),page.data());
    }

    void compactLayoutAndKeyboardDialog() {
        QVERIFY(window_->setCurrentPage("import"));
        window_->resize(1024,720);
        QTRY_VERIFY(window_->isCompact());
        QCOMPARE(window_->size(),QSize(1024,720));
        auto* choose = window_->findChild<QPushButton*>("chooseFileButton");
        QVERIFY(choose->isVisible());
        const QRect viewport(QPoint(0,0),window_->size());
        QVERIFY(viewport.contains(QRect(choose->mapTo(window_,QPoint(0,0)),choose->size())));
        // 最小窗口下底部导航栏仍完整显示，文字不收起。
        for (const char* id : {"map","favorites","history","online","offline","settings"}) {
            auto* button = window_->findChild<QPushButton*>(QString("nav_%1").arg(id));
            QVERIFY(!button->text().isEmpty());
            QVERIFY2(viewport.contains(QRect(button->mapTo(window_,QPoint(0,0)),button->size())),id);
        }
        QCOMPARE(window_->findChild<QPushButton*>("nav_import")->accessibleName(),QString("数据导入"));
        window_->setCurrentPage("components");
        QTest::mouseClick(window_->findChild<QPushButton*>("demoDialogButton"),Qt::LeftButton);
        auto* dialog = window_->findChild<QDialog*>("demoDialog");
        QVERIFY(dialog); QVERIFY(dialog->isVisible());
        QTest::keyClick(dialog,Qt::Key_Escape);
        QTRY_VERIFY(window_->findChild<QDialog*>("demoDialog")==nullptr);
        window_->resize(1440,900);
        QTRY_VERIFY(!window_->isCompact());
        QCOMPARE(window_->findChild<QPushButton*>("nav_import")->text(),QString("数据导入"));
    }
    void importPersistsAndCatalogReloads() {
        QTemporaryFile file(QDir::tempPath()+"/p1-ui-XXXXXX.osm");
        QVERIFY(file.open());
        file.write("<osm version=\"0.6\"><node id=\"1\" lat=\"30.5\" lon=\"114.3\"/></osm>"); file.flush();
        auto* page=window_->findChild<p1::app::ImportPage*>(); QVERIFY(page);
        QSignalSpy done(page,&p1::app::ImportPage::importFinished);
        page->selectFile(file.fileName()); page->startImport();
        QVERIFY(page->isImporting());
        theme_->setDark(true); QVERIFY(window_->setCurrentPage("settings"));
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        const auto result=qvariant_cast<p1::app::ImportResult>(done.at(0).at(0));
        QVERIFY2(result.ok,qPrintable(result.error)); QVERIFY(QFile::exists(result.cachePath));
        QVERIFY(!page->isImporting());
        p1::app::ImportPage reopened(*theme_,nullptr,cache_->path());
        auto* list=reopened.findChild<QListWidget*>("importedDatasets");
        QTRY_VERIFY_WITH_TIMEOUT(list->count()==1 && list->item(0)->text().contains(QFileInfo(file.fileName()).fileName()),10000);
    }
private:
    QTemporaryDir* cache_ = nullptr;
    p1::ui::Theme* theme_ = nullptr;
    p1::app::MainWindow* window_ = nullptr;
};
QTEST_MAIN(UiTests)
#include "UiTests.moc"
