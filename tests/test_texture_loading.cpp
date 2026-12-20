#include "texture_gl_utils.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void reportFailure(const char *testName, int line, const std::string &msg)
{
    std::cerr << "[FAIL] " << testName << " (line " << line << "): " << msg << std::endl;
    ++g_failures;
}

#define EXPECT_TRUE(cond, msg)                                                  \
    do {                                                                        \
        if (!(cond)) {                                                          \
            reportFailure(__func__, __LINE__, (msg));                           \
            return;                                                             \
        }                                                                       \
    } while (0)

bool test_vertical_orientation_bottom_up()
{
    const int before = g_failures;

    // 4x2 asymmetric image in Qt top-down coordinates:
    //   y = 0 (top row, UV t = 1)    -> Red  (255, 10, 20, 255)
    //   y = 1 (bottom row, UV t = 0) -> Blue (30, 40, 255, 255)
    QImage src(4, 2, QImage::Format_ARGB32);
    const QColor topRed(255, 10, 20, 255);
    const QColor bottomBlue(30, 40, 255, 255);
    for (int x = 0; x < 4; ++x) {
        src.setPixelColor(x, 0, topRed);
        src.setPixelColor(x, 1, bottomBlue);
    }

    const QImage glImg = parafashion_tex::prepareTextureForGL(src);
    if (glImg.isNull()) {
        reportFailure(__func__, __LINE__, "prepareTextureForGL returned null QImage");
        return false;
    }
    if (glImg.width() != 4 || glImg.height() != 2) {
        reportFailure(__func__, __LINE__, "Unexpected dimensions");
        return false;
    }
    if (glImg.format() != QImage::Format_RGBA8888) {
        reportFailure(__func__, __LINE__,
                      "Expected QImage::Format_RGBA8888 for GL_RGBA upload, got format=" +
                          std::to_string(static_cast<int>(glImg.format())));
    }
    if (glImg.bytesPerLine() != glImg.width() * 4) {
        reportFailure(__func__, __LINE__, "Expected bytesPerLine() == width * 4");
    }

    const uchar *bits = glImg.constBits();
    // Row 0 in glTexImage2D (t = 0, bottom-left UV (0,0)) MUST be bottomBlue in RGBA order
    if (bits[0] != 30 || bits[1] != 40 || bits[2] != 255 || bits[3] != 255) {
        reportFailure(__func__, __LINE__,
                      "Row 0 (t=0, bottom) expected RGBA=(30,40,255,255) but got (" +
                          std::to_string(bits[0]) + "," + std::to_string(bits[1]) + "," +
                          std::to_string(bits[2]) + "," + std::to_string(bits[3]) + ")");
    }

    // Last row in glTexImage2D (t = 1, top-left UV (0,1)) MUST be topRed in RGBA order
    const uchar *topRow = bits + (1 * 4 * 4);
    if (topRow[0] != 255 || topRow[1] != 10 || topRow[2] != 20 || topRow[3] != 255) {
        reportFailure(__func__, __LINE__,
                      "Row 1 (t=1, top) expected RGBA=(255,10,20,255) but got (" +
                          std::to_string(topRow[0]) + "," + std::to_string(topRow[1]) + "," +
                          std::to_string(topRow[2]) + "," + std::to_string(topRow[3]) + ")");
    }

    return g_failures == before;
}

bool test_dataset_human_body_chest_uv_not_inverted()
{
    const int before = g_failures;

    const QImage src("data/test_human_body/txt.png");
    if (src.isNull()) {
        reportFailure(__func__, __LINE__, "Failed to load data/test_human_body/txt.png");
        return false;
    }

    const QImage glImg = parafashion_tex::prepareTextureForGL(src);
    if (glImg.isNull()) {
        reportFailure(__func__, __LINE__, "prepareTextureForGL returned null on txt.png");
        return false;
    }

    const int W = src.width();
    const int H = src.height();
    // Male_T-Shirt.obj chest UV is around v = 0.57 (bottom-up Wavefront OBJ convention).
    const double vChest = 0.57;
    const int glRow = static_cast<int>(std::lround(vChest * (H - 1)));
    const int expectedQtRow = static_cast<int>(std::lround((1.0 - vChest) * (H - 1)));
    const int invertedQtRow = glRow;

    if (glImg.bytesPerLine() != W * 4) {
        reportFailure(__func__, __LINE__, "txt.png GL buffer bytesPerLine != width * 4");
        return false;
    }

    const uchar *glBits = glImg.constBits();
    int differingSrcCols = 0;
    int mismatchedCols = 0;
    int firstMismatchX = -1;
    QColor firstExpected;
    uchar gotR = 0, gotG = 0, gotB = 0, gotA = 0;

    for (int x = 0; x < W; ++x) {
        const QColor expected = src.pixelColor(x, expectedQtRow);
        const QColor inverted = src.pixelColor(x, invertedQtRow);
        if (expected != inverted) {
            ++differingSrcCols;
        }
        const uchar *px = glBits + (static_cast<size_t>(glRow) * W + x) * 4;
        if (px[0] != expected.red() || px[1] != expected.green() ||
            px[2] != expected.blue() || px[3] != expected.alpha()) {
            if (mismatchedCols == 0) {
                firstMismatchX = x;
                firstExpected = expected;
                gotR = px[0];
                gotG = px[1];
                gotB = px[2];
                gotA = px[3];
            }
            ++mismatchedCols;
        }
    }

    if (differingSrcCols == 0) {
        reportFailure(__func__, __LINE__, "Sanity check failed: chest and belly rows identical");
    }
    if (mismatchedCols > 0) {
        reportFailure(__func__, __LINE__,
                      "Sampling v=0.57 (GL row " + std::to_string(glRow) + ") mismatched Qt row " +
                          std::to_string(expectedQtRow) + " at " + std::to_string(mismatchedCols) +
                          "/" + std::to_string(W) + " pixels (first at x=" +
                          std::to_string(firstMismatchX) + ": expected RGBA=(" +
                          std::to_string(firstExpected.red()) + "," +
                          std::to_string(firstExpected.green()) + "," +
                          std::to_string(firstExpected.blue()) + "," +
                          std::to_string(firstExpected.alpha()) + "), got (" +
                          std::to_string(gotR) + "," + std::to_string(gotG) + "," +
                          std::to_string(gotB) + "," + std::to_string(gotA) + "))");
    }

    return g_failures == before;
}

bool test_rgb888_odd_width_tight_rgba_packing()
{
    const int before = g_failures;

    // 3x2 Format_RGB888 has 9 payload bytes/row, padded by QImage to 12 bytes/row!
    QImage src(3, 2, QImage::Format_RGB888);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 3; ++x) {
            src.setPixelColor(x, y, QColor(10 + x * 30 + y * 100, 20 + x * 25, 200 - y * 80));
        }
    }

    const QImage glImg = parafashion_tex::prepareTextureForGL(src);
    if (glImg.format() != QImage::Format_RGBA8888) {
        reportFailure(__func__, __LINE__, "RGB888 image was not converted to Format_RGBA8888");
        return false;
    }
    if (glImg.bytesPerLine() != 3 * 4 || glImg.sizeInBytes() != 3 * 2 * 4) {
        reportFailure(__func__, __LINE__,
                      "Expected tight RGBA buffer of 24 bytes, got bytesPerLine=" +
                          std::to_string(glImg.bytesPerLine()) +
                          ", sizeInBytes=" + std::to_string(glImg.sizeInBytes()));
        return false;
    }

    // Read as tightly packed GL_UNPACK_ALIGNMENT=1 RGBA buffer, especially checking GL row 1
    const uchar *tight = glImg.constBits();
    for (int glRow = 0; glRow < 2; ++glRow) {
        const int qtY = 1 - glRow;
        for (int x = 0; x < 3; ++x) {
            const QColor exp = src.pixelColor(x, qtY);
            const uchar *px = tight + (glRow * 3 + x) * 4;
            if (px[0] != exp.red() || px[1] != exp.green() || px[2] != exp.blue() || px[3] != 255) {
                reportFailure(__func__, __LINE__,
                              "Tight RGBA mismatch on 3x2 RGB888 at glRow=" +
                                  std::to_string(glRow) + ", x=" + std::to_string(x));
                return false;
            }
        }
    }

    // Also verify 101x50 odd-width RGB888
    QImage src101(101, 50, QImage::Format_RGB888);
    src101.fill(QColor(11, 22, 33));
    src101.setPixelColor(100, 0, QColor(210, 120, 30)); // top-right -> GL row 49, x=100
    const QImage gl101 = parafashion_tex::prepareTextureForGL(src101);
    if (gl101.bytesPerLine() != 101 * 4 || gl101.sizeInBytes() != 101 * 50 * 4) {
        reportFailure(__func__, __LINE__, "101x50 RGB888 GL buffer not tightly 4-byte RGBA packed");
        return false;
    }
    const uchar *pxTopRight = gl101.constBits() + (49 * 101 + 100) * 4;
    if (pxTopRight[0] != 210 || pxTopRight[1] != 120 || pxTopRight[2] != 30 || pxTopRight[3] != 255) {
        reportFailure(__func__, __LINE__, "101x50 top-right pixel mismatch in GL row 49");
    }

    return g_failures == before;
}

bool test_indexed8_and_null_formats()
{
    const int before = g_failures;

    QImage indexed(3, 2, QImage::Format_Indexed8);
    indexed.setColorCount(2);
    indexed.setColor(0, qRgb(250, 5, 15));  // palette 0: crimson
    indexed.setColor(1, qRgb(15, 240, 25)); // palette 1: green
    for (int x = 0; x < 3; ++x) {
        indexed.setPixel(x, 0, 0); // top -> crimson
        indexed.setPixel(x, 1, 1); // bottom -> green
    }

    const QImage glIndexed = parafashion_tex::prepareTextureForGL(indexed);
    if (glIndexed.format() != QImage::Format_RGBA8888 ||
        glIndexed.bytesPerLine() != 3 * 4 ||
        glIndexed.sizeInBytes() != 3 * 2 * 4) {
        reportFailure(__func__, __LINE__, "Indexed8 was not converted to tight Format_RGBA8888");
        return false;
    }
    const uchar *b0 = glIndexed.constBits();
    const uchar *b1 = b0 + 3 * 4;
    if (b0[0] != 15 || b0[1] != 240 || b0[2] != 25 || b0[3] != 255 ||
        b1[0] != 250 || b1[1] != 5 || b1[2] != 15 || b1[3] != 255) {
        reportFailure(__func__, __LINE__, "Indexed8 bottom-up RGBA pixel mismatch");
    }

    const QImage nullRes = parafashion_tex::prepareTextureForGL(QImage());
    if (!nullRes.isNull()) {
        reportFailure(__func__, __LINE__, "Expected null QImage when input is null");
    }

    // Format_ARGB32_Premultiplied (returned by QPixmap::toImage() for SVGTxt)
    QImage premul(2, 2, QImage::Format_ARGB32_Premultiplied);
    premul.setPixelColor(0, 0, QColor(200, 40, 20, 255)); // top-left opaque -> GL row 1
    premul.setPixelColor(1, 0, QColor(20, 40, 200, 255)); // top-right opaque -> GL row 1
    premul.setPixelColor(0, 1, QColor(255, 255, 255, 255)); // bottom-left -> GL row 0
    premul.setPixelColor(1, 1, QColor(10, 220, 30, 255));   // bottom-right -> GL row 0
    const QImage glPremul = parafashion_tex::prepareTextureForGL(premul);
    if (glPremul.format() != QImage::Format_RGBA8888 || glPremul.bytesPerLine() != 8) {
        reportFailure(__func__, __LINE__, "ARGB32_Premultiplied failed Format_RGBA8888 conversion");
        return false;
    }
    const uchar *p = glPremul.constBits();
    // GL row 0, col 1 -> bottom-right (10, 220, 30, 255)
    if (p[4] != 10 || p[5] != 220 || p[6] != 30 || p[7] != 255) {
        reportFailure(__func__, __LINE__, "ARGB32_Premultiplied GL row 0 mismatch");
    }
    // GL row 1, col 0 -> top-left (200, 40, 20, 255)
    if (p[8] != 200 || p[9] != 40 || p[10] != 20 || p[11] != 255) {
        reportFailure(__func__, __LINE__, "ARGB32_Premultiplied GL row 1 mismatch");
    }

    return g_failures == before;
}

bool test_resolve_texture_bare_filename_no_slash()
{
    const int before = g_failures;

    const QString origCwd = QDir::currentPath();
    try {
        // Must not throw std::out_of_range on bare filename with no '/'
        const std::string fromRoot = parafashion_tex::resolveMeshTexturePath("nonexistent_mesh.obj");
        if (!fromRoot.empty()) {
            reportFailure(__func__, __LINE__,
                          "Expected empty texture path for nonexistent bare filename, got: " + fromRoot);
        }

        // When CWD is data/test_human_body, bare "Male_T-Shirt.obj" must resolve txt.png
        if (!QDir::setCurrent(origCwd + "/data/test_human_body")) {
            reportFailure(__func__, __LINE__, "Failed to chdir to data/test_human_body");
        } else {
            const std::string inDir = parafashion_tex::resolveMeshTexturePath("Male_T-Shirt.obj");
            QImage loaded(QString::fromStdString(inDir));
            if (inDir.empty() || loaded.isNull()) {
                reportFailure(__func__, __LINE__,
                              "Bare Male_T-Shirt.obj in data/test_human_body failed to resolve txt.png, got: '" +
                                  inDir + "'");
            }
            QDir::setCurrent(origCwd);
        }
    } catch (const std::exception &ex) {
        QDir::setCurrent(origCwd);
        reportFailure(__func__, __LINE__,
                      std::string("resolveMeshTexturePath threw exception: ") + ex.what());
    }

    return g_failures == before;
}

bool test_resolve_texture_prefers_txt_png_and_falls_back_to_mtl()
{
    const int before = g_failures;

    // 1. data/test_human_body has BOTH txt.png and Male_T-Shirt.mtl -> must prefer txt.png
    const std::string bodyTex =
        parafashion_tex::resolveMeshTexturePath("data/test_human_body/Male_T-Shirt.obj");
    if (QFileInfo(QString::fromStdString(bodyTex)).fileName() != "txt.png" ||
        QImage(QString::fromStdString(bodyTex)).isNull()) {
        reportFailure(__func__, __LINE__,
                      "Expected data/test_human_body/txt.png as primary texture, got: '" + bodyTex + "'");
    }

    // 2. data/test_human has NO txt.png, but Male_T-Shirt.obj -> Male_T-Shirt.mtl -> map_Kd JPEG
    const std::string humanTex =
        parafashion_tex::resolveMeshTexturePath("data/test_human/Male_T-Shirt.obj");
    if (humanTex.empty() ||
        QFileInfo(QString::fromStdString(humanTex)).fileName() !=
            "493730D114EBC5591BEDC58E74FFC26B.jpg" ||
        QImage(QString::fromStdString(humanTex)).isNull()) {
        reportFailure(__func__, __LINE__,
                      "Expected fallback to data/test_human/493730D114EBC5591BEDC58E74FFC26B.jpg, got: '" +
                          humanTex + "'");
    }

    // 3. Synthetic .obj + .mtl with -s/-o/-bm options, CRLF endings, and relative subdir texture
    QTemporaryDir tmpDir;
    if (!tmpDir.isValid()) {
        reportFailure(__func__, __LINE__, "Failed to create QTemporaryDir");
        return false;
    }
    QDir(tmpDir.path()).mkpath("textures");
    const QString texPath = tmpDir.path() + "/textures/diffuse map.png";
    QImage tiny(2, 2, QImage::Format_RGBA8888);
    tiny.fill(QColor(100, 150, 200, 255));
    tiny.save(texPath);

    QFile mtlFile(tmpDir.path() + "/garment.mtl");
    if (mtlFile.open(QIODevice::WriteOnly)) {
        mtlFile.write("newmtl Mat0\r\nmap_Kd missing_file.png\r\n"
                      "newmtl Mat1\r\nmap_Kd -s 1 1 1 -o 0 0 0 -bm 0.5 textures\\diffuse map.png\r\n");
        mtlFile.close();
    }
    const QString objPath = tmpDir.path() + "/garment.obj";
    QFile objFile(objPath);
    if (objFile.open(QIODevice::WriteOnly)) {
        objFile.write("# Test OBJ\r\nmtllib garment.mtl\r\nv 0 0 0\r\n");
        objFile.close();
    }

    const std::string customTex = parafashion_tex::resolveMeshTexturePath(objPath.toStdString());
    if (customTex.empty() || QImage(QString::fromStdString(customTex)).isNull()) {
        reportFailure(__func__, __LINE__,
                      "Failed to resolve map_Kd with options/CRLF/subdir, got: '" + customTex + "'");
    }

    // 4. .ply mesh with txt.png (e.g. data/leggins/leggins.ply) -> data/leggins/txt.png
    const std::string plyTex = parafashion_tex::resolveMeshTexturePath("data/leggins/leggins.ply");
    if (QFileInfo(QString::fromStdString(plyTex)).fileName() != "txt.png") {
        reportFailure(__func__, __LINE__,
                      "Expected data/leggins/txt.png for leggins.ply, got: '" + plyTex + "'");
    }

    // 5. Mesh with neither txt.png nor MTL (e.g. data/katja/dress_09.obj) -> empty string
    const std::string noTex = parafashion_tex::resolveMeshTexturePath("data/katja/dress_09.obj");
    if (!noTex.empty()) {
        reportFailure(__func__, __LINE__,
                      "Expected empty texture path for data/katja/dress_09.obj, got: '" + noTex + "'");
    }

    return g_failures == before;
}

bool test_resolve_uv_texture_index()
{
    const int before = g_failures;

    if (parafashion_tex::resolveUVTextureIndex(true, false, 7u) != -1) {
        reportFailure(__func__, __LINE__, "Expected -1 when textured == false");
    }
    if (parafashion_tex::resolveUVTextureIndex(false, true, 7u) != -1) {
        reportFailure(__func__, __LINE__, "Expected -1 when hasTxt == false");
    }
    if (parafashion_tex::resolveUVTextureIndex(true, true, 0u) != -1) {
        reportFailure(__func__, __LINE__, "Expected -1 when textureId == 0");
    }
    if (parafashion_tex::resolveUVTextureIndex(true, true, 7u) != 7) {
        reportFailure(__func__, __LINE__, "Expected actual GL textureId (7) when hasTxt && textured");
    }

    return g_failures == before;
}

} // namespace

int main()
{
    struct TestCase {
        const char *name;
        bool (*fn)();
    };

    const std::vector<TestCase> tests = {
        {"test_vertical_orientation_bottom_up", test_vertical_orientation_bottom_up},
        {"test_dataset_human_body_chest_uv_not_inverted", test_dataset_human_body_chest_uv_not_inverted},
        {"test_rgb888_odd_width_tight_rgba_packing", test_rgb888_odd_width_tight_rgba_packing},
        {"test_indexed8_and_null_formats", test_indexed8_and_null_formats},
        {"test_resolve_texture_bare_filename_no_slash", test_resolve_texture_bare_filename_no_slash},
        {"test_resolve_texture_prefers_txt_png_and_falls_back_to_mtl",
         test_resolve_texture_prefers_txt_png_and_falls_back_to_mtl},
        {"test_resolve_uv_texture_index", test_resolve_uv_texture_index},
    };

    int passed = 0;
    for (const auto &tc : tests) {
        if (tc.fn()) {
            std::cout << "[PASS] " << tc.name << std::endl;
            ++passed;
        }
    }

    std::cout << "\nSummary: " << passed << "/" << tests.size() << " test suites passed ("
              << g_failures << " assertion failures)." << std::endl;
    return (g_failures == 0 && passed == static_cast<int>(tests.size())) ? 0 : 1;
}
