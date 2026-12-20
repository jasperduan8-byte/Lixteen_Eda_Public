#include "lixteen/pcb/progressive_net_select.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace lixteen::pcb
{

namespace
{

double PointToSegmentDistSq(double px, double py, double x1, double y1, double x2, double y2)
{
    const double dx = x2 - x1;
    const double dy = y2 - y1;
    const double l2 = dx * dx + dy * dy;
    if (l2 <= 1e-12)
    {
        const double ex = px - x1;
        const double ey = py - y1;
        return ex * ex + ey * ey;
    }
    double t = ((px - x1) * dx + (py - y1) * dy) / l2;
    t        = std::clamp(t, 0.0, 1.0);
    const double cx = x1 + t * dx;
    const double cy = y1 + t * dy;
    const double ex = px - cx;
    const double ey = py - cy;
    return ex * ex + ey * ey;
}

bool HasLayer(const std::vector<int>& aLayers, int aLayerId)
{
    if (aLayers.empty())
        return true;  // Empty layer list means through-hole spanning all copper layers
    return std::find(aLayers.begin(), aLayers.end(), aLayerId) != aLayers.end();
}

bool TracksTouchSameLayer(const NetSelectTrack& a, const NetSelectTrack& b)
{
    if (a.layer_id != b.layer_id || a.net_code != b.net_code || a.net_code <= 0)
        return false;
    const double tol   = std::max(0.06, 0.5 * (a.width_mm + b.width_mm) + 0.02);
    const double tolSq = tol * tol;

    if (PointToSegmentDistSq(a.x1_mm, a.y1_mm, b.x1_mm, b.y1_mm, b.x2_mm, b.y2_mm) <= tolSq)
        return true;
    if (PointToSegmentDistSq(a.x2_mm, a.y2_mm, b.x1_mm, b.y1_mm, b.x2_mm, b.y2_mm) <= tolSq)
        return true;
    if (PointToSegmentDistSq(b.x1_mm, b.y1_mm, a.x1_mm, a.y1_mm, a.x2_mm, a.y2_mm) <= tolSq)
        return true;
    if (PointToSegmentDistSq(b.x2_mm, b.y2_mm, a.x1_mm, a.y1_mm, a.x2_mm, a.y2_mm) <= tolSq)
        return true;
    return false;
}

bool TrackTouchesPoint(const NetSelectTrack& aTr, double aPx, double aPy, double aPadRadiusMm)
{
    const double tol = std::max(0.06, aPadRadiusMm + 0.5 * aTr.width_mm + 0.03);
    return PointToSegmentDistSq(aPx, aPy, aTr.x1_mm, aTr.y1_mm, aTr.x2_mm, aTr.y2_mm) <= tol * tol;
}

}  // namespace

ProgressiveTabResult ComputeProgressiveTabNetSelection(
    const ProgressiveNetGraph&   aGraph,
    const std::vector<uint64_t>& aCurrentSelectedIds,
    NetItemKind                  aSeedKind)
{
    ProgressiveTabResult out;
    if (aCurrentSelectedIds.empty())
        return out;

    const std::unordered_set<uint64_t> curSet(aCurrentSelectedIds.begin(), aCurrentSelectedIds.end());

    // Build lookup maps & determine active net code(s)
    std::unordered_map<uint64_t, size_t> idToTrack;
    std::unordered_map<uint64_t, size_t> idToVia;
    std::unordered_map<uint64_t, size_t> idToZone;
    std::unordered_map<uint64_t, size_t> idToPad;

    for (size_t i = 0; i < aGraph.tracks.size(); ++i)
        idToTrack[aGraph.tracks[i].id] = i;
    for (size_t i = 0; i < aGraph.vias.size(); ++i)
        idToVia[aGraph.vias[i].id] = i;
    for (size_t i = 0; i < aGraph.zones.size(); ++i)
        idToZone[aGraph.zones[i].id] = i;
    for (size_t i = 0; i < aGraph.pads.size(); ++i)
        idToPad[aGraph.pads[i].id] = i;

    std::unordered_set<int> activeNets;
    std::vector<size_t>     seedTrackIndices;
    bool                    hasSelectedVia  = false;
    bool                    hasSelectedTrk  = false;
    bool                    hasSelectedZone = false;

    for (uint64_t id : aCurrentSelectedIds)
    {
        if (auto itT = idToTrack.find(id); itT != idToTrack.end())
        {
            const int nc = aGraph.tracks[itT->second].net_code;
            if (nc > 0)
            {
                activeNets.insert(nc);
                seedTrackIndices.push_back(itT->second);
                hasSelectedTrk = true;
            }
        }
        else if (auto itV = idToVia.find(id); itV != idToVia.end())
        {
            const int nc = aGraph.vias[itV->second].net_code;
            if (nc > 0)
            {
                activeNets.insert(nc);
                hasSelectedVia = true;
            }
        }
        else if (auto itZ = idToZone.find(id); itZ != idToZone.end())
        {
            const int nc = aGraph.zones[itZ->second].net_code;
            if (nc > 0 && !aGraph.zones[itZ->second].is_rule_area)
            {
                activeNets.insert(nc);
                hasSelectedZone = true;
            }
        }
        else if (auto itP = idToPad.find(id); itP != idToPad.end())
        {
            const int nc = aGraph.pads[itP->second].net_code;
            if (nc > 0)
                activeNets.insert(nc);
        }
    }

    if (activeNets.empty())
        return out;

    out.net_code = *activeNets.begin();

    auto finalizeResult = [&](const std::unordered_set<uint64_t>& aIds, ProgressiveTabStage aStage) {
        out.stage = aStage;
        out.selected_ids.assign(aIds.begin(), aIds.end());
        std::sort(out.selected_ids.begin(), out.selected_ids.end());

        out.track_count = 0;
        out.via_count   = 0;
        out.zone_count  = 0;
        bool addedAny   = false;
        for (uint64_t id : out.selected_ids)
        {
            if (!curSet.count(id))
                addedAny = true;
            if (idToTrack.count(id)) ++out.track_count;
            else if (idToVia.count(id)) ++out.via_count;
            else if (idToZone.count(id)) ++out.zone_count;
        }
        out.changed = addedAny;
    };

    // Helper: full net selection across all layers + all same-net copper zones (non-rule-area)
    auto collectFullNetWithZones = [&]() -> std::unordered_set<uint64_t> {
        std::unordered_set<uint64_t> fullIds = curSet;
        for (const auto& t : aGraph.tracks)
        {
            if (activeNets.count(t.net_code))
                fullIds.insert(t.id);
        }
        for (const auto& v : aGraph.vias)
        {
            if (activeNets.count(v.net_code))
                fullIds.insert(v.id);
        }
        for (const auto& z : aGraph.zones)
        {
            if (!z.is_rule_area && activeNets.count(z.net_code))
                fullIds.insert(z.id);
        }
        return fullIds;
    };

    // Determine effective starting mode:
    // If user clicked a Via (and no tracks yet, or explicit Via seed), 1 tap selects ALL connected net items + zones!
    const bool treatAsViaOneTap = (aSeedKind == NetItemKind::Via)
                                  || (hasSelectedVia && !hasSelectedTrk)
                                  || (aSeedKind == NetItemKind::Zone)
                                  || (aSeedKind == NetItemKind::Pad)
                                  || (hasSelectedZone && !hasSelectedTrk);

    if (treatAsViaOneTap)
    {
        finalizeResult(collectFullNetWithZones(), ProgressiveTabStage::CrossLayerAndZones);
        return out;
    }

    // Track/Arc progressive expansion:
    // Stage 1: BFS strictly on the same copper layer(s) as the selected seed track(s),
    // stopping at layer-transition vias (including the boundary via so user sees the transition point).
    std::unordered_set<uint64_t> stage1Ids = curSet;
    std::vector<bool>            visitedTrack(aGraph.tracks.size(), false);
    std::queue<size_t>           q;

    for (size_t idx : seedTrackIndices)
    {
        if (!visitedTrack[idx])
        {
            visitedTrack[idx] = true;
            q.push(idx);
            stage1Ids.insert(aGraph.tracks[idx].id);
        }
    }

    // Collect indices of tracks & vias on active nets for fast local traversal
    std::vector<size_t> netTrackIndices;
    for (size_t i = 0; i < aGraph.tracks.size(); ++i)
    {
        if (activeNets.count(aGraph.tracks[i].net_code))
            netTrackIndices.push_back(i);
    }
    std::vector<size_t> netViaIndices;
    for (size_t i = 0; i < aGraph.vias.size(); ++i)
    {
        if (activeNets.count(aGraph.vias[i].net_code))
            netViaIndices.push_back(i);
    }

    while (!q.empty())
    {
        const size_t ti  = q.front();
        q.pop();
        const auto& tr = aGraph.tracks[ti];

        // Mark any touching via on this layer as the layer-transition boundary,
        // but DO NOT cross onto tracks on other layers in Stage 1!
        for (size_t vi : netViaIndices)
        {
            const auto& via = aGraph.vias[vi];
            if (via.net_code == tr.net_code && HasLayer(via.layers, tr.layer_id)
                && TrackTouchesPoint(tr, via.x_mm, via.y_mm, via.dia_mm * 0.5))
            {
                stage1Ids.insert(via.id);
            }
        }

        // Expand to physically touching tracks strictly on the SAME layer
        for (size_t ni : netTrackIndices)
        {
            if (visitedTrack[ni])
                continue;
            if (TracksTouchSameLayer(tr, aGraph.tracks[ni]))
            {
                visitedTrack[ni] = true;
                stage1Ids.insert(aGraph.tracks[ni].id);
                q.push(ni);
            }
        }
    }

    // Check if Stage 1 strictly expanded the selection beyond what is already selected.
    bool stage1Expanded = false;
    for (uint64_t id : stage1Ids)
    {
        if (!curSet.count(id))
        {
            stage1Expanded = true;
            break;
        }
    }

    if (stage1Expanded)
    {
        finalizeResult(stage1Ids, ProgressiveTabStage::SameLayerToTransition);
        return out;
    }

    // Stage 2: Already at layer transition (or entire single-layer branch already selected) ->
    // cross layer transition to include ALL other layers' tracks/vias AND same-net copper zones!
    finalizeResult(collectFullNetWithZones(), ProgressiveTabStage::CrossLayerAndZones);
    return out;
}

}  // namespace lixteen::pcb
