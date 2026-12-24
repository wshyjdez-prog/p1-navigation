#pragma once
// 线条图标，全部用 QPainter 绘制（24×24 网格），颜色由调用方给出。
#include "pal/linux/renderer/ArrowMark.h"

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QRectF>
#include <QString>

namespace p1::ui {
// 未知名称画一个小圆点，便于发现写错的名字。
void paintIcon(QPainter& painter, const QString& name, const QRectF& rect, const QColor& ink, double stroke = 1.9);
// 普通、禁用两种颜色；禁用色为空时用 ink 的半透明。
QIcon lineIcon(const QString& name, const QColor& ink, const QColor& disabled = {}, double stroke = 1.9);
using renderer::paintArrowMark;
// OSM 类别对应的图标名（搜索结果、目的地卡片）。
QString placeIcon(const QString& category, const QString& kind);
}
