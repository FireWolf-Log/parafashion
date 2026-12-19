#ifndef PARAFASHION_UNIT_SCALE_H
#define PARAFASHION_UNIT_SCALE_H

namespace parafashion {

// Explicit `int` underlying type matches AntTweakBar's 32-bit TwEnumVal storage.
enum ModelUnit : int {
    UnitMM = 0,
    UnitCM = 1,
    UnitM  = 2
};

static constexpr ModelUnit kDefaultModelUnit = UnitM;

inline float unitToMillimetersScale(ModelUnit unit)
{
    switch (unit) {
    case UnitMM:
        return 1.0f;
    case UnitCM:
        return 10.0f;
    case UnitM:
    default:
        return 1000.0f;
    }
}

inline const char *modelUnitLabel(ModelUnit unit)
{
    switch (unit) {
    case UnitMM:
        return "mm";
    case UnitCM:
        return "cm";
    case UnitM:
    default:
        return "m";
    }
}

} // namespace parafashion

#endif // PARAFASHION_UNIT_SCALE_H
