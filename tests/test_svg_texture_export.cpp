#include <GL/glew.h>

#include <QApplication>
#include <QColor>
#include <QFile>
#include <QImage>
#include <QString>
#include <QTemporaryDir>

#include <clocale>
#include <iostream>
#include <string>

#include <tracing/mesh_type.h>
#include <vcg/complex/allocate.h>

#include "pattern_texture.h"
#include "svg_exporter.h"
#include "texture_gl_utils.h"

namespace {

int g_failures = 0;

void reportFailure(const char *scenario, int line, const std::string &msg)
{
    std::cerr << "[FAIL] " << scenario << " (line " << line << "): " << msg << std::endl;
    ++g_failures;
}

void buildUnitSquareMesh(TraceMesh &mesh)
{
    mesh.Clear();
    auto vi = vcg::tri::Allocator<TraceMesh>::AddVertices(mesh, 4);
    vi[0].P() = TraceMesh::CoordType(0.0, 0.0, 0.0);
    vi[1].P() = TraceMesh::CoordType(1.0, 0.0, 0.0);
    vi[2].P() = TraceMesh::CoordType(1.0, 1.0, 0.0);
    vi[3].P() = TraceMesh::CoordType(0.0, 1.0, 0.0);

    auto fi = vcg::tri::Allocator<TraceMesh>::AddFaces(mesh, 2);
    // Triangle 0: (0, 1, 2) CCW
    fi[0].V(0) = &mesh.vert[0];
    fi[0].V(1) = &mesh.vert[1];
    fi[0].V(2) = &mesh.vert[2];
    fi[0].Q() = 0;
    fi[0].WT(0).P() = vcg::Point2d(0.0, 0.0);
    fi[0].WT(1).P() = vcg::Point2d(1.0, 0.0);
    fi[0].WT(2).P() = vcg::Point2d(1.0, 1.0);

    // Triangle 1: (0, 2, 3) CCW
    fi[1].V(0) = &mesh.vert[0];
    fi[1].V(1) = &mesh.vert[2];
    fi[1].V(2) = &mesh.vert[3];
    fi[1].Q() = 0;
    fi[1].WT(0).P() = vcg::Point2d(0.0, 0.0);
    fi[1].WT(1).P() = vcg::Point2d(1.0, 1.0);
    fi[1].WT(2).P() = vcg::Point2d(0.0, 1.0);

    mesh.UpdateAttributes();
}

parafashion_tex::SourceUVs buildUnitSquareSourceUVs()
{
    parafashion_tex::SourceUVs uvs(2);
    uvs[0][0] = vcg::Point2d(0.0, 0.0);
    uvs[0][1] = vcg::Point2d(1.0, 0.0);
    uvs[0][2] = vcg::Point2d(1.0, 1.0);
    uvs[1][0] = vcg::Point2d(0.0, 0.0);
    uvs[1][1] = vcg::Point2d(1.0, 1.0);
    uvs[1][2] = vcg::Point2d(0.0, 1.0);
    return uvs;
}

QImage buildVividRedTexture()
{
    QImage img(16, 16, QImage::Format_ARGB32);
    img.fill(QColor(220, 40, 40, 255));
    return img;
}

QByteArray readAllBytes(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return QByteArray();
    }
    return f.readAll();
}

int countVividRedPixels(const QImage &img)
{
    if (img.isNull()) {
        return 0;
    }
    const QImage argb = img.convertToFormat(QImage::Format_ARGB32);
    int count = 0;
    for (int y = 0; y < argb.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(argb.constScanLine(y));
        for (int x = 0; x < argb.width(); ++x) {
            const QRgb p = row[x];
            if (qRed(p) > 180 && qGreen(p) < 80 && qBlue(p) < 80) {
                ++count;
            }
        }
    }
    return count;
}

void verifyVectorOnlyOutput(const char *scenario,
                            const QString &svgPath,
                            const QString &pngPath,
                            const QImage &svgImg)
{
    const QByteArray svg = readAllBytes(svgPath);
    if (svg.isEmpty()) {
        reportFailure(scenario, __LINE__, "Exported SVG is missing or empty");
        return;
    }
    if (!svg.contains("<svg")) {
        reportFailure(scenario, __LINE__, "SVG missing <svg root tag");
    }
    if (!svg.contains("mm\"")) {
        reportFailure(scenario, __LINE__, "SVG missing physical mm dimensions");
    }
    if (!svg.contains("viewBox=\"")) {
        reportFailure(scenario, __LINE__, "SVG missing viewBox attribute");
    }
    if (!svg.contains("<path")) {
        reportFailure(scenario, __LINE__, "SVG missing vector <path outline");
    }
    if (svg.contains("<image")) {
        reportFailure(scenario, __LINE__, "Vector-only SVG must not contain <image tag");
    }
    if (svg.contains("data:image/png;base64,")) {
        reportFailure(scenario, __LINE__, "Vector-only SVG must not contain embedded base64 PNG");
    }

    const QImage loaded(pngPath);
    if (loaded.isNull()) {
        reportFailure(scenario, __LINE__, "Exported PNG failed to load");
    } else if (countVividRedPixels(loaded) != 0) {
        reportFailure(scenario, __LINE__,
                      "Vector-only PNG unexpectedly contains vivid red texture pixels: " +
                          std::to_string(countVividRedPixels(loaded)));
    }
    if (countVividRedPixels(svgImg) != 0) {
        reportFailure(scenario, __LINE__,
                      "Returned QImage unexpectedly contains vivid red texture pixels: " +
                          std::to_string(countVividRedPixels(svgImg)));
    }
}

void verifyTexturedOutput(const char *scenario,
                          const QString &svgPath,
                          const QString &pngPath,
                          const QImage &svgImg)
{
    const QByteArray svg = readAllBytes(svgPath);
    if (svg.isEmpty()) {
        reportFailure(scenario, __LINE__, "Exported textured SVG is missing or empty");
        return;
    }
    if (!svg.contains("<path")) {
        reportFailure(scenario, __LINE__, "Textured SVG missing vector <path outline");
    }
    if (!svg.contains("<image")) {
        reportFailure(scenario, __LINE__, "Textured SVG missing <image tag");
    }
    if (!svg.contains("data:image/png;base64,")) {
        reportFailure(scenario, __LINE__, "Textured SVG missing base64 PNG payload");
    }

    const QImage loaded(pngPath);
    if (loaded.isNull()) {
        reportFailure(scenario, __LINE__, "Exported textured PNG failed to load");
    } else {
        const int redCount = countVividRedPixels(loaded);
        if (redCount <= 100) {
            reportFailure(scenario, __LINE__,
                          "Textured PNG missing expected baked red pixels (got " +
                              std::to_string(redCount) + ")");
        }
    }
    const int memRedCount = countVividRedPixels(svgImg);
    if (memRedCount <= 100) {
        reportFailure(scenario, __LINE__,
                      "Returned QImage missing expected baked red pixels (got " +
                          std::to_string(memRedCount) + ")");
    }
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");

    QTemporaryDir tmpDir;
    if (!tmpDir.isValid()) {
        std::cerr << "[FAIL] Failed to create QTemporaryDir" << std::endl;
        return 1;
    }

    TraceMesh mesh;
    buildUnitSquareMesh(mesh);
    const parafashion_tex::SourceUVs uvs = buildUnitSquareSourceUVs();
    const parafashion_tex::SourceUVs emptyUVs;
    const QImage redTex = buildVividRedTexture();
    const bool hasMatchingUVs = !uvs.empty() && uvs.size() == mesh.face.size();
    const float scaleMm = 100.0f;

    // Scenario A: Textured = false (Issue #6 default state)
    {
        const char *name = "ScenarioA_TexturedOff";
        const int before = g_failures;
        const bool embedTex = parafashion_tex::shouldEmbedPatternTexture(
            true, false, hasMatchingUVs, !redTex.isNull());
        if (embedTex) {
            reportFailure(name, __LINE__, "shouldEmbedPatternTexture returned true when textured=false");
        }
        const QString svgPath = tmpDir.filePath("vec_only_patch.svg");
        const QString pngPath = tmpDir.filePath("vec_only_patch.png");
        const QByteArray svgPathBytes = svgPath.toLocal8Bit();
        const QByteArray pngPathBytes = pngPath.toLocal8Bit();
        QImage svgImg;
        SvgExporter<TraceMesh>::ExportUVPolyline(mesh,
                                                 svgPathBytes.constData(),
                                                 pngPathBytes.constData(),
                                                 svgImg,
                                                 scaleMm,
                                                 embedTex ? uvs : emptyUVs,
                                                 embedTex ? redTex : QImage());
        verifyVectorOnlyOutput(name, svgPath, pngPath, svgImg);
        if (g_failures == before) {
            std::cout << "[PASS] " << name << std::endl;
        }
    }

    const QString roundTripSvg = tmpDir.filePath("roundtrip_patch.svg");
    const QString roundTripPng = tmpDir.filePath("roundtrip_patch.png");
    const QByteArray roundTripSvgBytes = roundTripSvg.toLocal8Bit();
    const QByteArray roundTripPngBytes = roundTripPng.toLocal8Bit();

    // Scenario B: Textured = true
    {
        const char *name = "ScenarioB_TexturedOn";
        const int before = g_failures;
        const bool embedTex = parafashion_tex::shouldEmbedPatternTexture(
            true, true, hasMatchingUVs, !redTex.isNull());
        if (!embedTex) {
            reportFailure(name, __LINE__, "shouldEmbedPatternTexture returned false when textured=true");
        }
        QImage svgImg;
        SvgExporter<TraceMesh>::ExportUVPolyline(mesh,
                                                 roundTripSvgBytes.constData(),
                                                 roundTripPngBytes.constData(),
                                                 svgImg,
                                                 scaleMm,
                                                 embedTex ? uvs : emptyUVs,
                                                 embedTex ? redTex : QImage());
        verifyTexturedOutput(name, roundTripSvg, roundTripPng, svgImg);
        if (g_failures == before) {
            std::cout << "[PASS] " << name << std::endl;
        }
    }

    // Scenario C: Overwrite round-trip on same paths back to Textured = false
    {
        const char *name = "ScenarioC_OverwriteToTexturedOff";
        const int before = g_failures;
        const bool embedTex = parafashion_tex::shouldEmbedPatternTexture(
            true, false, hasMatchingUVs, !redTex.isNull());
        if (embedTex) {
            reportFailure(name, __LINE__, "shouldEmbedPatternTexture returned true when textured=false");
        }
        QImage svgImg;
        SvgExporter<TraceMesh>::ExportUVPolyline(mesh,
                                                 roundTripSvgBytes.constData(),
                                                 roundTripPngBytes.constData(),
                                                 svgImg,
                                                 scaleMm,
                                                 embedTex ? uvs : emptyUVs,
                                                 embedTex ? redTex : QImage());
        verifyVectorOnlyOutput(name, roundTripSvg, roundTripPng, svgImg);
        if (g_failures == before) {
            std::cout << "[PASS] " << name << std::endl;
        }
    }

    if (g_failures > 0) {
        std::cerr << g_failures << " SVG texture export check(s) failed." << std::endl;
        return 1;
    }

    std::cout << "All SVG texture export tests passed." << std::endl;
    return 0;
}
