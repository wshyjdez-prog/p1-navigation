#pragma once
// 界面与地图文字使用的默认字体。服务端绘制瓦片时必须用同一字体，否则与本地底图不一致。
#include <QFont>

namespace p1::ui {
QFont defaultFont();
// 是否装有能显示中文地名的字体；没有时地名会变成方块。
bool hasChineseFont();
}
