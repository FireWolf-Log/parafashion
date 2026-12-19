#include "unit_scale.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

static_assert(sizeof(parafashion::ModelUnit) == sizeof(int),
              "ModelUnit must match int size for AntTweakBar enum compatibility");

int g_failures = 0;

void checkTrue(const char *name, bool cond)
{
    if (!cond) {
        std::cerr << "[FAIL] " << name << std::endl;
        ++g_failures;
    }
}

void checkFloat(const char *name, float actual, float expected)
{
    if (actual != expected) {
        std::cerr << "[FAIL] " << name << ": expected " << expected
                  << ", got " << actual << std::endl;
        ++g_failures;
    }
}

void checkString(const char *name, const char *actual, const char *expected)
{
    if (actual == nullptr || std::strcmp(actual, expected) != 0) {
        std::cerr << "[FAIL] " << name << ": expected \"" << expected
                  << "\", got \"" << (actual ? actual : "<null>") << "\""
                  << std::endl;
        ++g_failures;
    }
}

void testSvgHeaderRewrite()
{
    const std::string qtSvg =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n"
        "<svg width=\"1936.4mm\" height=\"1920.88mm\"\n"
        " viewBox=\"0 0 5489 5445\"\n"
        " xmlns=\"http://www.w3.org/2000/svg\" version=\"1.2\" baseProfile=\"tiny\">\n"
        "<g stroke-width=\"2\" width=\"99\" height=\"88\">\n"
        "<path d=\"M10,20 L30,40\"/>\n"
        "</g>\n"
        "</svg>\n";

    bool updated = false;
    const std::string rewritten =
        parafashion::setSvgRootDimensionsInMillimeters(qtSvg, 5489, 5445, &updated);
    checkTrue("setSvgRootDimensionsInMillimeters updated", updated);
    checkTrue("root width/height rewritten to mm",
              rewritten.find("<svg width=\"5489mm\" height=\"5445mm\"") !=
                  std::string::npos);
    checkTrue("viewBox preserved",
              rewritten.find("viewBox=\"0 0 5489 5445\"") != std::string::npos);
    checkTrue("body attributes untouched",
              rewritten.find("<g stroke-width=\"2\" width=\"99\" height=\"88\">") !=
                  std::string::npos);

    bool invalidDimUpdated = true;
    const std::string invalidDimOut =
        parafashion::setSvgRootDimensionsInMillimeters(qtSvg, 0, 5445, &invalidDimUpdated);
    checkTrue("invalid widthMm leaves updated=false", !invalidDimUpdated);
    checkTrue("invalid widthMm leaves content unchanged", invalidDimOut == qtSvg);

    const std::string notSvg = "<xml foo=\"bar\"/>";
    bool missingSvgUpdated = true;
    const std::string missingSvgOut =
        parafashion::setSvgRootDimensionsInMillimeters(notSvg, 100, 200, &missingSvgUpdated);
    checkTrue("missing <svg> leaves updated=false", !missingSvgUpdated);
    checkTrue("missing <svg> leaves content unchanged", missingSvgOut == notSvg);

    const char *tmpPath = "test_unit_scale_tmp.svg";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        out << qtSvg;
    }
    checkTrue("fixSvgPhysicalDimensionsMm returns true on valid file",
              parafashion::fixSvgPhysicalDimensionsMm(tmpPath, 5489, 5445));
    {
        std::ifstream in(tmpPath, std::ios::binary);
        std::ostringstream buf;
        buf << in.rdbuf();
        const std::string fileContent = buf.str();
        checkTrue("file rewritten with 1:1 mm width/height",
                  fileContent.find("<svg width=\"5489mm\" height=\"5445mm\"") !=
                      std::string::npos);
        checkTrue("file keeps body attributes untouched",
                  fileContent.find("<g stroke-width=\"2\" width=\"99\" height=\"88\">") !=
                      std::string::npos);
    }
    std::remove(tmpPath);

    checkTrue("fixSvgPhysicalDimensionsMm returns false on missing file",
              !parafashion::fixSvgPhysicalDimensionsMm("nonexistent_svg_12345.svg", 100, 200));
}

} // namespace

int main()
{
    if (parafashion::kDefaultModelUnit != parafashion::UnitM) {
        std::cerr << "[FAIL] kDefaultModelUnit: expected UnitM ("
                  << static_cast<int>(parafashion::UnitM) << "), got "
                  << static_cast<int>(parafashion::kDefaultModelUnit)
                  << std::endl;
        ++g_failures;
    }

    const parafashion::ModelUnit invalidUnit =
        static_cast<parafashion::ModelUnit>(99);

    checkFloat("unitToMillimetersScale(UnitMM)",
               parafashion::unitToMillimetersScale(parafashion::UnitMM), 1.0f);
    checkFloat("unitToMillimetersScale(UnitCM)",
               parafashion::unitToMillimetersScale(parafashion::UnitCM), 10.0f);
    checkFloat("unitToMillimetersScale(UnitM)",
               parafashion::unitToMillimetersScale(parafashion::UnitM), 1000.0f);
    checkFloat("unitToMillimetersScale(invalid)",
               parafashion::unitToMillimetersScale(invalidUnit), 1000.0f);

    checkString("modelUnitLabel(UnitMM)",
                parafashion::modelUnitLabel(parafashion::UnitMM), "mm");
    checkString("modelUnitLabel(UnitCM)",
                parafashion::modelUnitLabel(parafashion::UnitCM), "cm");
    checkString("modelUnitLabel(UnitM)",
                parafashion::modelUnitLabel(parafashion::UnitM), "m");
    checkString("modelUnitLabel(invalid)",
                parafashion::modelUnitLabel(invalidUnit), "m");

    testSvgHeaderRewrite();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed." << std::endl;
        return 1;
    }

    std::cout << "All unit_scale tests passed." << std::endl;
    return 0;
}
