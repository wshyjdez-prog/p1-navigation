# 建筑高度数据

供地图 3D 视图使用，按 OSM 对象编号记录高度。由 `tools/building-heights/build_heights.py` 于 2026-12-23 生成。

| 文件 | 建筑数 | 采用 OSM 标签 | 估算 | 估算误差中位数 |
| --- | ---: | ---: | ---: | ---: |
| `wuhan.sqlite` | 64,729 | 11,832 | 52,897 | 约 4.8 米 |
| `singapore.sqlite` | 197,216 | 60,133 | 137,083 | 约 2.4 米 |

**估算高度只用于显示，不能当作测量值。** 误差用留出的 1 公里网格检验，见 `docs/benchmarks/trials/DEC-20261223-1-buildings-3d-01/height-validation.txt`。

## 来源与许可

- 建筑编号与标签：© OpenStreetMap contributors，ODbL 1.0。本目录的数据库是其衍生数据库，同样按 ODbL 1.0 提供。
- 估算的输入之一：3D-GloBFP（Che 等，2024，约 2020 年的高度），CC BY 4.0，<https://doi.org/10.5281/zenodo.15487006>。
  - 武汉：`2322_113.75_30.0_115.0_31.25_hubeiCN.zip`，MD5 `31d2725689fb63ca71d7a44951646220`。下载页 figshare 没有填写许可，CC BY 4.0 依据 Zenodo 主记录。
  - 新加坡：Zenodo 11397015 的 `Singapore.rar`，MD5 `5ecb9ad7968280147dd9f6c79df3116e`。

## 格式

- `heights(osm_type, osm_id, height_dm, base_dm, source)`：类型 1 为路、2 为关系；高度单位为分米。
- `source`：1 为 OSM 标签，2 为估算，3 为替换错误标签的估算。
- 地图中自带高度标签时以地图为准，只有 `source=3` 会覆盖标签。
