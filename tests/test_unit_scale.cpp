#include "unit_scale.h"

#include <cstring>
#include <iostream>

namespace {

static_assert(sizeof(parafashion::ModelUnit) == sizeof(int),
              "ModelUnit must match int size for AntTweakBar enum compatibility");

int g_failures = 0;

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

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed." << std::endl;
        return 1;
    }

    std::cout << "All unit_scale tests passed." << std::endl;
    return 0;
}
