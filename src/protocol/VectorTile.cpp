#include "protocol/VectorTile.h"

#include <QHash>
#include <QMetaType>

#include <algorithm>
#include <cstring>
#include <optional>

namespace p1::protocol {
namespace {
enum Wire { Varint = 0, Fixed64 = 1, Bytes = 2, Fixed32 = 5 };
enum Command { MoveTo = 1, LineTo = 2, ClosePath = 7 };

void putVarint(QByteArray& out, quint64 v) {
    while (v >= 0x80) { out.append(char(v | 0x80)); v >>= 7; }
    out.append(char(v));
}
void putKey(QByteArray& out, int field, Wire wire) { putVarint(out, quint64(field) << 3 | wire); }
void putNumber(QByteArray& out, int field, quint64 v) { putKey(out, field, Varint); putVarint(out, v); }
void putBytes(QByteArray& out, int field, const QByteArray& bytes) { putKey(out, field, Bytes); putVarint(out, quint64(bytes.size())); out.append(bytes); }
template <typename T> void putFixed(QByteArray& out, int field, T v) {
    static_assert(Q_BYTE_ORDER == Q_LITTLE_ENDIAN);
    putKey(out, field, sizeof(T) == 4 ? Fixed32 : Fixed64);
    out.append(reinterpret_cast<const char*>(&v), sizeof(T));
}
quint32 zigzag(int v) { return quint32(v) << 1 ^ quint32(v >> 31); }
int unzigzag(quint32 v) { return int(v >> 1) ^ -int(v & 1); }

QByteArray valueBytes(const QVariant& v) {
    QByteArray out;
    switch (v.typeId()) {
    case QMetaType::Bool: putNumber(out, 7, v.toBool()); break;
    case QMetaType::Int: putNumber(out, 4, quint64(qint64(v.toInt()))); break;
    case QMetaType::Float: putFixed(out, 2, v.toFloat()); break;
    case QMetaType::Double: putFixed(out, 3, v.toDouble()); break;
    default: putBytes(out, 1, v.toString().toUtf8());
    }
    return out;
}

QByteArray geometryBytes(const VectorFeature& f) {
    QByteArray out;
    QPoint at;
    const auto go = [&](QPoint p) { putVarint(out, zigzag(p.x() - at.x())); putVarint(out, zigzag(p.y() - at.y())); at = p; };
    if (f.type == VectorFeature::Point) {
        putVarint(out, quint64(f.parts.size()) << 3 | MoveTo);
        for (const auto& part : f.parts) go(part.value(0));
        return out;
    }
    for (const auto& part : f.parts) {
        if (part.size() < 2) continue;
        putVarint(out, 1 << 3 | MoveTo);
        go(part[0]);
        putVarint(out, quint64(part.size() - 1) << 3 | LineTo);
        for (int i = 1; i < part.size(); ++i) go(part[i]);
        if (f.type == VectorFeature::Polygon) putVarint(out, 1 << 3 | ClosePath);
    }
    return out;
}

// 越界时 ok 变为 false，之后都返回 0；调用者在循环结束后统一检查。
struct Reader {
    const char* at;
    const char* end;
    bool ok = true;

    bool more() const { return ok && at < end; }
    quint64 varint() {
        quint64 v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (at >= end) break;
            const auto byte = quint8(*at++);
            v |= quint64(byte & 0x7f) << shift;
            if (byte < 0x80) return v;
        }
        ok = false;
        return 0;
    }
    template <typename T> T fixed() {
        T v{};
        if (end - at < qint64(sizeof(T))) { ok = false; return v; }
        std::memcpy(&v, at, sizeof(T));
        at += sizeof(T);
        return v;
    }
    Reader nested() {
        const quint64 size = varint();
        if (!ok || size > quint64(end - at)) { ok = false; return {end, end}; }
        const Reader part{at, at + size};
        at += size;
        return part;
    }
    QString string() { const auto part = nested(); return QString::fromUtf8(part.at, part.end - part.at); }
    void skip(int wire) {
        if (wire == Varint) varint();
        else if (wire == Fixed64) fixed<quint64>();
        else if (wire == Fixed32) fixed<quint32>();
        else if (wire == Bytes) nested();
        else ok = false;
    }
};

QVariant readValue(Reader in, bool* ok) {
    QVariant v;
    while (in.more()) {
        const auto key = in.varint();
        switch (key) {
        case 1 << 3 | Bytes: v = in.string(); break;
        case 2 << 3 | Fixed32: v = in.fixed<float>(); break;
        case 3 << 3 | Fixed64: v = in.fixed<double>(); break;
        case 4 << 3 | Varint: case 5 << 3 | Varint: v = int(in.varint()); break;
        case 6 << 3 | Varint: v = unzigzag(quint32(in.varint())); break;
        case 7 << 3 | Varint: v = in.varint() != 0; break;
        default: in.skip(int(key & 7));
        }
    }
    *ok = *ok && in.ok;
    return v;
}

bool readGeometry(Reader in, VectorFeature* f) {
    QPoint at;
    while (in.more()) {
        const auto command = in.varint();
        const auto id = command & 7, count = command >> 3;
        if (id == ClosePath) continue;
        // 每个点至少占两个字节，据此拒绝虚报的数量。
        if ((id != MoveTo && id != LineTo) || count > quint64(in.end - in.at) / 2) return false;
        for (quint64 i = 0; i < count; ++i) {
            const int dx = unzigzag(quint32(in.varint())), dy = unzigzag(quint32(in.varint()));
            at = QPoint(int(quint32(at.x()) + quint32(dx)), int(quint32(at.y()) + quint32(dy)));
            if (id == MoveTo) f->parts.append(QVector<QPoint>{});
            if (f->parts.isEmpty()) return false;
            f->parts.last().append(at);
        }
    }
    return in.ok;
}

bool readLayer(Reader in, VectorLayer* layer) {
    QStringList keys;
    QVector<QVariant> values;
    QVector<Reader> features;  // 属性表可能写在要素之后
    bool ok = true;
    while (in.more()) {
        const auto key = in.varint();
        switch (key) {
        case 1 << 3 | Bytes: layer->name = in.string(); break;
        case 2 << 3 | Bytes: features.append(in.nested()); break;
        case 3 << 3 | Bytes: keys.append(in.string()); break;
        case 4 << 3 | Bytes: values.append(readValue(in.nested(), &ok)); break;
        case 5 << 3 | Varint: layer->extent = int(in.varint()); break;
        default: in.skip(int(key & 7));
        }
    }
    if (!in.ok || !ok || layer->extent < 1) return false;
    for (auto part : features) {
        VectorFeature f;
        quint64 type = f.type;
        std::optional<Reader> geometry;
        while (part.more()) {
            const auto key = part.varint();
            switch (key) {
            case 1 << 3 | Varint: f.id = part.varint(); break;
            case 2 << 3 | Bytes: {
                auto tags = part.nested();
                while (tags.more()) {
                    const auto name = tags.varint(), value = tags.varint();
                    if (!tags.ok || name >= quint64(keys.size()) || value >= quint64(values.size())) return false;
                    f.properties.insert(keys[int(name)], values[int(value)]);
                }
                if (!tags.ok) return false;
                break;
            }
            case 3 << 3 | Varint: type = part.varint(); break;
            case 4 << 3 | Bytes: geometry = part.nested(); break;
            default: part.skip(int(key & 7));
            }
        }
        if (!part.ok || (geometry && !readGeometry(*geometry, &f))) return false;
        if (type < VectorFeature::Point || type > VectorFeature::Polygon) continue;  // 不认识的种类
        f.type = VectorFeature::Type(type);
        layer->features.append(std::move(f));
    }
    return true;
}
}  // namespace

QByteArray vectorTileBody(const QVector<VectorLayer>& layers) {
    QByteArray tile;
    for (const auto& layer : layers) {
        if (layer.features.isEmpty()) continue;
        QByteArray out;
        putNumber(out, 15, 2);
        putBytes(out, 1, layer.name.toUtf8());
        QHash<QString, int> keys;
        QHash<QByteArray, int> values;
        QStringList keyOrder;
        QVector<QByteArray> valueOrder;
        for (const auto& f : layer.features) {
            QByteArray tags, feature;
            auto names = f.properties.keys();
            std::sort(names.begin(), names.end());  // 同样的内容总是得到同样的字节
            for (const auto& name : names) {
                const auto value = valueBytes(f.properties.value(name));
                if (!keys.contains(name)) { keys.insert(name, int(keyOrder.size())); keyOrder.append(name); }
                if (!values.contains(value)) { values.insert(value, int(valueOrder.size())); valueOrder.append(value); }
                putVarint(tags, quint64(keys.value(name)));
                putVarint(tags, quint64(values.value(value)));
            }
            if (f.id) putNumber(feature, 1, f.id);
            if (!tags.isEmpty()) putBytes(feature, 2, tags);
            putNumber(feature, 3, f.type);
            putBytes(feature, 4, geometryBytes(f));
            putBytes(out, 2, feature);
        }
        for (const auto& key : keyOrder) putBytes(out, 3, key.toUtf8());
        for (const auto& value : valueOrder) putBytes(out, 4, value);
        putNumber(out, 5, quint64(layer.extent));
        putBytes(tile, 3, out);
    }
    return tile;
}

bool parseVectorTile(const QByteArray& body, QVector<VectorLayer>* layers, QString* problem) {
    Reader in{body.constData(), body.constData() + body.size()};
    while (in.more()) {
        const auto key = in.varint();
        if (key != (3 << 3 | Bytes)) { in.skip(int(key & 7)); continue; }
        VectorLayer layer;
        if (!readLayer(in.nested(), &layer)) { in.ok = false; break; }
        layers->append(std::move(layer));
    }
    if (!in.ok && problem) *problem = QStringLiteral("矢量瓦片的内容不完整或已损坏");
    return in.ok;
}

}  // namespace p1::protocol
