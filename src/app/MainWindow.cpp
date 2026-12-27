#include "app/MainWindow.h"
#include "app/ImportFactory.h"
#include "app/ImportPage.h"
#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "app/user/OfflinePage.h"
#include "app/user/UserDataService.h"
#include "app/user/UserPage.h"
#include "contracts/ImportedDataset.h"
#include "remote/RemoteMap.h"
#ifdef P1_VOICE_AVAILABLE
#include "app/voice/DriveNavigationController.h"
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoicePage.h"
#include "app/voice/VoiceService.h"
#endif
#include "ui/common/Components.h"
#include "ui/common/NavBar.h"
#include "ui/common/ThemePicker.h"
#include "ui/map/MapOverlays.h"
#include "ui/map/MapPage.h"
#include "ui/map/SimulatedDrive.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <utility>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QLine>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalBlocker>
#include <QScopeGuard>
#include <QScreen>
#include <QSpinBox>
#include <QStackedWidget>
#include <QThread>
#include <QTimer>
#include <QtConcurrent/QtConcurrent>

namespace p1::app {
using namespace ui;
void restoreTheme(Theme& theme, const UserDataService& saved) {
    const auto name=[&](const char* key,bool dark){return saved.preference(UserDataService::kScopeApp,key,theme.lastUsed(dark).id);};
    theme.restore(name(UserDataService::kThemeLightName,false),name(UserDataService::kThemeDarkName,true),
                  saved.boolPreference(UserDataService::kScopeApp,UserDataService::kThemeDark,theme.isDark()));
}

MainWindow::MainWindow(Theme& theme, QWidget* parent, const QString& importCacheDirectory, UserDataService* userData)
    : QMainWindow(parent), theme_(theme), userData_(userData ? userData : new UserDataService({}, this)) {
    // 构造分段计时（--startup-report 输出 windowTrace，用于定位启动耗时；开销为几次时钟读取）。
    QElapsedTimer clock; clock.start(); double last=0;
    auto trace=[this,&clock,&last](const char* phase){const double now=clock.nsecsElapsed()/1e6;constructionTrace_.append({QString::fromLatin1(phase),now-last});last=now;};
    // 偏好在建页面前应用，避免先按默认主题绘制再切换（main.cpp 已在建窗前应用时这里是空操作）。
    restoreTheme(theme_,*userData_);
    setWindowTitle("P1 导航 · Linux");
    setObjectName("p1MainWindow");
    setMinimumSize(1024,720);
    const auto* screen = QGuiApplication::primaryScreen();
    resize(screen ? QSize(1440,900).boundedTo(screen->availableGeometry().size())
                  : QSize(1440,900));
    auto* canvas = new QWidget;
    canvas->setObjectName("canvas");
    setCentralWidget(canvas);
    auto* shell = new QVBoxLayout(canvas);
    shell->setContentsMargins(0,0,0,0); shell->setSpacing(0);
    auto* workspace = new QWidget;
    content_ = new QVBoxLayout(workspace);
    content_->setSpacing(18);
    header_=new QWidget;header_->setObjectName("workspaceHeader");
    auto* header = new QHBoxLayout(header_);header->setContentsMargins(0,0,0,0);header->setSpacing(12);
    back_ = new IconButton("back",QStringLiteral("返回设置"),IconButton::Tone::Panel);
    back_->setObjectName("pageBack");
    connect(back_,&QPushButton::clicked,this,[this]{setCurrentPage("settings");});
    header->addWidget(back_);
    auto* headings = new QVBoxLayout;
    headings->setSpacing(4);
    title_ = label({},"pageTitle"); title_->setObjectName("pageTitle");
    description_ = label({},"secondary");
    headings->addWidget(title_); headings->addWidget(description_);
    header->addLayout(headings,1);
    themeButton_ = new IconButton("moon",QStringLiteral("切换浅色或深色主题"),IconButton::Tone::Panel);
    themeButton_->setObjectName("themeButton");
    themeButton_->setCheckable(true);
    header->addWidget(themeButton_);
    connect(themeButton_, &QPushButton::clicked, &theme_, &Theme::setDark);
    content_->addWidget(header_);
    pages_ = new QStackedWidget;
    pages_->setObjectName("pageStack");
    content_->addWidget(pages_,1);
    shell->addWidget(workspace,1);
    bar_ = new NavBar;
    shell->addWidget(bar_);
    addNavigation("map","地图","map",true,true);
    addNavigation("favorites","收藏","star",false,true);
    addNavigation("history","历史","history",false,true);
    addNavigation("offline","离线地图","download",false,true);
    addNavigation("settings","设置","sliders",true,true);
    addNavigation("import","数据导入","upload",true,false);
#ifdef P1_VOICE_AVAILABLE
    addNavigation("voice","语音设置","mic",true,false);
#else
    addNavigation("voice","语音设置","mic",false,false);
#endif
    addNavigation("algorithms","算法实验","code",false,false);
    addNavigation("components","组件预览","grid",true,false);
    connect(bar_->place(),&QPushButton::clicked,this,[this]{
        setCurrentPage("map");
        QMetaObject::invokeMethod(map_,"popupDatasets",Q_ARG(QPoint,bar_->place()->mapToGlobal(QPoint(12,-6))));});
    connect(bar_->assistant(),&QPushButton::clicked,this,[this]{setCurrentPage("map");toggleMapVoiceControl();refreshNavigation();});
#ifndef P1_VOICE_AVAILABLE
    bar_->assistant()->hide();
#endif
    toast_ = new Toast(canvas);
    toast_->setObjectName("workspaceToast");
    toast_->setAttribute(Qt::WA_TransparentForMouseEvents);
    toast_->hide();
    notice_ = toast_->label();
    notice_->setObjectName("workspaceNotice");
    canvas->installEventFilter(this);

    trace("shell");
    registerPage(ImportFactory::pageId(),ImportFactory::pageTitle(),ImportFactory::pageDescription(),ImportFactory::createImportPage(theme,nullptr,importCacheDirectory));
    trace("importPage");
    auto* workflow = new NavigationWorkflow(this);
    workflow->setObjectName("navigationWorkflow");
    workflow_ = workflow;
    // 默认路线模式（偏好，地图菜单改动后随时保存）；在地图页创建前设置，菜单勾选与之一致。
    workflow->setRouteMode(routeModeFromKey(userData_->preference(UserDataService::kScopeNavigation, UserDataService::kRouteMode)));
    workflow->setRouteAlgorithm(routeAlgorithmFromKey(userData_->preference(UserDataService::kScopeNavigation, UserDataService::kRouteAlgorithm)));
    connect(workflow,&NavigationWorkflow::mapPickRequested,this,[this]{setCurrentPage("map");});
    trace("workflow");
    auto* map=createMapPage(theme,workflow,importCacheDirectory);
    registerPage("map","地图","搜索目的地、规划路线并导航。",map);
    connect(map,SIGNAL(pageRequested(QString)),this,SLOT(openPage(QString)));
    trace("mapPage");
    connect(map,SIGNAL(toggleMapOnlyRequested()),this,SLOT(toggleMapOnly()));
    map_ = map;
    // GPU 渲染开关：只有用户切换过才保存；换到没有 GPU 的设备时偏好保留但不生效。
    if(userData_->preference(UserDataService::kScopeNavigation,UserDataService::kMapGpu)==QLatin1String("0"))
        QMetaObject::invokeMethod(map,"setGpuRendering",Q_ARG(bool,false));
    connect(map,SIGNAL(gpuRenderingChanged(bool)),this,SLOT(saveMapGpu(bool)));
    connect(map,SIGNAL(framePublished()),this,SIGNAL(mapFramePublished()));
    connect(map,SIGNAL(navigatingChanged(bool)),this,SLOT(mapNavigatingChanged(bool)));
    connect(map,SIGNAL(endpointNamed(bool,QPointF,QString)),this,SLOT(mapEndpointNamed(bool,QPointF,QString)));
    wireUserSystem(map);
#ifdef P1_VOICE_AVAILABLE
    // 1 号：LinuxVoiceAdapter。语音服务按需启动；4 号导航控制器就绪后经 bridge->attach() 接入引导与语音控制。
    auto* voice = new VoiceService(this);
    voice->setObjectName("voiceService");
    auto* voiceBridge = new VoiceNavigationBridge(voice, this);
    voiceBridge->setObjectName("voiceNavigationBridge");
    registerPage("voice","语音设置","本地离线中文播报与语音指令，回调经 FFI 返回导航核心。",createVoicePage(theme,voice,voiceBridge));
    // 语音服务已启用时播报规划结果（不因规划而强制加载语音模型）。
    connect(workflow,&NavigationWorkflow::completed,voiceBridge,[voice,voiceBridge](const QString& kind,bool ok){
        if(kind==QStringLiteral("路线规划") && voice->running())
            voiceBridge->announce(ok?QStringLiteral("路线规划完成"):QStringLiteral("路线规划失败，请调整起终点"),false);
    });
    // 地图页模拟导航的引导播报（转弯前后、限速、即将到达/到达、偏航重算）。
    if(auto* drive=map->findChild<ui::SimulatedDrive*>("simulatedDrive")) {
        connect(drive,&ui::SimulatedDrive::announcement,voiceBridge,[voiceBridge](const QString& text,bool urgent){voiceBridge->announce(text,urgent);});
        // 第 4 次作业：语音控制作用于地图页正在进行的导航（暂停/继续/停止/还有多远）。
        auto* controller=new DriveNavigationController(drive,this);
        controller->setObjectName("driveNavigationController");
        voiceBridge->attach(controller);
    }
    voiceBridge_=voiceBridge;
    connectVoiceCommands();
    connect(map,SIGNAL(myLocationFound(QPointF,bool,bool)),this,SLOT(voiceLocationFound(QPointF,bool,bool)));
    connect(map,SIGNAL(myLocationFailed(QString)),this,SLOT(voiceLocationFailed(QString)));
    // 地图页语音按钮：点一下开始聆听，再点结束；首次使用征得麦克风同意（与语音助手页共用）。
    // 识别结果经 VoiceService::listenResult → 桥接解析指令，与语音助手页走同一路径。
    QMetaObject::invokeMethod(map,"setVoiceControlAvailable",Q_ARG(bool,true),Q_ARG(QString,QString()));
    auto mapVoiceStatus=[map](const QString& text){QMetaObject::invokeMethod(map,"showVoiceStatus",Q_ARG(QString,text));};
    connect(map,SIGNAL(voiceControlRequested()),this,SLOT(toggleMapVoiceControl()));
    connect(voice,&VoiceService::listeningChanged,map,[this,map](bool on){QMetaObject::invokeMethod(map,"setVoiceListening",Q_ARG(bool,on));bar_->assistant()->setChecked(on);});
    connect(voice,&VoiceService::listenStarted,map,[mapVoiceStatus]{mapVoiceStatus(QStringLiteral("正在聆听…请说出指令，如“开始导航”“导航到公司”"));});
    connect(voice,&VoiceService::listenPartial,map,[mapVoiceStatus](std::uint64_t,const QString& t){mapVoiceStatus(QStringLiteral("听到：%1 …").arg(t));});
    connect(voiceBridge,&VoiceNavigationBridge::commandRecognized,map,[mapVoiceStatus](const VoiceCommand& c){
        if(c.kind==VoiceCommandKind::None) return;  // 由应用层回答，见 MainWindowVoice.cpp
        QString name=voiceCommandName(c.kind);
        if(!c.argument.isEmpty()) name+=QStringLiteral("：")+c.argument;
        mapVoiceStatus(QStringLiteral("语音指令：%1（“%2”）").arg(name,c.heard));
    });
    // 只显示由地图按钮发起的那次 listen 的错误（无语音、超时、麦克风不可用等），播报错误不在此提示。
    connect(voice,&VoiceService::errorOccurred,map,[this,mapVoiceStatus](std::uint64_t id,int,const QString& message){
        if(id!=0&&id==mapListenId_) mapVoiceStatus(QStringLiteral("语音输入：")+message);});
    connect(voiceBridge,&VoiceNavigationBridge::zoomRequested,this,[this,map](bool in){
        setCurrentPage("map");QMetaObject::invokeMethod(map,in?"zoomIn":"zoomOut");});
    // 语音“打开/关闭语音播报”与地图页“播报”按钮、偏好三者一致。
    auto* navVoice=map->findChild<QPushButton*>("navigationVoice");
    const bool guidance=userData_->boolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,true);
    voiceBridge->setGuidanceEnabled(guidance);
    if(navVoice) navVoice->setChecked(guidance);
    connect(voiceBridge,&VoiceNavigationBridge::commandRecognized,this,[navVoice](const VoiceCommand& c){
        if(c.kind!=VoiceCommandKind::VoiceGuidanceOn&&c.kind!=VoiceCommandKind::VoiceGuidanceOff) return;
        const bool on=c.kind==VoiceCommandKind::VoiceGuidanceOn;
        if(navVoice) navVoice->setChecked(on);  // 按钮的 toggled 更新播报开关并保存偏好
    });
    if(navVoice) connect(navVoice,&QPushButton::toggled,this,[this,voiceBridge](bool on){
        voiceBridge->setGuidanceEnabled(on);
        userData_->setBoolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,on);
    });
#endif
    trace("voice");
    // 启动优化（第 4 次作业）：算法页构造约 13 ms 且会在后台扫描全部导入缓存，改为首次打开时创建。
    registerLazyPage("algorithms","算法实验","真实路网上的 A* 路径规划与 FMM/HMM 轨迹匹配。",
                     [this,workflow,importCacheDirectory]{return createAlgorithmsPage(theme_,workflow,importCacheDirectory);});
    trace("algorithmsLazy");
    connect(qobject_cast<ImportPage*>(registry_["import"].widget), &ImportPage::importFinished, this,
        [this](const ImportResult& result) { if(result.ok) openDataset(result,{},{},true); });
    connectDatasetRemoval();
    favorites_ = new FavoritesPage(theme,userData_);
    registerPage("favorites","收藏","常去的地点。选中后可以直接导航，也可以设为起点。",favorites_);
    connect(favorites_,&FavoritesPage::navigateToRequested,this,[this](QPointF geo,const QString& name){navigateTo(geo,name);});
    connect(favorites_,&FavoritesPage::setStartRequested,this,[this](QPointF geo,const QString& name){
        workflow_->setEndpoint(true,geo);nameEndpoint(true,geo,name);setCurrentPage("map");
        notify(QStringLiteral("起点：%1").arg(name));});
    connect(map,SIGNAL(favoriteRequested(QPointF,QString)),favorites_,SLOT(requestAddFavorite(QPointF,QString)));
    auto shareFavorites=[this]{
        QVariantList places;for(const auto& f:userData_->favorites()) places.append(QPointF(f.lon,f.lat));
        QMetaObject::invokeMethod(map_,"setFavorites",Q_ARG(QVariantList,places));};
    connect(userData_,&UserDataService::favoritesChanged,this,shareFavorites);shareFavorites();
    auto* history = new HistoryPage(theme,userData_);
    registerPage("history","历史","规划过的路线。选中后可以按原来的起终点再次导航。",history);
    connect(history,&HistoryPage::routeAgainRequested,this,[this](QPointF start,QPointF end,const QString& startName,const QString& endName){
        navigateTo(end,endName,start,startName);});
    trace("userPage");
    auto* offlinePage=new OfflinePage(theme,userData_->available()?userData_->adapter():nullptr);
    registerPage("offline","离线地图","从地图服务器下载和更新地图；下载后不联网也能看图、搜索、规划和导航。",offlinePage);
    connectOfflineMaps(offlinePage);
    trace("offlinePage");
    registerLazyPage("components","组件预览","检查公共控件与交互状态。此页为独立演示，不导入业务数据。",[this]{return makeGallery();});
    registerPage("settings","设置",userData_->available()?"偏好保存在本机，重启后保留。":"本地数据不可用，偏好仅在本次会话中保留。",makeSettings());
    trace("galleryAndSettings");
    connect(&theme_, &Theme::changed, this, &MainWindow::refreshNavigation);
    auto* help = new QShortcut(QKeySequence::HelpContents,this);
    connect(help,&QShortcut::activated,this,&MainWindow::showHelp);
    auto* importShortcut = new QShortcut(QKeySequence("Ctrl+1"),this);
    connect(importShortcut,&QShortcut::activated,this,[this]{setCurrentPage("import");});
    auto* settingsShortcut = new QShortcut(QKeySequence("Ctrl+,"),this);
    connect(settingsShortcut,&QShortcut::activated,this,[this]{setCurrentPage("settings");});
    auto* mapShortcut=new QShortcut(QKeySequence("Ctrl+M"),this);
    connect(mapShortcut,&QShortcut::activated,this,&MainWindow::toggleMapOnly);
    auto* searchShortcut=new QShortcut(QKeySequence::Find,this);
    connect(searchShortcut,&QShortcut::activated,this,[this]{setCurrentPage("map");QMetaObject::invokeMethod(map_,"focusSearch");});
    setCurrentPage("map");
    refreshNavigation();
    trace("finish");
}

// 先停止导航，再由 Qt 逐个析构子对象。否则地图页析构时才停止，changed 信号会进入 wireUserSystem 的
// 槽函数，而收藏页或本窗口自建的 UserDataService 可能已经析构（顺序取决于当前页）。
MainWindow::~MainWindow() {
    workflow_->stopNavigation();
}

QPushButton* MainWindow::addNavigation(const QString& id, const QString& text, const QString& icon, bool enabled, bool primary) {
    QPushButton* result;
    if (primary) {
        auto* entry = new NavButton(icon,text);
        bar_->add(entry); primary_.append(id); result = entry;
    } else {
        auto* entry = new ActionButton(text,this);  // makeSettings() 放进“数据与工具”
        entry->setIconName(icon); entry->hide(); result = entry;
    }
    result->setObjectName("nav_" + id);
    result->setAccessibleName(text);
    result->setCheckable(true); result->setEnabled(enabled);
    result->setToolTip(enabled ? QString() : text + "：本次构建未包含");
    connect(result,&QPushButton::clicked,this,[this,id]{setCurrentPage(id);});
    buttons_.insert(id,result);
    return result;
}

bool MainWindow::registerPage(const QString& id, const QString& title, const QString& description, QWidget* page) {
    if (QThread::currentThread() != thread() || !page || !buttons_.contains(id)) return false;
    // Reject reparenting cycles and sharing a page between two navigation entries.
    // A failed registration must not remove the old page or take caller ownership.
    if (page->thread() != thread() || page == pages_ || page->isAncestorOf(pages_)) return false;
    for (auto it = registry_.cbegin(); it != registry_.cend(); ++it) {
        if (it.key() != id && (it->widget == page || it->widget->isAncestorOf(page))) return false;
    }
    if (registry_.contains(id)) {
        auto* previous = registry_[id].widget;
        if (previous != page) {
            // A child of the page being replaced would otherwise die with its parent.
            if (previous->isAncestorOf(page)) return false;
            pages_->removeWidget(previous);
            previous->deleteLater();
        }
    }
    if (pages_->indexOf(page) < 0) pages_->addWidget(page);
    registry_.insert(id,Page{title,description,page});
    if (id == "map") map_ = page;  // 旧页面随后销毁，不能再向它发消息
    lazy_.remove(id);  // 外部注册取代尚未创建的延迟页面
    buttons_[id]->setEnabled(true);
    buttons_[id]->setToolTip({});
    if (currentId_ == id) setCurrentPage(id);
    return true;
}

bool MainWindow::registerLazyPage(const QString& id, const QString& title, const QString& description,
                                  std::function<QWidget*()> factory) {
    if (QThread::currentThread() != thread() || !factory || !buttons_.contains(id) || registry_.contains(id)) return false;
    lazy_.insert(id, LazyPage{title, description, std::move(factory)});
    buttons_[id]->setEnabled(true);
    buttons_[id]->setToolTip({});
    return true;
}

bool MainWindow::setCurrentPage(const QString& id) {
    if (!registry_.contains(id) && lazy_.contains(id)) {
        const LazyPage lazy = lazy_.take(id);
        if (!registerPage(id, lazy.title, lazy.description, lazy.factory())) return false;
    }
    const auto found = registry_.constFind(id);
    if (found == registry_.cend()) return false;
    currentId_ = id;
    pages_->setCurrentWidget(found->widget);
    if (id == "map") found->widget->setFocus();  // 方向键、加减号直接操作地图
    title_->setText(found->title); description_->setText(found->description);
    // 从设置进入的页面仍属于“设置”，页面上有返回按钮。
    const QString entry = primary_.contains(id) ? id : QStringLiteral("settings");
    for (auto it=buttons_.begin();it!=buttons_.end();++it) it.value()->setChecked(it.key()==entry);
    back_->setVisible(entry != id);
    applyMapLayout();
    return true;
}

void MainWindow::saveMapGpu(bool on) {
    userData_->setPreference(UserDataService::kScopeNavigation,UserDataService::kMapGpu,on?QStringLiteral("1"):QStringLiteral("0"));
}

void MainWindow::toggleMapOnly() {
    if(currentId_!="map") return;
    mapOnly_=!mapOnly_;applyMapLayout();
}
void MainWindow::applyMapLayout() {
    const bool onMap=currentId_=="map",bare=onMap&&mapOnly_;
    setProperty("mapOnly",bare);
    header_->setVisible(!onMap);
    bar_->setVisible(!bare&&!(onMap&&navigating_));
    const int margin=onMap?0:(compact_?16:27);
    content_->setContentsMargins(margin,margin?margin-6:0,margin,margin);
    if(map_) QMetaObject::invokeMethod(map_,"setBare",Q_ARG(bool,bare));
    placeNotice();
}

void MainWindow::mapNavigatingChanged(bool navigating) {
    navigating_=navigating;applyMapLayout();
}

void MainWindow::mapEndpointNamed(bool start,QPointF geo,const QString& name) {
    (start?startName_:endName_)=std::make_pair(geo,name);
}

void MainWindow::nameEndpoint(bool start,QPointF geo,const QString& name) {
    mapEndpointNamed(start,geo,name);
    QMetaObject::invokeMethod(map_,"setEndpointName",Q_ARG(bool,start),Q_ARG(QPointF,geo),Q_ARG(QString,name));
}

void MainWindow::refreshNavigation() {
    themeButton_->setChecked(theme_.isDark());
    themeButton_->setIconName(theme_.isDark()?"sun":"moon");
    themeButton_->setToolTip((theme_.isDark()?QStringLiteral("切换为浅色主题：%1"):QStringLiteral("切换为深色主题：%1")).arg(theme_.lastUsed(!theme_.isDark()).name));
    const auto map=workflow_?workflow_->map():nullptr;
    static const QRegularExpression fileType(QStringLiteral("(\\.(osm|osmx|pbf|gz|bz2|xml|sqlite))+$"),QRegularExpression::CaseInsensitiveOption);
    bar_->place()->setText(map?QString(map->info().name).remove(fileType):QStringLiteral("未打开地图"));
    bar_->place()->setDetail(!map?QStringLiteral("点这里选择"):map->localData()?QStringLiteral("离线"):QStringLiteral("在线"));
    bar_->place()->setToolTip(map?QStringLiteral("当前地图：%1。点一下切换地图").arg(map->info().name):QStringLiteral("选择已导入的地图"));
    bar_->place()->setAccessibleName(bar_->place()->toolTip());
#ifdef P1_VOICE_AVAILABLE
    const auto* voice=findChild<VoiceService*>("voiceService");
    bar_->assistant()->setChecked(voice&&voice->listening());
#endif
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    compact_ = width() < 1280;
    bar_->setCompact(compact_);
    applyMapLayout();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == centralWidget() && event->type() == QEvent::Resize) placeNotice();
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::placeNotice() {
    // 地图导航时上缘留给车道提示，这时只显示地图自己的提示。
    const bool shown=!notice_->text().isEmpty()&&!(currentId_=="map"&&navigating_);
    toast_->setVisible(shown);
    if(!shown) return;
    const auto size=toast_->sizeFor(std::min(620,centralWidget()->width()-80));
    toast_->place({(centralWidget()->width()-size.width())/2,21,size.width(),size.height()});
    toast_->raise();
}

QWidget* MainWindow::makeGallery() {
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(0,0,8,12); layout->setSpacing(18);
    auto* notice = badge("i  组件演示 · 所有数值由你手动调整");
    layout->addWidget(notice);
    auto* card = new Card(theme_);
    card->body()->addWidget(label("表单与进度", "sectionTitle"));
    auto* form = new QFormLayout;
    form->setSpacing(16);
    auto* name = new QLineEdit;
    name->setObjectName("demoName"); name->setPlaceholderText("例如：校园周边数据");
    name->setAccessibleName("演示数据集名称");
    form->addRow("数据集名称",name);
    auto* progressValue = new QSpinBox;
    progressValue->setObjectName("demoProgressValue");
    progressValue->setButtonSymbols(QAbstractSpinBox::NoButtons);
    progressValue->setRange(0,100); progressValue->setSuffix(" %"); progressValue->setValue(40);
    progressValue->setAccessibleName("手动设置演示进度");
    form->addRow("演示进度",progressValue);
    card->body()->addLayout(form);
    auto* progressText = label("演示进度：40%", "secondary");
    auto* progress = new QProgressBar;
    progress->setObjectName("demoProgress"); progress->setValue(40); progress->setTextVisible(false);
    progress->setAccessibleName("组件演示进度条");
    card->body()->addWidget(progressText); card->body()->addWidget(progress);
    auto* unknown = new QCheckBox("总量未知：展示不定进度");
    unknown->setObjectName("demoIndeterminate");
    card->body()->addWidget(unknown);
    connect(progressValue,&QSpinBox::valueChanged,card,[progress,progressText](int value) {
        progress->setValue(value); progressText->setText(QString("演示进度：%1%").arg(value));
    });
    connect(unknown,&QCheckBox::toggled,card,[progress,progressValue,progressText](bool checked) {
        progressValue->setEnabled(!checked);
        progress->setRange(0,checked ? 0 : 100);
        if (!checked) progress->setValue(progressValue->value());
        progressText->setText(checked ? "演示：总量未知，等待任务返回进度" : QString("演示进度：%1%").arg(progressValue->value()));
    });
    auto* actions = new QHBoxLayout;
    auto* dialogButton = button("打开演示对话框",true);
    dialogButton->setObjectName("demoDialogButton");
    connect(dialogButton,&QPushButton::clicked,this,[this] {
        auto* dialog = new QDialog(this);
        dialog->setObjectName("demoDialog");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle("组件演示"); dialog->setMinimumWidth(480);
        auto* body = new QVBoxLayout(dialog);
        body->setContentsMargins(24,24,24,24); body->setSpacing(24);
        body->addWidget(label("准备好开始了吗？","sectionTitle"));
        body->addWidget(label("此对话框演示确认、取消和键盘焦点。确认后只关闭窗口，不会修改数据。","secondary"));
        auto* buttons = new QHBoxLayout;
        buttons->setSpacing(16);
        auto* cancel = button("取消");
        auto* confirm = button("确认",true);
        buttons->addStretch();
        buttons->addWidget(cancel);
        buttons->addWidget(confirm);
        connect(cancel,&QPushButton::clicked,dialog,&QDialog::reject);
        connect(confirm,&QPushButton::clicked,dialog,&QDialog::accept);
        body->addLayout(buttons);
        dialog->setWindowModality(Qt::WindowModal);
        dialog->open(); cancel->setFocus();
    });
    actions->addWidget(dialogButton);
    auto* disabled = button("不可用操作"); disabled->setEnabled(false);
    disabled->setToolTip("此按钮用于展示禁用状态");
    actions->addWidget(disabled); actions->addStretch();
    card->body()->addLayout(actions);
    layout->addWidget(card);
    auto* listCard = new Card(theme_);
    listCard->body()->addWidget(label("列表与状态", "sectionTitle"));
    auto* stateRow = new QHBoxLayout;
    stateRow->addWidget(badge("✓  可用","success"));
    stateRow->addWidget(badge("!  等待接入","warning"));
    stateRow->addStretch(); listCard->body()->addLayout(stateRow);
    auto* list = new QListWidget;
    list->setObjectName("demoList"); list->setAccessibleName("公共组件演示列表");
    list->addItems({"卡片  /  统一容器、圆角与阴影", "表单  /  标签、输入与键盘焦点", "进度  /  确定进度与不定进度"});
    list->setCurrentRow(0); list->setMinimumHeight(180);
    listCard->body()->addWidget(list); layout->addWidget(listCard);
    layout->addStretch();
    return scrollable(content);
}

void MainWindow::notify(const QString& message) {
    if(!notice_) return;
    toast_->setMessage("info",message);placeNotice();
    QTimer::singleShot(8000,this,[this,message]{if(notice_->text()==message){notice_->clear();placeNotice();}});
}

void MainWindow::wireUserSystem(QWidget* map) {
    // 端点变化：同步“收藏当前起终点”按钮；改到别处的端点名称失效；路线模式与路径规划算法变化即保存。
    connect(workflow_,&NavigationWorkflow::changed,this,[this]{
        if(favorites_) favorites_->setCurrentEndpoints(workflow_->startPoint(),workflow_->endPoint());
        if(shownMap_.lock()!=workflow_->map()||!workflow_->map()) {shownMap_=workflow_->map();refreshNavigation();}
        auto stale=[](const std::optional<std::pair<QPointF,QString>>& named,const std::optional<QPointF>& now){
            return named&&(!now||QLineF(named->first,*now).length()>1e-7);};
        if(stale(startName_,workflow_->startPoint())) startName_.reset();
        if(stale(endName_,workflow_->endPoint())) endName_.reset();
        userData_->setPreference(UserDataService::kScopeNavigation,UserDataService::kRouteMode,routeModeKey(workflow_->routeMode()));
        userData_->setPreference(UserDataService::kScopeNavigation,UserDataService::kRouteAlgorithm,routeAlgorithmKey(workflow_->routeAlgorithm()));
        // 记住最近使用的标准 OSM 地图（启动恢复用），只在数据集切换时写一次。
        if(workflow_->datasetRevision()!=lastSavedDataset_&&workflow_->activeDataset()&&workflow_->state().network) {
            lastSavedDataset_=workflow_->datasetRevision();
            const auto& d=*workflow_->activeDataset();
            if(d.cachePath.endsWith(QLatin1String(".sqlite"))) {
                userData_->setPreference(UserDataService::kScopeApp,UserDataService::kLastDataset,d.cachePath);
                const auto& a=workflow_->state().loadedArea;
                userData_->setPreference(UserDataService::kScopeApp,"startup.lastCenter",
                    QStringLiteral("%1,%2").arg((a.minLon+a.maxLon)/2,0,'f',6).arg((a.minLat+a.maxLat)/2,0,'f',6));
            }
        }
    });
    connect(workflow_,&NavigationWorkflow::completed,this,[this](const QString& kind,bool ok){
        if(kind==QStringLiteral("路线规划")&&ok) recordRouteHistory();
    });
    Q_UNUSED(map);
}

void MainWindow::recordRouteHistory() {
    const auto start=workflow_->startPoint(),end=workflow_->endPoint();
    if(!start||!end||!userData_->available()) return;
    // 同一对起终点重复规划（模式切换、地图按钮再点一次）只记一次。
    if(lastRecorded_&&QLineF(lastRecorded_->first,*start).length()<1e-7&&QLineF(lastRecorded_->second,*end).length()<1e-7) return;
    lastRecorded_=std::make_pair(*start,*end);
    RouteHistoryRecord r;
    r.start=*start;r.end=*end;
    r.distanceM=workflow_->lastResult().distanceM;
    r.mode=routeModeKey(workflow_->lastResult().routeMode);
    auto nameFor=[this](const std::optional<std::pair<QPointF,QString>>& named,QPointF geo){
        if(named&&!named->second.isEmpty()) return named->second;
        const auto f=userData_->favoriteNear(geo);return f?f->name:QString();};
    r.startName=nameFor(startName_,*start);r.endName=nameFor(endName_,*end);
    userData_->addRouteHistory(r);
}

bool MainWindow::navigateTo(QPointF destination,const QString& name,std::optional<QPointF> start,const QString& startName) {
    if(start) {workflow_->setEndpoint(true,*start);nameEndpoint(true,*start,startName);}
    workflow_->setEndpoint(false,destination);nameEndpoint(false,destination,name);
    setCurrentPage("map");
    bool hasMap=false;QMetaObject::invokeMethod(map_,"hasMap",Q_RETURN_ARG(bool,hasMap));
    if(!hasMap) {notify(QStringLiteral("请先打开地图，再导航到 %1").arg(name));return false;}
    if(!workflow_->startPoint()) return false;  // 目的地卡片已经显示，点“开始规划”时用当前位置作起点
    bool ok=false;QMetaObject::invokeMethod(map_,"navigateNow",Q_RETURN_ARG(bool,ok));
    if(ok) notify(QStringLiteral("正在规划到 %1 的路线").arg(name));
    return ok;
}

void MainWindow::voiceLocationFound(QPointF geo,bool startSet,bool approximate) {
#ifdef P1_VOICE_AVAILABLE
    if(!std::exchange(voiceLocatePending_,false)) return;
    if(!startSet) {voiceReply(QStringLiteral("已定位到你的位置；导航中不修改起点"));return;}
    nameEndpoint(true,geo,QStringLiteral("我的位置"));
    QString text=QStringLiteral("已将你的位置设为起点");
    if(approximate) text+=QStringLiteral("，系统定位不可用，使用的是城市级网络定位，误差可能有几公里");
    bool planned=false;
    if(workflow_->endPoint()) QMetaObject::invokeMethod(map_,"planNow",Q_RETURN_ARG(bool,planned));
    voiceReply(planned?text+QStringLiteral("，正在规划路线"):text);
#else
    Q_UNUSED(geo);Q_UNUSED(startSet);Q_UNUSED(approximate);
#endif
}

void MainWindow::voiceLocationFailed(const QString& reason) {
#ifdef P1_VOICE_AVAILABLE
    if(std::exchange(voiceLocatePending_,false)) voiceReply(QStringLiteral("定位失败：")+reason,true);
#else
    Q_UNUSED(reason);
#endif
}

#ifndef P1_VOICE_AVAILABLE
void MainWindow::answerVoiceQuestion(bool) {}
#endif

void MainWindow::toggleMapVoiceControl() {
#ifdef P1_VOICE_AVAILABLE
    auto* voice=findChild<VoiceService*>("voiceService");
    auto* map=registry_.contains("map")?registry_.value("map").widget:nullptr;
    if(!voice||!map) return;
    if(voice->listening()) {voice->stopListening();return;}
    refreshVoiceNames();
    if(!confirmMicrophoneUse(this,voice)) {
        QMetaObject::invokeMethod(map,"showVoiceStatus",Q_ARG(QString,QStringLiteral("未允许使用麦克风，语音控制未开始")));
        return;
    }
    if(!voice->running()) voice->start(voice->options());
    mapListenId_=voice->listen(8000);
    if(mapListenId_==0)
        QMetaObject::invokeMethod(map,"showVoiceStatus",Q_ARG(QString,QStringLiteral("语音服务未就绪，请稍后再试或在“语音助手”页检查麦克风")));
#endif
}

// 数据导入页“删除所选数据集”：导航或计算中不允许删除正在使用的地图；删除成功后卸下地图、
// 清掉启动恢复记录与该数据集的瓦片缓存。瓦片缓存目录取决于数据文件的修改时间，须在删除前取得。
void MainWindow::connectDatasetRemoval() {
    auto* page=qobject_cast<ImportPage*>(registry_["import"].widget);
    page->setDatasetUsageQuery([this](const ImportResult& dataset){
        const auto use=datasetUse(dataset.cachePath);
        return ImportPage::DatasetUsage{use.inUse,use.blocked};
    });
    connect(page,&ImportPage::datasetRemoving,this,&MainWindow::rememberTileCache);
    connect(page,&ImportPage::datasetRemoved,this,[this](const ImportResult& dataset,const QString& error){
        if(!error.isEmpty()) {notify(QStringLiteral("删除数据集失败：%1").arg(error));return;}
        workflow_->unloadDataset(dataset.cachePath);
        forgetDataset(dataset,true);
        // 算法页只在打开时和点“刷新数据集”时读取列表；地图菜单每次打开都会刷新。
        if(auto* refresh=findChild<QPushButton*>("refreshMapDatasets")) refresh->click();
        notify(QStringLiteral("已删除本地数据集：%1").arg(dataset.fileName));
    });
}

MainWindow::DatasetUse MainWindow::datasetUse(const QString& cachePath) const {
    DatasetUse use;
    use.inUse=workflow_->usesDataset(cachePath);
    bool navigating=false;QMetaObject::invokeMethod(map_,"navigationActive",Q_RETURN_ARG(bool,navigating));
    if(use.inUse&&(navigating||workflow_->liveNavigation().active))
        use.blocked=QStringLiteral("正在用这份地图导航，请先停止导航再删除。");
    else if(restoring_||(use.inUse&&workflow_->busy()))
        use.blocked=QStringLiteral("地图正在加载或计算，请等它完成或取消后再删除。");
    return use;
}

void MainWindow::rememberTileCache(const ImportResult& dataset) {
    removedTileCache_.clear();
    QMetaObject::invokeMethod(map_,"tileCacheDirectory",Q_RETURN_ARG(QString,removedTileCache_),Q_ARG(p1::app::ImportResult,dataset));
}

void MainWindow::forgetDataset(const ImportResult& dataset,bool removed) {
    QMetaObject::invokeMethod(map_,"discardTileCache",Q_ARG(QString,removedTileCache_));
    if(removed&&userData_->preference(UserDataService::kScopeApp,UserDataService::kLastDataset)==dataset.cachePath) {
        userData_->setPreference(UserDataService::kScopeApp,UserDataService::kLastDataset,QString());
        userData_->setPreference(UserDataService::kScopeApp,"startup.lastCenter",QString());
    }
}

void MainWindow::openDataset(const ImportResult& dataset,std::optional<QPointF> preferred,std::optional<QPointF> fallback,bool showMap) {
    QVector<QPointF> candidates;if(preferred) candidates.append(*preferred);
    // 武汉演示点只在其附近确有道路时使用；否则按道路实际分布取中心，
    // 不用文件头范围的中心（远处的航线/边界会把它拉到海上）。
    const bool wuhan=dataset.hasBounds&&dataset.minLat<=30.593&&dataset.maxLat>=30.593&&
        dataset.minLon<=114.305&&dataset.maxLon>=114.305;
    if(wuhan) candidates.append(QPointF(114.305,30.593));
    if(fallback) candidates.append(*fallback);
    workflow_->loadNearRoads(dataset,candidates,1.0);
    if(showMap) setCurrentPage("map");
}

// 离线地图页：打开、替换、删除下载的地图。替换前关闭地图，完成后由页面要求重新打开。
void MainWindow::connectOfflineMaps(OfflinePage* page) {
    page->setMapUsageQuery([this](const ImportResult& map){
        const auto use=datasetUse(map.cachePath);
        return OfflinePage::MapUsage{use.inUse,use.blocked};
    });
    page->setServerAddress(userData_->preference(UserDataService::kScopeApp,UserDataService::kMapServer));
    connect(page,&OfflinePage::serverConnected,this,[this](const QString& address){
        userData_->setPreference(UserDataService::kScopeApp,UserDataService::kMapServer,address);});
    connect(page,&OfflinePage::openMapRequested,this,[this](const ImportResult& map,const QString& name,std::optional<QPointF> center,bool showMap){
        std::optional<QPointF> last;  // 同一张地图回到上次的位置
        if(userData_->preference(UserDataService::kScopeApp,UserDataService::kLastDataset)==map.cachePath) {
            const auto parts=userData_->preference(UserDataService::kScopeApp,"startup.lastCenter").split(',');
            if(parts.size()==2) last=QPointF(parts[0].toDouble(),parts[1].toDouble());
        }
        openDataset(map,last,center,showMap);
        notify(showMap?QStringLiteral("正在打开离线地图：%1").arg(name):QStringLiteral("已更新并重新打开：%1").arg(name));
    });
    connect(page,&OfflinePage::openOnlineRequested,this,[this](const std::shared_ptr<remote::ApiClient>& client,const protocol::DatasetOffer& offer){
        const auto& p=offer.package;
        // 武汉演示点在范围内时优先，与打开本地地图一致；否则用服务器给出的默认位置。
        const QPointF demo(114.305,30.593);
        const bool wuhan=p.hasBounds&&demo.y()>=p.minLat&&demo.y()<=p.maxLat&&demo.x()>=p.minLon&&demo.x()<=p.maxLon;
        const QPointF center=wuhan?demo:p.hasCenter?QPointF(p.centerLon,p.centerLat):QPointF((p.minLon+p.maxLon)/2,(p.minLat+p.maxLat)/2);
        workflow_->openMap(std::make_shared<remote::RemoteMap>(client,offer,center));
        setCurrentPage("map");
        notify(QStringLiteral("正在使用在线地图：%1").arg(p.name));
    });
    connect(page,&OfflinePage::mapReleasing,this,[this](const ImportResult& map){
        rememberTileCache(map);
        workflow_->unloadDataset(map.cachePath);
    });
    connect(page,&OfflinePage::mapReleased,this,&MainWindow::forgetDataset);
}

bool MainWindow::restoreLastMap() {
    if(restoring_||!userData_->boolPreference(UserDataService::kScopeApp,UserDataService::kRestoreLastMap,true)) return false;
    const QString path=userData_->preference(UserDataService::kScopeApp,UserDataService::kLastDataset);
    if(path.isEmpty()||!QFileInfo::exists(path)) return false;
    QPointF center;bool haveCenter=false;
    const auto parts=userData_->preference(UserDataService::kScopeApp,"startup.lastCenter").split(',');
    if(parts.size()==2) {bool a=false,b=false;center=QPointF(parts[0].toDouble(&a),parts[1].toDouble(&b));haveCenter=a&&b;}
    restoring_=true;QMetaObject::invokeMethod(map_,"setRestoring",Q_ARG(bool,true));
    auto* watcher=new QFutureWatcher<std::optional<ImportResult>>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,center,haveCenter]{
        const auto entry=watcher->result();watcher->deleteLater();restoring_=false;
        const auto finish=qScopeGuard([this]{QMetaObject::invokeMethod(map_,"setRestoring",Q_ARG(bool,false));});
        if(!entry) {notify(QStringLiteral("上次地图无法打开，请重新选择"));emit restoreFinished(false,QStringLiteral("summary failed"));return;}
        QVector<QPointF> candidates;if(haveCenter) candidates.append(center);
        workflow_->loadNearRoads(*entry,candidates,1.0);
        setCurrentPage("map");
        emit restoreFinished(true,entry->fileName);
    });
    watcher->setFuture(QtConcurrent::run([path]()->std::optional<ImportResult>{
        try {return data::ImportedDataset(path).summary();} catch(const std::exception&) {return std::nullopt;}
    }));
    return true;
}

QWidget* MainWindow::makeSettings() {
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(0,0,8,12); layout->setSpacing(18);
    const bool persistent = userData_->available();
    auto* appearance = new Card(theme_);
    appearance->body()->addWidget(label("外观与启动", "sectionTitle"));
    appearance->body()->addWidget(label("点一下立即换主题。页面右上角的日月按钮和语音“夜间模式”“白天模式”，在最近用过的浅色和深色主题之间切换。地图底图只分浅色和深色。", "secondary"));
    appearance->body()->addWidget(new ThemePicker(theme_));
    auto* restore = new QCheckBox("启动时恢复上次使用的地图与区域");
    restore->setObjectName("restoreMapCheck");
    restore->setChecked(userData_->boolPreference(UserDataService::kScopeApp,UserDataService::kRestoreLastMap,true));
    appearance->body()->addWidget(restore);
    appearance->body()->addWidget(persistent ? badge("✓  偏好保存在本机 SQLite，重启后保留","success")
                                             : badge("!  本地数据不可用：偏好仅在本次会话中保留","warning"));
    connect(&theme_,&Theme::changed,appearance,[this]{
        userData_->setBoolPreference(UserDataService::kScopeApp,UserDataService::kThemeDark,theme_.isDark());
        userData_->setPreference(UserDataService::kScopeApp,theme_.isDark()?UserDataService::kThemeDarkName:UserDataService::kThemeLightName,theme_.current().id);
    });
    connect(restore,&QCheckBox::toggled,this,[this](bool on){
        userData_->setBoolPreference(UserDataService::kScopeApp,UserDataService::kRestoreLastMap,on);});
    layout->addWidget(appearance);

    auto* navigation = new Card(theme_);
    navigation->body()->addWidget(label("导航偏好", "sectionTitle"));
    auto* navForm = new QFormLayout;
    navForm->setSpacing(16);
    auto* routeMode = new QComboBox;
    routeMode->setObjectName("routeModeCombo"); routeMode->setAccessibleName("默认路线模式");
    for(const auto mode:kRouteModes) routeMode->addItem(mode==RouteMode::General?QStringLiteral("一般模式（所有道路）"):routeModeName(mode),routeModeKey(mode));
    routeMode->setCurrentIndex(std::max(0,routeMode->findData(routeModeKey(workflow_?workflow_->routeMode():RouteMode::General))));
    navForm->addRow("路线模式",routeMode);
    auto* guidance = new QCheckBox("导航时语音播报转向与提示");
    guidance->setObjectName("voiceGuidanceCheck");
    guidance->setChecked(userData_->boolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,true));
    navForm->addRow("语音引导",guidance);
    auto* keep = new QComboBox;
    keep->setObjectName("historyLimitCombo"); keep->setAccessibleName("历史记录保留条数");
    for(int n:{50,200,1000,0}) keep->addItem(n?QStringLiteral("最近 %1 条").arg(n):QStringLiteral("不限制"),n);
    keep->setCurrentIndex(std::max(0,keep->findData(userData_->historyLimit())));
    navForm->addRow("历史记录",keep);
    navigation->body()->addLayout(navForm);
    if(persistent) {
        auto* where=label(QStringLiteral("数据位置：%1").arg(userData_->databasePath()),"caption");
        where->setObjectName("userDatabasePath");where->setTextInteractionFlags(Qt::TextSelectableByMouse);
        navigation->body()->addWidget(where);
    }
    connect(routeMode,&QComboBox::currentIndexChanged,this,[this,routeMode](int index){
        const auto key=routeMode->itemData(index).toString();
        if(workflow_) workflow_->setRouteMode(routeModeFromKey(key));
        userData_->setPreference(UserDataService::kScopeNavigation,UserDataService::kRouteMode,key);
    });
    connect(userData_,&UserDataService::preferenceChanged,routeMode,[routeMode](const QString& scope,const QString& key,const QString& value){
        if(scope!=QLatin1String(UserDataService::kScopeNavigation)||key!=QLatin1String(UserDataService::kRouteMode)) return;
        const QSignalBlocker block(routeMode);routeMode->setCurrentIndex(std::max(0,routeMode->findData(value)));
    });
    connect(guidance,&QCheckBox::toggled,this,[this](bool on){
        // 与地图页“播报”按钮同步（按钮的 toggled 会更新语音桥接并保存偏好）。
        if(auto* navVoice=map_?map_->findChild<QPushButton*>("navigationVoice"):nullptr) navVoice->setChecked(on);
        else userData_->setBoolPreference(UserDataService::kScopeNavigation,UserDataService::kVoiceGuidance,on);
    });
    connect(userData_,&UserDataService::preferenceChanged,guidance,[guidance](const QString& scope,const QString& key,const QString& value){
        if(scope!=QLatin1String(UserDataService::kScopeNavigation)||key!=QLatin1String(UserDataService::kVoiceGuidance)) return;
        const QSignalBlocker block(guidance);guidance->setChecked(value==QLatin1String("1"));
    });
    connect(keep,&QComboBox::currentIndexChanged,this,[this,keep](int){userData_->setHistoryLimit(keep->currentData().toInt());});
    layout->addWidget(navigation);

    auto* tools = new Card(theme_);
    tools->body()->addWidget(label("数据与工具", "sectionTitle"));
    tools->body()->addWidget(label("导入地图文件、检查语音服务，或在算法页比较路径规划与地图匹配。", "secondary"));
    auto* entries = new QHBoxLayout;
    entries->setSpacing(12);
    for (const char* id : {"import","voice","algorithms","components"}) { entries->addWidget(buttons_[id]); buttons_[id]->show(); }
    entries->addStretch();
    tools->body()->addLayout(entries);
    layout->insertWidget(0,tools);

    auto* help = new Card(theme_);
    help->body()->addWidget(label("快捷键", "sectionTitle"));
    help->body()->addWidget(label("Ctrl+F  搜索目的地\nCtrl+M  只显示地图 / 恢复界面\nCtrl+Enter  规划路线\nCtrl+1  数据导入\nCtrl+,  设置\nF1  帮助\nEsc  返回上一步或关闭对话框", "secondary"));
    auto* helpButton = button("关于当前版本");
    connect(helpButton,&QPushButton::clicked,this,&MainWindow::showHelp);
    help->body()->addWidget(helpButton);
    layout->addWidget(help); layout->addStretch();
    return scrollable(content);
}

void MainWindow::showHelp() {
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("关于 P1 导航"); dialog->setMinimumWidth(480);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24,24,24,24); layout->setSpacing(24);
    layout->addWidget(label(QStringLiteral("P1 导航 · %1").arg(QCoreApplication::applicationVersion()), "sectionTitle"));
    layout->addWidget(label("1. 打开地图：在“离线地图”下载，或在“设置 → 数据导入”导入 OSMX、PBF、OSM XML 文件；下次启动自动恢复上次的地图。\n"
        "2. 选择目的地：在左上角搜索，或在地图上右键“设为终点”。目的地卡片可以收藏、调整落点。\n"
        "3. 规划路线：点“开始规划”。没有设置起点时从当前位置出发；也可以右键地图设起点。路线方案里可以比较时间最短、少红绿灯、路程最短和一般路线。\n"
        "4. 导航：选择模拟定位或真实定位后点“开始导航”。下方行程条可以暂停、倍速、开关播报、查看全程和结束导航。\n"
        "5. 语音：点“语音助手”后说话，例如“导航到公司”“重新规划”“还有多远”“放大”。\n"
        "6. 图层按钮里有 3D 城市、清晰度、GPS 点、路线模式、路径规划算法和轨迹匹配。\n\n"
        "完整说明见安装目录 share/doc/p1-navigation/user-manual.md。", "secondary"));
    auto* close = button("知道了",true);
    connect(close,&QPushButton::clicked,dialog,&QDialog::accept);
    layout->addWidget(close); dialog->open(); close->setFocus();
}
}
