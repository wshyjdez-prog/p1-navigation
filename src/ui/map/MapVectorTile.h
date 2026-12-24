#pragma once
// 矢量瓦片里的地图内容，服务端写、客户端读（docs/server-api.md 第 4.1 节）。三个图层：
//   · buildings：带高度的建筑，只在 kBuildingTileZoom 级。每栋都是完整的，伸到几个瓦片里就在这几个瓦片中各写一次；
//     own 为 true 的那一份属于建筑中心所在的瓦片。
//   · labels：地名的位置；瓦片 z 级包含底图 z+kLabelLevels 级为止会出现的名称，kAllLabelsZoom 级起包含全部。
//     桌面程序最多取到 kAllLabelsZoom 级：再往上的瓦片要等服务端准备好 3D 建筑。
//   · label_roads：道路名所在道路的走向，编号与 labels 相同。
// 精度：16 级瓦片一格约 0.037 米，小于 3D 网格的 0.05 米，所以读回的建筑与服务端索引完全相同。
#include "BuildingIndex.h"
#include "SceneLabels.h"

#include <QByteArray>
#include <QVector>

namespace p1::ui {

inline constexpr int kVectorTileExtent = 16384;
inline constexpr int kLabelLevels = 2, kAllLabelsZoom = 15;
inline constexpr int kMaxVectorZoom = kBuildingTileZoom;
// 瓦片内容的版本；改变格式时递增，客户端的缓存随之失效。
inline constexpr int kVectorTileVersion = 1;

struct TileContent {
    QVector<SceneLabel> labels;
    QVector<renderer::BuildingShape> own;   // 相对本瓦片的原点，同 readBuildingTile()
    QVector<renderer::BuildingShape> near;  // 中心在别处、伸进本瓦片的建筑，也相对本瓦片的原点
};

// 从建筑索引读出瓦片 (x, y) 的 own 和 near。
void readBuildingsAround(const QString& index, int x, int y, TileContent* content);

QByteArray encodeMapTile(int z, int x, int y, const TileContent& content);
// near 不读出。内容不合法时抛出 std::runtime_error。
TileContent decodeMapTile(int z, int x, int y, const QByteArray& bytes);

}  // namespace p1::ui
