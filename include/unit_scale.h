#ifndef PARAFASHION_UNIT_SCALE_H
#define PARAFASHION_UNIT_SCALE_H

#include <cctype>
#include <fstream>
#include <sstream>
#include <string>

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

namespace detail {

inline bool replaceRootSvgAttribute(std::string &tag,
                                    const std::string &attrName,
                                    const std::string &newValue)
{
    const std::string needle = attrName + "=\"";
    std::size_t searchPos = 0;
    while ((searchPos = tag.find(needle, searchPos)) != std::string::npos) {
        if (searchPos > 0 &&
            std::isspace(static_cast<unsigned char>(tag[searchPos - 1]))) {
            const std::size_t valueStart = searchPos + needle.size();
            const std::size_t valueEnd = tag.find('"', valueStart);
            if (valueEnd == std::string::npos)
                return false;
            tag.replace(valueStart, valueEnd - valueStart, newValue);
            return true;
        }
        searchPos += needle.size();
    }
    return false;
}

} // namespace detail

// Rewrites the root <svg> element's width/height attributes to exact millimeter
// strings matching the mm viewBox coordinates (overriding QSvgGenerator's 72 DPI
// pt-to-mm conversion so 1 SVG user unit == 1 mm).
inline std::string setSvgRootDimensionsInMillimeters(
    const std::string &svgContent,
    int widthMm,
    int heightMm,
    bool *updated = nullptr)
{
    if (updated != nullptr)
        *updated = false;
    if (widthMm <= 0 || heightMm <= 0)
        return svgContent;

    const std::size_t svgStart = svgContent.find("<svg");
    if (svgStart == std::string::npos)
        return svgContent;
    const std::size_t svgEnd = svgContent.find('>', svgStart);
    if (svgEnd == std::string::npos)
        return svgContent;

    std::string openTag = svgContent.substr(svgStart, svgEnd - svgStart + 1);
    const bool okW = detail::replaceRootSvgAttribute(
        openTag, "width", std::to_string(widthMm) + "mm");
    const bool okH = detail::replaceRootSvgAttribute(
        openTag, "height", std::to_string(heightMm) + "mm");
    if (!okW || !okH)
        return svgContent;

    std::string result = svgContent;
    result.replace(svgStart, svgEnd - svgStart + 1, openTag);
    if (updated != nullptr)
        *updated = true;
    return result;
}

inline bool fixSvgPhysicalDimensionsMm(const char *svgPath,
                                       int widthMm,
                                       int heightMm)
{
    if (svgPath == nullptr || widthMm <= 0 || heightMm <= 0)
        return false;

    std::ifstream in(svgPath, std::ios::binary);
    if (!in.is_open())
        return false;

    std::ostringstream buffer;
    buffer << in.rdbuf();
    in.close();

    bool updated = false;
    const std::string fixed =
        setSvgRootDimensionsInMillimeters(buffer.str(), widthMm, heightMm, &updated);
    if (!updated)
        return false;

    std::ofstream out(svgPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
        return false;
    out << fixed;
    out.close();
    return out.good();
}

} // namespace parafashion

#endif // PARAFASHION_UNIT_SCALE_H
