#pragma once
// 1 号：“在线地图”页面：连接 p1-map-server，不下载，直接打开服务器上的城市地图。
// 底图、3D 城市、搜索、规划和导航都由服务器提供。下载到本机的地图在 OfflinePage。
//
// 只在点“连接”时联网。列表在工作线程获取；页面不访问本地存储。
#include <QString>
#include <QVector>
#include <QWidget>

#include <memory>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace p1::remote { class ApiClient; class HttpPackageSource; }
namespace p1::protocol { struct DatasetOffer; }
namespace p1::ui { class Theme; }

namespace p1::app {

class OnlinePage final : public QWidget {
    Q_OBJECT
public:
    explicit OnlinePage(ui::Theme& theme, QWidget* parent = nullptr);
    ~OnlinePage() override;

    bool busy() const { return connecting_ != nullptr; }
    // 填入服务器，不联网。地址栏里已有另一台服务器时不改动。令牌只留在内存里。
    void setServer(const QString& address, const QString& token = {});

public slots:
    void connectServer();
    void openSelected();

signals:
    void serverConnected(const QString& address, const QString& token);
    void openRequested(const std::shared_ptr<p1::remote::ApiClient>& client, const p1::protocol::DatasetOffer& offer);

private:
    struct Listing;
    void showMaps(const Listing& listing);
    void updateActions();
    int selected() const;

    std::shared_ptr<remote::HttpPackageSource> server_;      // 已连接
    std::shared_ptr<remote::HttpPackageSource> connecting_;  // 正在连接，用于取消
    QVector<protocol::DatasetOffer> offers_;
    QLineEdit *address_ = nullptr, *token_ = nullptr;
    QLabel* status_ = nullptr;
    QListWidget* maps_ = nullptr;
    QPushButton *connect_ = nullptr, *open_ = nullptr;
};

}  // namespace p1::app
