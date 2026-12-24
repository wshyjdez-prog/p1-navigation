#!/usr/bin/env python3
"""Heights for the OSM buildings of one city, written to a small SQLite file.

Order of trust:
  1. OSM tags height / building:levels (x 3.2 m).
  2. An estimate learned from that city's own tagged buildings. Inputs: the open
     3D-GloBFP height under the footprint, footprint size and shape, building
     type, density and the heights of tagged neighbours.
--distrust-one-level replaces building:levels=1 without a height. In Wuhan 3744
buildings carry it, 745 of them apartment blocks, and 3D-GloBFP puts their median
at 17.7 m, as high as real 40-80 m towers: a default value, not a survey.

Needs osmium-tool and Python with geopandas, scikit-learn and scipy. Example:
  osmium tags-filter -o b.osm.pbf singapore.osm.pbf wr/building wr/building:part
  osmium export -f geojsonseq --geometry-types=polygon -u type_id -o b.jsonl b.osm.pbf
  build_heights.py --name singapore b.jsonl Singapore.shp singapore.sqlite
"""
import argparse, json, os, re, sqlite3
import geopandas, numpy as np, shapely
from scipy.spatial import cKDTree
from shapely.geometry import shape
from sklearn.ensemble import HistGradientBoostingRegressor

LEVEL = 3.2          # metres per floor, as in src/data/import/FeatureRules.h
MIN_COVER = .3       # share of a footprint 3D-GloBFP has to cover


def metres(text):
    m = re.match(r"\s*(\d+(?:\.\d+)?)\s*(m|metres?|meters?|ft|')?\s*$", text or "")
    if not m: return 0.
    value = float(m[1]) * (.3048 if m[2] in ("ft", "'") else 1)
    return value if value < 900 else 0.


def is_set(tags, key): return tags.get(key, "no") not in ("no", "")


def read_buildings(path):
    shapes, rows = [], []
    for line in open(path, encoding="utf8"):
        o = json.loads(line.lstrip("\x1e")); t = o["properties"]
        if not is_set(t, "building") and not is_set(t, "building:part"): continue
        area = int(o["id"][1:])  # libosmium area id: 2 x way or 2 x relation + 1
        tagged = metres(t.get("height")) or metres(t.get("building:height"))
        levels = metres(t.get("building:levels"))
        rows.append((1 + area % 2, area // 2, tagged or levels * LEVEL, not tagged and levels == 1,
                     metres(t.get("min_height")) or metres(t.get("building:min_level")) * LEVEL,
                     not is_set(t, "building"), t.get("building", "part")))
        shapes.append(shape(o["geometry"]))
    return np.array(shapes, dtype=object), rows


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--name", required=True); p.add_argument("--distrust-one-level", action="store_true")
    p.add_argument("buildings"); p.add_argument("footprints"); p.add_argument("output"); a = p.parse_args()
    shapes, rows = read_buildings(a.buildings)
    tag = np.array([r[2] for r in rows]); one = np.array([r[3] for r in rows]); part = np.array([r[5] for r in rows])
    kind = np.array([r[6] for r in rows]); y = np.where((tag > 0) & (tag < 900), tag, np.nan)
    bounds = shapely.total_bounds(shapes); scale = [111320 * np.cos(np.radians(bounds[1::2].mean())), 110600]
    flat = lambda g: shapely.make_valid(shapely.transform(g, lambda c: c * scale))
    P = flat(shapes)
    d = geopandas.read_file(a.footprints, bbox=tuple(bounds), engine="pyogrio")
    Q, H = flat(np.array(d.geometry)), d[[c for c in d.columns if c.lower() == "height"][0]].to_numpy(float)
    i, j = shapely.STRtree(Q).query(P, predicate="intersects")
    over = shapely.area(shapely.intersection(P[i], Q[j])); size = shapely.area(P); n = len(P)
    cover = np.bincount(i, over, n)
    raw = np.where(cover >= MIN_COVER * size, np.bincount(i, over * H[j], n) / np.maximum(cover, 1e-6), np.nan)

    replaced = one & a.distrust_one_level
    y[replaced] = np.nan
    known = np.isfinite(y); train = known & ~part

    centre = shapely.centroid(P); xy = np.c_[shapely.get_x(centre), shapely.get_y(centre)]
    box = shapely.oriented_envelope(P); half = shapely.length(box) / 2; box = shapely.area(box)
    side = np.sqrt(np.maximum(half ** 2 - 4 * box, 0)); everyone = cKDTree(xy)
    density = everyone.query_ball_point(xy, 150, return_length=True)
    names, counts = np.unique(kind, return_counts=True); top = list(names[np.argsort(-counts)][:30])
    code = np.array([top.index(k) if k in top else 30 for k in kind])

    def features(use):
        logs = np.log(y[use]); near, k = cKDTree(xy[use]).query(xy, k=9)
        own = near[:, :1] < .01  # a training building is not its own neighbour
        near, k = np.where(own, near[:, 1:], near[:, :8]), np.where(own, k[:, 1:], k[:, :8])
        h, w = logs[k], 1 / (near + 20)
        alike = w * np.exp(-2 * np.abs(np.log(size[use][k] + 1) - np.log(size[:, None] + 1)))
        return np.c_[raw, np.log(size + 1), (half + side) / 2, (half - side) / 2, size / np.maximum(box, 1), code, density,
                     near[:, 0], near[:, 7], (h * w).sum(1) / w.sum(1), (h * alike).sum(1) / alike.sum(1), h.std(1), h[:, 0]]

    def fit(use):
        X = features(use)
        model = HistGradientBoostingRegressor(max_iter=250, learning_rate=.07, max_leaf_nodes=31, min_samples_leaf=20,
                                              categorical_features=[5], loss="absolute_error", random_state=1)
        return np.exp(model.fit(X[use], np.log(y[use])).predict(X))

    # Validation holds out whole 1 km blocks, so neighbours cannot give the answer away.
    block = (np.floor(xy / 1000).astype(int) @ [7919, 104729]) % 5
    held = np.full(n, np.nan)
    for b in range(5):
        test = train & (block == b)
        held[test] = fit(np.where(train & (block != b))[0])[test]

    def score(label, value, where):
        e = np.abs(value[where] - y[where])
        out = dict(n=int(where.sum()), mae=round(float(e.mean()), 1), median=round(float(np.median(e)), 1),
                   good=round(float(100 * np.mean((e <= LEVEL) | (e <= .25 * y[where]))), 1))
        print(f"{a.name}: {label}: {out}"); return out
    both = train & np.isfinite(raw)
    report = dict(model=score("estimate, held-out blocks", held, train), model_same=score("estimate, where 3D-GloBFP exists", held, both),
                  globfp=score("3D-GloBFP unchanged", raw, both))
    estimate = np.clip(fit(np.where(train)[0]), 2.5, 400)
    source = np.where(known, 1, np.where(replaced, 3, 2)); height = np.where(known, y, estimate)
    keep = known | ~part  # an untagged part takes the height of its building
    print(f"{a.name}: {n} buildings, {known.sum()} from tags, {(source == 2).sum()} estimated, {replaced.sum()} wrong tags replaced")

    tmp = a.output + ".tmp"
    if os.path.exists(tmp): os.remove(tmp)
    db = sqlite3.connect(tmp)
    db.executescript("""PRAGMA page_size=4096; CREATE TABLE metadata(key TEXT PRIMARY KEY, value TEXT NOT NULL) WITHOUT ROWID;
      CREATE TABLE heights(osm_type INTEGER, osm_id INTEGER, height_dm INTEGER NOT NULL, base_dm INTEGER NOT NULL,
      source INTEGER NOT NULL, PRIMARY KEY(osm_type, osm_id)) WITHOUT ROWID;""")
    db.executemany("INSERT OR REPLACE INTO heights VALUES(?,?,?,?,?)", sorted(
        (rows[k][0], rows[k][1], int(round(height[k] * 10)), int(round(rows[k][4] * 10)) if rows[k][4] < height[k] else 0, int(source[k]))
        for k in np.where(keep)[0]))
    db.executemany("INSERT INTO metadata VALUES(?,?)", {
        "schema": "1", "name": a.name, "bounds": json.dumps([round(float(v), 5) for v in bounds]), "validation": json.dumps(report),
        "sources": "OpenStreetMap contributors (ODbL 1.0); 3D-GloBFP, Che et al. 2024 (CC BY 4.0), doi:10.5281/zenodo.15487006",
        "source_codes": "1 OSM tag, 2 estimate, 3 estimate replacing a wrong OSM tag"}.items())
    db.commit(); db.execute("VACUUM"); db.close(); os.replace(tmp, a.output)


if __name__ == "__main__": main()
