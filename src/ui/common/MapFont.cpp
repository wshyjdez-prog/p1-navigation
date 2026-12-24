#include "ui/common/MapFont.h"

#include <QFontDatabase>
#include <QStringList>

namespace p1::ui {
QFont defaultFont() {
    const QStringList installedFonts = QFontDatabase::families();
    QStringList families;
    for (const QString& candidate : {
             QStringLiteral("Noto Sans CJK SC"),
             QStringLiteral("Microsoft YaHei"),
             QStringLiteral("Noto Sans"),
             QStringLiteral("DejaVu Sans")
         }) {
        if (installedFonts.contains(candidate, Qt::CaseInsensitive)) {
            families.push_back(candidate);
        }
    }
    QFont font;
    if (!families.isEmpty()) font.setFamilies(families);
    font.setStyleHint(QFont::SansSerif);
    font.setPixelSize(14);
    return font;
}
bool hasChineseFont() { return !QFontDatabase::families(QFontDatabase::SimplifiedChinese).isEmpty(); }
}
