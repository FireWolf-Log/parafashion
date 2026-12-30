#include <GL/glew.h>
#include <tracing/mesh_type.h>
#include <vcg/complex/algorithms/parametrization/uv_utils.h>
#include <vcg/space/index/grid_static_ptr.h>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <queue>
#include <utility>
#include <vector>
#include "pattern_texture.h"

namespace parafashion_tex {
namespace {

using Scalar = TraceMesh::ScalarType;
using Point = TraceMesh::CoordType;
using UV = vcg::Point2d;
using Box3 = vcg::Box3<Scalar>;

constexpr double kUvSeamEps = 1e-5;
constexpr size_t kMaxLocalPatchFaces = 1024;

bool finitePoint(const Point &p)
{
    return std::isfinite(p.X()) && std::isfinite(p.Y()) && std::isfinite(p.Z());
}

bool finiteUV(const UV &uv)
{
    return std::isfinite(uv.X()) && std::isfinite(uv.Y());
}

bool computeFaceNormal(const TraceMesh::FaceType &face, Point &unitNormal)
{
    const Point &p0 = face.cP(0);
    const Point &p1 = face.cP(1);
    const Point &p2 = face.cP(2);
    if (!finitePoint(p0) || !finitePoint(p1) || !finitePoint(p2))
        return false;
    const Point n = (p1 - p0) ^ (p2 - p0);
    const Scalar sqNorm = n.SquaredNorm();
    if (!std::isfinite(sqNorm) || sqNorm <= Scalar(1e-30))
        return false;
    unitNormal = n / std::sqrt(sqNorm);
    return finitePoint(unitNormal);
}

Box3 inflatedBox(const Box3 &box, Scalar pad)
{
    Box3 out = box;
    out.Offset(pad);
    return out;
}

Scalar pointBoxSquaredDistance(const Point &p, const Box3 &box)
{
    Scalar sq = Scalar(0);
    for (int k = 0; k < 3; ++k)
    {
        Scalar d = Scalar(0);
        if (p[k] < box.min[k])
            d = box.min[k] - p[k];
        else if (p[k] > box.max[k])
            d = p[k] - box.max[k];
        sq += d * d;
    }
    return sq;
}

// Exact Voronoi-region closest point on triangle (a, b, c) with clamped barycentrics.
void closestPointOnTriangle(const Point &p, const Point &a, const Point &b, const Point &c,
                            Point &closest, Scalar &wa, Scalar &wb, Scalar &wc)
{
    const Point ab = b - a;
    const Point ac = c - a;
    const Point ap = p - a;
    const Scalar d1 = ab.dot(ap);
    const Scalar d2 = ac.dot(ap);
    if (d1 <= Scalar(0) && d2 <= Scalar(0))
    {
        closest = a;
        wa = Scalar(1);
        wb = Scalar(0);
        wc = Scalar(0);
        return;
    }

    const Point bp = p - b;
    const Scalar d3 = ab.dot(bp);
    const Scalar d4 = ac.dot(bp);
    if (d3 >= Scalar(0) && d4 <= d3)
    {
        closest = b;
        wa = Scalar(0);
        wb = Scalar(1);
        wc = Scalar(0);
        return;
    }

    const Scalar vc = d1 * d4 - d3 * d2;
    if (vc <= Scalar(0) && d1 >= Scalar(0) && d3 <= Scalar(0))
    {
        const Scalar denom = d1 - d3;
        const Scalar v = denom > Scalar(0) ? d1 / denom : Scalar(0);
        closest = a + ab * v;
        wa = Scalar(1) - v;
        wb = v;
        wc = Scalar(0);
        return;
    }

    const Point cp = p - c;
    const Scalar d5 = ab.dot(cp);
    const Scalar d6 = ac.dot(cp);
    if (d6 >= Scalar(0) && d5 <= d6)
    {
        closest = c;
        wa = Scalar(0);
        wb = Scalar(0);
        wc = Scalar(1);
        return;
    }

    const Scalar vb = d5 * d2 - d1 * d6;
    if (vb <= Scalar(0) && d2 >= Scalar(0) && d6 <= Scalar(0))
    {
        const Scalar denom = d2 - d6;
        const Scalar w = denom > Scalar(0) ? d2 / denom : Scalar(0);
        closest = a + ac * w;
        wa = Scalar(1) - w;
        wb = Scalar(0);
        wc = w;
        return;
    }

    const Scalar va = d3 * d6 - d5 * d4;
    const Scalar d43 = d4 - d3;
    const Scalar d56 = d5 - d6;
    if (va <= Scalar(0) && d43 >= Scalar(0) && d56 >= Scalar(0))
    {
        const Scalar denom = d43 + d56;
        const Scalar w = denom > Scalar(0) ? d43 / denom : Scalar(0);
        closest = b + (c - b) * w;
        wa = Scalar(0);
        wb = Scalar(1) - w;
        wc = w;
        return;
    }

    const Scalar sum = va + vb + vc;
    if (!(sum > Scalar(0)))
    {
        closest = a;
        wa = Scalar(1);
        wb = Scalar(0);
        wc = Scalar(0);
        return;
    }
    const Scalar inv = Scalar(1) / sum;
    wb = std::max(Scalar(0), vb * inv);
    wc = std::max(Scalar(0), vc * inv);
    wa = std::max(Scalar(0), Scalar(1) - wb - wc);
    const Scalar wSum = wa + wb + wc;
    if (wSum > Scalar(0))
    {
        wa /= wSum;
        wb /= wSum;
        wc /= wSum;
    }
    closest = a * wa + b * wb + c * wc;
}

struct SourceFaceEntry {
    using ScalarType = Scalar;

    size_t entryIndex = 0;
    size_t faceIndex = 0;
    Point p[3];
    UV uv[3];
    Point normal = Point(0, 0, 0);
    Point posCenter = Point(0, 0, 0);
    UV uvCenter = UV(0, 0);
    Box3 bbox;
    int chartId = -1;
    double maxUvEdge = 0.0;
    double maxUvPer3D = 0.0;

    bool IsD() const { return false; }
    void GetBBox(Box3 &b) const { b = bbox; }
};

Scalar closestPointOnEntry(const SourceFaceEntry &entry, const Point &query,
                           Point &closest, Scalar &wa, Scalar &wb, Scalar &wc)
{
    closestPointOnTriangle(query, entry.p[0], entry.p[1], entry.p[2], closest, wa, wb, wc);
    return (query - closest).SquaredNorm();
}

UV evaluateEntryUV(const SourceFaceEntry &entry, Scalar wa, Scalar wb, Scalar wc)
{
    return entry.uv[0] * wa + entry.uv[1] * wb + entry.uv[2] * wc;
}

bool projectPointOnEntryUV(const SourceFaceEntry &entry, const Point &query, UV &uvOut)
{
    Point closest;
    Scalar wa = 0, wb = 0, wc = 0;
    closestPointOnEntry(entry, query, closest, wa, wb, wc);
    uvOut = evaluateEntryUV(entry, wa, wb, wc);
    return finiteUV(uvOut);
}

class EntryMarker {
public:
    explicit EntryMarker(size_t count = 0) : stamps_(count, 0), gen_(1) {}

    void resize(size_t count)
    {
        stamps_.assign(count, 0);
        gen_ = 1;
    }

    void UnMarkAll()
    {
        ++gen_;
        if (gen_ == 0)
        {
            std::fill(stamps_.begin(), stamps_.end(), 0);
            gen_ = 1;
        }
    }

    bool IsMarked(const SourceFaceEntry *elem) const
    {
        return stamps_[elem->entryIndex] == gen_;
    }

    void Mark(const SourceFaceEntry *elem)
    {
        stamps_[elem->entryIndex] = gen_;
    }

private:
    std::vector<uint32_t> stamps_;
    uint32_t gen_ = 1;
};

struct UnconstrainedEntryDistFunctor {
    using ScalarType = Scalar;
    using QueryType = Point;

    static const Point &Pos(const Point &p) { return p; }

    bool operator()(const SourceFaceEntry &entry, const Point &query,
                    Scalar &minDist, Point &closest) const
    {
        const Scalar minDistSq = minDist * minDist;
        if (pointBoxSquaredDistance(query, entry.bbox) >= minDistSq)
            return false;
        Point candClosest;
        Scalar wa = 0, wb = 0, wc = 0;
        const Scalar distSq = closestPointOnEntry(entry, query, candClosest, wa, wb, wc);
        if (distSq < minDistSq)
        {
            minDist = std::sqrt(distSq);
            closest = candClosest;
            return true;
        }
        return false;
    }
};

struct FrontFacingEntryDistFunctor {
    using ScalarType = Scalar;
    using QueryType = Point;

    Point targetNormal;

    static const Point &Pos(const Point &p) { return p; }

    bool operator()(const SourceFaceEntry &entry, const Point &query,
                    Scalar &minDist, Point &closest) const
    {
        if (entry.normal.dot(targetNormal) <= Scalar(0))
            return false;
        const Scalar minDistSq = minDist * minDist;
        if (pointBoxSquaredDistance(query, entry.bbox) >= minDistSq)
            return false;
        Point candClosest;
        Scalar wa = 0, wb = 0, wc = 0;
        const Scalar distSq = closestPointOnEntry(entry, query, candClosest, wa, wb, wc);
        if (distSq < minDistSq)
        {
            minDist = std::sqrt(distSq);
            closest = candClosest;
            return true;
        }
        return false;
    }
};

class SourceSurfaceIndex {
public:
    SourceSurfaceIndex() = default;
    explicit SourceSurfaceIndex(const TraceMesh &source)
    {
        build(source);
    }

    void build(const TraceMesh &source)
    {
        valid_ = false;
        entries_.clear();
        uvAdj_.clear();
        seamOpposite_.clear();
        chartHasSelfSeam_.clear();
        sourceBBox_.SetNull();
        avgEdgeLen_ = Scalar(0);
        buildImpl(source);
    }

    bool valid() const { return valid_; }
    const Box3 &bbox() const { return sourceBBox_; }
    Scalar avgEdgeLen() const { return avgEdgeLen_; }
    bool chartHasSelfSeam(int chartId) const
    {
        return chartId >= 0 && static_cast<size_t>(chartId) < chartHasSelfSeam_.size()
            && chartHasSelfSeam_[static_cast<size_t>(chartId)];
    }

    const SourceFaceEntry *findClosestNormalAware(const Point &query,
                                                  const Point &targetNormal,
                                                  bool hasTargetNormal,
                                                  Scalar localScale,
                                                  Scalar maxDistance,
                                                  Scalar &outDist,
                                                  Point &outClosest)
    {
        if (!valid_)
            return nullptr;

        const Scalar paddedMax = maxDistance * Scalar(1.0 + 1e-6) + Scalar(1e-12);
        UnconstrainedEntryDistFunctor anyFunctor;
        Scalar dAny = paddedMax;
        Point pAny;
        const SourceFaceEntry *eAny = grid_.GetClosest(anyFunctor, marker_, query,
                                                       paddedMax, dAny, pAny);
        if (!eAny)
            return nullptr;

        if (!hasTargetNormal || eAny->normal.dot(targetNormal) > Scalar(0))
        {
            outDist = dAny;
            outClosest = pAny;
            return eAny;
        }

        const Scalar normalMaxDist = std::min(
            maxDistance,
            std::max({dAny * Scalar(4.0),
                      localScale * Scalar(2.0),
                      sourceBBox_.Diag() * Scalar(0.05)}));
        const Scalar paddedNormalMax = normalMaxDist * Scalar(1.0 + 1e-6) + Scalar(1e-12);
        FrontFacingEntryDistFunctor frontFunctor{targetNormal};
        Scalar dFront = paddedNormalMax;
        Point pFront;
        const SourceFaceEntry *eFront = grid_.GetClosest(frontFunctor, marker_, query,
                                                         paddedNormalMax, dFront, pFront);
        if (eFront)
        {
            outDist = dFront;
            outClosest = pFront;
            return eFront;
        }

        outDist = dAny;
        outClosest = pAny;
        return eAny;
    }

    void collectLocalUvPatch(const SourceFaceEntry *seed,
                             const Box3 &triBox,
                             Scalar centroidDist,
                             std::vector<const SourceFaceEntry *> &outPatch)
    {
        outPatch.clear();
        if (!seed || !valid_)
            return;

        const bool selfSeam = chartHasSelfSeam(seed->chartId);
        const Scalar triDiag = triBox.Diag();
        const Scalar pad = selfSeam
            ? std::max(triDiag * Scalar(0.75), centroidDist * Scalar(2.0) + avgEdgeLen_ * Scalar(0.5))
            : std::max(triDiag * Scalar(0.75), centroidDist * Scalar(2.0) + avgEdgeLen_ * Scalar(2.0));
        const Scalar maxPathDist = std::max(triDiag * Scalar(2.0),
                                            centroidDist * Scalar(2.5) + seed->bbox.Diag() * Scalar(1.5));
        Box3 patchBox = triBox;
        patchBox.Add(seed->bbox);
        patchBox.Offset(pad);

        nextVisitGen();
        if (selfSeam)
            nextBlockGen();

        std::queue<std::pair<size_t, Scalar>> q;
        const size_t seedIdx = seed->entryIndex;
        visited_[seedIdx] = visitGen_;
        q.push({seedIdx, Scalar(0)});

        auto blockOpposites = [&](size_t idx) {
            if (!selfSeam)
                return;
            for (size_t opp : seamOpposite_[idx])
                blocked_[opp] = blockGen_;
        };
        blockOpposites(seedIdx);

        while (!q.empty() && outPatch.size() < kMaxLocalPatchFaces)
        {
            const size_t cur = q.front().first;
            const Scalar curDist = q.front().second;
            q.pop();
            const SourceFaceEntry &curEntry = entries_[cur];
            outPatch.push_back(&curEntry);

            for (size_t nxt : uvAdj_[cur])
            {
                if (visited_[nxt] == visitGen_)
                    continue;
                if (selfSeam && blocked_[nxt] == blockGen_)
                    continue;

                const SourceFaceEntry &nxtEntry = entries_[nxt];
                const bool isOneRing = (cur == seedIdx);
                if (!isOneRing && !nxtEntry.bbox.Collide(patchBox))
                    continue;

                const Scalar stepDist = (nxtEntry.posCenter - curEntry.posCenter).Norm();
                const Scalar nextDist = curDist + stepDist;
                if (selfSeam && !isOneRing)
                {
                    if (nextDist > maxPathDist)
                        continue;
                    const double dist3D = (nxtEntry.posCenter - seed->posCenter).Norm();
                    const double uvDist = (nxtEntry.uvCenter - seed->uvCenter).Norm();
                    const double uvLimit = std::max(
                        4.0 * seed->maxUvPer3D * (dist3D + static_cast<double>(triDiag)),
                        2.5 * seed->maxUvEdge);
                    if (uvDist > uvLimit)
                        continue;
                }

                visited_[nxt] = visitGen_;
                blockOpposites(nxt);
                q.push({nxt, nextDist});
            }
        }
    }

    bool areEntriesLocallyUvConsistent(const SourceFaceEntry *e0,
                                       const SourceFaceEntry *e1,
                                       const SourceFaceEntry *e2,
                                       const Box3 &triBox,
                                       Scalar maxCornerDist)
    {
        if (!e0 || !e1 || !e2)
            return false;
        if (e0 == e1 && e1 == e2)
            return true;
        if (e0->chartId != e1->chartId || e0->chartId != e2->chartId)
            return false;
        if (!chartHasSelfSeam(e0->chartId))
            return true;

        collectLocalUvPatch(e0, triBox, maxCornerDist, scratchPatch_);
        bool found1 = (e1 == e0);
        bool found2 = (e2 == e0);
        for (const SourceFaceEntry *entry : scratchPatch_)
        {
            if (entry == e1)
                found1 = true;
            if (entry == e2)
                found2 = true;
            if (found1 && found2)
                return true;
        }
        return false;
    }

    void getInBox(const Box3 &box, std::vector<SourceFaceEntry *> &outEntries)
    {
        outEntries.clear();
        if (!valid_)
            return;
        grid_.GetInBox(marker_, box, outEntries);
    }

private:
    struct EdgeIncident {
        size_t entry = 0;
        int cornerA = 0;
        int cornerB = 0;
    };

    void nextVisitGen()
    {
        ++visitGen_;
        if (visitGen_ == 0)
        {
            std::fill(visited_.begin(), visited_.end(), 0);
            visitGen_ = 1;
        }
    }

    void nextBlockGen()
    {
        ++blockGen_;
        if (blockGen_ == 0)
        {
            std::fill(blocked_.begin(), blocked_.end(), 0);
            blockGen_ = 1;
        }
    }

    static bool uvClose(const UV &a, const UV &b)
    {
        return std::abs(a.X() - b.X()) <= kUvSeamEps
            && std::abs(a.Y() - b.Y()) <= kUvSeamEps;
    }

    static void addUnique(std::vector<size_t> &list, size_t value)
    {
        if (std::find(list.begin(), list.end(), value) == list.end())
            list.push_back(value);
    }

    void buildImpl(const TraceMesh &source)
    {
        if (source.fn == 0 || source.vert.empty())
            return;

        entries_.reserve(source.face.size());
        Scalar edgeSum = Scalar(0);
        size_t edgeCount = 0;

        for (size_t fi = 0; fi < source.face.size(); ++fi)
        {
            const auto &f = source.face[fi];
            if (f.IsD())
                continue;
            if (!finiteUV(f.cWT(0).P()) || !finiteUV(f.cWT(1).P()) || !finiteUV(f.cWT(2).P()))
                continue;
            Point normal;
            if (!computeFaceNormal(f, normal))
                continue;

            SourceFaceEntry entry;
            entry.entryIndex = entries_.size();
            entry.faceIndex = fi;
            entry.normal = normal;
            for (int k = 0; k < 3; ++k)
            {
                entry.p[k] = f.cP(k);
                entry.uv[k] = f.cWT(k).P();
                entry.bbox.Add(entry.p[k]);
            }
            entry.posCenter = (entry.p[0] + entry.p[1] + entry.p[2]) / Scalar(3);
            entry.uvCenter = (entry.uv[0] + entry.uv[1] + entry.uv[2]) / 3.0;
            for (int k = 0; k < 3; ++k)
            {
                const int kn = (k + 1) % 3;
                const Scalar len3d = (entry.p[kn] - entry.p[k]).Norm();
                const double uvLen = (entry.uv[kn] - entry.uv[k]).Norm();
                edgeSum += len3d;
                ++edgeCount;
                entry.maxUvEdge = std::max(entry.maxUvEdge, uvLen);
                if (len3d > Scalar(1e-12))
                    entry.maxUvPer3D = std::max(entry.maxUvPer3D, uvLen / static_cast<double>(len3d));
            }
            sourceBBox_.Add(entry.bbox);
            entries_.push_back(entry);
        }

        if (entries_.empty() || !std::isfinite(sourceBBox_.Diag()) || !(sourceBBox_.Diag() > Scalar(0)))
            return;

        avgEdgeLen_ = edgeCount > 0 ? edgeSum / static_cast<Scalar>(edgeCount) : sourceBBox_.Diag() * Scalar(0.01);

        // Build 3D shared-edge and shared-vertex topology without requiring precomputed FFAdj on source.
        const auto *vertBase = &source.vert[0];
        std::map<std::pair<size_t, size_t>, std::vector<EdgeIncident>> edgeMap;
        std::vector<std::vector<std::pair<size_t, int>>> vertInc(source.vert.size());
        for (const auto &entry : entries_)
        {
            const auto &f = source.face[entry.faceIndex];
            for (int k = 0; k < 3; ++k)
            {
                const int kn = (k + 1) % 3;
                const size_t v0 = static_cast<size_t>(f.cV(k) - vertBase);
                const size_t v1 = static_cast<size_t>(f.cV(kn) - vertBase);
                if (v0 < vertInc.size())
                    vertInc[v0].push_back({entry.entryIndex, k});
                if (v0 < v1)
                    edgeMap[{v0, v1}].push_back({entry.entryIndex, k, kn});
                else
                    edgeMap[{v1, v0}].push_back({entry.entryIndex, kn, k});
            }
        }

        uvAdj_.resize(entries_.size());
        seamOpposite_.resize(entries_.size());
        for (const auto &kv : edgeMap)
        {
            const auto &inc = kv.second;
            for (size_t a = 0; a < inc.size(); ++a)
            {
                for (size_t b = a + 1; b < inc.size(); ++b)
                {
                    const auto &ea = inc[a];
                    const auto &eb = inc[b];
                    const bool continuous = uvClose(entries_[ea.entry].uv[ea.cornerA],
                                                    entries_[eb.entry].uv[eb.cornerA])
                                         && uvClose(entries_[ea.entry].uv[ea.cornerB],
                                                    entries_[eb.entry].uv[eb.cornerB]);
                    if (continuous)
                    {
                        addUnique(uvAdj_[ea.entry], eb.entry);
                        addUnique(uvAdj_[eb.entry], ea.entry);
                    }
                    else
                    {
                        addUnique(seamOpposite_[ea.entry], eb.entry);
                        addUnique(seamOpposite_[eb.entry], ea.entry);
                    }
                }
            }
        }

        // Also record faces meeting at a shared 3D seam vertex with discontinuous wedge UVs.
        for (const auto &inc : vertInc)
        {
            if (inc.size() < 2)
                continue;
            for (size_t a = 0; a < inc.size(); ++a)
            {
                for (size_t b = a + 1; b < inc.size(); ++b)
                {
                    const size_t ea = inc[a].first;
                    const size_t eb = inc[b].first;
                    if (ea == eb)
                        continue;
                    if (!uvClose(entries_[ea].uv[inc[a].second], entries_[eb].uv[inc[b].second]))
                    {
                        addUnique(seamOpposite_[ea], eb);
                        addUnique(seamOpposite_[eb], ea);
                    }
                }
            }
        }

        // Assign UV-continuous chart IDs via BFS.
        int numCharts = 0;
        std::queue<size_t> q;
        for (size_t i = 0; i < entries_.size(); ++i)
        {
            if (entries_[i].chartId >= 0)
                continue;
            const int cid = numCharts++;
            entries_[i].chartId = cid;
            q.push(i);
            while (!q.empty())
            {
                const size_t cur = q.front();
                q.pop();
                for (size_t nxt : uvAdj_[cur])
                {
                    if (entries_[nxt].chartId < 0)
                    {
                        entries_[nxt].chartId = cid;
                        q.push(nxt);
                    }
                }
            }
        }

        chartHasSelfSeam_.assign(static_cast<size_t>(numCharts), false);
        for (size_t i = 0; i < entries_.size(); ++i)
        {
            const int cid = entries_[i].chartId;
            for (size_t opp : seamOpposite_[i])
            {
                if (entries_[opp].chartId == cid)
                    chartHasSelfSeam_[static_cast<size_t>(cid)] = true;
            }
        }

        // Ensure positive grid extent along all 3 axes even for flat planar source meshes.
        Box3 gridBox = sourceBBox_;
        const Scalar pad = std::max(sourceBBox_.Diag() / static_cast<Scalar>(entries_.size()),
                                    sourceBBox_.Diag() * Scalar(1e-4));
        gridBox.Offset(pad);
        grid_.Set(entries_.begin(), entries_.end(), gridBox, static_cast<int>(entries_.size()));

        marker_.resize(entries_.size());
        visited_.assign(entries_.size(), 0);
        blocked_.assign(entries_.size(), 0);
        valid_ = true;
    }

    bool valid_ = false;
    std::vector<SourceFaceEntry> entries_;
    std::vector<std::vector<size_t>> uvAdj_;
    std::vector<std::vector<size_t>> seamOpposite_;
    std::vector<bool> chartHasSelfSeam_;
    Box3 sourceBBox_;
    Scalar avgEdgeLen_ = Scalar(0);
    vcg::GridStaticPtr<SourceFaceEntry, Scalar> grid_;
    EntryMarker marker_;
    std::vector<uint32_t> visited_;
    std::vector<uint32_t> blocked_;
    uint32_t visitGen_ = 1;
    uint32_t blockGen_ = 1;
    std::vector<const SourceFaceEntry *> scratchPatch_;
};

QPointF patternPoint(const TraceMesh::FaceType &face, int corner, const QPointF &shift, double scale)
{
    const auto &uv = face.cWT(corner).P();
    return shift + QPointF(uv.X() * scale, uv.Y() * scale);
}

double cross(const QPointF &a, const QPointF &b)
{
    return a.x() * b.y() - a.y() * b.x();
}

// Match the OpenGL sampler (repeat and linear filtering, with V=0 at the bottom).
QRgb sampleTexture(const QImage &image, double u, double v)
{
    const double x = (u - std::floor(u)) * image.width() - 0.5;
    const double y = (1.0 - (v - std::floor(v))) * image.height() - 0.5;
    const int left = static_cast<int>(std::floor(x));
    const int top = static_cast<int>(std::floor(y));
    const double dx = x - left;
    const double dy = y - top;
    const int x0 = (left + image.width()) % image.width();
    const int x1 = (left + 1) % image.width();
    const int y0 = (top + image.height()) % image.height();
    const int y1 = (top + 1) % image.height();
    const QRgb a = image.pixel(x0, y0);
    const QRgb b = image.pixel(x1, y0);
    const QRgb c = image.pixel(x0, y1);
    const QRgb d = image.pixel(x1, y1);
    const auto mix = [&](int av, int bv, int cv, int dv) {
        return qRound((av * (1 - dx) + bv * dx) * (1 - dy)
                    + (cv * (1 - dx) + dv * dx) * dy);
    };
    return qRgba(mix(qRed(a), qRed(b), qRed(c), qRed(d)),
                 mix(qGreen(a), qGreen(b), qGreen(c), qGreen(d)),
                 mix(qBlue(a), qBlue(b), qBlue(c), qBlue(d)),
                 mix(qAlpha(a), qAlpha(b), qAlpha(c), qAlpha(d)));
}

void rasterizeLinearTriangle(QImage &raster, const QImage &source,
                             const QPointF &a, const QPointF &b, const QPointF &c,
                             double area, int x0, int x1, int y0, int y1,
                             const UV &uv0, const UV &uv1, const UV &uv2)
{
    for (int y = y0; y < y1; ++y)
    {
        auto *row = reinterpret_cast<QRgb *>(raster.scanLine(y));
        for (int x = x0; x < x1; ++x)
        {
            const QPointF local = QPointF(x + 0.5, y + 0.5) - a;
            const double wb = cross(local, c - a) / area;
            const double wc = cross(b - a, local) / area;
            const double wa = 1.0 - wb - wc;
            if (wa >= -1e-9 && wb >= -1e-9 && wc >= -1e-9)
            {
                const UV uv = uv0 * wa + uv1 * wb + uv2 * wc;
                row[x] = sampleTexture(source, uv.X(), uv.Y());
            }
        }
    }
}

Box3 computeTargetBBox(const TraceMesh &target)
{
    Box3 box;
    for (size_t i = 0; i < target.face.size(); ++i)
    {
        const auto &face = target.face[i];
        if (face.IsD())
            continue;
        for (int j = 0; j < 3; ++j)
        {
            if (finitePoint(face.cP(j)))
                box.Add(face.cP(j));
        }
    }
    return box;
}

} // namespace

bool loadSourceUVs(const std::string &path, TraceMesh &mesh, SourceUVs &uvs)
{
    using namespace vcg::tri::io;
    const QString suffix = QFileInfo(QString::fromStdString(path)).suffix().toLower();
    int mask = 0;
    if (suffix == QStringLiteral("obj"))
        ImporterOBJ<TraceMesh>::LoadMask(path.c_str(), mask);
    else if (suffix == QStringLiteral("ply"))
        ImporterPLY<TraceMesh>::LoadMask(path.c_str(), mask);
    if (mesh.fn == 0 || !(mask & (Mask::IOM_WEDGTEXCOORD | Mask::IOM_VERTTEXCOORD)))
        return false;

    SourceUVs loaded(mesh.face.size());
    for (size_t i = 0; i < mesh.face.size(); ++i)
    {
        auto &face = mesh.face[i];
        for (int j = 0; j < 3; ++j)
        {
            if (!(mask & Mask::IOM_WEDGTEXCOORD))
                face.WT(j).P() = face.V(j)->T().P();
            loaded[i][j] = face.WT(j).P();
            if (!finiteUV(loaded[i][j]))
                return false;
        }
    }
    uvs.swap(loaded);
    return true;
}

SourceUVs projectSourceUVs(const TraceMesh &source, const TraceMesh &target)
{
    if (source.fn == 0 || target.fn == 0)
        return {};

    SourceSurfaceIndex srcIndex(source);
    if (!srcIndex.valid())
        return {};

    const Box3 targetBBox = computeTargetBBox(target);
    if (targetBBox.IsNull())
        return {};
    const Scalar maxDistance = srcIndex.bbox().Diag() + targetBBox.Diag()
                             + (srcIndex.bbox().Center() - targetBBox.Center()).Norm();
    if (!std::isfinite(maxDistance) || !(maxDistance > Scalar(0)))
        return {};

    SourceUVs projected(target.face.size());
    std::vector<const SourceFaceEntry *> localPatch;
    localPatch.reserve(64);

    for (size_t i = 0; i < target.face.size(); ++i)
    {
        const auto &targetFace = target.face[i];
        if (targetFace.IsD())
            continue;

        const Point p[3] = {targetFace.cP(0), targetFace.cP(1), targetFace.cP(2)};
        if (!finitePoint(p[0]) || !finitePoint(p[1]) || !finitePoint(p[2]))
            return {};

        Point targetNormal;
        const bool hasTargetNormal = computeFaceNormal(targetFace, targetNormal);
        const Point center = (p[0] + p[1] + p[2]) / Scalar(3);

        Box3 triBox;
        triBox.Add(p[0]);
        triBox.Add(p[1]);
        triBox.Add(p[2]);
        const Scalar triMaxEdge = std::max({(p[1] - p[0]).Norm(),
                                            (p[2] - p[1]).Norm(),
                                            (p[0] - p[2]).Norm()});

        const SourceFaceEntry *entries[3] = {nullptr, nullptr, nullptr};
        UV cornerUVs[3];
        Scalar maxCornerDist = Scalar(0);

        for (int j = 0; j < 3; ++j)
        {
            // Query slightly inside the triangle so adjacent faces keep distinct UVs at a seam.
            const Point query = p[j] + (center - p[j]) * Scalar(0.001);
            Scalar dist = Scalar(0);
            Point closest;
            entries[j] = srcIndex.findClosestNormalAware(query, targetNormal, hasTargetNormal,
                                                         triMaxEdge, maxDistance, dist, closest);
            if (!entries[j] || !projectPointOnEntryUV(*entries[j], p[j], cornerUVs[j]))
                return {};
            maxCornerDist = std::max(maxCornerDist, dist);
        }

        if (!srcIndex.areEntriesLocallyUvConsistent(entries[0], entries[1], entries[2],
                                                    triBox, maxCornerDist))
        {
            Scalar centroidDist = Scalar(0);
            Point centroidClosest;
            const SourceFaceEntry *seed = srcIndex.findClosestNormalAware(
                center, targetNormal, hasTargetNormal, triMaxEdge, maxDistance,
                centroidDist, centroidClosest);
            if (!seed)
                return {};

            srcIndex.collectLocalUvPatch(seed, triBox, centroidDist, localPatch);
            const bool seedSelfSeam = srcIndex.chartHasSelfSeam(seed->chartId);

            for (int j = 0; j < 3; ++j)
            {
                if (!seedSelfSeam && entries[j]->chartId == seed->chartId)
                    continue;

                const SourceFaceEntry *bestFront = nullptr;
                Scalar bestFrontSq = std::numeric_limits<Scalar>::max();
                UV bestFrontUV;

                const SourceFaceEntry *bestAny = nullptr;
                Scalar bestAnySq = std::numeric_limits<Scalar>::max();
                UV bestAnyUV;

                for (const SourceFaceEntry *cand : localPatch)
                {
                    const bool isFront = !hasTargetNormal || cand->normal.dot(targetNormal) > Scalar(0);
                    const Scalar boxSq = pointBoxSquaredDistance(p[j], cand->bbox);
                    if (isFront && boxSq >= bestFrontSq && boxSq >= bestAnySq)
                        continue;
                    if (!isFront && (bestFront != nullptr || boxSq >= bestAnySq))
                        continue;

                    Point closest;
                    Scalar wa = 0, wb = 0, wc = 0;
                    const Scalar distSq = closestPointOnEntry(*cand, p[j], closest, wa, wb, wc);
                    if (isFront && distSq < bestFrontSq)
                    {
                        bestFrontSq = distSq;
                        bestFront = cand;
                        bestFrontUV = evaluateEntryUV(*cand, wa, wb, wc);
                    }
                    if (distSq < bestAnySq)
                    {
                        bestAnySq = distSq;
                        bestAny = cand;
                        bestAnyUV = evaluateEntryUV(*cand, wa, wb, wc);
                    }
                }

                if (bestFront)
                    cornerUVs[j] = bestFrontUV;
                else if (bestAny)
                    cornerUVs[j] = bestAnyUV;
                else if (!projectPointOnEntryUV(*seed, p[j], cornerUVs[j]))
                    return {};
            }
        }

        for (int j = 0; j < 3; ++j)
        {
            if (!finiteUV(cornerUVs[j]))
                return {};
            projected[i][j] = cornerUVs[j];
        }
    }
    return projected;
}

QImage bakePattern(const TraceMesh &mesh, const SourceUVs &uvs, const QImage &texture,
                   double scale, QPointF shift, QSize canvas,
                   const TraceMesh *textureSource)
{
    if (texture.isNull() || canvas.isEmpty())
        return {};

    const bool hasLinearUVs = !uvs.empty() && uvs.size() == mesh.face.size();
    SourceSurfaceIndex srcIndex;
    if (textureSource != nullptr)
        srcIndex.build(*textureSource);
    const bool useExact3D = textureSource != nullptr && srcIndex.valid();
    if (!useExact3D && !hasLinearUVs)
        return {};

    const QSize resolution = canvas.boundedTo(QSize(4000, 4000)) == canvas
        ? canvas : canvas.scaled(QSize(4000, 4000), Qt::KeepAspectRatio);
    QImage raster(resolution, QImage::Format_ARGB32);
    if (raster.isNull())
        return raster;

    const QImage source = texture.convertToFormat(QImage::Format_ARGB32);
    const double sx = double(raster.width()) / canvas.width();
    const double sy = double(raster.height()) / canvas.height();
    raster.fill(Qt::transparent);

    Scalar maxDistance = Scalar(0);
    if (useExact3D)
    {
        const Box3 targetBBox = computeTargetBBox(mesh);
        if (!targetBBox.IsNull())
        {
            maxDistance = srcIndex.bbox().Diag() + targetBBox.Diag()
                        + (srcIndex.bbox().Center() - targetBBox.Center()).Norm();
        }
        if (!std::isfinite(maxDistance) || !(maxDistance > Scalar(0)))
            return hasLinearUVs ? bakePattern(mesh, uvs, texture, scale, shift, canvas, nullptr) : QImage{};
    }

    std::vector<SourceFaceEntry *> boxCandidates;
    std::vector<const SourceFaceEntry *> frontCandidates;
    boxCandidates.reserve(128);
    frontCandidates.reserve(128);

    const auto clip = [](double coordinate, int limit) {
        return int(std::max(0.0, std::min(double(limit), coordinate)));
    };

    for (size_t i = 0; i < mesh.face.size(); ++i)
    {
        const auto &face = mesh.face[i];
        if (face.IsD() || !finiteUV(face.cWT(0).P())
            || !finiteUV(face.cWT(1).P()) || !finiteUV(face.cWT(2).P()))
            continue;

        const auto pixel = [&](int corner) {
            const QPointF pt = patternPoint(face, corner, shift, scale);
            return QPointF(pt.x() * sx, pt.y() * sy);
        };
        const QPointF a = pixel(0), b = pixel(1), c = pixel(2);
        const double area = cross(b - a, c - a);
        if (!std::isfinite(area) || std::abs(area) < 1e-10)
            continue;

        const int x0 = clip(std::floor(std::min({a.x(), b.x(), c.x()})), raster.width());
        const int x1 = clip(std::ceil(std::max({a.x(), b.x(), c.x()})), raster.width());
        const int y0 = clip(std::floor(std::min({a.y(), b.y(), c.y()})), raster.height());
        const int y1 = clip(std::ceil(std::max({a.y(), b.y(), c.y()})), raster.height());
        if (x0 >= x1 || y0 >= y1)
            continue;

        if (!useExact3D)
        {
            rasterizeLinearTriangle(raster, source, a, b, c, area, x0, x1, y0, y1,
                                    uvs[i][0], uvs[i][1], uvs[i][2]);
            continue;
        }

        const Point p0 = face.cP(0), p1 = face.cP(1), p2 = face.cP(2);
        if (!finitePoint(p0) || !finitePoint(p1) || !finitePoint(p2))
            continue;

        Point targetNormal;
        const bool hasTargetNormal = computeFaceNormal(face, targetNormal);
        const Point center = (p0 + p1 + p2) / Scalar(3);

        Box3 triBox;
        triBox.Add(p0);
        triBox.Add(p1);
        triBox.Add(p2);
        const Scalar triMaxEdge = std::max({(p1 - p0).Norm(),
                                            (p2 - p1).Norm(),
                                            (p0 - p2).Norm()});

        Scalar d0 = 0, d1 = 0, d2 = 0, dc = 0;
        Point tmpClosest;
        const Point q0 = p0 + (center - p0) * Scalar(0.001);
        const Point q1 = p1 + (center - p1) * Scalar(0.001);
        const Point q2 = p2 + (center - p2) * Scalar(0.001);
        const SourceFaceEntry *e0 = srcIndex.findClosestNormalAware(
            q0, targetNormal, hasTargetNormal, triMaxEdge, maxDistance, d0, tmpClosest);
        const SourceFaceEntry *e1 = srcIndex.findClosestNormalAware(
            q1, targetNormal, hasTargetNormal, triMaxEdge, maxDistance, d1, tmpClosest);
        const SourceFaceEntry *e2 = srcIndex.findClosestNormalAware(
            q2, targetNormal, hasTargetNormal, triMaxEdge, maxDistance, d2, tmpClosest);
        const SourceFaceEntry *ec = srcIndex.findClosestNormalAware(
            center, targetNormal, hasTargetNormal, triMaxEdge, maxDistance, dc, tmpClosest);
        if (!e0 || !e1 || !e2 || !ec)
            continue;

        // Exact single-face fast path: all 3 corners and centroid lie on the exact same flat source face.
        const Scalar flatEps = srcIndex.avgEdgeLen() * Scalar(1e-4);
        if (e0 == e1 && e1 == e2 && e2 == ec && dc <= flatEps)
        {
            Scalar wa = 0, wb = 0, wc = 0;
            const Scalar c0Sq = closestPointOnEntry(*e0, p0, tmpClosest, wa, wb, wc);
            const UV fuv0 = evaluateEntryUV(*e0, wa, wb, wc);
            const Scalar c1Sq = closestPointOnEntry(*e0, p1, tmpClosest, wa, wb, wc);
            const UV fuv1 = evaluateEntryUV(*e0, wa, wb, wc);
            const Scalar c2Sq = closestPointOnEntry(*e0, p2, tmpClosest, wa, wb, wc);
            const UV fuv2 = evaluateEntryUV(*e0, wa, wb, wc);
            const Scalar flatEpsSq = flatEps * flatEps;
            if (c0Sq <= flatEpsSq && c1Sq <= flatEpsSq && c2Sq <= flatEpsSq)
            {
                rasterizeLinearTriangle(raster, source, a, b, c, area, x0, x1, y0, y1,
                                        fuv0, fuv1, fuv2);
                continue;
            }
        }

        // General per-pixel 3D surface re-projection path.
        const Scalar dMax = std::max({d0, d1, d2, dc});
        const Scalar margin = std::max(dMax * Scalar(2.0), triBox.Diag() * Scalar(0.25))
                            + srcIndex.avgEdgeLen() * Scalar(0.5);
        const Scalar marginSq = margin * margin;

        srcIndex.getInBox(inflatedBox(triBox, margin), boxCandidates);
        frontCandidates.clear();
        auto addIfFront = [&](const SourceFaceEntry *cand) {
            if (!cand)
                return;
            if (hasTargetNormal && cand->normal.dot(targetNormal) <= Scalar(0))
                return;
            if (std::find(frontCandidates.begin(), frontCandidates.end(), cand) == frontCandidates.end())
                frontCandidates.push_back(cand);
        };
        for (const SourceFaceEntry *cand : boxCandidates)
        {
            if (!hasTargetNormal || cand->normal.dot(targetNormal) > Scalar(0))
                frontCandidates.push_back(cand);
        }
        addIfFront(e0);
        addIfFront(e1);
        addIfFront(e2);
        addIfFront(ec);

        const SourceFaceEntry *lastHit = (!hasTargetNormal || ec->normal.dot(targetNormal) > Scalar(0))
            ? ec : nullptr;

        for (int y = y0; y < y1; ++y)
        {
            auto *row = reinterpret_cast<QRgb *>(raster.scanLine(y));
            for (int x = x0; x < x1; ++x)
            {
                const QPointF local = QPointF(x + 0.5, y + 0.5) - a;
                double wb = cross(local, c - a) / area;
                double wc = cross(b - a, local) / area;
                double wa = 1.0 - wb - wc;
                if (wa < -1e-9 || wb < -1e-9 || wc < -1e-9)
                    continue;

                // Clamp scanline edge slack so boundary pixels never extrapolate off the target face.
                wa = std::max(0.0, wa);
                wb = std::max(0.0, wb);
                wc = std::max(0.0, wc);
                const double wSum = wa + wb + wc;
                if (wSum > 0.0)
                {
                    wa /= wSum;
                    wb /= wSum;
                    wc /= wSum;
                }

                const Point p3d = p0 * Scalar(wa) + p1 * Scalar(wb) + p2 * Scalar(wc);

                const SourceFaceEntry *bestEntry = nullptr;
                Scalar bestDistSq = std::numeric_limits<Scalar>::max();
                Scalar bestB0 = 0, bestB1 = 0, bestB2 = 0;

                if (lastHit)
                {
                    Scalar b0 = 0, b1 = 0, b2 = 0;
                    const Scalar distSq = closestPointOnEntry(*lastHit, p3d, tmpClosest, b0, b1, b2);
                    bestEntry = lastHit;
                    bestDistSq = distSq;
                    bestB0 = b0;
                    bestB1 = b1;
                    bestB2 = b2;
                }

                for (const SourceFaceEntry *cand : frontCandidates)
                {
                    if (cand == lastHit)
                        continue;
                    if (pointBoxSquaredDistance(p3d, cand->bbox) >= bestDistSq)
                        continue;
                    Scalar b0 = 0, b1 = 0, b2 = 0;
                    const Scalar distSq = closestPointOnEntry(*cand, p3d, tmpClosest, b0, b1, b2);
                    if (distSq < bestDistSq)
                    {
                        bestEntry = cand;
                        bestDistSq = distSq;
                        bestB0 = b0;
                        bestB1 = b1;
                        bestB2 = b2;
                    }
                }

                UV uv;
                if (!bestEntry || bestDistSq > marginSq)
                {
                    Scalar fallbackDist = Scalar(0);
                    Point fallbackClosest;
                    const SourceFaceEntry *fb = srcIndex.findClosestNormalAware(
                        p3d, targetNormal, hasTargetNormal, triMaxEdge, maxDistance,
                        fallbackDist, fallbackClosest);
                    if (!fb || !projectPointOnEntryUV(*fb, p3d, uv))
                        continue;
                    if (!hasTargetNormal || fb->normal.dot(targetNormal) > Scalar(0))
                        lastHit = fb;
                }
                else
                {
                    uv = evaluateEntryUV(*bestEntry, bestB0, bestB1, bestB2);
                    lastHit = bestEntry;
                }

                if (finiteUV(uv))
                    row[x] = sampleTexture(source, uv.X(), uv.Y());
            }
        }
    }
    return raster;
}

void drawTexturedPattern(TraceMesh &mesh, const SourceUVs &uvs, unsigned texture)
{
    const auto box = vcg::tri::UV_Utils<TraceMesh>::PerWedgeUVBox(mesh);
    if (!std::isfinite(box.Diag()) || box.Diag() <= 0)
        return;

    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glPushMatrix();
    const double scale = 3.0 / box.Diag();
    glScaled(scale, scale, 1.0);
    glTranslated(-box.Center().X(), -box.Center().Y(), 0);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture);
    glColor4ub(255, 255, 255, 255);
    glBegin(GL_TRIANGLES);
    for (size_t i = 0; i < mesh.face.size(); ++i)
    {
        const auto &face = mesh.face[i];
        if (face.IsD() || !finiteUV(face.cWT(0).P())
            || !finiteUV(face.cWT(1).P()) || !finiteUV(face.cWT(2).P()))
            continue;
        for (int j = 0; j < 3; ++j)
        {
            const auto &position = face.cWT(j).P();
            glTexCoord2d(uvs[i][j].X(), uvs[i][j].Y());
            glVertex3d(position.X(), position.Y(), 0);
        }
    }
    glEnd();
    glPopMatrix();
    glPopAttrib();
}

bool embedPatternTexture(const char *svgPath, const TraceMesh &mesh,
                         const SourceUVs &uvs, const QImage &texture,
                         double scale, QPointF shift, QSize canvas,
                         const TraceMesh *textureSource)
{
    if (texture.isNull() || uvs.empty() || uvs.size() != mesh.face.size() || canvas.isEmpty())
        return false;
    const QImage raster = bakePattern(mesh, uvs, texture, scale, shift, canvas, textureSource);
    if (raster.isNull())
        return false;
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !raster.save(&buffer, "PNG"))
        return false;

    QFile outlines(QString::fromLocal8Bit(svgPath));
    if (!outlines.open(QIODevice::ReadOnly))
        return false;
    QByteArray svg = outlines.readAll();
    outlines.close();
    const int root = svg.indexOf("<svg");
    const int tagEnd = root < 0 ? -1 : svg.indexOf('>', root);
    if (tagEnd < 0)
        return false;

    const QByteArray layer = "\n<image x=\"0\" y=\"0\" width=\"" + QByteArray::number(canvas.width())
        + "\" height=\"" + QByteArray::number(canvas.height())
        + "\" preserveAspectRatio=\"none\" xlink:href=\"data:image/png;base64," + png.toBase64() + "\"/>\n";
    svg.insert(tagEnd + 1, layer);
    QSaveFile output(outlines.fileName());
    return output.open(QIODevice::WriteOnly) && output.write(svg) == svg.size() && output.commit();
}

} // namespace parafashion_tex
