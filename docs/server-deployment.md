# 地图服务端部署说明（p1-map-server）

负责人：1 号。接口见 [服务端接口文档](server-api.md)，设计见 [服务端方案](server-plan.md)。

当前能力（阶段 4）：城市列表与地图文件下载、在线底图、地点搜索、路径规划、在线导航和文字指令。

## 1. 构建

服务端随主工程一起构建（`P1_BUILD_SERVER`，默认打开），使用已安装的 Boost，不需要另外安装软件。它不依赖 Qt Widgets，可以在没有桌面的机器上运行。

绘制地名需要中文字体，没有时拒绝启动：

```bash
sudo apt install fonts-noto-cjk
```

```bash
cmake --build build --target p1-map-server p1-map-publish
```

程序位于 `build/src/server/`；执行 `cmake --install` 后位于 `bin/`。

## 2. 发布地图

先用桌面程序的“数据导入”页或 `p1-import-cli` 导入地图，再发布：

```bash
p1-map-publish --data-dir ~/p1-maps --source ~/.local/share/P1Linux/p1-navigation/imports/<编号>.sqlite --id hubei --name 湖北
```

- 发布时复制一份，原文件不改动。复制后会清除源文件在本机的完整路径，并检查文件里不再含有该路径。
- 版本默认是当天日期，必须比已发布的新；确实要覆盖时加 `--replace`。
- 发布过旧版本时，同时生成更新包：客户端从上一版更新只需下载变化的部分（湖北约 4.5 MB，整份 268 MB）。隔了不止一版的客户端仍下载整份。湖北的发布时间由约 3 秒增加到约 6 秒。
- 服务端不需要重启，列表会自动更新。服务端先在后台核对新文件，湖北通常一两秒，文件大或磁盘慢时更久；核对完之前仍提供旧版本，其他请求不受影响。正在进行的下载会继续收完旧版本。

## 3. 只在本机使用

```bash
p1-map-server --data-dir ~/p1-maps
```

默认监听 `127.0.0.1:8090`，可以不设令牌。按 `Ctrl+C` 或发送 `SIGTERM` 正常退出。

没有令牌时，服务端只接受发往本机地址的请求。**不要把没有令牌的服务放在反向代理后面。**

## 4. 局域网使用

监听其他地址前必须设置令牌（至少 32 个字符），否则拒绝启动。令牌只从环境变量读取：

```bash
umask 077 && openssl rand -hex 32 > ~/.p1-server-token
```

```bash
P1_SERVER_TOKEN="$(cat ~/.p1-server-token)" p1-map-server --listen 0.0.0.0 --data-dir ~/p1-maps
```

- 令牌文件不要放进项目目录，也不要提交到 Git。
- 局域网直接用 HTTP 时，令牌没有加密，同一网络的人可能看到。客户端会提示这一点；建议局域网也按第 5 节使用 HTTPS。

## 5. 公网使用：必须 HTTPS

服务端本身不处理 HTTPS。让它继续只监听 `127.0.0.1` 并设置令牌，前面放一个负责 HTTPS 的反向代理。以 nginx 为例：

```nginx
limit_req_zone $binary_remote_addr zone=p1map:10m rate=50r/s;
limit_req_zone $binary_remote_addr zone=p1tiles:10m rate=200r/s;

server {
    listen 443 ssl;
    server_name maps.example.com;
    ssl_certificate     /etc/letsencrypt/live/maps.example.com/fullchain.pem;
    ssl_certificate_key /etc/letsencrypt/live/maps.example.com/privkey.pem;

    location /api/v1/tiles/ {
        access_log off;
        limit_req zone=p1tiles burst=400 nodelay;
        proxy_pass http://127.0.0.1:8090;
        proxy_http_version 1.1;
        proxy_set_header Connection "";
    }

    location /api/v1/ {
        limit_req zone=p1map burst=100 nodelay;
        client_max_body_size 64k;
        proxy_pass http://127.0.0.1:8090;
        proxy_http_version 1.1;
        proxy_set_header Connection "";
        proxy_buffering off;
        proxy_read_timeout 70s;
    }
}
```

- 经过代理后，服务端看到的来源都是代理本机，自带的频率限制会变成所有人共用，所以在代理上按用户地址限制。用户较多时，用 `--requests-per-second` 提高服务端的上限；每个导航中的用户每秒约 2–3 个请求。
- 导航会用长轮询等待事件，最长 25 秒没有数据。代理的读取超时不要短于 40 秒。
- 底图网址中的行列号能反映用户在看哪里，所以配置中关闭了 `/tiles/` 的访问日志。
- 防火墙只开放 443，不开放 8090。

这份配置是示例，**没有在公网环境实测**。

## 6. 默认限制

| 限制 | 默认值 |
| --- | --- |
| 请求头 / 请求体 | 8 KiB / 64 KiB |
| 同时连接 | 256 |
| 同时下载 | 4 |
| 每个来源地址的请求 | 每秒 50 次（`--requests-per-second`），短时间可到 100 次；底图另计，每秒 200 次，短时间可到 400 次 |
| 计算时限 | 底图 15 秒，规划 60 秒，其他 10 秒；超时返回 504 |
| 计算线程 | 底图 4 个，规划 2 个，其他 2 个；每个导航会话另有 1 个 |
| 同时导航的会话 | 8 个（`--max-sessions`，1 到 32） |
| 会话闲置 | 5 分钟没有请求就结束，暂停中为 30 分钟；到达后保留 1 分钟 |
| 进程内存 | 达到 4 GB 时暂不接受新的规划和导航 |
| 连接没有进展 | 30 秒后关闭 |

## 7. 底图缓存

- 服务端启动后在后台为每张地图建立底图索引，湖北约 6 秒，之后的启动直接使用缓存。准备期间下载和列表照常可用。
- 缓存默认在 `~/.cache/P1Linux/p1-map-server/server-tiles/`，可用 `--cache-dir` 改到别处。每张地图的图片最多占 2 GB，另有索引（湖北约 200 MB）。
- 全部底图准备好后，再准备 3D 建筑，每座城市约 0.5 秒。期间平面地图和导航照常可用。索引与底图缓存放在一起。
- 建筑高度文件随程序安装在 `share/p1-navigation/building-heights/`；用环境变量 `P1_BUILDING_HEIGHTS_DIR` 可以指定别处。没有这些文件时，只显示地图自带高度的建筑。换了高度文件后，要删除缓存目录里的 `buildings-*.sqlite` 再重启，已经看过的客户端也要清除各自的地图缓存；正式更新应在代码中提高 `kBuildingIndexVersion`，客户端就会自动重新下载。
- 缓存可随时删除，会自动重新生成。更新或删除地图后，旧缓存自动清理。

## 8. 日志

每个请求一行，写到标准错误：时间、请求编号、方法、接口名称、状态、字节数和耗时。不记录令牌、来源地址、网址参数和数据集编号。加 `--quiet` 可关闭。

用户报告问题时，请其提供错误信息里的 `requestId`，即可在日志中找到对应的一行。
