#include "TurnRestrictions.h"
#include <algorithm>
#include <array>

namespace p1::app {
namespace {
constexpr std::array<QStringView, 3> kCarKeys{u"motorcar", u"motor_vehicle", u"vehicle"};

// Restriction kind that applies to cars, empty when none does.
QString carRestriction(const data::OsmxDataset& roads, quint32 relation) {
    if (roads.relationTag(relation, u"type").value_or(QString()) != u"restriction") return {};
    if (const auto except = roads.relationTag(relation, u"except"))
        for (const auto& item : except->split(';'))
            if (std::any_of(kCarKeys.begin(), kCarKeys.end(), [&](QStringView k) { return item.trimmed() == k; })) return {};
    for (const auto key : kCarKeys)
        if (const auto v = roads.relationTag(relation, QString("restriction:" + key.toString()))) return v->trimmed();
    return roads.relationTag(relation, u"restriction").value_or(QString()).trimmed();
}
bool nodeBlocksCars(const data::OsmxDataset& roads, quint32 node) {
    for (const auto key : {kCarKeys[0], kCarKeys[1], kCarKeys[2], QStringView(u"access")})
        if (const auto v = roads.nodeTag(node, key)) {
            const auto value = v->trimmed().toLower();
            return value == u"no" || value == u"private";
        }
    return false;
}
}

DrivingRules drivingRules(const data::OsmxDataset& roads, const std::function<bool(quint32)>& carWay) {
    DrivingRules rules;
    for (quint32 i = 0; i < roads.nodeCount(); ++i)
        if (roads.nodeAt(i).tagCount && nodeBlocksCars(roads, i)) rules.blockedNodes.push_back(i);

    auto usable = [&](const data::OsmxEdge& e) { return e.from != e.to && e.lengthMeters > 0 && carWay(e.way); };
    auto outgoing = [&](quint32 node, auto&& visit) {
        const quint32 first = roads.outgoingEdgeFirst(node), count = roads.outgoingEdgeCount(node);
        for (quint32 k = first; k < first + count; ++k)
            if (usable(roads.edgeAt(k))) visit(k);
    };
    for (quint32 r = 0; r < roads.relationCount(); ++r) {
        const auto kind = carRestriction(roads, r);
        const bool only = kind.startsWith(u"only_");
        if (!only && !kind.startsWith(u"no_")) continue;
        std::optional<quint32> from, via, to;
        bool simple = true;
        for (const auto& m : roads.relationMembers(r)) {
            const auto role = roads.stringAt(m.role);
            auto put = [&](std::optional<quint32>& slot, data::OsmxMemberType type) {
                if (slot || m.type != type) { simple = false; return; }
                slot = type == data::OsmxMemberType::Way ? roads.wayIndex(m.ref) : roads.nodeIndex(m.ref);
                if (!slot) simple = false;
            };
            if (role == u"from") put(from, data::OsmxMemberType::Way);
            else if (role == u"via") put(via, data::OsmxMemberType::Node);
            else if (role == u"to") put(to, data::OsmxMemberType::Way);
        }
        if (!simple || !from || !via || !to || !carWay(*from) || !carWay(*to)) continue;

        // Edges of the from-way that end at the via node, and the exits onto the to-way.
        std::vector<quint32> arriving, leaving;
        const auto& way = roads.wayAt(*from);
        std::vector<quint32> neighbours;
        for (quint32 k = 0; k < way.refCount; ++k) {
            if (roads.wayNodePool()[int(way.refFirst + k)] != *via) continue;
            if (k > 0) neighbours.push_back(roads.wayNodePool()[int(way.refFirst + k - 1)]);
            if (k + 1 < way.refCount) neighbours.push_back(roads.wayNodePool()[int(way.refFirst + k + 1)]);
        }
        std::sort(neighbours.begin(), neighbours.end());
        neighbours.erase(std::unique(neighbours.begin(), neighbours.end()), neighbours.end());
        for (const auto n : neighbours)
            outgoing(n, [&](quint32 e) { if (roads.edgeAt(e).to == *via && roads.edgeAt(e).way == *from) arriving.push_back(e); });
        outgoing(*via, [&](quint32 e) { if (roads.edgeAt(e).way == *to) leaving.push_back(e); });

        std::vector<std::pair<quint32, quint32>> pairs;
        const bool uTurn = kind.endsWith(u"u_turn");
        for (const auto in : arriving)
            for (const auto out : leaving) {
                const bool back = roads.edgeAt(out).to == roads.edgeAt(in).from;
                if (*from == *to && ((uTurn && !back) || (kind.endsWith(u"straight_on") && back))) continue;
                pairs.push_back({in, out});
            }
        if (pairs.empty() || (pairs.size() > 1 && !(uTurn && !only && *from == *to))) continue;
        ++rules.appliedRelations;
        for (const auto& [in, out] : pairs) {
            auto ban = [&](quint32 exit) {
                rules.bans.push_back({algorithms::model::EdgeId(quint64(in) + 1), algorithms::model::EdgeId(quint64(exit) + 1)});
            };
            if (only) outgoing(*via, [&, keep = out](quint32 e) { if (e != keep) ban(e); });
            else ban(out);
        }
    }
    return rules;
}
}
