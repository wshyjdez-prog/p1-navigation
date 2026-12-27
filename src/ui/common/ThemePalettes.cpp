#include "ui/common/Theme.h"

// 界面主题的配色。每套都须通过 UiTests::themesAreReadable 的对比度检查；
// 安卓端的 Theme.kt 有同名的一套，改动时两处同时改（design.md 第 3 节）。
namespace p1::ui {
const QVector<ThemeInfo>& themes() {
    static const QString kPin = QStringLiteral("#E7523B");
    // 每套依次为：背景、强调色 / 文字、边界 / 状态 / 地图浮层、主按钮 / 深色条、目的地。
    static const QVector<ThemeInfo> all{
        {"sky", QStringLiteral("晴空"), QStringLiteral("清爽的蓝，默认主题"), false, {
            "#EAF0F6", "#F9FCFE", "#FFFFFF", "#E6EFF9", "#D9E8FB",  "#1160CF", "#FFFFFF",
            "#10253D", "#56687B", "#5F7185", "#92A1B0",  "#D5DFE9", "#7A8B9D", "#1160CF",
            "#1259B8", "#E2EDFC", "#0B6E55", "#DDF3EC", "#875016", "#FFF0DA", "#B5301F", "#FCE8E5",
            "#F9FCFE", "#FFFFFF",  "#1972DD", "#0E52B4", "#FFFFFF",
            "#1E3C58", "#0F2740", "#FFFFFF", "#B9C7D6", "#7FE3F0", "#1E4669", kPin}},
        {"forest", QStringLiteral("青山"), QStringLiteral("松绿与薄雾"), false, {
            "#EAF1EC", "#F9FCF9", "#FFFFFF", "#E6F2E9", "#D3E9DA",  "#17704A", "#FFFFFF",
            "#14291F", "#50655A", "#5B6F64", "#93A399",  "#D3E0D7", "#768B7E", "#17704A",
            "#11687A", "#DDF0F3", "#0B6E55", "#DDF3EC", "#875016", "#FFF0DA", "#B5301F", "#FCE8E5",
            "#F9FCF9", "#FFFFFF",  "#1A8054", "#0D5F3E", "#FFFFFF",
            "#1F4A3B", "#0E2C22", "#FFFFFF", "#B5CABF", "#93EBB9", "#1E5843", kPin}},
        {"sunset", QStringLiteral("晚霞"), QStringLiteral("暖橙配暮色靛蓝"), false, {
            "#F7EFE8", "#FFFBF7", "#FFFFFF", "#FBEEE3", "#FADFCC",  "#AC430F", "#FFFFFF",
            "#33201A", "#705A4F", "#786257", "#B09D92",  "#EBDACD", "#97806F", "#AC430F",
            "#6B4596", "#EFE7F8", "#0B6E55", "#DDF3EC", "#875016", "#FFF0DA", "#B5301F", "#FCE8E5",
            "#FFFBF7", "#FFFFFF",  "#C64F1C", "#A2322E", "#FFFFFF",
            "#37325F", "#1B1939", "#FFFFFF", "#C3BFDC", "#FFB98A", "#4C4583", kPin}},
        {"sakura", QStringLiteral("樱花"), QStringLiteral("浅粉与梅紫"), false, {
            "#F9EFF3", "#FFFAFC", "#FFFFFF", "#FCEBF1", "#F9DAE5",  "#B02A5B", "#FFFFFF",
            "#2F1B25", "#6F5663", "#775F6C", "#B39DA7",  "#EFDAE2", "#98808B", "#B02A5B",
            "#7A3F98", "#F3E7F9", "#0B6E55", "#DDF3EC", "#875016", "#FFF0DA", "#B5301F", "#FCE8E5",
            "#FFFAFC", "#FFFFFF",  "#C93A6E", "#A02359", "#FFFFFF",
            "#56293F", "#311624", "#FFFFFF", "#DCC0CC", "#FFB7CF", "#773A57", kPin}},
        {"night", QStringLiteral("夜航"), QStringLiteral("深蓝，适合夜间行车"), true, {
            "#0B1A2A", "#11263B", "#183249", "#1D3C57", "#1E4669",  "#7CBBFF", "#08203A",
            "#EEF5FB", "#B4C4D3", "#9DB0C2", "#6F8397",  "#2A435B", "#7E95AB", "#8FC6FF",
            "#9CCBFF", "#17395A", "#7FD9BC", "#143B35", "#F0C17B", "#43331F", "#FFAA9E", "#4A2526",
            "#12283E", "#2A435B",  "#1972DD", "#0E52B4", "#FFFFFF",
            "#1E3C58", "#0F2740", "#FFFFFF", "#B9C7D6", "#7FE3F0", "#1E4669", kPin}},
        {"ink", QStringLiteral("墨金"), QStringLiteral("近黑底色，琥珀强调"), true, {
            "#0C0C0D", "#161618", "#202023", "#2B2B2E", "#3D3420",  "#F2BC57", "#231700",
            "#F3F1EC", "#BDB8AD", "#A39E93", "#7B776F",  "#36353A", "#8C887E", "#F7CE7E",
            "#C3CFDD", "#2A313A", "#7FD9BC", "#143B35", "#F0C17B", "#43331F", "#FFAA9E", "#4A2526",
            "#18181A", "#36353A",  "#F2B544", "#DD962F", "#1E1300",
            "#29292D", "#131315", "#FFFFFF", "#BFBBB2", "#F6C667", "#40361F", kPin}},
        {"violet", QStringLiteral("星紫"), QStringLiteral("深紫夜空"), true, {
            "#110F24", "#1A1734", "#252146", "#302B59", "#3B3470",  "#BBA8FF", "#1B1145",
            "#F1EFFC", "#BEB8DA", "#A8A2C7", "#7A749C",  "#38326A", "#8D86B6", "#CDBEFF",
            "#A9C4FF", "#232F5C", "#7FD9BC", "#143B35", "#F0C17B", "#43331F", "#FFAA9E", "#4A2526",
            "#1C1938", "#3B3568",  "#7854E0", "#5535B8", "#FFFFFF",
            "#30285F", "#181336", "#FFFFFF", "#C2BBE2", "#F2BDFF", "#463A86", kPin}},
    };
    return all;
}
}  // namespace p1::ui
