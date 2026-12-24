#include "lixteen/import/pcb_outline_detector.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace lixteen::import
{
namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

constexpr double kSnapTolMm      = 0.06;
constexpr double kMinLoopAreaMm2 = 0.15;
constexpr double kMinLoopPerimMm = 1.6;

std::string CompactAlphaNum(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv)
    {
        if (std::isalnum(c))
        {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

bool ContainsAny(const std::string& hay, std::initializer_list<const char*> needles)
{
    for (const char* n : needles)
    {
        if (hay.find(n) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

int ParseInnerLayerNumber(std::string_view canonical)
{
    const std::string low = ToLowerAscii(TrimAscii(canonical));
    if (low.rfind("in", 0) != 0)
    {
        return 0;
    }
    std::size_t pos = 2;
    int num = 0;
    while (pos < low.size() && std::isdigit(static_cast<unsigned char>(low[pos])))
    {
        num = num * 10 + (low[pos] - '0');
        ++pos;
    }
    const std::string rest = low.substr(pos);
    if (num >= 1 && num <= 30 && (rest.empty() || rest == ".cu" || rest == "_cu"))
    {
        return num;
    }
    return 0;
}

bool MatchesNumberedToken(const std::string& compact, const char* prefix, int targetNum)
{
    const std::string p(prefix);
    if (compact.size() <= p.size() || compact.rfind(p, 0) != 0)
    {
        return false;
    }
    int parsed = 0;
    for (std::size_t i = p.size(); i < compact.size(); ++i)
    {
        const unsigned char ch = static_cast<unsigned char>(compact[i]);
        if (!std::isdigit(ch))
        {
            return false;
        }
        parsed = parsed * 10 + (ch - '0');
    }
    return parsed == targetNum;
}

struct BBox2D
{
    double min_x = std::numeric_limits<double>::max();
    double min_y = std::numeric_limits<double>::max();
    double max_x = std::numeric_limits<double>::lowest();
    double max_y = std::numeric_limits<double>::lowest();

    void Expand(double x, double y)
    {
        min_x = std::min(min_x, x);
        min_y = std::min(min_y, y);
        max_x = std::max(max_x, x);
        max_y = std::max(max_y, y);
    }

    void ExpandBox(const BBox2D& o)
    {
        if (!o.Valid()) return;
        Expand(o.min_x, o.min_y);
        Expand(o.max_x, o.max_y);
    }

    bool Valid() const { return max_x >= min_x && max_y >= min_y; }
    double Width() const { return Valid() ? (max_x - min_x) : 0.0; }
    double Height() const { return Valid() ? (max_y - min_y) : 0.0; }
    double BoxArea() const { return Width() * Height(); }
    double CenterX() const { return 0.5 * (min_x + max_x); }
    double CenterY() const { return 0.5 * (min_y + max_y); }

    bool ContainsBox(const BBox2D& inner, double tolMm) const
    {
        return Valid() && inner.Valid() &&
               inner.min_x >= min_x - tolMm && inner.max_x <= max_x + tolMm &&
               inner.min_y >= min_y - tolMm && inner.max_y <= max_y + tolMm;
    }

    bool Intersects(const BBox2D& o, double tolMm = 0.0) const
    {
        return Valid() && o.Valid() &&
               !(o.max_x < min_x - tolMm || o.min_x > max_x + tolMm ||
                 o.max_y < min_y - tolMm || o.min_y > max_y + tolMm);
    }
};

double PolygonSignedArea(const std::vector<ImportedPointMm>& pts)
{
    if (pts.size() < 3) return 0.0;
    double sum = 0.0;
    const std::size_t n = pts.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto& a = pts[i];
        const auto& b = pts[(i + 1) % n];
        sum += (a.x * b.y - b.x * a.y);
    }
    return 0.5 * sum;
}

double PolygonPerimeter(const std::vector<ImportedPointMm>& pts)
{
    if (pts.size() < 2) return 0.0;
    double perim = 0.0;
    const std::size_t n = pts.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto& a = pts[i];
        const auto& b = pts[(i + 1) % n];
        perim += std::hypot(b.x - a.x, b.y - a.y);
    }
    return perim;
}

bool PointInPolygon(double x, double y, const std::vector<ImportedPointMm>& poly)
{
    if (poly.size() < 3) return false;
    bool inside = false;
    const std::size_t n = poly.size();
    for (std::size_t i = 0, j = n - 1; i < n; j = i++)
    {
        const double xi = poly[i].x, yi = poly[i].y;
        const double xj = poly[j].x, yj = poly[j].y;
        const bool intersect = ((yi > y) != (yj > y)) &&
                               (x < (xj - xi) * (y - yi) / ((yj - yi) != 0.0 ? (yj - yi) : 1e-12) + xi);
        if (intersect) inside = !inside;
    }
    return inside;
}

double ComputeBBoxIoU(const BBox2D& a, const BBox2D& b)
{
    if (!a.Valid() || !b.Valid()) return 0.0;
    const double ix0 = std::max(a.min_x, b.min_x);
    const double iy0 = std::max(a.min_y, b.min_y);
    const double ix1 = std::min(a.max_x, b.max_x);
    const double iy1 = std::min(a.max_y, b.max_y);
    if (ix1 <= ix0 || iy1 <= iy0) return 0.0;
    const double inter = (ix1 - ix0) * (iy1 - iy0);
    const double uni   = a.BoxArea() + b.BoxArea() - inter;
    return (uni > 1e-9) ? (inter / uni) : 0.0;
}

enum class LayerCandidateAffinity
{
    Excluded = 0,
    GenericUser,
    PreferredMechanical,
    ExplicitOutline,
};

LayerCandidateAffinity ClassifyLayerAffinity(const ImportedGraphicPrimitive& prim)
{
    if (prim.is_edge_cuts) return LayerCandidateAffinity::Excluded;

    const std::string lowCanon = ToLowerAscii(TrimAscii(prim.canonical_layer));
    const std::string lowName  = ToLowerAscii(TrimAscii(prim.layer_name));
    const std::string comb     = lowName + " " + lowCanon;

    // Never hijack copper/silk/mask/paste layers.
    if (lowCanon == "f.cu" || lowCanon == "b.cu" || lowCanon.rfind("in", 0) == 0 ||
        lowCanon.find("silks") != std::string::npos ||
        lowCanon.find("mask") != std::string::npos ||
        lowCanon.find("paste") != std::string::npos ||
        lowCanon.find("adhes") != std::string::npos)
    {
        return LayerCandidateAffinity::Excluded;
    }

    // Reject explicit 3D body, courtyard, assembly, fab, or dimension annotation layers.
    if (lowCanon == "f.crtyd" || lowCanon == "b.crtyd" ||
        lowCanon == "f.fab" || lowCanon == "b.fab" ||
        ContainsAny(comb, {"3d", "step", "courtyard", "crtyd", "assy", "assembly",
                           "dimension", "title", "legend", "silk", "paste", "solder", "mask",
                           "package", "component", "footprint", "body", "place_bound", "place bound",
                           "装配", "丝印", "阻焊", "标注", "注释", "封装", "本体", "器件"}))
    {
        return LayerCandidateAffinity::Excluded;
    }

    // A package outline, including a closed path on a numbered mechanical
    // layer, carries no routing intent. Native Edge.Cuts bypass inference.
    if (ContainsAny(comb, {"milling", "cutout", "cut-out", "cut out", "slot", "挖槽", "开槽", "铣", "镂空"}) &&
        !ContainsAny(comb, {"keepout", "keep-out", "keep out", "禁布"}))
        return LayerCandidateAffinity::ExplicitOutline;

    if (!prim.is_footprint_child && ContainsAny(comb, {"outline", "board", "v-cut", "vcut",
                                                       "板框", "边框", "外形", "外框"}))
        return LayerCandidateAffinity::ExplicitOutline;

    if (lowCanon == "user.1" || lowCanon == "margin" ||
        ContainsAny(comb, {"mechanical", "mech", "keepout", "keep-out", "机械", "frame", "border"}))
    {
        return LayerCandidateAffinity::PreferredMechanical;
    }

    if (lowCanon.rfind("user.", 0) == 0 || lowCanon == "dwgs.user" ||
        lowCanon == "eco1.user" || lowCanon == "eco2.user" || lowCanon == "cmts.user")
    {
        return LayerCandidateAffinity::GenericUser;
    }

    return LayerCandidateAffinity::Excluded;
}

struct ExtractedLoop
{
    int                          layer_id           = -1;
    std::string                  layer_name;
    std::string                  canonical_layer;
    bool                         is_edge_cuts       = false;
    bool                         is_footprint_child = false;
    std::uint64_t                footprint_uid      = 0;
    LayerCandidateAffinity       affinity           = LayerCandidateAffinity::GenericUser;
    std::vector<std::uint64_t>   primitive_uids;
    std::vector<ImportedPointMm> poly;
    BBox2D                       bbox;
    double                       area_mm2           = 0.0;
    double                       perimeter_mm       = 0.0;
    bool                         is_plain_rect      = false;
    bool                         has_arcs_or_curves = false;
};

struct SpatialNodeIndex
{
    double tol = kSnapTolMm;
    std::vector<ImportedPointMm> nodes;

    int GetOrAdd(const ImportedPointMm& p)
    {
        for (std::size_t i = 0; i < nodes.size(); ++i)
        {
            if (std::hypot(nodes[i].x - p.x, nodes[i].y - p.y) <= tol)
            {
                return static_cast<int>(i);
            }
        }
        nodes.push_back(p);
        return static_cast<int>(nodes.size() - 1);
    }
};

void BuildLoopGeometry(const ImportedGraphicPrimitive& p,
                       std::vector<ImportedPointMm>& pts,
                       BBox2D& bb,
                       bool& hasArc,
                       bool& isRect)
{
    pts.clear();
    if (p.kind == ImportedShapeKind::Rect)
    {
        const double x0 = std::min(p.p0.x, p.p1.x);
        const double y0 = std::min(p.p0.y, p.p1.y);
        const double x1 = std::max(p.p0.x, p.p1.x);
        const double y1 = std::max(p.p0.y, p.p1.y);
        pts = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        isRect = true;
    }
    else if (p.kind == ImportedShapeKind::Circle)
    {
        const double r = (p.radius_mm > 0.0) ? p.radius_mm : std::hypot(p.p1.x - p.p0.x, p.p1.y - p.p0.y);
        constexpr int kSteps = 24;
        for (int i = 0; i < kSteps; ++i)
        {
            const double ang = (2.0 * 3.14159265358979323846 * i) / kSteps;
            pts.push_back({p.p0.x + r * std::cos(ang), p.p0.y + r * std::sin(ang)});
        }
        hasArc = true;
    }
    else if (p.kind == ImportedShapeKind::Poly)
    {
        pts = p.poly_pts;
        if (pts.size() == 4)
        {
            // Check axis alignment
            bool ortho = true;
            for (int i = 0; i < 4; ++i)
            {
                const auto& a = pts[i];
                const auto& b = pts[(i + 1) % 4];
                if (std::abs(a.x - b.x) > 1e-3 && std::abs(a.y - b.y) > 1e-3) ortho = false;
            }
            isRect = ortho;
        }
    }

    for (const auto& pt : pts)
    {
        bb.Expand(pt.x, pt.y);
    }
}

void ExtractClosedLoopsFromBucket(const std::vector<const ImportedGraphicPrimitive*>& bucket,
                                  bool isEdgeCutsBucket,
                                  std::vector<ExtractedLoop>& outLoops)
{
    if (bucket.empty()) return;

    const auto* first = bucket.front();
    const LayerCandidateAffinity affinity =
        isEdgeCutsBucket ? LayerCandidateAffinity::ExplicitOutline : ClassifyLayerAffinity(*first);
    if (!isEdgeCutsBucket && affinity == LayerCandidateAffinity::Excluded)
    {
        return;
    }

    std::vector<const ImportedGraphicPrimitive*> openEdges;
    for (const auto* p : bucket)
    {
        if (p->kind == ImportedShapeKind::Rect ||
            p->kind == ImportedShapeKind::Circle ||
            (p->kind == ImportedShapeKind::Poly && p->poly_pts.size() >= 3))
        {
            ExtractedLoop lp;
            lp.layer_id           = p->layer_id;
            lp.layer_name         = p->layer_name;
            lp.canonical_layer    = p->canonical_layer;
            lp.is_edge_cuts       = isEdgeCutsBucket;
            lp.is_footprint_child = p->is_footprint_child;
            lp.footprint_uid      = p->footprint_uid;
            lp.affinity           = affinity;
            lp.primitive_uids     = {p->uid};
            BuildLoopGeometry(*p, lp.poly, lp.bbox, lp.has_arcs_or_curves, lp.is_plain_rect);
            lp.area_mm2     = std::abs(PolygonSignedArea(lp.poly));
            lp.perimeter_mm = PolygonPerimeter(lp.poly);
            if (lp.area_mm2 >= kMinLoopAreaMm2 && lp.perimeter_mm >= kMinLoopPerimMm)
            {
                outLoops.push_back(std::move(lp));
            }
        }
        else if (p->kind == ImportedShapeKind::Segment || p->kind == ImportedShapeKind::Arc)
        {
            // Filter out zero-length degenerate edges
            if (std::hypot(p->p1.x - p->p0.x, p->p1.y - p->p0.y) > 1e-3 || !p->poly_pts.empty())
            {
                openEdges.push_back(p);
            }
        }
    }

    if (openEdges.size() < 2)
    {
        return;
    }

    // Group open edges by endpoint spatial graph and iteratively peel degree-1 dead ends.
    SpatialNodeIndex snap;
    struct EdgeRec
    {
        const ImportedGraphicPrimitive* prim;
        int  n0;
        int  n1;
        bool alive = true;
    };
    std::vector<EdgeRec> recs;
    recs.reserve(openEdges.size());
    for (const auto* p : openEdges)
    {
        const int u = snap.GetOrAdd(p->p0);
        const int v = snap.GetOrAdd(p->p1);
        if (u != v)
        {
            recs.push_back({p, u, v, true});
        }
        else if (p->kind == ImportedShapeKind::Arc && p->poly_pts.size() >= 3)
        {
            // Full circle arc
            ExtractedLoop lp;
            lp.layer_id           = p->layer_id;
            lp.layer_name         = p->layer_name;
            lp.canonical_layer    = p->canonical_layer;
            lp.is_edge_cuts       = isEdgeCutsBucket;
            lp.is_footprint_child = p->is_footprint_child;
            lp.footprint_uid      = p->footprint_uid;
            lp.affinity           = affinity;
            lp.primitive_uids     = {p->uid};
            lp.poly               = p->poly_pts;
            lp.has_arcs_or_curves = true;
            for (const auto& pt : lp.poly) lp.bbox.Expand(pt.x, pt.y);
            lp.area_mm2     = std::abs(PolygonSignedArea(lp.poly));
            lp.perimeter_mm = PolygonPerimeter(lp.poly);
            if (lp.area_mm2 >= kMinLoopAreaMm2 && lp.perimeter_mm >= kMinLoopPerimMm)
            {
                outLoops.push_back(std::move(lp));
            }
        }
    }

    // Peel dead-end leaves iteratively until only cyclic core edges remain.
    bool peeled = true;
    while (peeled)
    {
        peeled = false;
        std::vector<int> deg(snap.nodes.size(), 0);
        for (const auto& r : recs)
        {
            if (r.alive)
            {
                ++deg[r.n0];
                ++deg[r.n1];
            }
        }
        for (auto& r : recs)
        {
            if (r.alive && (deg[r.n0] < 2 || deg[r.n1] < 2))
            {
                r.alive = false;
                peeled  = true;
            }
        }
    }

    // Connected components of remaining core edges form closed loops (including slots with 2 segments + 2 arcs).
    std::vector<std::vector<std::size_t>> adj(snap.nodes.size());
    for (std::size_t ei = 0; ei < recs.size(); ++ei)
    {
        if (recs[ei].alive)
        {
            adj[recs[ei].n0].push_back(ei);
            adj[recs[ei].n1].push_back(ei);
        }
    }

    std::vector<bool> usedEdge(recs.size(), false);
    for (std::size_t startEi = 0; startEi < recs.size(); ++startEi)
    {
        if (!recs[startEi].alive || usedEdge[startEi]) continue;

        // BFS component of edges
        std::vector<std::size_t> compEdges;
        std::vector<std::size_t> q = {startEi};
        usedEdge[startEi] = true;
        for (std::size_t qi = 0; qi < q.size(); ++qi)
        {
            const std::size_t cur = q[qi];
            compEdges.push_back(cur);
            for (int node : {recs[cur].n0, recs[cur].n1})
            {
                for (std::size_t nxt : adj[node])
                {
                    if (recs[nxt].alive && !usedEdge[nxt])
                    {
                        usedEdge[nxt] = true;
                        q.push_back(nxt);
                    }
                }
            }
        }

        if (compEdges.size() < 2) continue;

        // Trace ordered walk along component when degree-2 (or best walk on simple branches).
        std::unordered_set<std::size_t> walked;
        std::vector<ImportedPointMm>    polyPts;
        std::vector<std::uint64_t>      uids;
        bool hasArc = false;

        std::size_t curEi  = compEdges.front();
        int         curEnd = recs[curEi].n1;
        const int   startN = recs[curEi].n0;

        auto appendPrim = [&](std::size_t ei, bool forward) {
            const auto* pr = recs[ei].prim;
            uids.push_back(pr->uid);
            if (pr->kind == ImportedShapeKind::Arc) hasArc = true;
            if (!pr->poly_pts.empty())
            {
                if (forward)
                {
                    for (std::size_t k = 0; k + 1 < pr->poly_pts.size(); ++k)
                        polyPts.push_back(pr->poly_pts[k]);
                }
                else
                {
                    for (std::size_t k = pr->poly_pts.size(); k > 1; --k)
                        polyPts.push_back(pr->poly_pts[k - 1]);
                }
            }
            else
            {
                polyPts.push_back(forward ? pr->p0 : pr->p1);
            }
        };

        walked.insert(curEi);
        appendPrim(curEi, true);

        bool closedWalk = false;
        while (true)
        {
            if (curEnd == startN && walked.size() >= 2)
            {
                closedWalk = true;
                break;
            }
            bool foundNext = false;
            for (std::size_t cand : adj[curEnd])
            {
                if (walked.count(cand)) continue;
                walked.insert(cand);
                const bool fwd = (recs[cand].n0 == curEnd);
                appendPrim(cand, fwd);
                curEnd    = fwd ? recs[cand].n1 : recs[cand].n0;
                foundNext = true;
                break;
            }
            if (!foundNext) break;
        }

        if (!closedWalk || polyPts.size() < 3) continue;

        ExtractedLoop lp;
        lp.layer_id           = first->layer_id;
        lp.layer_name         = first->layer_name;
        lp.canonical_layer    = first->canonical_layer;
        lp.is_edge_cuts       = isEdgeCutsBucket;
        lp.is_footprint_child = first->is_footprint_child;
        lp.footprint_uid      = first->footprint_uid;
        lp.affinity           = affinity;
        lp.primitive_uids     = std::move(uids);
        lp.has_arcs_or_curves = hasArc;
        lp.poly               = std::move(polyPts);
        for (const auto& pt : lp.poly) lp.bbox.Expand(pt.x, pt.y);
        lp.area_mm2     = std::abs(PolygonSignedArea(lp.poly));
        lp.perimeter_mm = PolygonPerimeter(lp.poly);
        if (!hasArc && compEdges.size() == 4)
        {
            bool ortho = true;
            for (std::size_t ei : compEdges)
            {
                const auto* pr = recs[ei].prim;
                if (std::abs(pr->p0.x - pr->p1.x) > 1e-3 && std::abs(pr->p0.y - pr->p1.y) > 1e-3)
                    ortho = false;
            }
            lp.is_plain_rect = ortho;
        }

        if (lp.area_mm2 >= kMinLoopAreaMm2 && lp.perimeter_mm >= kMinLoopPerimMm)
        {
            outLoops.push_back(std::move(lp));
        }
    }
}

bool AreLoopsGeometricallySame(const ExtractedLoop& a, const ExtractedLoop& b)
{
    if (a.is_plain_rect != b.is_plain_rect)
    {
        return false;
    }
    if (std::abs(a.bbox.min_x - b.bbox.min_x) > 0.25 ||
        std::abs(a.bbox.min_y - b.bbox.min_y) > 0.25 ||
        std::abs(a.bbox.max_x - b.bbox.max_x) > 0.25 ||
        std::abs(a.bbox.max_y - b.bbox.max_y) > 0.25)
    {
        return false;
    }
    const double areaRatio = std::min(a.area_mm2, b.area_mm2) / std::max(1e-6, std::max(a.area_mm2, b.area_mm2));
    return areaRatio >= 0.94 && (a.has_arcs_or_curves == b.has_arcs_or_curves || std::abs(a.perimeter_mm - b.perimeter_mm) < 0.8);
}

}  // namespace

bool IsDefaultVendorPcbLayerAlias(
    std::string_view canonical_kicad_layer,
    std::string_view layer_display_name)
{
    const std::string canon = ToLowerAscii(TrimAscii(canonical_kicad_layer));
    const std::string disp  = TrimAscii(layer_display_name);
    if (disp.empty())
    {
        return false;
    }

    const std::string low  = ToLowerAscii(disp);
    const std::string comp = CompactAlphaNum(disp);

    if (canon == "f.cu")
    {
        return comp == "top" || comp == "toplayer" || comp == "fcu" || comp == "l1" ||
               comp == "layer1" || comp == "signal1" || comp == "sig1" ||
               comp == "componentside" || comp == "primary" ||
               low == "顶层" || low == "顶层铜皮" || low == "top";
    }
    if (canon == "b.cu")
    {
        return comp == "bottom" || comp == "bottomlayer" || comp == "botlayer" || comp == "bcu" ||
               comp == "solderside" || comp == "secondary" ||
               low == "底层" || low == "底层铜皮" || low == "bottom";
    }
    if (const int innerNum = ParseInnerLayerNumber(canon); innerNum > 0)
    {
        if (MatchesNumberedToken(comp, "midlayer", innerNum) ||
            MatchesNumberedToken(comp, "mid", innerNum) ||
            MatchesNumberedToken(comp, "inner", innerNum) ||
            MatchesNumberedToken(comp, "innerlayer", innerNum) ||
            MatchesNumberedToken(comp, "internalplane", innerNum) ||
            MatchesNumberedToken(comp, "plane", innerNum) ||
            MatchesNumberedToken(comp, "in", innerNum) ||
            MatchesNumberedToken(comp, "route", innerNum) ||
            MatchesNumberedToken(comp, "ly", innerNum) ||
            MatchesNumberedToken(comp, "signal", innerNum) ||
            comp == ("in" + std::to_string(innerNum) + "cu"))
        {
            return true;
        }
        const std::string nStr = std::to_string(innerNum);
        return low == ("内层" + nStr) || low == ("内层 " + nStr) ||
               low == ("内电层" + nStr) || low == ("内电层 " + nStr) ||
               low == ("中间层" + nStr) || low == ("中间层 " + nStr);
    }

    if (canon == "f.silks")
    {
        return comp == "topoverlay" || comp == "topsilk" || comp == "topsilkscreen" ||
               comp == "topsilkscreens" || comp == "topsilkscreentop" || comp == "tsilk" ||
               comp == "tplace" || comp == "tnames" || comp == "fsilks" || comp == "fsilkscreen" ||
               low == "顶层丝印" || low == "顶层丝印层";
    }
    if (canon == "b.silks")
    {
        return comp == "bottomoverlay" || comp == "bottomsilk" || comp == "bottomsilkscreen" ||
               comp == "bsilk" || comp == "bplace" || comp == "bnames" ||
               comp == "bsilks" || comp == "bsilkscreen" ||
               low == "底层丝印" || low == "底层丝印层";
    }
    if (canon == "f.mask")
    {
        return comp == "topsolder" || comp == "topsoldermask" || comp == "topmask" ||
               comp == "tmask" || comp == "tstop" || comp == "fmask" || low == "顶层阻焊";
    }
    if (canon == "b.mask")
    {
        return comp == "bottomsolder" || comp == "bottomsoldermask" || comp == "bottommask" ||
               comp == "bmask" || comp == "bstop" || low == "底层阻焊";
    }
    if (canon == "f.paste")
    {
        return comp == "toppaste" || comp == "toppastemask" || comp == "tpaste" ||
               comp == "tcream" || comp == "fpaste" || low == "顶层助焊" || low == "顶层钢网";
    }
    if (canon == "b.paste")
    {
        return comp == "bottompaste" || comp == "bottompastemask" || comp == "bpaste" ||
               comp == "bcream" || low == "底层助焊" || low == "底层钢网";
    }
    if (canon == "f.adhes")
    {
        return comp == "fadhes" || comp == "fadhesive" || comp == "tadhes" || comp == "tadhesive" || comp == "tglue";
    }
    if (canon == "b.adhes")
    {
        return comp == "badhes" || comp == "badhesive" || comp == "bglue";
    }
    if (canon == "f.crtyd")
    {
        return comp == "fcrtyd" || comp == "fcourtyard" || comp == "tcrtyd" || comp == "tcourtyard" ||
               comp == "topcourtyard";
    }
    if (canon == "b.crtyd")
    {
        return comp == "bcrtyd" || comp == "bcourtyard" || comp == "bottomcourtyard";
    }
    if (canon == "f.fab")
    {
        return comp == "ffab" || comp == "tfab" || comp == "topassembly" || comp == "topassy";
    }
    if (canon == "b.fab")
    {
        return comp == "bfab" || comp == "bottomassembly" || comp == "bottomassy";
    }
    if (canon == "edge.cuts")
    {
        return comp == "edgecuts";
    }
    return false;
}

ImportedOutlineAnalysisResult AnalyzeImportedOutlinesAndCutouts(const ImportedOutlineInput& input)
{
    ImportedOutlineAnalysisResult result;

    // Partition primitives into buckets keyed by (is_edge_cuts, layer_id, is_footprint_child, footprint_uid)
    using BucketKey = std::tuple<bool, int, bool, std::uint64_t>;
    std::map<BucketKey, std::vector<const ImportedGraphicPrimitive*>> buckets;
    // Some importers emit both the board object's perimeter and an identical
    // mechanical drawing. Remove coincident board strokes before chaining:
    // duplicate segments otherwise turn a closed loop into a branching graph.
    using Stroke = std::tuple<ImportedShapeKind, double, double, double, double>;
    std::map<Stroke, std::vector<ImportedPointMm>> boardStrokes;
    for (const auto& p : input.primitives)
    {
        const bool arc = p.kind == ImportedShapeKind::Arc && p.poly_pts.size() == 3;
        if (p.is_edge_cuts && !p.is_footprint_child && (arc || p.kind == ImportedShapeKind::Segment)
            && std::isfinite(p.p0.x) && std::isfinite(p.p0.y)
            && std::isfinite(p.p1.x) && std::isfinite(p.p1.y))
        {
            auto a = p.p0, b = p.p1;
            if (std::tie(b.x, b.y) < std::tie(a.x, a.y))
                std::swap(a, b);
            auto& mids = boardStrokes[{p.kind, a.x, a.y, b.x, b.y}];
            // Endpoints must be exact. Allow 10 nm of conversion noise in
            // arc midpoints only. Opposite semicircles form a real hole.
            const auto mid = arc ? p.poly_pts[1] : ImportedPointMm{};
            const auto side = [&](const auto& pt) {
                return (b.x - a.x) * (pt.y - a.y) - (b.y - a.y) * (pt.x - a.x);
            };
            if (std::any_of(mids.begin(), mids.end(), [&](const auto& prior) {
                    return !arc || (side(prior) * side(mid) > 0.0 &&
                                    std::hypot(prior.x - mid.x, prior.y - mid.y) <= 0.000010);
                }))
            {
                result.remove_duplicate_edge_uids.push_back(p.uid);
                continue;
            }
            mids.push_back(mid);
        }
        buckets[{p.is_edge_cuts, p.layer_id, p.is_footprint_child, p.footprint_uid}].push_back(&p);
    }
    if (!result.remove_duplicate_edge_uids.empty())
        result.notes.push_back("已合并重合的板级 Edge.Cuts 线段或圆弧：" +
                               std::to_string(result.remove_duplicate_edge_uids.size()) + "。");

    std::vector<ExtractedLoop> edgeLoops;
    std::vector<ExtractedLoop> candBoardLoops;
    std::vector<ExtractedLoop> candFpLoops;

    for (const auto& [key, vec] : buckets)
    {
        const bool isEdge = std::get<0>(key);
        const bool isFp   = std::get<2>(key);
        std::vector<ExtractedLoop> extracted;
        ExtractClosedLoopsFromBucket(vec, isEdge, extracted);
        for (auto& lp : extracted)
        {
            if (isEdge) edgeLoops.push_back(std::move(lp));
            else if (isFp) candFpLoops.push_back(std::move(lp));
            else candBoardLoops.push_back(std::move(lp));
        }
    }

    // Identify primary existing outer Edge.Cuts loop (largest area)
    const ExtractedLoop* existingOuter = nullptr;
    for (const auto& lp : edgeLoops)
    {
        if (!lp.is_footprint_child && (!existingOuter || lp.area_mm2 > existingOuter->area_mm2))
        {
            existingOuter = &lp;
        }
    }

    auto copperCoverage = [&](const ExtractedLoop& lp) -> double {
        if (input.copper_items.empty()) return 1.0;
        std::size_t hit = 0;
        for (const auto& ci : input.copper_items)
        {
            if (lp.bbox.ContainsBox({ci.center_x, ci.center_y, ci.center_x, ci.center_y}, 0.5) &&
                PointInPolygon(ci.center_x, ci.center_y, lp.poly))
            {
                ++hit;
            }
        }
        return static_cast<double>(hit) / static_cast<double>(input.copper_items.size());
    };

    auto countCopperStrictlyInside = [&](const ExtractedLoop& lp) -> std::size_t {
        std::size_t hit = 0;
        for (const auto& ci : input.copper_items)
        {
            if (ci.center_x > lp.bbox.min_x && ci.center_x < lp.bbox.max_x &&
                ci.center_y > lp.bbox.min_y && ci.center_y < lp.bbox.max_y &&
                PointInPolygon(ci.center_x, ci.center_y, lp.poly))
            {
                ++hit;
            }
        }
        return hit;
    };

    const double copperBoxArea =
        input.has_copper_bounds
            ? std::max(1.0, (input.copper_max_x - input.copper_min_x) * (input.copper_max_y - input.copper_min_y))
            : 0.0;

    std::unordered_set<std::uint64_t> moveSet;
    std::unordered_set<std::string>   layerNamesUsed;
    const ExtractedLoop*              activeOuter = existingOuter;
    std::size_t                       chosenCandIdx = std::numeric_limits<std::size_t>::max();

    // Step 1: Detect / refine outer board outline if Edge.Cuts missing or superseded by richer mechanical outline
    if (!existingOuter || existingOuter->is_plain_rect)
    {
        double      bestScore = -1.0;
        std::size_t bestIdx   = std::numeric_limits<std::size_t>::max();

        for (std::size_t i = 0; i < candBoardLoops.size(); ++i)
        {
            const auto& lp = candBoardLoops[i];
            if (!input.copper_items.empty() && copperCoverage(lp) < 0.70)
            {
                continue;
            }

            if (existingOuter)
            {
                // Do not let a giant A4/A3 drawing border replace an existing fitting board rect.
                if (input.has_copper_bounds &&
                    lp.area_mm2 > existingOuter->area_mm2 * 2.5 &&
                    lp.area_mm2 > copperBoxArea * 3.0)
                {
                    continue;
                }
                const double iou = ComputeBBoxIoU(lp.bbox, existingOuter->bbox);
                // Only supersede an existing plain rectangle if candidate aligns closely AND adds non-rect detail (arcs/notches)
                if (!(iou >= 0.70 && !lp.is_plain_rect))
                {
                    continue;
                }
            }
            else if (input.has_copper_bounds && copperBoxArea > 1.0 &&
                     lp.area_mm2 > copperBoxArea * 8.0 && lp.affinity != LayerCandidateAffinity::ExplicitOutline)
            {
                // Skip obvious outer titleblock borders when an inner tight outline also exists
                bool hasTighter = false;
                for (const auto& other : candBoardLoops)
                {
                    if (&other != &lp && copperCoverage(other) >= 0.70 && other.area_mm2 < lp.area_mm2 * 0.65)
                    {
                        hasTighter = true;
                        break;
                    }
                }
                if (hasTighter) continue;
            }

            double score = 100.0 * copperCoverage(lp);
            if (lp.affinity == LayerCandidateAffinity::ExplicitOutline)      score += 60.0;
            else if (lp.affinity == LayerCandidateAffinity::PreferredMechanical) score += 35.0;
            else                                                              score += 10.0;
            if (!lp.is_plain_rect) score += 15.0;
            // Slightly prefer tighter enclosing boundary over oversized frame
            score -= std::log10(std::max(1.0, lp.area_mm2)) * 2.0;

            if (score > bestScore)
            {
                bestScore = score;
                bestIdx   = i;
            }
        }

        if (bestIdx != std::numeric_limits<std::size_t>::max())
        {
            const auto& chosen = candBoardLoops[bestIdx];
            bool dupExisting = false;
            if (existingOuter && AreLoopsGeometricallySame(*existingOuter, chosen))
            {
                dupExisting = true;
            }
            if (!dupExisting)
            {
                if (existingOuter && existingOuter->is_plain_rect && !chosen.is_plain_rect)
                {
                    for (std::uint64_t duid : existingOuter->primitive_uids)
                    {
                        result.remove_duplicate_edge_uids.push_back(duid);
                    }
                    result.notes.push_back("检测到机械层非矩形异形板框（含圆弧/倒角），替代默认矩形外框迁移至 Edge.Cuts。");
                }
                for (std::uint64_t uid : chosen.primitive_uids)
                {
                    if (moveSet.insert(uid).second)
                    {
                        result.move_to_edge_cuts_uids.push_back(uid);
                    }
                }
                ++result.promoted_outline_count;
                layerNamesUsed.insert(chosen.layer_name.empty() ? chosen.canonical_layer : chosen.layer_name);
                activeOuter   = &chosen;
                chosenCandIdx = bestIdx;
            }
        }
    }

    // Step 2: Detect internal board cutouts / milled slots strictly inside activeOuter
    if (activeOuter)
    {
        for (std::size_t i = 0; i < candBoardLoops.size(); ++i)
        {
            if (i == chosenCandIdx) continue;
            const auto& lp = candBoardLoops[i];

            if (!activeOuter->bbox.ContainsBox(lp.bbox, 0.20)) continue;
            if (lp.area_mm2 >= activeOuter->area_mm2 * 0.68) continue;

            const double cx = lp.bbox.CenterX();
            const double cy = lp.bbox.CenterY();
            if (!PointInPolygon(cx, cy, activeOuter->poly)) continue;

            bool dupEdge = false;
            for (const auto& elp : edgeLoops)
            {
                if (AreLoopsGeometricallySame(elp, lp))
                {
                    dupEdge = true;
                    break;
                }
            }
            if (dupEdge) continue;

            const bool explicitCutoutLayer = lp.affinity == LayerCandidateAffinity::ExplicitOutline &&
                    ContainsAny(ToLowerAscii(lp.layer_name), {"milling", "cutout", "cut-out", "cut out",
                                                             "slot", "挖槽", "开槽", "铣", "镂空"});
            // Cutouts do not enclose SMD/THT component centers inside the hole.
            if (!explicitCutoutLayer && (countCopperStrictlyInside(lp) > 0 ||
                std::any_of(input.pad_bounds.begin(), input.pad_bounds.end(), [&](const auto& pad) {
                    return pad.max_x > lp.bbox.min_x && pad.min_x < lp.bbox.max_x &&
                           pad.max_y > lp.bbox.min_y && pad.min_y < lp.bbox.max_y;
                })))
            {
                continue;
            }
            // On generic drawing layers without mechanical affinity, avoid accidental annotation circles < 0.8 mm
            if (lp.affinity == LayerCandidateAffinity::GenericUser && lp.area_mm2 < 0.5)
            {
                continue;
            }

            bool addedAny = false;
            for (std::uint64_t uid : lp.primitive_uids)
            {
                if (moveSet.insert(uid).second)
                {
                    result.move_to_edge_cuts_uids.push_back(uid);
                    addedAny = true;
                }
            }
            if (addedAny)
            {
                ++result.promoted_cutout_count;
                layerNamesUsed.insert(lp.layer_name.empty() ? lp.canonical_layer : lp.layer_name);
            }
        }
    }

    // Step 3: Only explicit routing layers qualify within a footprint. A
    // package body often passes between pad centres or overlaps only their toes.
    std::size_t retained = 0;
    for (const auto& lp : candFpLoops)
    {
        if (lp.affinity == LayerCandidateAffinity::Excluded) continue;
        if (lp.affinity != LayerCandidateAffinity::ExplicitOutline)
        {
            ++retained;
            continue;
        }
        if (lp.area_mm2 < 0.20) continue;

        bool dupEdge = false;
        for (const auto& elp : edgeLoops)
        {
            if (elp.is_footprint_child && elp.footprint_uid == lp.footprint_uid &&
                AreLoopsGeometricallySame(elp, lp))
            {
                dupEdge = true;
                break;
            }
        }
        if (dupEdge) continue;

        bool addedAny = false;
        for (std::uint64_t uid : lp.primitive_uids)
        {
            if (moveSet.insert(uid).second)
            {
                result.move_to_edge_cuts_uids.push_back(uid);
                addedAny = true;
            }
        }
        if (addedAny)
        {
            ++result.footprint_slot_cutout_count;
            layerNamesUsed.insert(lp.layer_name.empty() ? lp.canonical_layer : lp.layer_name);
        }
    }

    if (retained)
        result.notes.emplace_back("已保留 " + std::to_string(retained) +
                                  " 个无明确铣槽标识的封装闭合轮廓在原层。如需开槽，请核对源层。");
    result.source_layers_used.assign(layerNamesUsed.begin(), layerNamesUsed.end());
    return result;
}

}  // namespace lixteen::import
