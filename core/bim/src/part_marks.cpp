#include "spark3d/bim/part_marks.hpp"

#include <algorithm>
#include <set>

namespace spark3d::bim {

std::map<std::string, std::string> MarksOf(const IfcDocument& building) {
    std::map<std::string, std::string> marks;
    std::set<std::string> taken;
    for (const auto& part : building.Elements()) {
        if (part.type != IfcElementType::Door && part.type != IfcElementType::Window) {
            continue;
        }
        if (const auto mark = part.properties.find(kMark); mark != part.properties.end() && !mark->second.empty()) {
            marks[part.globalId] = mark->second;
            taken.insert(mark->second);
        }
    }
    auto levels = building.Levels();
    std::stable_sort(levels.begin(), levels.end(), [](const IfcLevel& a, const IfcLevel& b) { return a.elevationMeters < b.elevationMeters; });
    std::map<std::string, int> last;
    for (const auto& part : building.Elements()) {
        if ((part.type != IfcElementType::Door && part.type != IfcElementType::Window) || marks.contains(part.globalId)) {
            continue;
        }
        const auto level = std::find_if(levels.begin(), levels.end(), [&](const IfcLevel& each) { return each.globalId == part.levelGlobalId; });
        const std::string storey = (part.type == IfcElementType::Door ? "D" : "W") + std::to_string(level == levels.end() ? 0 : level - levels.begin() + 1);
        std::string mark;
        do {
            const int number = ++last[storey];
            mark = storey + (number < 10 ? "0" : "") + std::to_string(number);
        } while (!taken.insert(mark).second);
        marks[part.globalId] = std::move(mark);
    }
    return marks;
}

} // namespace spark3d::bim
