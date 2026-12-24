#pragma once
// Keeps the FMM distance table (UBODT) of a batch match within the storage limit.
// Every pair of junctions closer than the threshold is one table row, so on dense
// footpath networks (Singapore) the usual 2000 m gives several GB.
#include "algorithms/core/BoostAStar.h"
#include "algorithms/fmm/FmmClient.h"
#include "algorithms/model/Types.h"
#include <optional>
#include <vector>

namespace p1::app {

struct BatchPlan {
    // Only the roads that matter for these points; empty = use the whole network.
    std::optional<algorithms::model::GraphData> nearby;
    int ubodtDeltaM = 2000;
};

// Expected size of the generated table: exact up to 400 nodes, else from 400
// evenly spaced start nodes (within about 5 % on the tested networks).
qint64 estimatedTableBytes(const algorithms::model::GraphData& graph, int deltaM,
                           const algorithms::Cancellation& token);

// Roads that a path of at most deltaM between candidates (within searchRadiusM) of two
// points can use. Matching on them gives the same result as on the whole network.
algorithms::model::GraphData roadsNearTrack(const algorithms::model::GraphData& graph,
    const std::vector<algorithms::FmmPoint>& points, double searchRadiusM, int deltaM,
    const algorithms::Cancellation& token);

// Whole network at 2000 m if its table fits, else the nearby roads with the largest
// threshold that needs at most half the limit (more only for points far apart). Throws std::runtime_error (user message) when the points are too far
// apart for any threshold that fits, or when cancelled.
BatchPlan planBatchMatching(const algorithms::model::GraphData& graph,
    const std::vector<algorithms::FmmPoint>& points, double searchRadiusM, qint64 tableLimitBytes,
    const algorithms::Cancellation& token);

} // namespace p1::app
