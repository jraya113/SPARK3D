#include "spark3d/drawing/view_store.hpp"

#include "view_print.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <exception>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>
#include <utility>
#include <vector>

namespace spark3d::kernel {

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Vec2, u, v)

} // namespace spark3d::kernel

namespace spark3d::drawing {

// Everything of ViewGeometry that Compute fills in. The model adds the rest afterwards.
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Curve, kind, points, center, radius, start, sweep)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(DrawnCurve, curve, line)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(SourceEdge, body, edge, kind, start, end, middle, center, low, high, radius, sweep, points, visible, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(CenterMark, at, radius, hidden)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(CenterLine, from, to, hidden, radius)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(CutFace, body, outline)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Hole, at, diameter, depth, boreDiameter, boreDepth, sinkDiameter, thread, threadDepth, count)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ThreadLine, curve, kind, hidden)

namespace {

using nlohmann::json;

struct Store {
    std::mutex mutex;
    std::filesystem::path folder;
    ViewCounts counts;
};
Store& TheStore() {
    static Store store;
    return store;
}

std::filesystem::path FileOf(const std::string& name) {
    const std::lock_guard lock(TheStore().mutex);
    return TheStore().folder.empty() ? std::filesystem::path() : TheStore().folder / (name + ".view");
}

json ToJson(const ViewThread& t) {
    json out{{"body", t.body}, {"at", t.at}, {"diameter", t.diameter}, {"length", t.length}, {"name", t.name}};
    if (t.along) {
        out["along"] = *t.along;
    }
    return out;
}

ViewThread ThreadFrom(const json& j) {
    ViewThread out{j.at("body").get<std::string>(), j.at("at").get<Vec2>(), {}, j.at("diameter").get<double>(), j.at("length").get<double>(),
                   j.at("name").get<std::string>()};
    if (j.contains("along")) {
        out.along = j["along"].get<Vec2>();
    }
    return out;
}

json ToJson(const ViewGeometry& view) {
    json threads = json::array();
    for (const auto& thread : view.threads) {
        threads.push_back(ToJson(thread));
    }
    return {{"curves", view.curves}, {"edges", view.edges}, {"sides", view.sides}, {"holeCircles", view.holeCircles}, {"marks", view.marks},
            {"arcMarks", view.arcMarks}, {"centerLines", view.centerLines}, {"cuts", view.cuts}, {"holes", view.holes}, {"threads", std::move(threads)},
            {"threadLines", view.threadLines}, {"low", view.low}, {"high", view.high}, {"breakOutDepths", view.breakOutDepths}};
}

ViewGeometry ViewFrom(const json& j) {
    ViewGeometry out;
    j.at("curves").get_to(out.curves);
    j.at("edges").get_to(out.edges);
    j.at("sides").get_to(out.sides);
    j.at("holeCircles").get_to(out.holeCircles);
    j.at("marks").get_to(out.marks);
    j.at("arcMarks").get_to(out.arcMarks);
    j.at("centerLines").get_to(out.centerLines);
    j.at("cuts").get_to(out.cuts);
    j.at("holes").get_to(out.holes);
    for (const auto& thread : j.at("threads")) {
        out.threads.push_back(ThreadFrom(thread));
    }
    j.at("threadLines").get_to(out.threadLines);
    j.at("low").get_to(out.low);
    j.at("high").get_to(out.high);
    j.at("breakOutDepths").get_to(out.breakOutDepths);
    return out;
}

void DeleteOldest(const std::filesystem::path& folder, std::uintmax_t mostBytes) {
    struct Kept {
        std::filesystem::file_time_type used;
        std::uintmax_t bytes = 0;
        std::filesystem::path file;
    };
    std::vector<Kept> all;
    std::uintmax_t bytes = 0;
    std::error_code failed;
    for (auto it = std::filesystem::directory_iterator(folder, failed); !failed && it != std::filesystem::directory_iterator(); it.increment(failed)) {
        std::error_code gone; // Another window of the program can delete it at the same time.
        const auto size = it->file_size(gone);
        const auto used = gone ? std::filesystem::file_time_type() : it->last_write_time(gone);
        const auto ending = it->path().extension();
        if (!gone && (ending == ".view" || ending == ".part")) {
            all.push_back({used, size, it->path()});
            bytes += size;
        }
    }
    std::sort(all.begin(), all.end(), [](const Kept& a, const Kept& b) { return a.used < b.used; });
    for (auto it = all.begin(); it != all.end() && bytes > mostBytes; ++it) {
        std::error_code gone;
        std::filesystem::remove(it->file, gone);
        bytes -= it->bytes;
    }
}

} // namespace

void KeepViewsIn(const std::filesystem::path& folder, std::uintmax_t mostBytes) {
    std::error_code failed;
    if (!folder.empty()) {
        std::filesystem::create_directories(folder, failed);
        DeleteOldest(folder, mostBytes);
    }
    const std::lock_guard lock(TheStore().mutex);
    TheStore().folder = failed ? std::filesystem::path() : folder;
}

ViewCounts CountViews() {
    const std::lock_guard lock(TheStore().mutex);
    return TheStore().counts;
}

namespace detail {

bool AreViewsKept() {
    const std::lock_guard lock(TheStore().mutex);
    return !TheStore().folder.empty();
}

void CountComputed() {
    const std::lock_guard lock(TheStore().mutex);
    ++TheStore().counts.computed;
}

std::optional<ViewGeometry> ReadView(const std::string& name) {
    const auto file = FileOf(name);
    std::ifstream in(file, std::ios::binary);
    if (file.empty() || !in) {
        return std::nullopt;
    }
    try {
        auto view = ViewFrom(json::from_cbor(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
        in.close();
        std::error_code failed;
        std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now(), failed); // It was used now.
        const std::lock_guard lock(TheStore().mutex);
        ++TheStore().counts.read;
        return view;
    } catch (const std::exception&) {
        return std::nullopt; // It is worked out again, which replaces the file.
    }
}

void KeepView(const std::string& name, const ViewGeometry& view) {
    const auto file = FileOf(name);
    if (file.empty()) {
        return;
    }
    auto part = file;
    part.replace_extension(".part");
    std::error_code failed;
    {
        const auto bytes = json::to_cbor(ToJson(view));
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        std::copy(bytes.begin(), bytes.end(), std::ostreambuf_iterator<char>(out));
        out.close();
        if (!out) {
            std::filesystem::remove(part, failed);
            return;
        }
    }
    std::filesystem::rename(part, file, failed); // Nobody ever reads half a file.
    if (failed) {
        std::filesystem::remove(part, failed);
    }
}

} // namespace detail

} // namespace spark3d::drawing
