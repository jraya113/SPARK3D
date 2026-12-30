#include "spark3d/machining/job.hpp"

#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/package.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <type_traits>

namespace spark3d::machining {

namespace {

using nlohmann::json;
constexpr std::size_t kMost = 500; // Of anything in a list

/// Writes and reads the same fields in the same way. A field that is missing or not usable keeps its value.
class Writer {
public:
    json j = json::object();

    void operator()(const char* name, const double& value) { j[name] = std::isfinite(value) ? value : 0.0; }
    void operator()(const char* name, const int& value) { j[name] = value; }
    void operator()(const char* name, const bool& value) { j[name] = value; }
    void operator()(const char* name, const std::string& value) { j[name] = value; }
    template <class Kind>
        requires std::is_enum_v<Kind>
    void operator()(const char* name, const Kind& value, Kind) {
        j[name] = static_cast<int>(value);
    }
};

class Reader {
public:
    explicit Reader(const json& j) : j_(j) {}

    void operator()(const char* name, double& value) const {
        if (const auto* found = Find(name); found != nullptr && found->is_number()) {
            const double number = found->get<double>();
            value = std::isfinite(number) && std::abs(number) < 1.0e9 ? number : value;
        }
    }
    void operator()(const char* name, int& value) const {
        if (const auto* found = Find(name); found != nullptr && found->is_number()) {
            value = package::WholeNumber(*found);
        }
    }
    void operator()(const char* name, bool& value) const {
        if (const auto* found = Find(name); found != nullptr && found->is_boolean()) {
            value = found->get<bool>();
        }
    }
    void operator()(const char* name, std::string& value) const {
        if (const auto* found = Find(name); found != nullptr && found->is_string()) {
            value = found->get<std::string>();
        }
    }
    template <class Kind>
        requires std::is_enum_v<Kind>
    void operator()(const char* name, Kind& value, Kind last) const {
        int number = static_cast<int>(value);
        (*this)(name, number);
        if (number >= 0 && number <= static_cast<int>(last)) {
            value = static_cast<Kind>(number);
        }
    }

private:
    [[nodiscard]] const json* Find(const char* name) const {
        const auto found = j_.find(name);
        return found == j_.end() ? nullptr : &*found;
    }
    const json& j_;
};

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, Tool>
{
    visit("number", v.number);
    visit("name", v.name);
    visit("shape", v.shape, ToolShape::Bull);
    visit("diameter", v.diameter);
    visit("corner", v.corner);
    visit("cutLength", v.cutLength);
    visit("reach", v.reach);
    visit("holder", v.holder);
    visit("edges", v.edges);
}

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, Machine>
{
    visit("name", v.name);
    visit("kind", v.kind, MachineKind::Plasma);
    visit("controller", v.controller, Controller::Other);
    visit("travelX", v.travel.x);
    visit("travelY", v.travel.y);
    visit("travelZ", v.travel.z);
    visit("fastest", v.fastest);
    visit("rapid", v.rapid);
    visit("slowestSpindle", v.slowestSpindle);
    visit("fastestSpindle", v.fastestSpindle);
    visit("fullPower", v.fullPower);
    visit("changesTools", v.changesTools);
    visit("pauseInMilliseconds", v.pauseInMilliseconds);
}

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, Operation>
{
    visit("kind", v.kind, OperationKind::Raster);
    visit("tool", v.tool);
    visit("stepover", v.stepover);
    visit("stepdown", v.stepdown);
    visit("allowance", v.allowance);
    visit("angle", v.angle);
    visit("steepFrom", v.steepFrom);
    visit("feed", v.feed);
    visit("plunge", v.plunge);
    visit("spindle", v.spindle);
    visit("active", v.active);
}

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, FlatItem>
{
    visit("body", v.bodyId);
    visit("quantity", v.quantity);
    visit("canTurn", v.canTurn);
}

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, Sheet>
{
    visit("width", v.width);
    visit("depth", v.depth);
    visit("thickness", v.thickness);
    visit("margin", v.margin);
    visit("gap", v.gap);
    visit("most", v.most);
}

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, FlatProcess>
{
    visit("kerf", v.kerf);
    visit("feed", v.feed);
    visit("leadIn", v.leadIn);
    visit("leadOut", v.leadOut);
    visit("pierceTime", v.pierceTime);
    visit("power", v.power);
    visit("evenPower", v.evenPower);
    visit("passes", v.passes);
    visit("pierceHeight", v.pierceHeight);
    visit("cutHeight", v.cutHeight);
    visit("stepdown", v.stepdown);
    visit("plunge", v.plunge);
    visit("spindle", v.spindle);
    visit("below", v.below);
    visit("tabs", v.tabs);
    visit("tabWidth", v.tabWidth);
    visit("tabHeight", v.tabHeight);
}

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, MillSetup>
{
    visit("name", v.name);
    visit("body", v.bodyId);
    visit("side", v.side, PartSide::Right);
    visit("margin", v.margin);
    visit("marginAbove", v.marginAbove);
    visit("marginBelow", v.marginBelow);
    visit("depth", v.depth);
    visit("zeroX", v.zeroX, ZeroAt::High);
    visit("zeroY", v.zeroY, ZeroAt::High);
    visit("zeroOnTop", v.zeroOnTop);
    visit("zeroPoint", v.zeroPoint);
    visit("goesOn", v.goesOn);
}

template <class Visit, class Value>
void Fields(Visit& visit, Value& v)
    requires std::is_same_v<std::remove_const_t<Value>, FlatSetup>
{
    visit("name", v.name);
    visit("zeroPoint", v.zeroPoint);
}

template <class Value>
json Write(const Value& value) {
    Writer writer;
    Fields(writer, value);
    return std::move(writer.j);
}

template <class Value>
json WriteAll(const std::vector<Value>& values) {
    json out = json::array();
    for (const auto& value : values) {
        out.push_back(Write(value));
    }
    return out;
}

template <class Value>
void Read(const json& j, Value& value) {
    if (j.is_object()) {
        const Reader reader(j);
        Fields(reader, value);
    }
}

template <class Value>
void Read(const json& j, const char* name, Value& value) {
    if (const auto found = j.find(name); found != j.end()) {
        Read(*found, value);
    }
}

template <class Value>
void ReadAll(const json& j, const char* name, std::vector<Value>& values) {
    const auto found = j.find(name);
    if (found == j.end() || !found->is_array()) {
        return;
    }
    for (const auto& entry : *found) {
        if (entry.is_object() && values.size() < kMost) {
            Read(entry, values.emplace_back());
        }
    }
}

std::string Dump(const json& j) {
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

MillSetup ReadMill(const json& j) {
    MillSetup setup;
    Read(j, setup);
    Read(j, "machine", setup.machine);
    ReadAll(j, "tools", setup.tools);
    ReadAll(j, "operations", setup.operations);
    return setup;
}

FlatSetup ReadFlat(const json& j) {
    FlatSetup setup;
    Read(j, setup);
    Read(j, "machine", setup.machine);
    Read(j, "sheet", setup.sheet);
    ReadAll(j, "items", setup.items);
    if (const auto process = j.find("process"); process != j.end() && process->is_object()) {
        Read(*process, setup.process);
        Read(*process, "tool", setup.process.tool);
    }
    return setup;
}

} // namespace

std::string ToJson(const MachiningPlan& plan) {
    if (plan.IsEmpty()) {
        return {};
    }
    json mill = json::array();
    for (const auto& setup : plan.mill) {
        auto& j = mill.emplace_back(Write(setup));
        j["machine"] = Write(setup.machine);
        j["tools"] = WriteAll(setup.tools);
        j["operations"] = WriteAll(setup.operations);
    }
    json flat = json::array();
    for (const auto& setup : plan.flat) {
        auto& j = flat.emplace_back(Write(setup));
        j["machine"] = Write(setup.machine);
        j["sheet"] = Write(setup.sheet);
        j["items"] = WriteAll(setup.items);
        j["process"] = Write(setup.process);
        j["process"]["tool"] = Write(setup.process.tool);
    }
    return Dump({{"mill", std::move(mill)}, {"flat", std::move(flat)}});
}

kernel::Result<MachiningPlan> PlanFromJson(std::string_view text) {
    using Out = kernel::Result<MachiningPlan>;
    MachiningPlan plan;
    if (text.empty()) {
        return Out::Success(plan);
    }
    if (package::IsTooDeep(text)) {
        return Out::Failure("The machining data in this file is damaged.");
    }
    try {
        const json j = json::parse(text);
        if (!j.is_object()) {
            return Out::Failure("The machining data in this file is damaged.");
        }
        for (const auto& [name, list] : j.items()) {
            for (const auto& entry : list.is_array() ? list : json::array()) {
                if (entry.is_object() && name == "mill" && plan.mill.size() < kMost) {
                    plan.mill.push_back(ReadMill(entry));
                } else if (entry.is_object() && name == "flat" && plan.flat.size() < kMost) {
                    plan.flat.push_back(ReadFlat(entry));
                }
            }
        }
    } catch (const json::exception&) {
        return Out::Failure("The machining data in this file is damaged.");
    }
    return Out::Success(std::move(plan));
}

std::string ToJson(const std::vector<Tool>& tools) {
    return Dump({{"tools", WriteAll(tools)}});
}

kernel::Result<std::vector<Tool>> ToolsFromJson(std::string_view text) {
    using Out = kernel::Result<std::vector<Tool>>;
    std::vector<Tool> tools;
    if (package::IsTooDeep(text)) {
        return Out::Failure("The list of tools is damaged.");
    }
    try {
        const json j = json::parse(text);
        if (!j.is_object()) {
            return Out::Failure("The list of tools is damaged.");
        }
        ReadAll(j, "tools", tools);
    } catch (const json::exception&) {
        return Out::Failure("The list of tools is damaged.");
    }
    return Out::Success(std::move(tools));
}

} // namespace spark3d::machining
