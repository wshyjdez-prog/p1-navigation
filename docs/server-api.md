# 服务端接口文档（p1-map-server，/api/v1）

负责人：1 号。方案见 [服务端方案](server-plan.md)，部署见 [部署说明](server-deployment.md)。

| 接口 | 状态（2026-12-24） |
| --- | --- |
| `/health`、`/datasets`、`/datasets/{id}/file` | **已实现**（阶段 1） |
| `/datasets/{id}/deltas/{sha256}`（2026-12-26 新增） | **已实现**，1.1.0 版服务端没有 |
| `/tiles/…`（`.png`；3D 用的 `.mvt` 为 2026-12-24 新增）、`/datasets/{id}/pois`、`/datasets/{id}/pois/search`、`/routes` | **已实现**（阶段 2） |
| `/navigation/sessions` 及其 `locations`、`snapshot`、`events`、`actions` | **已实现**（阶段 3） |
| `/voice/commands` | **已实现**（阶段 4）；`alternatives` 和“从…到…”为 2026-12-26 新增 |
| `/datasets/{id}/pois/names`（2026-12-26 新增） | **已实现**，1.1.0 版服务端没有 |

接口已全部实现；网址写错时返回 404 `NOT_FOUND`。文中示例的数值和地点只用来说明格式。标有“新增”的内容不在最初的接口草案里，1 号已于 2026-12-24 一并确认；标有“阶段 3 新增”“阶段 4 新增”的是实现时补充的，只增加字段、可选参数或说明。

## 1. 通用约定

| 项目 | 约定 |
| --- | --- |
| 地址 | 默认 `http://127.0.0.1:8090/api/v1`；公网必须经 HTTPS 反向代理 |
| 格式 | JSON、UTF-8；字段名用小驼峰；客户端应忽略不认识的字段 |
| 坐标 | WGS84 度，字段名固定为 `latitude`、`longitude`，不使用数组或“x/y” |
| 单位 | 距离米（`…Meters`）、速度米/秒（`…Mps`）、角度度（正北为 0，顺时针）、限速公里/小时（`…Kmh`） |
| 时间 | Unix 毫秒（`…Ms`） |
| 缺失值 | 写 `null`，不用 0 或 -1 代替 |
| 编号 | 都是字符串；会话编号是 128 位随机数，不可猜测 |
| 兼容 | `/api/v1` 内只增加字段，不改含义、不删字段 |

### 1.1 令牌

- 请求头：`Authorization: Bearer <令牌>`。令牌只从服务端环境变量 `P1_SERVER_TOKEN` 读取。
- 监听 127.0.0.1 时可以不设令牌；设了就必须带。监听其他地址而没有令牌，或令牌少于 32 个字符时，服务端拒绝启动。
- 没有设令牌时，只接受 `Host` 为本机地址的请求，否则返回 400。这样可以防止网页借域名解析访问本机服务。
- 不接受放在网址里的令牌，避免进入日志。
- `/health` 不带令牌也能访问，但只返回最少信息。

### 1.2 请求限制

| 限制 | 默认值 | 超出时 |
| --- | --- | --- |
| 请求头 | 8 KiB | 431 |
| 请求体 | 64 KiB | 413 |
| 分块传输（`Transfer-Encoding`） | 不接受，须带 `Content-Length` | 411 |
| 请求频率 | 每个来源地址每秒 50 次（可用启动参数调整），短时间可到 100 次；瓦片单独计数，每秒 200 次，短时间可到 400 次 | 429，带 `Retry-After` |
| 同时导航的会话 | 8 个（可用启动参数调整） | 429 `SESSION_LIMIT` |
| 同时连接 | 256（每个客户端会保持十几个连接） | 503 |
| 同时下载 | 4 | 503，带 `Retry-After` |
| 连接无数据 | 30 秒 | 关闭连接 |

客户端断开连接，即视为取消：服务端停止对应的瓦片、搜索或规划计算。

带正文的请求必须使用 `Content-Type: application/json`，否则返回 400。这样其他网站的网页表单无法借用户的浏览器提交请求。

瓦片、规划（含创建会话）、导航操作、导航等待和其他接口分别使用各自的线程，互不阻塞。某一类等待的请求过多时返回 503 `SERVER_BUSY`（瓦片 256 个，规划和其他接口 32 个，导航操作 64 个，导航等待 128 个）。

### 1.3 错误格式

所有非 2xx 响应（304 除外）使用同一格式：

```json
{
  "error": {
    "code": "NO_ROAD_NEARBY",
    "message": "起点 500 米内没有可通行道路，请靠近道路重选",
    "requestId": "f3b0c1d2",
    "retryable": false,
    "details": { "field": "origin" }
  }
}
```

`message` 可以直接显示给用户；程序只判断 `code`。每个响应都带 `X-Request-Id` 头，便于对照日志。

| HTTP | code | 含义 | 可重试 |
| --- | --- | --- | --- |
| 400 | `INVALID_REQUEST` | JSON 无法解析、缺字段、类型或范围错误 | 否 |
| 400 | `INVALID_TILE` | 瓦片层级或行列号不合法 | 否 |
| 401 | `UNAUTHORIZED` | 缺少令牌或令牌错误 | 否 |
| 404 | `NOT_FOUND` | 接口不存在 | 否 |
| 404 | `DATASET_NOT_FOUND` | 没有这个数据集（编号含非法字符也返回这个） | 否 |
| 404 | `TILE_NOT_FOUND` | 瓦片在数据范围之外 | 否 |
| 404 | `ROUTE_EXPIRED` | 路线编号不存在或已过期，请重新规划 | 否 |
| 404 | `SESSION_NOT_FOUND` | 没有这个导航会话 | 否 |
| 405 | `METHOD_NOT_ALLOWED` | 方法不支持 | 否 |
| 409 | `DATASET_CHANGED` | 数据集已更新，请重新获取列表 | 否 |
| 409 | `ACTION_NOT_ALLOWED` | 当前状态不能执行该动作 | 否 |
| 410 | `SESSION_ENDED` | 会话已停止、到达后关闭或闲置过期 | 否 |
| 411 / 413 / 431 | `LENGTH_REQUIRED` / `BODY_TOO_LARGE` / `HEADERS_TOO_LARGE` | 见 1.2 节 | 否 |
| 416 | `RANGE_NOT_SATISFIABLE` | 续传位置超出文件 | 否 |
| 422 | `NO_ROAD_NEARBY` | 起点或终点 500 米内没有可通行道路 | 否 |
| 422 | `NO_ROUTE` | 两点之间没有可走的路线 | 否 |
| 422 | `POINTS_TOO_CLOSE` | 起终点吸附到同一位置 | 否 |
| 422 | `AREA_TOO_LARGE` | 两点间路网超出规模上限 | 否 |
| 429 | `RATE_LIMITED` | 请求过于频繁 | 是 |
| 429 | `SESSION_LIMIT` | 同时在线的导航会话已满 | 是 |
| 503 | `SERVER_BUSY` | 计算队列已满或内存达到上限 | 是 |
| 503 | `MAP_PREPARING` | 该地图的底图索引还在准备，或刚更新的文件还在核对 | 是 |
| 504 | `TIMEOUT` | 计算超时 | 是 |
| 500 | `INTERNAL` | 未预期的错误，不返回内部细节 | 是 |

### 1.4 建议的客户端超时

| 接口 | 服务端上限 | 客户端超时 |
| --- | --- | --- |
| `/health`、列表、快照、定位、动作 | 5 秒 | 8 秒 |
| 搜索、文字指令 | 10 秒 | 15 秒 |
| 瓦片 | 15 秒 | 连续 20 秒没有进展；不限总时长，否则网络慢时总是从头再来 |
| 路径规划、创建会话 | 60 秒 | 65 秒 |
| 事件长轮询 | `waitMs` + 5 秒 | `waitMs` + 10 秒 |
| 文件下载 | 不限总时长 | 30 秒无数据视为中断，再续传 |

换了网络或休眠唤醒后，旧连接可能既不通也不报错。请求超时后应改用新连接，不要再取用同一批闲置连接；正在等待的事件长轮询也应重新发起。使用 HTTP/2 时，取消请求不会关闭连接，要用 PING 检查，或只用 HTTP/1.1。

## 2. 服务状态

### GET /health

不带令牌：

```json
{ "service": "p1-map-server", "apiVersion": "1", "status": "ok", "serverTimeMs": 1798095600000 }
```

带有效令牌（或本机免令牌）时，另外返回：

```json
{
  "version": "1.1.0",
  "uptimeMs": 86400000,
  "datasets": 2,
  "sessions": { "active": 1, "max": 8 },
  "limits": { "maxBodyBytes": 65536, "maxDownloads": 4, "maxSamplesPerRequest": 20, "maxEventWaitMs": 25000, "maxTextLength": 200 }
}
```

`status` 为 `ok` 或 `degraded`（内存达到上限，暂不接受新的规划和导航）。

客户端连接时必须检查 `service` 和 `apiVersion`。G6 组的服务也使用 `/api/v1/navigation/sessions`，但字段不同，两者不能混用。

## 3. 数据集

### GET /datasets

```json
{
  "datasets": [
    {
      "id": "singapore",
      "name": "新加坡",
      "version": "2026.12.24",
      "versionCode": 20261224,
      "sizeBytes": 192638976,
      "sha256": "<64 位十六进制>",
      "format": "osm-sqlite",
      "formatVersion": 2,
      "features": ["roads", "pois", "areas", "turnRestrictions", "nodeAccess", "trafficSignals", "railways", "buildingHeights"],
      "bounds": { "minLatitude": 1.1432, "minLongitude": 103.5593, "maxLatitude": 1.5085, "maxLongitude": 104.1127 },
      "center": { "latitude": 1.2900, "longitude": 103.8500 },
      "createdAtMs": 1798041545907,
      "license": "ODbL-1.0",
      "attribution": "© OpenStreetMap contributors",
      "routeModes": ["general", "driving", "fastest", "fewerSignals"],
      "tiles": { "minZoom": 0, "maxZoom": 18, "sizes": [256, 384, 512], "themes": ["light", "dark"], "revision": "28a5a2818b4c-10" },
      "vectorTiles": { "minZoom": 0, "maxZoom": 16, "revision": "28a5a2818b4c-v1.1", "attribution": "部分建筑高度据 3D-GloBFP 估算" }
    }
  ]
}
```

- `id` 只含 `A-Z a-z 0-9 _ -`，最长 64 个字符，与离线包编号规则相同。
- `bounds` 是道路的实际范围，不用源文件头里的范围：新加坡源文件头写的是东经 80.6–140.7 度，明显过大。
- `formatVersion` 是现有导入格式的版本。`features` 说明文件里实际有哪些内容，因为部分表是后来加入的，格式版本没有随之改变。客户端不支持该 `formatVersion` 时拒绝下载；缺少某项 `features` 时允许下载，但要提示缺少的功能。
- `routeModes`（2026-12-24 新增）是这张地图可用的路线模式，含义见第 6 节。没有 `trafficSignals` 的地图不含 `fewerSignals`。1.0.0 版服务端没有这个字段，客户端按只有 `general`、`driving` 处理。
- `tiles.revision` 由数据的 SHA-256 前 12 位和绘制样式版本组成，数据或样式变化时改变。
- `vectorTiles`（2026-12-24 新增）说明 3D 建筑和地名瓦片（第 4.1 节）的层级和版本，它的 `revision` 与底图的不同。没有这个字段的是 1.0.0 版服务端，客户端应停用 3D 并说明原因。显示 3D 建筑时，界面还要写明这里的 `attribution`。
- `deltas`（2026-12-26 新增，可选）列出更新包：`[{ "fromSha256": "<旧文件的 SHA-256>", "sizeBytes": 4675664, "sha256": "<更新包的 SHA-256>" }]`。目前只提供由上一个发布版本更新的一项；第一次发布、两版差别太大或更新包损坏时没有这个字段，客户端下载整份。
- `bounds`、`center`、`createdAtMs` 未知时为 `null`。
- 支持 `ETag` 和 `If-None-Match`，未变化时返回 304。
- 服务端只列出由 `p1-map-publish` 生成、大小和 SHA-256 与清单一致的数据；文件被改动后不再列出。

### GET /datasets/{id}/file

返回整个 SQLite 文件，`Content-Type: application/vnd.sqlite3`。同时支持 `HEAD`。

| 请求头 | 说明 |
| --- | --- |
| `Range: bytes=<起点>-` | 从指定位置续传，返回 206；只支持单段 |
| `If-Range: "<sha256>"` | 与 `Range` 一起使用；文件已更新时返回 200 和完整内容 |

响应头包含 `Accept-Ranges: bytes`、`Content-Length`、`ETag: "<sha256>"`，206 时另有 `Content-Range`。

客户端流程：

1. 从列表取得大小和 SHA-256，检查磁盘空间。
2. 下载到临时文件；中断后用 `Range` + `If-Range` 续传。
3. 续传请求收到 200，说明服务端文件已更新：放弃已下载部分，重新获取列表。
4. 校验大小、SHA-256 和 `formatVersion`，通过后原子改名启用；失败时保留旧版本。

### GET /datasets/{id}/deltas/{sha256}

2026-12-26 新增。返回更新包，`Content-Type: application/zstd`。`{sha256}` 是本机旧文件的 SHA-256，即列表中的 `fromSha256`。`HEAD`、`Range`、`If-Range`、`ETag` 的用法与下载整份相同；没有适用的更新包时返回 404 `NOT_FOUND`。

- 更新包是一个 zstd 帧，以旧文件的全部内容为前缀（`ZSTD_DCtx_refPrefix`，相当于 `zstd -d --long=31 --patch-from=旧文件`）。
- 合并结果与列表中的新文件逐字节相同，必须核对它的大小和 `sha256` 后才能启用。
- 更新包不存在、损坏，或合并结果不符时，改为下载整份。

更新地图时，服务端一次性换成新文件；正在进行的下载继续收完旧文件，不受影响。同时下载数已满时返回 503 `SERVER_BUSY`。

## 4. 在线底图

### GET /tiles/{dataset}/{z}/{x}/{y}.png

标准 Web Mercator 瓦片（XYZ，y 自上而下），可直接用于常见的安卓地图控件。

| 参数 | 取值 | 默认 | 说明 |
| --- | --- | --- | --- |
| `theme` | `light` / `dark` | `light` | 明暗主题 |
| `size` | 256 / 384 / 512 | 256 | 图片边长，对应客户端的清晰度 低 / 中 / 高 |
| `names` | `true` / `false` | `true` | 是否绘制道路和地点名称 |
| `v` | 列表中的 `tiles.revision` | 无 | 带上后可长期缓存 |

- 带正确的 `v`：`Cache-Control: private, max-age=31536000, immutable`。
- 不带 `v`：`Cache-Control: private, max-age=300`，并提供 `ETag`。
- `v` 与当前版本不符：409 `DATASET_CHANGED`。
- 层级 0–18；数据范围之外返回 404 `TILE_NOT_FOUND`，客户端显示底色即可（浅色 `#E8EBF1`，深色 `#15283A`）。
- 新地图第一次使用前要建立索引，约几秒。期间返回 503 `MAP_PREPARING`，客户端按 `Retry-After` 重试。
- 网址中的行列号能反映用户在看哪里，反向代理应关闭 `/tiles/` 的访问日志。
- 界面必须显示列表中的 `attribution`。

### 4.1 3D 建筑和地名：GET /tiles/{dataset}/{z}/{x}/{y}.mvt（2026-12-24 新增）

[Mapbox Vector Tile 2.1](https://github.com/mapbox/vector-tile-spec/tree/master/2.1) 格式，`Content-Type: application/vnd.mapbox-vector-tile`，`extent` 为 16384。行列号与底图相同，层级 0–16；更大的比例沿用 16 级。倾斜的地图用它配合 `names=false` 的底图：文字由客户端画，才能始终正着显示。

| 图层 | 类型 | 层级 | 属性 |
| --- | --- | --- | --- |
| `buildings` | 面 | 只在 16 级 | `height` 楼顶高度（米）、`min_height` 底部高度（米）、`own` 中心是否在本瓦片 |
| `labels` | 点 | 0–16 | `name`、`class`（`road`、`landuse`、`green`、`water`、`building`）、`min_zoom` 从哪一级开始显示、`weight` 重要程度，越大越优先 |
| `label_roads` | 线 | 0–16 | 无。编号与 `labels` 中同一道路名称的相同，用来计算文字方向 |

- 一栋楼完整地写进它伸到的每张瓦片。逐张显示的地图控件直接画即可；自己汇总的客户端只取 `own` 为真的，避免重复。
- `min_zoom` 按 256 像素的瓦片计。按 512 像素分级的控件（如 MapLibre）比例值小 1，应显示 `min_zoom ≤ zoom + 1` 的名称。z 级瓦片含有 `min_zoom ≤ z + 2` 的名称，15 级起包含全部。
- 高度取自地图标注；没有标注，或标注不可靠时，用随服务端分发的 3D-GloBFP 估算文件（目前只有武汉和新加坡）。两处都没有的建筑不在瓦片里，只画在底图上。高度仅供显示。
- 参数只有 `v`（取 `vectorTiles.revision`）；缓存头、`ETag`、404 和 409 的规则与底图相同。层级大于 16 返回 400 `INVALID_TILE`。
- 服务端先准备全部底图，再准备 3D 建筑。期间 16 级返回 503 `MAP_PREPARING`，其他层级不受影响；准备失败时 16 级返回 500 `INTERNAL`，平面地图照常使用。

## 5. 地点搜索

### GET /datasets/{id}/pois

用于不带位置的查询。

| 参数 | 说明 |
| --- | --- |
| `query` | 名称包含的文字，1–100 个字符 |
| `category` | 口语类别（如“停车场”）或标签（如 `amenity:parking`） |
| `limit` | 1–50，默认 20 |

`query` 和 `category` 必须且只能填一个；`category` 不认识时返回 400。结果按到数据集中心的距离排序。

### POST /datasets/{id}/pois/search（新增）

按位置由近到远搜索。位置放在请求体里，不放在网址里，因为网址会进入代理和访问日志。

```json
{ "query": "黄鹤楼", "category": null, "origin": { "latitude": 30.5900, "longitude": 114.3000 }, "limit": 20 }
```

两个接口的响应相同：

```json
{
  "pois": [
    {
      "id": "1:123456789",
      "name": "黄鹤楼",
      "category": "tourism",
      "kind": "attraction",
      "kindLabel": "景点",
      "latitude": 30.5446,
      "longitude": 114.3023,
      "distanceMeters": 5053.1
    }
  ],
  "truncated": false
}
```

`id` 为 `<OSM 类型>:<OSM 编号>`，类型 0 为点、1 为路、2 为关系。`distanceMeters` 是直线距离，GET 时为 `null`。按类别搜索时最远查到 100 公里。

### POST /datasets/{id}/pois/names（2026-12-26 新增）

附近的地点名称，用作语音识别的词表。

```json
{ "origin": { "latitude": 30.5900, "longitude": 114.3000 }, "limit": 3000 }
```

```json
{ "names": ["黄鹤楼", "武汉长江大桥"] }
```

名称不重复，由近到远排列；只含 2 到 10 个汉字的名称，繁体转为简体，不含公交站台。`limit` 必填，1–3000。客户端在打开地图、或离开上次的位置超过 3 公里后重新获取。

## 6. 路径规划

### POST /routes

```json
{
  "datasetId": "singapore",
  "origin": { "latitude": 1.2900, "longitude": 103.8500 },
  "destination": { "latitude": 1.3000, "longitude": 103.8400 },
  "mode": "driving"
}
```

| `mode` | 路线 |
| --- | --- |
| `general` | 一般路线，可以走所有道路 |
| `driving` | 路程最短的行车路线，遵守转向限制和通行限制 |
| `fastest` | 时间最短的行车路线，规则同上 |
| `fewerSignals` | 少红绿灯的行车路线：每经过一个信号路口按多花 30 秒计算，总用时不超过 `fastest` 的 1.25 倍 |

`fastest`、`fewerSignals` 为 2026-12-24 新增。请求这张地图没有的模式（见 `routeModes`），或 1.0.0 版服务端不认识的模式，返回 400 `INVALID_REQUEST`。

```json
{
  "datasetId": "singapore",
  "datasetVersionCode": 20261224,
  "mode": "driving",
  "algorithm": "A*",
  "distanceMeters": 2150.4,
  "estimatedSeconds": 214.6,
  "signalJunctions": 5,
  "polyline": [
    { "latitude": 1.29001, "longitude": 103.85002 },
    { "latitude": 1.29044, "longitude": 103.84971 }
  ],
  "maneuvers": [
    {
      "index": 0,
      "type": "turnLeft",
      "instruction": "左转，进入某某路",
      "roadName": "某某路",
      "distanceFromStartMeters": 320.5,
      "polylineIndex": 12,
      "latitude": 1.2921,
      "longitude": 103.8489
    }
  ],
  "speedLimits": [
    { "fromMeters": 0, "toMeters": 900, "limitKmh": 50, "roadName": "某某路" }
  ],
  "roads": [
    { "fromMeters": 0, "toMeters": 320.5, "name": "某某街", "lanes": 4, "turnLanes": ["left", "through", "through;right"] },
    { "fromMeters": 320.5, "toMeters": 2150.4, "name": "某某路", "lanes": null, "turnLanes": [] }
  ],
  "warnings": [
    { "code": "PASSES_PRIVATE_ACCESS", "message": "路线经过标注为禁止或私有通行的门禁节点" }
  ]
}
```

- 坐标保留 7 位小数，距离保留 1 位小数。
- 同样的数据、起终点和模式，结果与桌面程序离线规划相同：都按起终点外扩 3 公里取路网；这样会超出路网上限的较长路线用 1 公里；不通时扩大到 4、8 公里，再改用分级路网。
- `algorithm` 目前总是 `A*`。桌面程序的 CH 和双向 A* 只影响速度，路线长度相同。
- `maneuvers[].type`：`turnLeft`、`turnRight`、`slightLeft`、`slightRight`、`sharpLeft`、`sharpRight`、`uTurn`、`other`、`arrive`。客户端遇到未知类型时显示 `instruction` 文字。
- `speedLimits` 不在 `general` 返回，没有标注的道路不推测。
- `estimatedSeconds`（新增）按限速估算；没有标注限速的道路按等级取常见限速。不含等红绿灯、转弯和实时路况，不能当作实际到达时间。
- `signalJunctions`（新增）是经过的信号路口数，同一路口的多个红绿灯算一个。`general` 和没有红绿灯数据的地图为 `null`。
- `roads`（2026-12-24 新增）是沿路线依次经过的道路，首尾相接，所有模式都返回。`name` 为空表示没有名称。`lanes` 是整条道路的车道数，没有标注时为 `null`。`turnLanes` 是行驶方向上从左到右的车道，写法与 OpenStreetMap 的 `turn:lanes` 相同，一条车道有多个方向时用分号隔开；没有标注时为空数组。导航快照中的 `route` 也有这一项。
- 旧客户端会忽略这些新字段，不受影响。

| `warnings[].code` | 含义 |
| --- | --- |
| `PASSES_PRIVATE_ACCESS` | 没有别的走法，路线经过禁止或私有通行的门禁 |
| `REDUCED_DETAIL` | 远距离路线，中段只使用主干道，可能不是严格最短 |
| `AREA_EXPANDED` | 路线绕出了起终点附近区域 |

响应还包含 `routeId` 和 `expiresAtMs`（阶段 3 起）：路线在服务端内存中保留 10 分钟，可用 `routeId` 创建导航会话，保证显示的路线就是导航的路线，也不必重新计算。保留的路线过多时会提前丢弃最早的，这时创建会话返回 `ROUTE_EXPIRED`，改用起终点创建即可。

## 7. 在线导航

### 7.1 创建会话：POST /navigation/sessions

```json
{ "clientRequestId": "c1f7…", "routeId": "r_5Qm…" }
```

也可以不用 `routeId`，改传 `datasetId`、`origin`、`destination`、`mode`。这时响应的快照里带有完整的 `route`。

`clientRequestId`（新增）由客户端随机生成，8–64 个字母、数字、点、下划线或连字符，可以省略。网络重试时使用相同的值，服务端返回同一个会话，不会重复创建。

响应 201：`{ "sessionId": "n_8c…", "snapshot": { … } }`，快照格式见 7.3 节。

- 默认最多同时 8 个会话，已满时返回 429 `SESSION_LIMIT`。
- 创建后开始准备匹配用的路网，这段时间 `preparing` 为 `true`，可以先上传定位。
- 闲置 5 分钟（没有任何请求）自动结束；暂停中的会话为 30 分钟。
- 定位只保存在会话内存中，会话结束立即清除。

### 7.2 上传定位：POST /navigation/sessions/{id}/locations

```json
{
  "source": "gps",
  "samples": [
    {
      "sequence": 41,
      "timestampMs": 1798095601000,
      "latitude": 1.29011,
      "longitude": 103.84995,
      "horizontalAccuracyMeters": 8.0,
      "speedMps": 9.2,
      "bearingDegrees": 271.0
    }
  ]
}
```

- `source`：`gps` 或 `simulated`，快照中原样返回，模拟定位不会被当成真实定位。
- 每次 1–20 个点；建议每秒 1 个。精度、速度、方向可以为 `null`。
- `sequence` 和 `timestampMs` 必须递增。重复或更旧的点会被忽略，因此可以放心重发。
- 服务端只用时间差，不要求客户端时钟准确。
- 开始时、中断超过 5 秒后和继续导航后，需要至少两个点才能匹配。
- 几个点同时到达而来不及逐个匹配时，只处理其中最新的点。

响应 202：`{ "acceptedSequence": 41, "lastEventSequence": 17 }`。

### 7.3 快照：GET /navigation/sessions/{id}/snapshot

```json
{
  "sessionId": "n_8c…",
  "serverTimeMs": 1798095601100,
  "status": "navigating",
  "message": null,
  "paused": false,
  "preparing": false,
  "locationLost": false,
  "rerouting": false,
  "wrongWay": false,
  "deviating": false,
  "source": "gps",
  "routeRevision": 1,
  "processedSequence": 41,
  "position": { "latitude": 1.29010, "longitude": 103.84996, "bearingDegrees": 270.5, "speedMps": 9.2, "horizontalAccuracyMeters": 8.0, "sequence": 41 },
  "distanceToRouteMeters": 1.8,
  "remainingDistanceMeters": 2040.2,
  "estimatedRemainingSeconds": 245,
  "nextManeuver": { "index": 0, "type": "turnLeft", "instruction": "左转，进入某某路", "roadName": "某某路", "displayText": "前方210米左转进入某某路", "distanceMeters": 210.3 },
  "lastEventSequence": 17,
  "route": null
}
```

| 字段 | 说明 |
| --- | --- |
| `status` | `navigating`、`offRoute`（已确认偏航，正在或等待重算）、`arrived` |
| `message` | 阶段 3 新增。最近的定位无法匹配时的说明，可直接显示；正常时为 `null` |
| `deviating` | 阶段 3 新增。最近一个点偏离路线，还没有确认偏航 |
| `processedSequence` | 阶段 3 新增。最近处理完的定位点；`position.sequence` 小于它，说明之后的点没有匹配成功。匹配成功的位置会立即给出，这时 `position.sequence` 可能暂时比它大 |
| `position` | 地图匹配后的位置；首次匹配前为 `null` |
| `estimatedRemainingSeconds` | 与现有界面一致，按固定 30 公里/小时估算，不是实时路况 |
| `nextManeuver.type` | 同第 6 节，另有 `straight`：前方没有转弯，直行到终点 |
| `nextManeuver.displayText` | 阶段 3 新增。包含距离的完整提示，与 Linux 端转向卡的文字相同 |
| `route` | 默认 `null`。请求带 `?knownRouteRevision=N` 且路线已变化时，返回与第 6 节相同结构的完整路线 |

可选参数（阶段 3 新增）：`positionSequence=N&waitMs=M`（M 为 0–5000）。服务端等到第 N 个定位点处理完再返回，最多等 M 毫秒。上传定位后立即这样请求，就能及时得到匹配位置，不必反复查询。暂停中或已到达时立即返回。

### 7.4 事件：GET /navigation/sessions/{id}/events?after=N

| 参数 | 说明 |
| --- | --- |
| `after` | 上次收到的最大 `sequence`，首次为 0 |
| `waitMs`（新增） | 0–25000。没有新事件时最多等待这么久再返回，减少轮询；默认 0 |

```json
{
  "serverTimeMs": 1798095602000,
  "events": [
    {
      "sequence": 18,
      "timestampMs": 1798095601900,
      "type": "announcement",
      "announcement": { "text": "前方200米左转，进入某某路", "urgent": false, "validForMs": 8000 }
    }
  ],
  "lastSequence": 18,
  "missed": false
}
```

| `type` | 说明 |
| --- | --- |
| `sessionStarted` | 会话已建立 |
| `announcement` | 需要播报的文字，包括转弯、限速、偏航、到达 |
| `offRoute` / `rerouting` | 判定偏航 / 开始重算（重算没有成功时，约 10 秒后可能再次开始） |
| `routeUpdated` | 路线已更换，附 `routeRevision`；客户端再取快照中的路线 |
| `rerouteFailed` | 没有换路线，继续使用原路线，附 `message`；包括车辆已自行回到原路线 |
| `locationLost` / `locationRecovered` | 5 秒没有定位 / 定位恢复 |
| `paused` / `resumed` / `arrived` | 状态变化 |
| `stopped` | 会话结束，附 `reason`：`client`、`arrived`、`idle`、`serverShutdown`、`error`；之后不再有任何事件 |

播报不重复的规则：

1. 客户端记住已播报的最大 `sequence`，不播报小于或等于它的事件。
2. `serverTimeMs - timestampMs` 大于 `validForMs` 时不播报，避免断线重连后补播过期提示。
3. 播报只来自 `announcement`，客户端不再根据 `offRoute` 等事件自行生成语音。

`validForMs`：普通提示 8 秒，紧急提示 5 秒，到达提示 60 秒。

同一会话只需要一个等待者：新的等待请求到达时，之前的立即返回空列表。会话结束后 60 秒内仍可取走尚未收到的事件（最后一条是 `stopped`），取完后返回 410 `SESSION_ENDED`。

服务端保留最近 500 条事件。`after` 太旧时返回 `"missed": true`，客户端应重新获取快照。

### 7.5 动作：POST /navigation/sessions/{id}/actions

```json
{ "clientActionId": "a_31…", "action": "reroute", "destination": { "latitude": 1.3100, "longitude": 103.8300 } }
```

| `action` | 说明 |
| --- | --- |
| `pause` / `resume` | 暂停 / 继续；重复执行返回当前状态，不报错 |
| `reroute` | 从当前位置重新规划；带 `destination` 时同时更换目的地。响应立即返回，结果见 `routeUpdated` 或 `rerouteFailed` 事件；失败时原路线不变。到达后返回 409 `ACTION_NOT_ALLOWED` |
| `stop` | 结束会话并清除定位；重复执行返回 200 |

响应 200：`{ "status": "navigating", "paused": false, "lastEventSequence": 20 }`。

`clientActionId`（新增）避免网络重试时重复执行，格式同 `clientRequestId`，可以省略。

### 7.6 断线重连

1. 网络恢复后，用原 `sessionId` 获取快照，带 `knownRouteRevision`。
2. 从最后收到的 `sequence` 继续取事件，按 7.4 节规则播报。
3. 继续上传最新定位；断线期间的旧点不必补传。
4. 处理完一批事件后才更新“最后收到的 `sequence`”。例如收到 `arrived` 后还要取最终快照，这时断网，重连后应能再次收到这条事件。
5. 收到 410 `SESSION_ENDED`，或服务端重启后收到 404 `SESSION_NOT_FOUND` 时，提示用户并从当前位置重新规划。

## 8. 文字指令

### POST /voice/commands

客户端已在本机把语音识别成文字，这里只接收文字。接口不接受音频，请求类型不是 `application/json` 时返回 400。

```json
{
  "text": "导航到最近的加油站",
  "alternatives": ["导航到最近的加油占"],
  "datasetId": "singapore",
  "sessionId": null,
  "mode": "driving",
  "position": { "latitude": 1.2900, "longitude": 103.8500 },
  "start": null,
  "destination": { "latitude": 1.3000, "longitude": 103.8400 },
  "viewCenter": { "latitude": 1.2900, "longitude": 103.8500 }
}
```

`text` 为 1 到 200 个字符。`alternatives` 可省略（2026-12-26 新增）：同一句话的其他识别结果，按可信程度排列，最多 10 个，每个 1 到 200 个字符；客户端不得放入含收藏名称的候选。`position`、`start`、`destination`、`viewCenter`、`sessionId` 都可以为 `null`；`mode` 省略时为 `general`；这里只有 `general` 和 `driving` 两种，时间最短和少红绿灯都填 `driving`。服务端不保存这些内容，也不写入日志。

- `position` 是当前位置，没有定位权限时为 `null`。查找地点时依次以当前位置、起点、地图中心为参照；“最近的…”不使用地图中心。
- `sessionId` 只在正在在线导航时填写（阶段 4 说明）。没有给出 `position` 或 `destination` 时，使用会话中的车辆位置和目的地。会话已结束返回 410，不存在返回 404。

```json
{
  "understood": true,
  "intent": "navigateToNearby",
  "intentName": "导航到最近的地点",
  "arguments": { "place": "加油站" },
  "candidates": [
    { "name": "某某加油站", "kindLabel": "加油站", "latitude": 1.2950, "longitude": 103.8470, "distanceMeters": 648.2 }
  ],
  "needsConfirmation": true,
  "confirmationPrompt": "要把目的地改为某某加油站吗？",
  "speech": { "text": "找到某某加油站，距当前位置约650米。要把目的地改为这里吗？", "urgent": false },
  "speechOnConfirm": { "text": "正在规划去某某加油站的路线并开始导航", "urgent": false },
  "actions": [
    { "type": "setDestination", "candidateIndex": 0 },
    { "type": "startNavigation" }
  ]
}
```

- `needsConfirmation` 为 `true` 时，客户端先询问用户，确认后才执行 `actions`；取消则什么都不做。服务端不保存待确认的状态。
- 需要确认的情况：已有目的地或正在导航时更换目的地；清除路线；地点来自后面的候选，或者名称只是读音相近（`confirmationPrompt` 为“你是说…吗？”）。第一次设置目的地，且听到的名称相同或读音相同时，不用确认。
- 名称找不到时按读音查找（不分声调，平翘舌、前后鼻音、n/l 视为相同），不再改用最近的同类地点。
- 否定的话（如“不要停止导航”）一律当作听不懂，不看 `alternatives`。
- “从武汉大学到黄鹤楼”（`routeBetween`，2026-12-26 新增）：`arguments` 为 `place`（起点）和 `destination`，动作依次为 `setStart`、`setDestination`、`planRoute`；导航中不能使用。
- 听不懂时返回 200，`understood` 为 `false`，`actions` 为空，`speech` 给出提示，不猜测意图。
- 听懂了但缺少条件（例如没有位置又要找“最近的”），`understood` 为 `true`，`actions` 为空，`speech` 说明缺什么。
- `speech` 可以为 `null`（阶段 4 说明）：例如“开始导航”，开始后由导航自己播报。
- 没有起点但有当前位置时，`candidates` 中另有一项“我的位置”，并多一个 `setStart` 动作。
- 从收到回答到用户确认，如果起终点、地图或导航状态已经改变，客户端不应再执行，请用户再说一遍。

| `actions[].type` | 参数 | 客户端执行 |
| --- | --- | --- |
| `setStart` / `setDestination` | `candidateIndex` | 设置起点 / 终点 |
| `planRoute` / `startNavigation` | 无 | 规划 / 规划并开始导航 |
| `navigationAction` | `action`：`pause`、`resume`、`stop`、`reroute` | 有会话时调用 7.5 节；`reroute` 在没有导航时表示重新规划并开始导航 |
| `clearRoute` / `showRouteOverview` | 无 | 清除 / 显示全程 |
| `setRouteMode` | `mode` | 切换模式并按需重新规划 |
| `setTheme` / `setVoiceGuidance` / `zoom` | `dark`、`enabled`、`in`（布尔值） | 本机设置 |
| `locateMe` | `asStart` | 本机定位，成功后可设为起点 |
| `saveFavorite` | `name`，可为 `null` | 存入本机收藏；没有名称时由客户端起名 |
| `speakRemaining` | 无 | 播报本机快照中的剩余距离 |

### 8.1 在本机执行的指令

服务端能理解现有全部 25 种指令，但下列 13 种由客户端先在本机识别并执行，断网也可用：

暂停导航、继续导航、停止导航、放大、缩小、打开播报、关闭播报、深色主题、浅色主题、路线总览、还有多远、收藏这里、定位我的位置。

其中暂停、继续、停止在本机生效后，再通过 7.5 节同步到服务端；同步失败时重试，并提示用户。

收藏地点只保存在本机，不上传。所以“导航到公司”这类指令，客户端先查本机收藏，没有找到才发给服务端。“最近的…”不查收藏。“从公司到黄鹤楼”只有一端是收藏时，客户端把收藏名换成“这里”、把收藏的坐标填入 `position` 再发送，名称不发送。

等待确认时，“确认”“确定”“好的”“取消”“不用了”等回答也在本机处理，不发给服务端。

### 8.2 公用规则文件（阶段 4 新增）

安卓客户端要在本机识别这 13 种指令，规则不能与 Linux 不同，所以整理成两个文件，由 Linux 程序生成并在测试中检查。2027-01-01 起为版本 3（`version`），与版本 2 不兼容：

| 文件 | 内容 |
| --- | --- |
| `resources/voice/command-rules.json` | 识别前的文字整理（`normalize`：繁体转简体，去掉标点、句首的客套话和句尾的语气词）、地名的整理和检查（`place`）、按顺序匹配的规则、每种指令是否在本机执行（`runsOnClient`）、确认和取消的说法、否定的说法（`negated`）、可能说到的短句（`phrases`，`{}` 换成地名，用作识别的词表） |
| `resources/voice/command-examples.json` | 949 条例句及应得到的指令和参数，用来检查各端的实现 |

用法：先整理文字，再从上到下逐条匹配，先命中的生效。命中的指令 `runsOnClient` 为 `true` 时在本机执行，否则把原文发给服务端；都没有命中也发给服务端。

- 整理文字：先按 `traditionalToSimplified` 换字，再依次删去匹配 `remove`、`removeStart`、`removeEnd` 的部分。整理后为空，或匹配 `negated` 时，不是指令。
- `anyOf`：包含其中任何一个词；`pattern`：正则表达式。满足一个就算命中。参数是规则里的 `argument`（“我要停车”→“停车场”）；没有时取正则表达式的第一个非空分组。
- `isPlace`：参数是地名，再删去匹配 `place.removeStart`、`place.removeEnd` 的部分。
- `checkPlace`：参数或终点匹配 `place.refuse`（不像地名，例如“去上班”）时，这条规则不算命中，继续看下一条。
- `hasDestination`：正则表达式的第 1 个分组是起点，第 2 个是终点。
- 有多个识别结果时，取第一个听得懂的；但第一个结果是否定的话时，不执行任何指令。
- `intentWhenHere`：参数是“这里”“我的位置”等说法时，改为这个指令，并且不带参数。这一步在 `checkPlace` 之前。

服务端用的是同一份规则，`POST /voice/commands` 的格式没有改。规则编译在程序里，所以服务端没有升级时，仍按旧规则理解。

## 9. 日志与隐私

访问日志只记录：时间、方法、接口模板（如 `/navigation/sessions/{id}/locations`）、状态码、耗时、字节数、请求编号。

不记录：网址参数、请求体、令牌、会话编号、坐标、指令文字、地点名称。反向代理的日志也要关闭网址参数，见 [部署说明](server-deployment.md)。

文字指令处理完即丢弃，不保留。

只在内存中保留：规划过的路线（10 分钟，用于开始导航）；会话中的定位和路线（会话结束立即清除）；已结束会话的提示文字（60 秒）。都不写入磁盘。
