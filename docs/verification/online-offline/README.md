# 在线地图与离线地图分开、没有 GPU 时的 3D 城市截图（2026-12-31，1 号）

| 文件 | 内容 | 怎样得到 |
| --- | --- | --- |
| `01-pages.jpg` | “在线地图”页和“离线地图”页 | GNOME Shell 46 的 Wayland 会话（`gnome-shell --headless`），模拟鼠标和键盘；服务端为本机的 `p1-map-server`，数据为真实湖北地图 |
| `02-city.jpg` | 在线湖北地图的 3D 城市图层，路线方案面板 | 同一会话中的 `p1-online-navigation-tests realWindow3d:hubei`；路线为真实规划结果 |
| `03-drive.jpg` | 在线 3D 导航 | 同上，**模拟定位** |

本机没有 GPU，3D 由处理器绘制。没有在真实 GPU 上看过，也没有连接用户自己的服务器。使用单独的测试数据目录。
