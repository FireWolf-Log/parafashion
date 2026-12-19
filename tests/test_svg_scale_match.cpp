#include "unit_scale.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Vec3 {
    double x;
    double y;
    double z;
};

struct ObjStats {
    std::size_t verts = 0;
    std::size_t tris = 0;
    double dimX = 0.0;
    double dimY = 0.0;
    double dimZ = 0.0;
    double diag = 0.0;
    double surfaceArea3D = 0.0;
};

struct SvgMetrics {
    double widthMm = 0.0;
    double heightMm = 0.0;
    double vbX = 0.0;
    double vbY = 0.0;
    double vbW = 0.0;
    double vbH = 0.0;
    std::size_t totalPaths = 0;
    double innerAreaViewBox = 0.0;
    bool clipped = false;
};

bool fileExistsReadable(const std::string &path)
{
    std::ifstream in(path.c_str(), std::ios::binary);
    return in.is_open();
}

bool parseUnitArg(const std::string &str, parafashion::ModelUnit &unitOut)
{
    if (str == "mm") {
        unitOut = parafashion::UnitMM;
        return true;
    }
    if (str == "cm") {
        unitOut = parafashion::UnitCM;
        return true;
    }
    if (str == "m") {
        unitOut = parafashion::UnitM;
        return true;
    }
    return false;
}

void printUsage(const char *prog)
{
    std::cerr << "Usage: " << prog
              << " [<input.obj> <output_patch.svg> <output_patch.txt> [m|cm|mm]]"
              << std::endl;
}

void printMissingFilesPrompt(const std::vector<std::string> &missingFiles,
                             const std::string &inputObjPath,
                             parafashion::ModelUnit unit)
{
    std::cerr << "[MISSING FILE] Required input/output file(s) not found:\n";
    for (std::size_t i = 0; i < missingFiles.size(); ++i) {
        std::cerr << "  - " << missingFiles[i] << "\n";
    }
    std::cerr
        << "\nPlease run parafashion once to generate the output files:\n"
        << "  1. Launch: ./build/parafashion " << inputObjPath
        << "  (inside Docker: cd /app/build && ./parafashion ../"
        << inputObjPath << ")\n"
        << "  2. Set 'Model Unit' to '" << parafashion::modelUnitLabel(unit)
        << "' in the control panel.\n"
        << "  3. Click 'Batch Process', then 'Generate SVG' (or 'Save Data').\n"
        << "  4. Re-run this test.\n";
}

bool parseObjFaceVertexIndex(const std::string &token,
                             std::size_t numVerts,
                             std::size_t &indexOut)
{
    const std::size_t slashPos = token.find('/');
    const std::string idxStr =
        (slashPos == std::string::npos) ? token : token.substr(0, slashPos);
    if (idxStr.empty())
        return false;

    char *endPtr = nullptr;
    const long rawIdx = std::strtol(idxStr.c_str(), &endPtr, 10);
    if (endPtr == idxStr.c_str() || *endPtr != '\0' || rawIdx == 0)
        return false;

    long resolved = 0;
    if (rawIdx > 0) {
        resolved = rawIdx - 1;
    } else {
        resolved = static_cast<long>(numVerts) + rawIdx;
    }
    if (resolved < 0 || static_cast<std::size_t>(resolved) >= numVerts)
        return false;

    indexOut = static_cast<std::size_t>(resolved);
    return true;
}

bool computeObjSurfaceArea3D(const std::string &objPath, ObjStats &stats)
{
    std::ifstream in(objPath.c_str());
    if (!in.is_open()) {
        std::cerr << "[FAIL] Could not open OBJ file: " << objPath << std::endl;
        return false;
    }

    std::vector<Vec3> verts;
    double minX = std::numeric_limits<double>::max();
    double minY = std::numeric_limits<double>::max();
    double minZ = std::numeric_limits<double>::max();
    double maxX = -std::numeric_limits<double>::max();
    double maxY = -std::numeric_limits<double>::max();
    double maxZ = -std::numeric_limits<double>::max();

    double totalArea = 0.0;
    std::size_t triCount = 0;

    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 2)
            continue;

        if (line[0] == 'v' && std::isspace(static_cast<unsigned char>(line[1]))) {
            std::istringstream iss(line.substr(1));
            Vec3 p{};
            if (!(iss >> p.x >> p.y >> p.z)) {
                std::cerr << "[FAIL] Invalid vertex line in OBJ: " << line
                          << std::endl;
                return false;
            }
            verts.push_back(p);
            minX = std::min(minX, p.x);
            minY = std::min(minY, p.y);
            minZ = std::min(minZ, p.z);
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
            maxZ = std::max(maxZ, p.z);
        } else if (line[0] == 'f' &&
                   std::isspace(static_cast<unsigned char>(line[1]))) {
            std::istringstream iss(line.substr(1));
            std::vector<std::size_t> faceVerts;
            std::string tok;
            while (iss >> tok) {
                std::size_t idx = 0;
                if (!parseObjFaceVertexIndex(tok, verts.size(), idx)) {
                    std::cerr << "[FAIL] Invalid face vertex token in OBJ: "
                              << tok << std::endl;
                    return false;
                }
                faceVerts.push_back(idx);
            }
            if (faceVerts.size() < 3)
                continue;

            const Vec3 &p0 = verts[faceVerts[0]];
            for (std::size_t k = 1; k + 1 < faceVerts.size(); ++k) {
                const Vec3 &p1 = verts[faceVerts[k]];
                const Vec3 &p2 = verts[faceVerts[k + 1]];
                const double ax = p1.x - p0.x;
                const double ay = p1.y - p0.y;
                const double az = p1.z - p0.z;
                const double bx = p2.x - p0.x;
                const double by = p2.y - p0.y;
                const double bz = p2.z - p0.z;
                const double cx = ay * bz - az * by;
                const double cy = az * bx - ax * bz;
                const double cz = ax * by - ay * bx;
                totalArea += 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
                ++triCount;
            }
        }
    }

    if (verts.empty() || triCount == 0 || totalArea <= 0.0) {
        std::cerr << "[FAIL] OBJ mesh has no valid geometry: verts="
                  << verts.size() << ", tris=" << triCount
                  << ", area3D=" << totalArea << std::endl;
        return false;
    }

    stats.verts = verts.size();
    stats.tris = triCount;
    stats.dimX = maxX - minX;
    stats.dimY = maxY - minY;
    stats.dimZ = maxZ - minZ;
    stats.diag = std::sqrt(stats.dimX * stats.dimX +
                           stats.dimY * stats.dimY +
                           stats.dimZ * stats.dimZ);
    stats.surfaceArea3D = totalArea;
    return true;
}

bool countUniquePatches(const std::string &patchTxtPath,
                        std::size_t &faceCountOut,
                        std::size_t &numPatchesOut)
{
    std::ifstream in(patchTxtPath.c_str());
    if (!in.is_open()) {
        std::cerr << "[FAIL] Could not open patch txt file: " << patchTxtPath
                  << std::endl;
        return false;
    }

    std::size_t faceCount = 0;
    if (!(in >> faceCount) || faceCount == 0) {
        std::cerr << "[FAIL] Invalid face count in patch txt: " << patchTxtPath
                  << std::endl;
        return false;
    }

    std::set<int> uniqueIds;
    int patchId = 0;
    while (in >> patchId) {
        uniqueIds.insert(patchId);
    }

    if (uniqueIds.empty()) {
        std::cerr << "[FAIL] No patch IDs found in patch txt: " << patchTxtPath
                  << std::endl;
        return false;
    }

    faceCountOut = faceCount;
    numPatchesOut = uniqueIds.size();
    return true;
}

bool findSvgAttribute(const std::string &tag,
                      const std::string &attrName,
                      std::string &valueOut)
{
    const std::string needle = attrName + "=\"";
    std::size_t pos = 0;
    while ((pos = tag.find(needle, pos)) != std::string::npos) {
        if (pos > 0 && std::isspace(static_cast<unsigned char>(tag[pos - 1]))) {
            const std::size_t start = pos + needle.size();
            const std::size_t end = tag.find('"', start);
            if (end == std::string::npos)
                return false;
            valueOut = tag.substr(start, end - start);
            return true;
        }
        pos += needle.size();
    }
    return false;
}

bool parseMillimeterValue(const std::string &str, double &valOut)
{
    if (str.size() < 3 || str.substr(str.size() - 2) != "mm")
        return false;
    const std::string numPart = str.substr(0, str.size() - 2);
    char *endPtr = nullptr;
    const double val = std::strtod(numPart.c_str(), &endPtr);
    if (endPtr == numPart.c_str() || *endPtr != '\0' || !std::isfinite(val) ||
        val <= 0.0) {
        return false;
    }
    valOut = val;
    return true;
}

void extractNumbers(const std::string &d, std::vector<double> &numsOut)
{
    numsOut.clear();
    const char *p = d.c_str();
    while (*p != '\0') {
        const char *start = p;
        char *endPtr = nullptr;
        if (std::isdigit(static_cast<unsigned char>(*p)) || *p == '-' ||
            *p == '+' || *p == '.') {
            const double val = std::strtod(start, &endPtr);
            if (endPtr != start && std::isfinite(val)) {
                numsOut.push_back(val);
                p = endPtr;
                continue;
            }
        }
        ++p;
    }
}

bool parseSvgMetrics(const std::string &svgPath,
                     std::size_t numInnerPatches,
                     SvgMetrics &metrics)
{
    std::ifstream in(svgPath.c_str(), std::ios::binary);
    if (!in.is_open()) {
        std::cerr << "[FAIL] Could not open SVG file: " << svgPath << std::endl;
        return false;
    }

    std::ostringstream buf;
    buf << in.rdbuf();
    const std::string content = buf.str();

    const std::size_t svgStart = content.find("<svg");
    if (svgStart == std::string::npos) {
        std::cerr << "[FAIL] Missing <svg> root element in " << svgPath
                  << std::endl;
        return false;
    }
    const std::size_t svgEnd = content.find('>', svgStart);
    if (svgEnd == std::string::npos) {
        std::cerr << "[FAIL] Unterminated <svg> opening tag in " << svgPath
                  << std::endl;
        return false;
    }

    const std::string openTag = content.substr(svgStart, svgEnd - svgStart + 1);
    std::string wStr, hStr, vbStr;
    if (!findSvgAttribute(openTag, "width", wStr) ||
        !findSvgAttribute(openTag, "height", hStr) ||
        !findSvgAttribute(openTag, "viewBox", vbStr)) {
        std::cerr << "[FAIL] Root <svg> missing width, height, or viewBox in "
                  << svgPath << std::endl;
        return false;
    }

    if (!parseMillimeterValue(wStr, metrics.widthMm) ||
        !parseMillimeterValue(hStr, metrics.heightMm)) {
        std::cerr << "[FAIL] Expected root width/height in 'mm', got width=\""
                  << wStr << "\", height=\"" << hStr << "\"" << std::endl;
        return false;
    }

    std::istringstream vbStream(vbStr);
    if (!(vbStream >> metrics.vbX >> metrics.vbY >> metrics.vbW >> metrics.vbH) ||
        metrics.vbW <= 0.0 || metrics.vbH <= 0.0) {
        std::cerr << "[FAIL] Invalid viewBox=\"" << vbStr << "\"" << std::endl;
        return false;
    }

    const double eps = 1e-3;
    std::size_t pathIdx = 0;
    std::size_t searchPos = svgEnd + 1;
    std::vector<double> nums;

    while ((searchPos = content.find("<path", searchPos)) != std::string::npos) {
        const std::size_t tagEnd = content.find('>', searchPos);
        if (tagEnd == std::string::npos)
            break;
        const std::string pathTag =
            content.substr(searchPos, tagEnd - searchPos + 1);
        searchPos = tagEnd + 1;

        std::string dAttr;
        if (!findSvgAttribute(pathTag, "d", dAttr))
            continue;

        extractNumbers(dAttr, nums);
        if (nums.size() < 6 || (nums.size() % 2) != 0)
            continue;

        const std::size_t numPts = nums.size() / 2;
        double sum = 0.0;
        for (std::size_t i = 0; i < numPts; ++i) {
            const double x = nums[2 * i];
            const double y = nums[2 * i + 1];
            if (x < metrics.vbX - eps || x > metrics.vbX + metrics.vbW + eps ||
                y < metrics.vbY - eps || y > metrics.vbY + metrics.vbH + eps) {
                metrics.clipped = true;
            }
            const std::size_t next = (i + 1) % numPts;
            sum += x * nums[2 * next + 1] - nums[2 * next] * y;
        }

        if (pathIdx < numInnerPatches) {
            metrics.innerAreaViewBox += 0.5 * std::fabs(sum);
        }
        ++pathIdx;
    }

    metrics.totalPaths = pathIdx;
    if (metrics.totalPaths < numInnerPatches) {
        std::cerr << "[FAIL] SVG has only " << metrics.totalPaths
                  << " paths, expected at least " << numInnerPatches
                  << " inner patch outlines." << std::endl;
        return false;
    }
    if (metrics.innerAreaViewBox <= 0.0) {
        std::cerr << "[FAIL] Computed inner SVG patch area is non-positive."
                  << std::endl;
        return false;
    }

    return true;
}

} // namespace

int main(int argc, char *argv[])
{
    std::string inputObjPath = "data/wet/wet.obj";
    std::string outputSvgPath = "data/wet/wet_patch.svg";
    std::string outputPatchTxtPath = "data/wet/wet_patch.txt";
    parafashion::ModelUnit unit = parafashion::UnitM;

    if (argc == 1) {
        // Use defaults above.
    } else if (argc == 4 || argc == 5) {
        inputObjPath = argv[1];
        outputSvgPath = argv[2];
        outputPatchTxtPath = argv[3];
        if (argc == 5 && !parseUnitArg(argv[4], unit)) {
            std::cerr << "[FAIL] Invalid unit '" << argv[4]
                      << "' (expected m, cm, or mm)." << std::endl;
            printUsage(argv[0]);
            return 1;
        }
    } else {
        printUsage(argv[0]);
        return 1;
    }

    std::vector<std::string> missingFiles;
    if (!fileExistsReadable(inputObjPath))
        missingFiles.push_back(inputObjPath);
    if (!fileExistsReadable(outputSvgPath))
        missingFiles.push_back(outputSvgPath);
    if (!fileExistsReadable(outputPatchTxtPath))
        missingFiles.push_back(outputPatchTxtPath);

    if (!missingFiles.empty()) {
        printMissingFilesPrompt(missingFiles, inputObjPath, unit);
        return 1;
    }

    ObjStats objStats;
    if (!computeObjSurfaceArea3D(inputObjPath, objStats))
        return 1;

    std::size_t patchTxtFaces = 0;
    std::size_t numPatches = 0;
    if (!countUniquePatches(outputPatchTxtPath, patchTxtFaces, numPatches))
        return 1;

    SvgMetrics svg;
    if (!parseSvgMetrics(outputSvgPath, numPatches, svg))
        return 1;

    const double scale =
        static_cast<double>(parafashion::unitToMillimetersScale(unit));
    const double expectedAreaMm2 = objStats.surfaceArea3D * scale * scale;
    const double viewBoxLinearRatio =
        std::sqrt(svg.innerAreaViewBox / expectedAreaMm2);

    const double mmPerUnitX = svg.widthMm / svg.vbW;
    const double mmPerUnitY = svg.heightMm / svg.vbH;
    const double physicalAreaMm2 =
        svg.innerAreaViewBox * mmPerUnitX * mmPerUnitY;
    const double physicalLinearRatio =
        std::sqrt(physicalAreaMm2 / expectedAreaMm2);

    std::cout << std::fixed << std::setprecision(4);
    std::cout << "=== Input vs Output Scale Check ===\n"
              << "Input OBJ       : " << inputObjPath
              << " (verts=" << objStats.verts << ", tris=" << objStats.tris
              << ")\n"
              << "Input bbox      : (" << objStats.dimX << ", " << objStats.dimY
              << ", " << objStats.dimZ << "), diag=" << objStats.diag << "\n"
              << "Input 3D area   : " << objStats.surfaceArea3D
              << " model_units^2\n"
              << "Model Unit      : " << parafashion::modelUnitLabel(unit)
              << " (scale=" << scale << " mm/unit)\n"
              << "Expected area   : " << expectedAreaMm2 << " mm^2\n"
              << "Patch txt       : " << outputPatchTxtPath
              << " (faces=" << patchTxtFaces << ", patches=" << numPatches
              << ")\n"
              << "Output SVG      : " << outputSvgPath
              << " (paths=" << svg.totalPaths << ")\n"
              << "SVG width/height: " << svg.widthMm << "mm x " << svg.heightMm
              << "mm\n"
              << "SVG viewBox     : " << svg.vbX << " " << svg.vbY << " "
              << svg.vbW << " " << svg.vbH << "\n"
              << "Inner 2D area   : " << svg.innerAreaViewBox
              << " viewBox_units^2\n"
              << "viewBox ratio   : " << viewBoxLinearRatio
              << " (expected 1.0 +/- 0.05)\n"
              << "mm/unit (X, Y)  : (" << mmPerUnitX << ", " << mmPerUnitY
              << ") (expected 1.0 +/- 0.005)\n"
              << "Physical ratio  : " << physicalLinearRatio
              << " (expected 1.0 +/- 0.05)\n";

    int failures = 0;

    if (svg.clipped) {
        std::cerr << "[FAIL] One or more SVG paths extend outside viewBox."
                  << std::endl;
        ++failures;
    }

    if (viewBoxLinearRatio < 0.95 || viewBoxLinearRatio > 1.05) {
        std::cerr << "[FAIL] viewBox linear scale ratio " << viewBoxLinearRatio
                  << " is outside [0.95, 1.05]. Check that 'Model Unit' ("
                  << parafashion::modelUnitLabel(unit)
                  << ") matches the input model." << std::endl;
        ++failures;
    }

    if (mmPerUnitX < 0.995 || mmPerUnitX > 1.005 || mmPerUnitY < 0.995 ||
        mmPerUnitY > 1.005) {
        std::cerr << "[FAIL] SVG root width/height does not match viewBox in "
                     "1:1 mm (mm/unit X="
                  << mmPerUnitX << ", Y=" << mmPerUnitY
                  << "). This SVG may have been exported before the 1:1 mm "
                     "header fix; please re-run parafashion once to regenerate "
                  << outputSvgPath << "." << std::endl;
        ++failures;
    }

    if (physicalLinearRatio < 0.95 || physicalLinearRatio > 1.05) {
        std::cerr << "[FAIL] Physical printed linear scale ratio "
                  << physicalLinearRatio << " is outside [0.95, 1.05]."
                  << std::endl;
        ++failures;
    }

    if (failures > 0) {
        std::cerr << failures << " scale check(s) failed." << std::endl;
        return 1;
    }

    std::cout << "[PASS] Input 3D and output SVG scales match 1:1."
              << std::endl;
    return 0;
}
