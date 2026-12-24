# 在线 3D 截图（2026-12-24，1 号）

| 文件 | 内容 | 怎样得到 |
| --- | --- | --- |
| `desktop-singapore-city.jpg` | 桌面端，在线地图的 3D 城市图层 | 真实桌面窗口连接真实 `p1-map-server`，本机没有地图数据；软件 OpenGL |
| `desktop-singapore-lanes.jpg` | 桌面端，在线 3D 导航：车道面板、当前道路名 | 同上，模拟行驶 |
| `desktop-hubei-drive.jpg` | 桌面端，湖北在线 3D 导航 | 同上 |
| `android-screens.jpg` | 安卓的浏览和导航界面 | 界面由安卓测试在电脑上渲染，转向、车速、道路名是**测试数据**；背景见下 |
| `android-style-singapore.jpg` | 安卓地图样式在新加坡的效果 | 见下 |
| `android-landscape.jpg` | 安卓横屏导航 | 界面由安卓测试渲染，没有地图 |

**安卓的地图部分不是手机画面。** 它是把安卓应用生成的同一份地图样式，交给网页版 MapLibre GL JS 5.24.2（Chrome，软件渲染），连接真实服务端画出来的，只能说明样式和瓦片正确。手机上用的是 MapLibre Android 13.8.1，尚未在真机上看过；网页中的文字字体也与手机不同。

桌面截图的重做方法：

```bash
P1_CAPTURE_DIR=<目录> P1_REAL_DATASET_DIR=<发布目录> P1_MAP_GPU=software QT_QPA_PLATFORM=xcb build/p1-online-navigation-tests realWindow3d
```
