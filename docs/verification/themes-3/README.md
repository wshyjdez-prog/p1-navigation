# 圆角界面与七套主题截图（2026-12-27，1 号）

主题顺序为：晴空、青山、晚霞、樱花、夜航、墨金、星紫。

| 文件 | 内容 | 怎样得到 |
| --- | --- | --- |
| `01-desktop-routes.jpg` | 桌面端路线方案，七套主题 | 真实湖北地图和真实规划结果，1440 × 810 |
| `02-desktop-drive.jpg` | 桌面端导航中，七套主题 | 同上，模拟行驶 |
| `03-desktop-stages.jpg` | 桌面端搜索结果和目的地面板 | 同上 |
| `04-desktop-settings.jpg` | 设置页的主题选择、数据导入页、1024 × 720 窗口 | `p1-navigation --capture-dir <目录>` |
| `05-desktop-parts.jpg` | 车速、车道、转向卡、提示条、按钮的各种状态 | 直接给控件设置**测试数据** |
| `06-android-drive.jpg` | 安卓导航中，七套主题 | 安卓测试在电脑上渲染，**测试数据**，没有地图画面 |
| `07-android-settings.jpg` | 安卓设置页，七套主题 | 同上 |
| `08-android-stages.jpg` | 安卓浏览、搜索、目的地、路线、确认、1.5 倍字号 | 同上 |
| `09-desktop-wayland.jpg` | 桌面端真实窗口：星紫主题的地图和设置页、清晰度子菜单、界面主题子菜单 | GNOME Shell 46 的 Wayland 会话（`gnome-shell --headless`），真实湖北地图，模拟鼠标 |

除 09 外，桌面截图用 Qt 离屏方式绘制。所有桌面截图都没有经过 GPU。安卓没有在真机上看过。

安卓截图的重做方法（在 `android/` 目录）：

```bash
P1_CAPTURE_DIR=<目录> ./gradlew :app:testDebugUnitTest
```
