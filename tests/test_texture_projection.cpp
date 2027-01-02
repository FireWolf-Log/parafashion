#include <GL/glew.h>
#include <tracing/mesh_type.h>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>
#include "parafashion.h"
#include "pattern_texture.h"
#include "svg_exporter.h"
#include "texture_gl_utils.h"
#include "unit_scale.h"

namespace {

using Point = TraceMesh::CoordType;
using UV = vcg::Point2d;

constexpr double kPi = 3.14159265358979323846;

bool fail(const std::string &msg)
{
    std::cerr << "[FAIL] " << msg << std::endl;
    return false;
}

bool computeUnitNormal(const TraceMesh::FaceType &f, Point &outN)
{
    const Point n = (f.cP(1) - f.cP(0)) ^ (f.cP(2) - f.cP(0));
    const double sq = n.SquaredNorm();
    if (!std::isfinite(sq) || sq <= 1e-30)
        return false;
    outN = n / std::sqrt(sq);
    return true;
}

void buildMeshFromArrays(TraceMesh &mesh,
                         const std::vector<Point> &verts,
                         const std::vector<std::array<size_t, 3>> &tris,
                         const std::vector<std::array<UV, 3>> &uvs,
                         bool updateAttrs = true)
{
    mesh.Clear();
    vcg::tri::Allocator<TraceMesh>::AddVertices(mesh, verts.size());
    for (size_t i = 0; i < verts.size(); ++i)
        mesh.vert[i].P() = verts[i];

    vcg::tri::Allocator<TraceMesh>::AddFaces(mesh, tris.size());
    for (size_t i = 0; i < tris.size(); ++i)
    {
        auto &f = mesh.face[i];
        f.V(0) = &mesh.vert[tris[i][0]];
        f.V(1) = &mesh.vert[tris[i][1]];
        f.V(2) = &mesh.vert[tris[i][2]];
        for (int k = 0; k < 3; ++k)
            f.WT(k).P() = uvs[i][k];
    }
    if (updateAttrs)
        mesh.UpdateAttributes();
}

void paintAtlasRect(QImage &img, double u0, double u1, double v0, double v1, QRgb color)
{
    const int w = img.width();
    const int h = img.height();
    for (int y = 0; y < h; ++y)
    {
        const double v = 1.0 - (y + 0.5) / h;
        if (v < v0 || v > v1)
            continue;
        auto *row = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; ++x)
        {
            const double u = (x + 0.5) / w;
            if (u >= u0 && u <= u1)
                row[x] = color;
        }
    }
}

bool isMagentaGutter(QRgb px)
{
    return qAlpha(px) > 128 && qRed(px) > 180 && qBlue(px) > 180 && qGreen(px) < 60;
}

size_t countMagentaPixels(const QImage &img)
{
    const QImage rgba = img.convertToFormat(QImage::Format_ARGB32);
    size_t count = 0;
    for (int y = 0; y < rgba.height(); ++y)
    {
        const auto *row = reinterpret_cast<const QRgb *>(rgba.constScanLine(y));
        for (int x = 0; x < rgba.width(); ++x)
        {
            if (isMagentaGutter(row[x]))
                ++count;
        }
    }
    return count;
}

double maxProjectedUvEdge(const TraceMesh &target, const parafashion_tex::SourceUVs &uvs)
{
    double maxEdge = 0.0;
    for (size_t i = 0; i < target.face.size(); ++i)
    {
        if (target.face[i].IsD())
            continue;
        for (int k = 0; k < 3; ++k)
            maxEdge = std::max(maxEdge, (uvs[i][(k + 1) % 3] - uvs[i][k]).Norm());
    }
    return maxEdge;
}

size_t countLongUvEdgeFaces(const TraceMesh &target, const parafashion_tex::SourceUVs &uvs, double thresh)
{
    size_t count = 0;
    for (size_t i = 0; i < target.face.size(); ++i)
    {
        if (target.face[i].IsD())
            continue;
        double fMax = 0.0;
        for (int k = 0; k < 3; ++k)
            fMax = std::max(fMax, (uvs[i][(k + 1) % 3] - uvs[i][k]).Norm());
        if (fMax > thresh)
            ++count;
    }
    return count;
}

bool uvInTriangle(const UV &p, const UV &a, const UV &b, const UV &c, double eps)
{
    const double det = (b.X() - a.X()) * (c.Y() - a.Y()) - (b.Y() - a.Y()) * (c.X() - a.X());
    if (std::abs(det) < 1e-16)
        return false;
    const double wb = ((p.X() - a.X()) * (c.Y() - a.Y()) - (p.Y() - a.Y()) * (c.X() - a.X())) / det;
    const double wc = ((b.X() - a.X()) * (p.Y() - a.Y()) - (b.Y() - a.Y()) * (p.X() - a.X())) / det;
    const double wa = 1.0 - wb - wc;
    return wa >= -eps && wb >= -eps && wc >= -eps;
}

size_t countWrongNormalCorners(const TraceMesh &source,
                               const TraceMesh &target,
                               const parafashion_tex::SourceUVs &uvs,
                               bool verbose = false)
{
    struct SrcInfo {
        Point normal;
        Point center;
        Point p[3];
        UV uv[3];
        double minU, maxU, minV, maxV;
    };
    std::vector<SrcInfo> srcInfos;
    srcInfos.reserve(source.face.size());
    for (size_t i = 0; i < source.face.size(); ++i)
    {
        const auto &f = source.face[i];
        if (f.IsD())
            continue;
        Point n;
        if (!computeUnitNormal(f, n))
            continue;
        SrcInfo info;
        info.normal = n;
        info.center = (f.cP(0) + f.cP(1) + f.cP(2)) / 3.0;
        info.minU = info.minV = std::numeric_limits<double>::max();
        info.maxU = info.maxV = -std::numeric_limits<double>::max();
        for (int k = 0; k < 3; ++k)
        {
            info.p[k] = f.cP(k);
            info.uv[k] = f.cWT(k).P();
            info.minU = std::min(info.minU, info.uv[k].X());
            info.maxU = std::max(info.maxU, info.uv[k].X());
            info.minV = std::min(info.minV, info.uv[k].Y());
            info.maxV = std::max(info.maxV, info.uv[k].Y());
        }
        srcInfos.push_back(info);
    }

    size_t wrongCount = 0;
    for (size_t i = 0; i < target.face.size(); ++i)
    {
        const auto &tf = target.face[i];
        if (tf.IsD())
            continue;
        Point tfN;
        if (!computeUnitNormal(tf, tfN))
            continue;
        for (int j = 0; j < 3; ++j)
        {
            const Point corner = tf.cP(j);
            const UV uv = uvs[i][j];
            bool foundFront = false;
            const SrcInfo *bestBack = nullptr;
            double bestBackDistSq = std::numeric_limits<double>::max();
            for (const auto &info : srcInfos)
            {
                if (uv.X() < info.minU - 1e-4 || uv.X() > info.maxU + 1e-4
                    || uv.Y() < info.minV - 1e-4 || uv.Y() > info.maxV + 1e-4)
                    continue;
                if (!uvInTriangle(uv, info.uv[0], info.uv[1], info.uv[2], 1e-3))
                    continue;
                if (info.normal.dot(tfN) > 0.0)
                {
                    foundFront = true;
                    break;
                }
                const double dSq = (corner - info.center).SquaredNorm();
                if (dSq < bestBackDistSq)
                {
                    bestBackDistSq = dSq;
                    bestBack = &info;
                }
            }
            if (!foundFront && bestBack)
            {
                ++wrongCount;
                if (verbose && wrongCount <= 15)
                {
                    std::cout << "    [wrongNormal] face=" << i << " corner=" << j
                              << " dot=" << bestBack->normal.dot(tfN)
                              << " dist=" << std::sqrt(bestBackDistSq) << std::endl;
                }
            }
        }
    }
    return wrongCount;
}

bool testTwoIslandSeamStraddling()
{
    std::cout << "Running test_two_island_seam_straddling..." << std::endl;

    QImage atlas(256, 256, QImage::Format_ARGB32);
    atlas.fill(qRgb(255, 0, 255)); // Neon magenta gutter
    paintAtlasRect(atlas, 0.04, 0.36, 0.08, 0.92, qRgb(20, 80, 230));  // Left island: Blue
    paintAtlasRect(atlas, 0.64, 0.96, 0.08, 0.92, qRgb(20, 210, 60));  // Right island: Green

    // Source mesh: 2 quads sharing x = 0.5 seam in 3D, separated across the UV gutter.
    TraceMesh source;
    buildMeshFromArrays(
        source,
        {
            Point(0.0, 0.0, 0.0), // 0
            Point(0.5, 0.0, 0.0), // 1
            Point(1.0, 0.0, 0.0), // 2
            Point(0.0, 1.0, 0.0), // 3
            Point(0.5, 1.0, 0.0), // 4
            Point(1.0, 1.0, 0.0)  // 5
        },
        {
            {0, 1, 4}, {0, 4, 3}, // Left island
            {1, 2, 5}, {1, 5, 4}  // Right island
        },
        {
            {UV(0.05, 0.10), UV(0.35, 0.10), UV(0.35, 0.90)},
            {UV(0.05, 0.10), UV(0.35, 0.90), UV(0.05, 0.90)},
            {UV(0.65, 0.10), UV(0.95, 0.10), UV(0.95, 0.90)},
            {UV(0.65, 0.10), UV(0.95, 0.90), UV(0.65, 0.90)}
        });

    // Target mesh: 2 large triangles straddling x = 0.5.
    TraceMesh target;
    buildMeshFromArrays(
        target,
        {
            Point(0.0, 0.0, 0.0), // 0
            Point(1.0, 0.0, 0.0), // 1
            Point(1.0, 1.0, 0.0), // 2
            Point(0.0, 1.0, 0.0)  // 3
        },
        {
            {0, 1, 2}, {0, 2, 3}
        },
        {
            {UV(0.0, 0.0), UV(1.0, 0.0), UV(1.0, 1.0)},
            {UV(0.0, 0.0), UV(1.0, 1.0), UV(0.0, 1.0)}
        });

    const auto previewUVs = parafashion_tex::projectSourceUVs(source, target);
    if (previewUVs.size() != target.face.size())
        return fail("two_island: projectSourceUVs returned unexpected size");

    double maxUSpan = 0.0;
    for (size_t i = 0; i < target.face.size(); ++i)
    {
        for (int k = 0; k < 3; ++k)
            maxUSpan = std::max(maxUSpan, std::abs(previewUVs[i][(k + 1) % 3].X() - previewUVs[i][k].X()));
    }
    if (maxUSpan > 0.35)
        return fail("two_island: preview UV jumped across gutter (maxUSpan=" + std::to_string(maxUSpan) + ")");

    const QImage previewRaster = parafashion_tex::bakePattern(
        target, previewUVs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), nullptr);
    if (previewRaster.isNull())
        return fail("two_island: linear preview raster is null");
    const size_t previewMagenta = countMagentaPixels(previewRaster);
    if (previewMagenta != 0)
        return fail("two_island: preview raster had magenta gutter pixels: " + std::to_string(previewMagenta));

    const QImage exactRaster = parafashion_tex::bakePattern(
        target, previewUVs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), &source);
    if (exactRaster.isNull())
        return fail("two_island: exact 3D bake raster is null");
    const size_t exactMagenta = countMagentaPixels(exactRaster);
    if (exactMagenta != 0)
        return fail("two_island: exact 3D bake had magenta gutter pixels: " + std::to_string(exactMagenta));

    size_t blueChecked = 0, greenChecked = 0;
    for (int y = 4; y < 196; ++y)
    {
        for (int x = 4; x < 196; ++x)
        {
            const QRgb px = exactRaster.pixel(x, y);
            if (x < 94)
            {
                if (!(qBlue(px) > 200 && qRed(px) < 50 && qGreen(px) < 110))
                    return fail("two_island: expected Blue on left side of seam at x=" + std::to_string(x));
                ++blueChecked;
            }
            else if (x > 106)
            {
                if (!(qGreen(px) > 180 && qRed(px) < 50 && qBlue(px) < 90))
                    return fail("two_island: expected Green on right side of seam at x=" + std::to_string(x));
                ++greenChecked;
            }
        }
    }
    if (blueChecked == 0 || greenChecked == 0)
        return fail("two_island: insufficient pixels verified");

    // Verify embedPatternTexture with textureSource writes embedded PNG into SVG.
    QTemporaryDir tmpDir;
    const QString svgPath = tmpDir.filePath("two_island.svg");
    {
        QFile f(svgPath);
        if (!f.open(QIODevice::WriteOnly))
            return fail("two_island: failed to create temp svg");
        f.write("<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"200mm\" height=\"200mm\" viewBox=\"0 0 200 200\"></svg>");
    }
    if (!parafashion_tex::embedPatternTexture(svgPath.toLocal8Bit().constData(), target, previewUVs,
                                              atlas, 200.0, QPointF(0, 0), QSize(200, 200), &source))
        return fail("two_island: embedPatternTexture failed");
    {
        QFile f(svgPath);
        if (!f.open(QIODevice::ReadOnly))
            return fail("two_island: could not reopen embedded svg");
        const QByteArray content = f.readAll();
        if (!content.contains("data:image/png;base64,"))
            return fail("two_island: embedded SVG missing base64 PNG layer");
    }

    std::cout << "  [PASS] two_island (preview maxUSpan=" << maxUSpan
              << ", exact magenta=0, blue=" << blueChecked
              << ", green=" << greenChecked << ")" << std::endl;
    return true;
}

bool testIntraChartSelfSeam()
{
    std::cout << "Running test_intra_chart_self_seam..." << std::endl;

    QImage atlas(256, 256, QImage::Format_ARGB32);
    atlas.fill(qRgb(200, 200, 200));
    paintAtlasRect(atlas, 0.04, 0.25, 0.05, 0.95, qRgb(25, 80, 235));  // u near 0.10: Blue
    paintAtlasRect(atlas, 0.35, 0.65, 0.05, 0.95, qRgb(255, 0, 255));  // middle of chart: Neon Magenta trap
    paintAtlasRect(atlas, 0.75, 0.96, 0.05, 0.95, qRgb(25, 210, 65));  // u near 0.90: Green

    // Single-chart cylinder (all faces UV-connected around the circumference except closing seam at theta=0).
    const int N = 16;
    const double R = 0.5;
    std::vector<Point> srcVerts;
    srcVerts.reserve(2 * N);
    for (int i = 0; i < N; ++i)
    {
        const double theta = (2.0 * kPi * i) / N;
        srcVerts.push_back(Point(R * std::cos(theta), 0.0, R * std::sin(theta)));
    }
    for (int i = 0; i < N; ++i)
    {
        const double theta = (2.0 * kPi * i) / N;
        srcVerts.push_back(Point(R * std::cos(theta), 1.0, R * std::sin(theta)));
    }

    std::vector<std::array<size_t, 3>> srcTris;
    std::vector<std::array<UV, 3>> srcUVs;
    for (int i = 0; i < N; ++i)
    {
        const size_t iNext = static_cast<size_t>((i + 1) % N);
        const size_t b0 = static_cast<size_t>(i);
        const size_t b1 = iNext;
        const size_t t0 = static_cast<size_t>(N + i);
        const size_t t1 = static_cast<size_t>(N) + iNext;
        const double u0 = 0.10 + 0.80 * (static_cast<double>(i) / N);
        const double u1 = 0.10 + 0.80 * (static_cast<double>(i + 1) / N);
        // Winding gives outward radial normal.
        srcTris.push_back({b0, t1, b1});
        srcUVs.push_back({UV(u0, 0.10), UV(u1, 0.90), UV(u1, 0.10)});
        srcTris.push_back({b0, t0, t1});
        srcUVs.push_back({UV(u0, 0.10), UV(u0, 0.90), UV(u1, 0.90)});
    }

    TraceMesh source;
    buildMeshFromArrays(source, srcVerts, srcTris, srcUVs);

    // Target quad straddling the closing self-seam theta=0 (from -thetaStep to +thetaStep).
    const double aNeg = -0.75 * (2.0 * kPi / N);
    const double aPos = +0.75 * (2.0 * kPi / N);
    TraceMesh target;
    buildMeshFromArrays(
        target,
        {
            Point(R * std::cos(aNeg), 0.2, R * std::sin(aNeg)), // 0 (Green side)
            Point(R * std::cos(aPos), 0.2, R * std::sin(aPos)), // 1 (Blue side)
            Point(R * std::cos(aPos), 0.8, R * std::sin(aPos)), // 2 (Blue side)
            Point(R * std::cos(aNeg), 0.8, R * std::sin(aNeg))  // 3 (Green side)
        },
        {
            {0, 2, 1}, {0, 3, 2} // Outward +X normal
        },
        {
            {UV(0.0, 0.0), UV(1.0, 1.0), UV(1.0, 0.0)},
            {UV(0.0, 0.0), UV(0.0, 1.0), UV(1.0, 1.0)}
        });

    const auto previewUVs = parafashion_tex::projectSourceUVs(source, target);
    if (previewUVs.size() != target.face.size())
        return fail("self_seam: projectSourceUVs returned unexpected size");

    double maxUSpan = 0.0;
    for (size_t i = 0; i < target.face.size(); ++i)
    {
        for (int k = 0; k < 3; ++k)
            maxUSpan = std::max(maxUSpan, std::abs(previewUVs[i][(k + 1) % 3].X() - previewUVs[i][k].X()));
    }
    if (maxUSpan > 0.35)
        return fail("self_seam: preview UV jumped across intra-chart self-seam (maxUSpan=" + std::to_string(maxUSpan) + ")");

    const QImage previewRaster = parafashion_tex::bakePattern(
        target, previewUVs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), nullptr);
    if (countMagentaPixels(previewRaster) != 0)
        return fail("self_seam: preview raster swept across magenta middle of chart");

    const QImage exactRaster = parafashion_tex::bakePattern(
        target, previewUVs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), &source);
    if (countMagentaPixels(exactRaster) != 0)
        return fail("self_seam: exact bake hit magenta middle of chart");

    size_t greenLeft = 0, blueRight = 0;
    for (int y = 10; y < 190; ++y)
    {
        for (int x = 10; x < 190; ++x)
        {
            const QRgb px = exactRaster.pixel(x, y);
            if (x < 85)
            {
                if (!(qGreen(px) > 180 && qRed(px) < 60 && qBlue(px) < 90))
                    return fail("self_seam: expected Green on negative-theta side at x=" + std::to_string(x));
                ++greenLeft;
            }
            else if (x > 115)
            {
                if (!(qBlue(px) > 200 && qRed(px) < 60 && qGreen(px) < 110))
                    return fail("self_seam: expected Blue on positive-theta side at x=" + std::to_string(x));
                ++blueRight;
            }
        }
    }
    if (greenLeft == 0 || blueRight == 0)
        return fail("self_seam: insufficient side pixels verified");

    std::cout << "  [PASS] self_seam (preview maxUSpan=" << maxUSpan
              << ", exact magenta=0, greenLeft=" << greenLeft
              << ", blueRight=" << blueRight << ")" << std::endl;
    return true;
}

bool testBackfaceSnappingPrevention()
{
    std::cout << "Running test_backface_snapping_prevention..." << std::endl;

    QImage atlas(256, 256, QImage::Format_ARGB32);
    atlas.fill(qRgb(255, 0, 255));
    paintAtlasRect(atlas, 0.04, 0.36, 0.08, 0.92, qRgb(230, 30, 30));  // Front (+Z): Red
    paintAtlasRect(atlas, 0.64, 0.96, 0.08, 0.92, qRgb(30, 220, 220)); // Back  (-Z): Cyan

    // Two-layer thin shell: front (+Z) at z=+0.002, back (-Z) at z=0.0.
    TraceMesh source;
    buildMeshFromArrays(
        source,
        {
            // Front layer (+Z normal)
            Point(0.0, 0.0, 0.002), // 0
            Point(1.0, 0.0, 0.002), // 1
            Point(1.0, 1.0, 0.002), // 2
            Point(0.0, 1.0, 0.002), // 3
            // Back layer (-Z normal)
            Point(0.0, 0.0, 0.0),   // 4
            Point(1.0, 0.0, 0.0),   // 5
            Point(1.0, 1.0, 0.0),   // 6
            Point(0.0, 1.0, 0.0)    // 7
        },
        {
            {0, 1, 2}, {0, 2, 3}, // +Z
            {4, 6, 5}, {4, 7, 6}  // -Z
        },
        {
            {UV(0.05, 0.10), UV(0.35, 0.10), UV(0.35, 0.90)},
            {UV(0.05, 0.10), UV(0.35, 0.90), UV(0.05, 0.90)},
            {UV(0.65, 0.10), UV(0.95, 0.90), UV(0.95, 0.10)},
            {UV(0.65, 0.10), UV(0.65, 0.90), UV(0.95, 0.90)}
        });

    // Target (+Z normal) placed at z = +0.0005 (closer to back layer than front layer!).
    TraceMesh target;
    buildMeshFromArrays(
        target,
        {
            Point(0.1, 0.1, 0.0005),
            Point(0.9, 0.1, 0.0005),
            Point(0.5, 0.9, 0.0005)
        },
        {{0, 1, 2}},
        {{UV(0.1, 0.1), UV(0.9, 0.1), UV(0.5, 0.9)}});

    const auto previewUVs = parafashion_tex::projectSourceUVs(source, target);
    if (previewUVs.size() != 1)
        return fail("backface: projectSourceUVs returned unexpected size");
    for (int j = 0; j < 3; ++j)
    {
        if (previewUVs[0][j].X() < 0.04 || previewUVs[0][j].X() > 0.36)
            return fail("backface: corner " + std::to_string(j) + " snapped to backface UV u="
                        + std::to_string(previewUVs[0][j].X()));
    }
    if (countWrongNormalCorners(source, target, previewUVs) != 0)
        return fail("backface: wrong-normal corners detected");

    const QImage exactRaster = parafashion_tex::bakePattern(
        target, previewUVs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), &source);
    size_t redCount = 0;
    for (int y = 0; y < exactRaster.height(); ++y)
    {
        for (int x = 0; x < exactRaster.width(); ++x)
        {
            const QRgb px = exactRaster.pixel(x, y);
            if (qAlpha(px) < 128)
                continue;
            if (!(qRed(px) > 200 && qGreen(px) < 60 && qBlue(px) < 60))
                return fail("backface: non-Red pixel found in exact bake");
            ++redCount;
        }
    }
    if (redCount < 1000)
        return fail("backface: expected covered Red pixels, got " + std::to_string(redCount));

    // Graceful fallback when NO front-facing source face exists at all.
    TraceMesh backOnlySource;
    buildMeshFromArrays(
        backOnlySource,
        {
            Point(0.0, 0.0, 0.0),
            Point(1.0, 0.0, 0.0),
            Point(1.0, 1.0, 0.0),
            Point(0.0, 1.0, 0.0)
        },
        {{0, 2, 1}, {0, 3, 2}}, // -Z only
        {
            {UV(0.65, 0.10), UV(0.95, 0.90), UV(0.95, 0.10)},
            {UV(0.65, 0.10), UV(0.65, 0.90), UV(0.95, 0.90)}
        });
    const auto fallbackUVs = parafashion_tex::projectSourceUVs(backOnlySource, target);
    if (fallbackUVs.size() != 1)
        return fail("backface: fallback projectSourceUVs failed when only opposite faces exist");
    const QImage fallbackRaster = parafashion_tex::bakePattern(
        target, fallbackUVs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), &backOnlySource);
    size_t cyanCount = 0;
    for (int y = 0; y < fallbackRaster.height(); ++y)
    {
        for (int x = 0; x < fallbackRaster.width(); ++x)
        {
            const QRgb px = fallbackRaster.pixel(x, y);
            if (qAlpha(px) >= 128 && qGreen(px) > 180 && qBlue(px) > 180 && qRed(px) < 60)
                ++cyanCount;
        }
    }
    if (cyanCount < 1000)
        return fail("backface: fallback bake failed to cover triangle with Cyan");

    std::cout << "  [PASS] backface (redPixels=" << redCount
              << ", fallbackCyanPixels=" << cyanCount << ")" << std::endl;
    return true;
}

bool testDegenerateSourceFaceResilience()
{
    std::cout << "Running test_degenerate_source_face_resilience..." << std::endl;

    QImage atlas(128, 128, QImage::Format_ARGB32);
    atlas.fill(qRgb(40, 180, 90));

    TraceMesh source;
    buildMeshFromArrays(
        source,
        {
            Point(0.0, 0.0, 0.0), // 0
            Point(1.0, 0.0, 0.0), // 1
            Point(1.0, 1.0, 0.0), // 2
            Point(0.0, 1.0, 0.0), // 3
            Point(0.5, 0.5, 0.0)  // 4 (degenerate face vertex)
        },
        {
            {0, 1, 2},
            {0, 2, 3},
            {4, 4, 4}, // Zero-area degenerate triangle
            {0, 1, 2}  // Non-finite UV triangle
        },
        {
            {UV(0.1, 0.1), UV(0.9, 0.1), UV(0.9, 0.9)},
            {UV(0.1, 0.1), UV(0.9, 0.9), UV(0.1, 0.9)},
            {UV(0.5, 0.5), UV(0.5, 0.5), UV(0.5, 0.5)},
            {UV(std::numeric_limits<double>::quiet_NaN(), 0.0), UV(0.5, 0.5), UV(0.5, 0.5)}
        },
        false); // Intentionally omit UpdateAttributes() to verify independence from precomputed f.cN()

    TraceMesh target;
    buildMeshFromArrays(
        target,
        {Point(0.2, 0.2, 0.0), Point(0.8, 0.2, 0.0), Point(0.5, 0.8, 0.0)},
        {{0, 1, 2}},
        {{UV(0.2, 0.2), UV(0.8, 0.2), UV(0.5, 0.8)}});

    const auto uvs = parafashion_tex::projectSourceUVs(source, target);
    if (uvs.size() != 1)
        return fail("degenerate: projectSourceUVs aborted on degenerate/NaN source faces");
    for (int j = 0; j < 3; ++j)
    {
        if (!std::isfinite(uvs[0][j].X()) || !std::isfinite(uvs[0][j].Y()))
            return fail("degenerate: produced non-finite UV");
    }

    const QImage raster = parafashion_tex::bakePattern(
        target, uvs, atlas, 100.0, QPointF(0, 0), QSize(100, 100), &source);
    if (raster.isNull())
        return fail("degenerate: bakePattern returned null");
    size_t covered = 0;
    for (int y = 0; y < raster.height(); ++y)
        for (int x = 0; x < raster.width(); ++x)
            if (qAlpha(raster.pixel(x, y)) > 128)
                ++covered;
    if (covered < 500)
        return fail("degenerate: expected covered pixels, got " + std::to_string(covered));

    std::cout << "  [PASS] degenerate (coveredPixels=" << covered << ")" << std::endl;
    return true;
}

bool runWetDiagnosticBatch(bool symmetricMode, const std::string &outDir)
{
    const std::string modeLabel = symmetricMode ? "symmetric" : "asymmetric";
    std::cout << "Running wet_3d_painted full batch (" << modeLabel << ")..." << std::endl;

    const std::string meshPath = "data/texture_diagnostic_test/wet_3d_painted.obj";
    const std::string texPath = parafashion_tex::resolveMeshTexturePath(meshPath);
    QImage atlas(QString::fromStdString(texPath));
    if (atlas.isNull())
        return fail("wet_batch: failed to load texture " + texPath);

    TraceMesh deformed, reference, textureSource;
    if (!deformed.LoadMesh(meshPath.c_str()) || !reference.LoadMesh(meshPath.c_str()))
        return fail("wet_batch: failed to load " + meshPath);
    deformed.UpdateAttributes();
    reference.UpdateAttributes();
    deformed.MoveCenterOnZero();
    reference.MoveCenterOnZero();

    parafashion_tex::SourceUVs initialUVs;
    if (!parafashion_tex::loadSourceUVs(meshPath, deformed, initialUVs))
        return fail("wet_batch: loadSourceUVs failed");

    vcg::tri::Append<TraceMesh, TraceMesh>::Mesh(textureSource, deformed);
    textureSource.UpdateAttributes();

    AnimationManager<TraceMesh> animMgr(deformed);
    Parafashion<TraceMesh> pfashion(deformed, reference, animMgr);
    pfashion.texture_projection_source = &textureSource;
    pfashion.symmetric_model = symmetricMode;
    pfashion.UVMode = PMCloth;
    pfashion.Init();

    std::vector<std::vector<Point>> emptyPicked;
    pfashion.BatchProcess(emptyPicked, animMgr, false, false);

    const auto tProj0 = std::chrono::steady_clock::now();
    const auto projectedUVs = parafashion_tex::projectSourceUVs(textureSource, deformed);
    const auto tProj1 = std::chrono::steady_clock::now();
    const double projMs = std::chrono::duration<double, std::milli>(tProj1 - tProj0).count();
    if (projectedUVs.size() != deformed.face.size())
        return fail("wet_batch(" + modeLabel + "): projectSourceUVs returned empty/wrong size");

    const size_t longEdges = countLongUvEdgeFaces(deformed, projectedUVs, 0.12);
    const size_t wrongNormals = countWrongNormalCorners(textureSource, deformed, projectedUVs, true);
    const double maxEdge = maxProjectedUvEdge(deformed, projectedUVs);

    QTemporaryDir tmpDir;
    const QString baseDir = outDir.empty() ? tmpDir.path() : QString::fromStdString(outDir);
    QDir().mkpath(baseDir);
    const QString svgPath = QDir(baseDir).filePath(QString::fromStdString("wet_" + modeLabel + "_patch.svg"));
    const QString pngPath = QDir(baseDir).filePath(QString::fromStdString("wet_" + modeLabel + "_patch.png"));

    QImage svgRaster;
    const float scale = parafashion::unitToMillimetersScale(parafashion::UnitM);
    const auto tExp0 = std::chrono::steady_clock::now();
    SvgExporter<TraceMesh>::ExportUVPolyline(
        deformed,
        svgPath.toLocal8Bit().constData(),
        pngPath.toLocal8Bit().constData(),
        svgRaster,
        scale,
        projectedUVs,
        atlas,
        2, 15, 7,
        &textureSource);
    const auto tExp1 = std::chrono::steady_clock::now();
    const double exportMs = std::chrono::duration<double, std::milli>(tExp1 - tExp0).count();

    if (svgRaster.isNull())
        return fail("wet_batch(" + modeLabel + "): exported PNG raster is null");
    const size_t magentaPixels = countMagentaPixels(svgRaster);

    std::cout << "  [" << modeLabel << "] faces=" << deformed.face.size()
              << " maxUvEdge=" << maxEdge
              << " edges>0.12=" << longEdges
              << " wrongNormals=" << wrongNormals
              << " magentaPixels=" << magentaPixels
              << " pngSize=" << svgRaster.width() << "x" << svgRaster.height()
              << " projMs=" << projMs
              << " exportMs=" << exportMs << std::endl;

    if (longEdges != 0)
        return fail("wet_batch(" + modeLabel + "): expected 0 faces with UV edge > 0.12, got " + std::to_string(longEdges));
    if (wrongNormals != 0)
        return fail("wet_batch(" + modeLabel + "): expected 0 wrong-normal corners, got " + std::to_string(wrongNormals));
    if (magentaPixels != 0)
        return fail("wet_batch(" + modeLabel + "): expected 0 magenta gutter pixels, got " + std::to_string(magentaPixels));

    return true;
}

bool testWet3DPaintedDiagnostic(bool fullBatch, const std::string &outDir)
{
    if (fullBatch)
    {
        const bool symOk = runWetDiagnosticBatch(true, outDir);
        const bool asymOk = runWetDiagnosticBatch(false, outDir);
        return symOk && asymOk;
    }

    std::cout << "Running test_wet_3d_painted_diagnostic (fast symmetrize)..." << std::endl;
    const std::string meshPath = "data/texture_diagnostic_test/wet_3d_painted.obj";
    const std::string texPath = parafashion_tex::resolveMeshTexturePath(meshPath);
    QImage atlas(QString::fromStdString(texPath));
    if (atlas.isNull())
        return fail("wet_fast: failed to load texture " + texPath);

    TraceMesh deformed, reference, textureSource;
    if (!deformed.LoadMesh(meshPath.c_str()) || !reference.LoadMesh(meshPath.c_str()))
        return fail("wet_fast: failed to load " + meshPath);
    deformed.UpdateAttributes();
    reference.UpdateAttributes();
    deformed.MoveCenterOnZero();
    reference.MoveCenterOnZero();

    parafashion_tex::SourceUVs initialUVs;
    if (!parafashion_tex::loadSourceUVs(meshPath, deformed, initialUVs))
        return fail("wet_fast: loadSourceUVs failed");

    vcg::tri::Append<TraceMesh, TraceMesh>::Mesh(textureSource, deformed);
    textureSource.UpdateAttributes();

    Symmetrizer<TraceMesh> symm(deformed, reference);
    symm.SymmetrizeDeformedMesh(&textureSource);
    deformed.UpdateAttributes();

    const auto projectedUVs = parafashion_tex::projectSourceUVs(textureSource, deformed);
    if (projectedUVs.size() != deformed.face.size())
        return fail("wet_fast: projectSourceUVs returned unexpected size");

    const size_t longEdges = countLongUvEdgeFaces(deformed, projectedUVs, 0.12);
    const size_t wrongNormals = countWrongNormalCorners(textureSource, deformed, projectedUVs, true);
    const double maxEdge = maxProjectedUvEdge(deformed, projectedUVs);

    // Assign a simple front-facing XY projection as flattened 2D WT for fast bake smoke check.
    for (size_t i = 0; i < deformed.face.size(); ++i)
    {
        auto &f = deformed.face[i];
        if (f.IsD())
            continue;
        for (int k = 0; k < 3; ++k)
            f.WT(k).P() = UV(f.cP(k).X() + 0.6, f.cP(k).Y() + 0.6);
    }

    const auto t0 = std::chrono::steady_clock::now();
    const QImage baked = parafashion_tex::bakePattern(
        deformed, projectedUVs, atlas, 500.0, QPointF(0, 0), QSize(600, 600), &textureSource);
    const auto t1 = std::chrono::steady_clock::now();
    const double bakeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    if (baked.isNull())
        return fail("wet_fast: bakePattern returned null");
    const size_t magentaPixels = countMagentaPixels(baked);

    std::cout << "  [PASS] wet_fast (faces=" << deformed.face.size()
              << ", maxUvEdge=" << maxEdge
              << ", edges>0.12=" << longEdges
              << ", wrongNormals=" << wrongNormals
              << ", magentaPixels=" << magentaPixels
              << ", bakeMs=" << bakeMs << ")" << std::endl;

    if (longEdges != 0)
        return fail("wet_fast: expected 0 faces with UV edge > 0.12, got " + std::to_string(longEdges));
    if (wrongNormals != 0)
        return fail("wet_fast: expected 0 wrong-normal corners, got " + std::to_string(wrongNormals));
    if (magentaPixels != 0)
        return fail("wet_fast: expected 0 magenta gutter pixels, got " + std::to_string(magentaPixels));

    return true;
}

bool testBakeSingleFaceFastPathAndScaledCanvas()
{
    std::cout << "Running test_bake_single_face_fast_path_and_scaled_canvas..." << std::endl;

    QImage atlas(256, 256, QImage::Format_ARGB32);
    atlas.fill(qRgb(255, 0, 255)); // Neon magenta trap outside painted islands
    paintAtlasRect(atlas, 0.04, 0.44, 0.08, 0.92, qRgb(20, 80, 230)); // Left island: Blue
    paintAtlasRect(atlas, 0.56, 0.96, 0.08, 0.92, qRgb(20, 210, 60)); // Right island: Green

    // 1. Single-face flat fast path (e0 == e1 == e2 == ec && dc <= flatEps).
    TraceMesh singleSource;
    buildMeshFromArrays(
        singleSource,
        {
            Point(0.0, 0.0, 0.0),
            Point(1.0, 0.0, 0.0),
            Point(1.0, 1.0, 0.0),
            Point(0.0, 1.0, 0.0)
        },
        {{0, 1, 2}, {0, 2, 3}},
        {
            {UV(0.08, 0.12), UV(0.40, 0.12), UV(0.40, 0.88)},
            {UV(0.08, 0.12), UV(0.40, 0.88), UV(0.08, 0.88)}
        });

    TraceMesh innerTarget;
    buildMeshFromArrays(
        innerTarget,
        {
            Point(0.30, 0.10, 0.0),
            Point(0.90, 0.20, 0.0),
            Point(0.85, 0.70, 0.0)
        },
        {{0, 1, 2}},
        {{UV(0.10, 0.10), UV(0.90, 0.20), UV(0.85, 0.70)}});

    const auto fastUVs = parafashion_tex::projectSourceUVs(singleSource, innerTarget);
    if (fastUVs.size() != 1)
        return fail("fast_path: projectSourceUVs returned unexpected size");

    const QImage fastRaster = parafashion_tex::bakePattern(
        innerTarget, fastUVs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), &singleSource);
    if (fastRaster.isNull())
        return fail("fast_path: bakePattern returned null");
    if (countMagentaPixels(fastRaster) != 0)
        return fail("fast_path: unexpected magenta pixels");

    size_t fastBlue = 0;
    for (int y = 0; y < fastRaster.height(); ++y)
    {
        for (int x = 0; x < fastRaster.width(); ++x)
        {
            const QRgb px = fastRaster.pixel(x, y);
            if (qAlpha(px) < 128)
                continue;
            if (!(qBlue(px) > 200 && qRed(px) < 50 && qGreen(px) < 110))
                return fail("fast_path: expected Blue pixel in single-face fast path");
            ++fastBlue;
        }
    }
    if (fastBlue < 500)
        return fail("fast_path: expected >= 500 Blue pixels, got " + std::to_string(fastBlue));

    // 2. Downscaled large canvas (> 4000x4000 -> 4000x3000) for both linear and exact 3D paths.
    TraceMesh twoSource;
    buildMeshFromArrays(
        twoSource,
        {
            Point(0.0, 0.0, 0.0),
            Point(0.5, 0.0, 0.0),
            Point(1.0, 0.0, 0.0),
            Point(0.0, 1.0, 0.0),
            Point(0.5, 1.0, 0.0),
            Point(1.0, 1.0, 0.0)
        },
        {{0, 1, 4}, {0, 4, 3}, {1, 2, 5}, {1, 5, 4}},
        {
            {UV(0.06, 0.12), UV(0.42, 0.12), UV(0.42, 0.88)},
            {UV(0.06, 0.12), UV(0.42, 0.88), UV(0.06, 0.88)},
            {UV(0.58, 0.12), UV(0.94, 0.12), UV(0.94, 0.88)},
            {UV(0.58, 0.12), UV(0.94, 0.88), UV(0.58, 0.88)}
        });

    TraceMesh straddleTarget;
    buildMeshFromArrays(
        straddleTarget,
        {
            Point(0.0, 0.0, 0.0),
            Point(1.0, 0.0, 0.0),
            Point(1.0, 1.0, 0.0),
            Point(0.0, 1.0, 0.0)
        },
        {{0, 1, 2}, {0, 2, 3}},
        {
            {UV(0.0, 0.0), UV(1.0, 0.0), UV(1.0, 0.75)},
            {UV(0.0, 0.0), UV(1.0, 0.75), UV(0.0, 0.75)}
        });

    const auto scaledUVs = parafashion_tex::projectSourceUVs(twoSource, straddleTarget);
    if (scaledUVs.size() != straddleTarget.face.size())
        return fail("scaled_canvas: projectSourceUVs returned unexpected size");

    const QSize largeCanvas(8000, 6000);
    const QImage scaledLinear = parafashion_tex::bakePattern(
        straddleTarget, scaledUVs, atlas, 8000.0, QPointF(0, 0), largeCanvas, nullptr);
    if (scaledLinear.size() != QSize(4000, 3000))
        return fail("scaled_canvas: expected 4000x3000 linear raster");
    if (countMagentaPixels(scaledLinear) != 0)
        return fail("scaled_canvas: linear raster had magenta gutter pixels");

    const QImage scaledExact = parafashion_tex::bakePattern(
        straddleTarget, scaledUVs, atlas, 8000.0, QPointF(0, 0), largeCanvas, &twoSource);
    if (scaledExact.size() != QSize(4000, 3000))
        return fail("scaled_canvas: expected 4000x3000 exact raster");
    if (countMagentaPixels(scaledExact) != 0)
        return fail("scaled_canvas: exact raster had magenta gutter pixels");

    // Sample scaled coordinates (x in [0, 4000), y in [0, 3000)): left Blue, right Green.
    const QRgb leftSample = scaledExact.pixel(1000, 1500);
    const QRgb rightSample = scaledExact.pixel(3000, 1500);
    if (!(qBlue(leftSample) > 200 && qRed(leftSample) < 50))
        return fail("scaled_canvas: expected Blue at scaled left sample (1000, 1500)");
    if (!(qGreen(rightSample) > 180 && qRed(rightSample) < 50))
        return fail("scaled_canvas: expected Green at scaled right sample (3000, 1500)");

    std::cout << "  [PASS] fast_path_and_scaled_canvas (fastBlue=" << fastBlue
              << ", scaledSize=" << scaledExact.width() << "x" << scaledExact.height() << ")"
              << std::endl;
    return true;
}

bool testThreeIslandJunctionAndDegenerateTargetNormal()
{
    std::cout << "Running test_three_island_junction_and_degenerate_target_normal..." << std::endl;

    QImage atlas(256, 256, QImage::Format_ARGB32);
    atlas.fill(qRgb(255, 0, 255)); // Neon magenta gutter
    paintAtlasRect(atlas, 0.04, 0.28, 0.06, 0.42, qRgb(20, 80, 230));  // Chart 0: Blue
    paintAtlasRect(atlas, 0.72, 0.96, 0.06, 0.42, qRgb(20, 210, 60));  // Chart 1: Green
    paintAtlasRect(atlas, 0.36, 0.64, 0.62, 0.94, qRgb(240, 210, 20)); // Chart 2: Yellow

    // 3 triangles meeting at (0.5, 0.5, 0) in 3D, separated across 3 UV charts.
    TraceMesh source;
    buildMeshFromArrays(
        source,
        {
            Point(0.0, 0.0, 0.0), // 0
            Point(1.0, 0.0, 0.0), // 1
            Point(1.0, 1.0, 0.0), // 2
            Point(0.0, 1.0, 0.0), // 3
            Point(0.5, 0.5, 0.0)  // 4
        },
        {
            {0, 1, 4}, // bottom (Blue)
            {1, 2, 4}, // right (Green)
            {2, 3, 4}, // top (Yellow)
            {3, 0, 4}  // left (Blue, UV-connected to bottom? Separate chart at UV!)
        },
        {
            {UV(0.06, 0.08), UV(0.26, 0.08), UV(0.16, 0.40)},
            {UV(0.74, 0.08), UV(0.94, 0.08), UV(0.84, 0.40)},
            {UV(0.38, 0.64), UV(0.62, 0.64), UV(0.50, 0.92)},
            {UV(0.06, 0.36), UV(0.06, 0.08), UV(0.16, 0.40)}
        });

    // Target has one large triangle straddling 3 charts plus one zero-area degenerate target triangle.
    TraceMesh target;
    buildMeshFromArrays(
        target,
        {
            Point(0.50, 0.12, 0.0), // 0 (Chart 0 - Blue)
            Point(0.88, 0.50, 0.0), // 1 (Chart 1 - Green)
            Point(0.50, 0.88, 0.0), // 2 (Chart 2 - Yellow)
            Point(0.20, 0.20, 0.0)  // 3
        },
        {
            {0, 1, 2}, // spans all 3 charts
            {3, 3, 0}  // degenerate target face (hasTargetNormal == false)
        },
        {
            {UV(0.50, 0.12), UV(0.88, 0.50), UV(0.50, 0.88)},
            {UV(0.20, 0.20), UV(0.20, 0.20), UV(0.50, 0.12)}
        });

    const auto uvs = parafashion_tex::projectSourceUVs(source, target);
    if (uvs.size() != target.face.size())
        return fail("three_island: projectSourceUVs failed on 3-island or degenerate target face");
    for (size_t i = 0; i < uvs.size(); ++i)
    {
        for (int k = 0; k < 3; ++k)
        {
            if (!std::isfinite(uvs[i][k].X()) || !std::isfinite(uvs[i][k].Y()))
                return fail("three_island: non-finite UV returned");
        }
    }

    double maxSpan = 0.0;
    for (int k = 0; k < 3; ++k)
        maxSpan = std::max(maxSpan, (uvs[0][(k + 1) % 3] - uvs[0][k]).Norm());
    if (maxSpan > 0.40)
        return fail("three_island: preview UVs jumped across 3-island gutter (maxSpan="
                    + std::to_string(maxSpan) + ")");

    const QImage linearRaster = parafashion_tex::bakePattern(
        target, uvs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), nullptr);
    if (countMagentaPixels(linearRaster) != 0)
        return fail("three_island: linear preview raster hit magenta gutter");

    const QImage exactRaster = parafashion_tex::bakePattern(
        target, uvs, atlas, 200.0, QPointF(0, 0), QSize(200, 200), &source);
    if (countMagentaPixels(exactRaster) != 0)
        return fail("three_island: exact 3D bake hit magenta gutter");

    size_t bluePx = 0, greenPx = 0, yellowPx = 0;
    for (int y = 0; y < exactRaster.height(); ++y)
    {
        for (int x = 0; x < exactRaster.width(); ++x)
        {
            const QRgb px = exactRaster.pixel(x, y);
            if (qAlpha(px) < 128)
                continue;
            if (qBlue(px) > 180 && qRed(px) < 60 && qGreen(px) < 120)
                ++bluePx;
            else if (qGreen(px) > 180 && qRed(px) < 60 && qBlue(px) < 90)
                ++greenPx;
            else if (qRed(px) > 200 && qGreen(px) > 170 && qBlue(px) < 60)
                ++yellowPx;
        }
    }
    if (bluePx == 0 || greenPx == 0 || yellowPx == 0)
        return fail("three_island: expected Blue, Green, and Yellow pixels in exact 3D bake");

    std::cout << "  [PASS] three_island_and_degenerate_target (maxSpan=" << maxSpan
              << ", blue=" << bluePx << ", green=" << greenPx << ", yellow=" << yellowPx << ")"
              << std::endl;
    return true;
}

bool testSvgExporterDualPathAndRestoreLifecycle()
{
    std::cout << "Running test_svg_exporter_dual_path_and_restore_lifecycle..." << std::endl;

    QImage atlas(256, 256, QImage::Format_ARGB32);
    atlas.fill(qRgb(255, 0, 255));
    paintAtlasRect(atlas, 0.04, 0.36, 0.08, 0.92, qRgb(20, 80, 230));
    paintAtlasRect(atlas, 0.64, 0.96, 0.08, 0.92, qRgb(20, 210, 60));

    TraceMesh source;
    buildMeshFromArrays(
        source,
        {
            Point(0.0, 0.0, 0.0), Point(0.5, 0.0, 0.0), Point(1.0, 0.0, 0.0),
            Point(0.0, 1.0, 0.0), Point(0.5, 1.0, 0.0), Point(1.0, 1.0, 0.0)
        },
        {{0, 1, 4}, {0, 4, 3}, {1, 2, 5}, {1, 5, 4}},
        {
            {UV(0.05, 0.10), UV(0.35, 0.10), UV(0.35, 0.90)},
            {UV(0.05, 0.10), UV(0.35, 0.90), UV(0.05, 0.90)},
            {UV(0.65, 0.10), UV(0.95, 0.10), UV(0.95, 0.90)},
            {UV(0.65, 0.10), UV(0.95, 0.90), UV(0.65, 0.90)}
        });

    TraceMesh target;
    buildMeshFromArrays(
        target,
        {
            Point(0.0, 0.0, 0.0), Point(1.0, 0.0, 0.0),
            Point(1.0, 1.0, 0.0), Point(0.0, 1.0, 0.0)
        },
        {{0, 1, 2}, {0, 2, 3}},
        {
            {UV(0.0, 0.0), UV(1.0, 0.0), UV(1.0, 1.0)},
            {UV(0.0, 0.0), UV(1.0, 1.0), UV(0.0, 1.0)}
        });

    const auto projectedUVs = parafashion_tex::projectSourceUVs(source, target);
    if (projectedUVs.size() != target.face.size())
        return fail("svg_dual: projectSourceUVs failed");

    QTemporaryDir tmpDir;
    const QString fallbackSvg = tmpDir.filePath("fallback.svg");
    const QString fallbackPng = tmpDir.filePath("fallback.png");
    const QString exactSvg = tmpDir.filePath("exact.svg");
    const QString exactPng = tmpDir.filePath("exact.png");

    QImage fallbackRaster, exactRaster;
    SvgExporter<TraceMesh>::ExportUVPolyline(
        target, fallbackSvg.toLocal8Bit().constData(), fallbackPng.toLocal8Bit().constData(),
        fallbackRaster, 200.0f, projectedUVs, atlas, 2, 15, 7, nullptr);
    SvgExporter<TraceMesh>::ExportUVPolyline(
        target, exactSvg.toLocal8Bit().constData(), exactPng.toLocal8Bit().constData(),
        exactRaster, 200.0f, projectedUVs, atlas, 2, 15, 7, &source);

    if (fallbackRaster.isNull() || exactRaster.isNull())
        return fail("svg_dual: ExportUVPolyline returned null raster");
    if (countMagentaPixels(fallbackRaster) != 0 || countMagentaPixels(exactRaster) != 0)
        return fail("svg_dual: magenta gutter pixels leaked into ExportUVPolyline output");

    size_t exactBlue = 0, exactGreen = 0;
    for (int y = 0; y < exactRaster.height(); ++y)
    {
        for (int x = 0; x < exactRaster.width(); ++x)
        {
            const QRgb px = exactRaster.pixel(x, y);
            if (qBlue(px) > 200 && qRed(px) < 50 && qGreen(px) < 110)
                ++exactBlue;
            else if (qGreen(px) > 180 && qRed(px) < 50 && qBlue(px) < 90)
                ++exactGreen;
        }
    }
    if (exactBlue < 1000 || exactGreen < 1000)
        return fail("svg_dual: exact ExportUVPolyline missing Blue/Green island pixels");

    // Verify Parafashion::RestoreInitMesh() resets texture_projection_source across sym/asym runs.
    const std::string meshPath = "data/texture_diagnostic_test/wet_3d_painted.obj";
    TraceMesh deformed, reference, textureSource;
    if (!deformed.LoadMesh(meshPath.c_str()) || !reference.LoadMesh(meshPath.c_str()))
        return fail("restore_lifecycle: failed to load " + meshPath);
    deformed.UpdateAttributes();
    reference.UpdateAttributes();
    deformed.MoveCenterOnZero();
    reference.MoveCenterOnZero();

    parafashion_tex::SourceUVs initUVs;
    if (!parafashion_tex::loadSourceUVs(meshPath, deformed, initUVs))
        return fail("restore_lifecycle: loadSourceUVs failed");
    vcg::tri::Append<TraceMesh, TraceMesh>::Mesh(textureSource, deformed);
    textureSource.UpdateAttributes();

    AnimationManager<TraceMesh> animMgr(deformed);
    Parafashion<TraceMesh> pf(deformed, reference, animMgr);
    pf.texture_projection_source = &textureSource;
    pf.Init();

    std::vector<std::vector<Point>> emptyPicked;
    pf.symmetric_model = true;
    pf.MakeMeshSymmetric(emptyPicked, false);
    const auto symUVs = parafashion_tex::projectSourceUVs(textureSource, deformed);
    if (symUVs.size() != deformed.face.size()
        || countLongUvEdgeFaces(deformed, symUVs, 0.12) != 0
        || countWrongNormalCorners(textureSource, deformed, symUVs) != 0)
        return fail("restore_lifecycle: symmetric projection check failed");

    pf.RestoreInitMesh();
    if (textureSource.fn != 2274 || deformed.fn != 2274)
        return fail("restore_lifecycle: RestoreInitMesh did not restore original face count");
    pf.symmetric_model = false;
    pf.MakeMeshSymmetric(emptyPicked, false);
    const auto asymUVs = parafashion_tex::projectSourceUVs(textureSource, deformed);
    if (asymUVs.size() != deformed.face.size()
        || countLongUvEdgeFaces(deformed, asymUVs, 0.12) != 0
        || countWrongNormalCorners(textureSource, deformed, asymUVs) != 0)
        return fail("restore_lifecycle: post-restore asymmetric projection check failed");

    std::cout << "  [PASS] svg_dual_and_restore_lifecycle (exactBlue=" << exactBlue
              << ", exactGreen=" << exactGreen << ", restoredFn=" << textureSource.fn << ")"
              << std::endl;
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    bool fullBatch = false;
    std::string outDir;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--full-batch")
            fullBatch = true;
        else if (arg == "--out-dir" && i + 1 < argc)
            outDir = argv[++i];
    }

    bool ok = true;
    ok &= testTwoIslandSeamStraddling();
    ok &= testIntraChartSelfSeam();
    ok &= testBackfaceSnappingPrevention();
    ok &= testDegenerateSourceFaceResilience();
    ok &= testBakeSingleFaceFastPathAndScaledCanvas();
    ok &= testThreeIslandJunctionAndDegenerateTargetNormal();
    ok &= testSvgExporterDualPathAndRestoreLifecycle();
    ok &= testWet3DPaintedDiagnostic(fullBatch, outDir);

    if (!ok)
    {
        std::cerr << "test_texture_projection FAILED" << std::endl;
        return 1;
    }
    std::cout << "All test_texture_projection checks PASSED" << std::endl;
    return 0;
}
