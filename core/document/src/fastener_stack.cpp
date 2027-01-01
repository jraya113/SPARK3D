#include "spark3d/document/fastener_stack.hpp"

#include "spark3d/assembly/line_through.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>

namespace spark3d::document {

namespace {

using assembly::Span;
using generators::LibraryGroup;
using kernel::Vec3;
using Kind = StackNote::Kind;

constexpr double kInch = 25.4;
constexpr double kTouching = 0.05; // Closer parts count as touching
constexpr double kOffAxis = 0.1;

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& v, double s) { return {v.x * s, v.y * s, v.z * s}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

/// Where the own Z axis of a placed part is in the assembly.
struct Axis {
    Vec3 origin{};
    Vec3 up{};
};

/// Copies of a pattern or mirror do not know their place, so this looks for two faces that have their
/// middle on the axis.
std::optional<Axis> AxisOf(const kernel::Shape& part, const kernel::Shape& placed) {
    const auto before = kernel::KernelAdapter::EnumerateFaces(part);
    const auto after = kernel::KernelAdapter::EnumerateFaces(placed);
    if (before.size() != after.size()) {
        return std::nullopt;
    }
    std::optional<std::size_t> low;
    std::optional<std::size_t> high;
    for (std::size_t i = 0; i < before.size(); ++i) {
        const auto& at = before[i].centroid;
        if (std::hypot(at.x, at.y) > 1.0e-5) {
            continue;
        }
        low = !low || at.z < before[*low].centroid.z ? i : *low;
        high = !high || at.z > before[*high].centroid.z ? i : *high;
    }
    if (!low || before[*high].centroid.z - before[*low].centroid.z < 1.0e-3) {
        return std::nullopt;
    }
    const Vec3 up = after[*high].centroid - after[*low].centroid;
    Axis axis;
    axis.up = up * (1.0 / Length(up));
    axis.origin = after[*low].centroid - axis.up * before[*low].centroid.z;
    return axis;
}

struct Part {
    std::string id;
    kernel::Shape shape;
    kernel::BoundingBox bounds{};
    const FeatureNode* component = nullptr;
    const generators::LibraryFamily* family = nullptr; // Of a screw, nut or washer
    const generators::LibrarySize* size = nullptr;
    generators::LibraryItem item{};
    Axis axis{};
    kernel::BoundingBox own{}; // The box in its own coordinates
};

std::vector<Part> PartsOf(const ICommandSession& session, const std::vector<FeatureNode>& features) {
    std::vector<Part> parts;
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            continue;
        }
        Part part{body.id, shape.value, body.bounds};
        const auto* component = ComponentOfBody(features, body.id).component;
        if (component && component->component) {
            part.component = component;
            const auto item = generators::ReadLibraryKey(component->componentFile);
            const auto* family = item ? generators::FindLibraryFamily(item->family) : nullptr;
            if (family && (family->group == LibraryGroup::Bolts || family->group == LibraryGroup::Nuts ||
                           family->group == LibraryGroup::Washers)) {
                const auto size = std::find_if(family->sizes.begin(), family->sizes.end(),
                                               [&](const auto& s) { return s.name == item->size; });
                const auto axis = AxisOf(component->component->shape, part.shape);
                const auto own = kernel::KernelAdapter::ComputeBoundingBox(component->component->shape);
                if (size != family->sizes.end() && axis && own) {
                    part.own = own.value;
                    part.family = family;
                    part.size = &*size;
                    part.item = *item;
                    part.axis = *axis;
                }
            }
        }
        parts.push_back(std::move(part));
    }
    return parts;
}

/// Shoulder screws and lag screws go by their diameter, and an eye bolt has no length to choose.
bool HasThreadForNut(const Part& part) {
    return part.family && part.family->group == LibraryGroup::Bolts && part.item.length > 0.0 &&
           (part.size->name.starts_with('M') || part.size->name.find(" UN") != std::string::npos);
}

/// False for parts that are clearly somewhere else. True may still be wrong.
bool IsNear(const kernel::BoundingBox& box, const Vec3& from, const Vec3& to, double radius) {
    const auto apart = [&](double a, double b, double low, double high) {
        return std::max(a, b) + radius < low || std::min(a, b) - radius > high;
    };
    return !apart(from.x, to.x, box.min.x, box.max.x) && !apart(from.y, to.y, box.min.y, box.max.y) &&
           !apart(from.z, to.z, box.min.z, box.max.z);
}

/// The pieces that at least half of the lines run through.
std::vector<Span> Usual(const std::vector<std::vector<Span>>& lines) {
    std::vector<Span> all;
    std::size_t hit = 0;
    for (const auto& line : lines) {
        hit += line.empty() ? 0 : 1;
        all.insert(all.end(), line.begin(), line.end());
    }
    if (2 * hit < lines.size()) {
        return {};
    }
    std::sort(all.begin(), all.end(), [](const Span& a, const Span& b) { return a.from < b.from; });
    std::vector<Span> out;
    for (const auto& span : all) {
        if (!out.empty() && span.from < out.back().to + 1.0e-4) {
            out.back().to = std::max(out.back().to, span.to);
        } else {
            out.push_back(span);
        }
    }
    return out;
}

/// A part around the screw. Distances go from under the head to the end of the screw.
struct Held {
    const Part* part = nullptr;
    std::vector<Span> clamped; // Under the head
    std::vector<Span> thread;  // Where the screw can hold. Empty in a hole with clearance
    std::vector<Span> middle;  // On the axis
};

class Analysis {
public:
    Analysis(const std::vector<Part>& parts, const Part& screw)
        : parts_(parts), screw_(screw), down_(screw.axis.up * -1.0) {
        out_.bodyId = screw.id;
        out_.featureId = screw.component->id;
        out_.diameter = screw.size->values.at(0);
        out_.pitch = screw.size->values.at(1);
        out_.length = screw.item.length * Unit();
    }

    FastenerStack Run() {
        FindFasteners();
        FindParts();
        nuts_.empty() ? CheckThreadedHole() : CheckNut();
        CheckGaps();
        return std::move(out_);
    }

    /// From where to where a screw of this size may end. It has to be a long one, so that this sees the whole stack.
    Span Wanted() {
        FindFasteners();
        FindParts();
        const double d = out_.diameter;
        if (!nuts_.empty()) {
            return {nuts_.back().span.to + 2.0 * out_.pitch, 1.0e9};
        }
        double reached = 0.0;
        for (std::size_t i = 0; i < held_.size(); ++i) {
            const auto& held = held_[i];
            for (const auto& washer : washers_) {
                reached = washer.span.from < reached + kTouching ? std::max(reached, washer.span.to) : reached;
            }
            if (i > 0 && held.clamped.front().from > reached + kTouching) {
                break; // Behind the air, other parts follow.
            }
            if ((i > 0 || held_.size() == 1) && !held.thread.empty() && !HasNoHole(held)) {
                const double bottom = held.middle.empty() ? 1.0e9 : held.middle.front().from;
                const double from = held.thread.front().from;
                return {from + std::min(d, std::min(held.thread.front().to, bottom) - from), bottom};
            }
            reached = std::max(reached, held.clamped.back().to);
        }
        return reached > 0.0 ? Span{reached + 0.9 * d + 2.0 * out_.pitch, 1.0e9} : Span{}; // A nut will follow.
    }

private:
    [[nodiscard]] double Unit() const { return screw_.family->inch ? kInch : 1.0; }
    [[nodiscard]] double Along(const Vec3& at) const { return Dot(at - screw_.axis.origin, down_); }
    void Note(Kind kind, double value = 0.0, const std::string& part = {}) { out_.notes.push_back({kind, value, part}); }

    struct Ring {
        const Part* part = nullptr;
        Span span{};
    };

    void FindFasteners() {
        const double d = out_.diameter;
        for (const auto& part : parts_) {
            if (!part.family || part.family->group == LibraryGroup::Bolts) {
                continue;
            }
            const Vec3 away = part.axis.origin - screw_.axis.origin;
            if (std::abs(Dot(part.axis.up, down_)) < 0.9999 || Length(away - down_ * Dot(away, down_)) > kOffAxis) {
                continue;
            }
            const auto& box = part.own;
            const double a = Along(part.axis.origin + part.axis.up * box.min.z);
            const double b = Along(part.axis.origin + part.axis.up * box.max.z);
            const Span span{std::min(a, b), std::max(a, b)};
            // Farther away it belongs to another screw on the same axis.
            if (span.from < -kTouching || span.from > out_.length + 3.0 * d) {
                continue;
            }
            (part.family->group == LibraryGroup::Nuts ? nuts_ : washers_).push_back({&part, span});
        }
        const auto first = [](const Ring& x, const Ring& y) { return x.span.from < y.span.from; };
        std::sort(nuts_.begin(), nuts_.end(), first);
        std::sort(washers_.begin(), washers_.end(), first);
        for (const auto& nut : nuts_) {
            out_.nuts.push_back(nut.part->id);
            const auto& values = nut.part->size->values;
            if (std::abs(values.at(0) - d) > 1.0e-3 || std::abs(values.at(1) - out_.pitch) > 1.0e-3) {
                Note(Kind::OtherNut, 0.0, nut.part->id);
            }
        }
        for (const auto& washer : washers_) {
            out_.washers.push_back(washer.part->id);
            if (std::abs(washer.part->size->values.at(0) - d) > 0.06 * d) {
                Note(Kind::OtherWasher, 0.0, washer.part->id);
            }
        }
    }

    [[nodiscard]] double Reach() const {
        return std::max(out_.length, nuts_.empty() ? 0.0 : nuts_.back().span.to) + 3.0 * out_.diameter;
    }

    /// The starts of lines beside the axis, all around it.
    [[nodiscard]] std::vector<Vec3> Around(double radius) const {
        const Vec3 aside = std::abs(down_.x) < 0.7 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        Vec3 u = Cross(down_, aside);
        u = u * (1.0 / Length(u));
        const Vec3 v = Cross(down_, u);
        std::vector<Vec3> out;
        constexpr int kLines = 8;
        for (int i = 0; i < kLines; ++i) {
            const double angle = 2.0 * std::numbers::pi * (i + 0.3) / kLines; // Not along an edge
            out.push_back(screw_.axis.origin + (u * std::cos(angle) + v * std::sin(angle)) * radius);
        }
        return out;
    }

    void FindParts() {
        const double d = out_.diameter;
        const Vec3 end = screw_.axis.origin + down_ * Reach();
        for (const auto& part : parts_) {
            // Screws from the other side and what belongs to them hold nothing together here.
            if (part.family || !IsNear(part.bounds, screw_.axis.origin, end, d)) {
                continue;
            }
            // The standards make clearance holes 1.03 to 1.2 times as wide as the screw, and a head
            // covers at least 1.5 times its width.
            const auto under = assembly::MaterialAlong(part.shape, Around(0.7 * d), down_, Reach());
            const auto thread = assembly::MaterialAlong(part.shape, Around(0.51 * d), down_, Reach());
            const auto middle = assembly::MaterialAlong(part.shape, {screw_.axis.origin}, down_, Reach());
            if (!under || !thread || !middle) {
                continue;
            }
            Held held{&part, Usual(under.value), Usual(thread.value), middle.value.front()};
            if (!held.clamped.empty()) {
                held_.push_back(std::move(held));
            }
        }
        std::sort(held_.begin(), held_.end(),
                  [](const Held& a, const Held& b) { return a.clamped.front().from < b.clamped.front().from; });
    }

    /// True when the part is solid where the screw should be.
    static bool HasNoHole(const Held& held) {
        return !held.middle.empty() && held.middle.front().from < held.clamped.front().from + 1.0e-3;
    }

    void Suggest(double atLeast, double atMost) {
        for (const double usual : screw_.size->lengths) {
            const double length = usual * Unit();
            if (length > atMost + 1.0e-6) {
                return;
            }
            if (length > atLeast - 1.0e-6) {
                if (std::abs(length - out_.length) > 1.0e-6) {
                    out_.betterLength = length;
                    auto item = screw_.item;
                    item.length = usual;
                    out_.betterKey = generators::LibraryKey(item);
                }
                return;
            }
        }
    }

    void CheckNut() {
        const Span first = nuts_.front().span;
        const Span last = nuts_.back().span;
        out_.grip = first.from;
        for (const auto& held : held_) {
            if (held.clamped.front().from > first.from - kTouching) {
                break;
            }
            if (HasNoHole(held)) {
                Note(Kind::NoHole, 0.0, held.part->id);
            }
            out_.held.push_back(held.part->id);
        }
        stackEnd_ = first.from;

        // A cap nut is closed at its end.
        const auto cap = assembly::MaterialAlong(nuts_.back().part->shape, {screw_.axis.origin}, down_, Reach());
        const bool closed = cap && !cap.value.front().empty();
        const double end = closed ? cap.value.front().front().from : last.to;
        out_.engagement = std::max(0.0, std::min(out_.length, closed ? end : first.to) - first.from);
        if (closed) {
            if (out_.length > end + kTouching) {
                Note(Kind::HitsBottom, out_.length - end, nuts_.back().part->id);
            } else if (out_.engagement < std::min(0.8 * out_.diameter, end - first.from) - kTouching) {
                Note(Kind::ShortThread, out_.engagement, nuts_.back().part->id);
            } else {
                return;
            }
            Suggest(first.from + std::min(0.8 * out_.diameter, end - first.from), end);
            return;
        }
        const double out = out_.length - end;
        out_.protrusion = out;
        if (out < -1.0e-3) {
            Note(Kind::TooShortForNut, -out, nuts_.back().part->id);
        } else if (out < out_.pitch - 1.0e-3) {
            Note(Kind::BarelyThroughNut, out, nuts_.back().part->id);
        }
        Suggest(end + 2.0 * out_.pitch, 1.0e9);
        // One thread is enough for a screw that is there already.
        if (out > out_.pitch - 1.0e-3 && out_.betterLength && *out_.betterLength > out_.length) {
            out_.betterLength.reset();
            out_.betterKey.clear();
        }
    }

    void CheckThreadedHole() {
        const Held* holder = nullptr;
        for (const auto& held : held_) {
            // The first part is under the head. It has the thread only when there is no other part.
            if ((&held != &held_.front() || held_.size() == 1) && !held.thread.empty() &&
                (held.thread.front().from < out_.length || !HasNoHole(held))) {
                holder = &held;
                break;
            }
        }
        if (!holder) {
            for (const auto& held : held_) {
                if (held.clamped.front().from < out_.length) {
                    out_.held.push_back(held.part->id);
                    stackEnd_ = std::min(held.clamped.back().to, out_.length);
                    if (HasNoHole(held)) {
                        Note(Kind::NoHole, 0.0, held.part->id);
                    }
                }
            }
            out_.grip = stackEnd_;
            Note(Kind::NothingHolds);
            return;
        }
        for (const auto* held = held_.data(); held != holder; ++held) {
            out_.held.push_back(held->part->id);
            if (HasNoHole(*held)) {
                Note(Kind::NoHole, 0.0, held->part->id);
            }
        }
        out_.threadedPart = holder->part->id;
        const Span thread = holder->thread.front();
        out_.grip = thread.from;
        stackEnd_ = holder->clamped.front().from;
        if (HasNoHole(*holder)) {
            Note(Kind::NoHole, 0.0, holder->part->id);
            out_.engagement = 0.0;
            return;
        }
        // The end of a drilled hole is solid on the axis.
        const double bottom = holder->middle.empty() ? 1.0e9 : holder->middle.front().from;
        const double end = std::min(thread.to, bottom);
        out_.engagement = std::max(0.0, std::min(out_.length, end) - thread.from);
        const double wanted = std::min(out_.diameter, end - thread.from);
        const bool isLong = out_.length > bottom + kTouching;
        const bool isShort = out_.engagement < out_.diameter - kTouching;
        if (isLong) {
            Note(Kind::HitsBottom, out_.length - bottom, holder->part->id);
        }
        if (isShort) {
            Note(Kind::ShortThread, out_.engagement, holder->part->id);
        }
        if (isLong || out_.engagement < wanted - kTouching) {
            Suggest(thread.from + wanted, bottom);
        }
    }

    /// Looks for air between the parts from the head to the nut or the threaded hole.
    void CheckGaps() {
        struct Piece {
            Span span{};
            const Part* part = nullptr;
        };
        std::vector<Piece> pieces;
        for (const auto& washer : washers_) {
            pieces.push_back({washer.span, washer.part});
        }
        for (const auto& held : held_) {
            for (const auto& span : held.clamped) {
                pieces.push_back({span, held.part});
            }
        }
        if (!nuts_.empty()) {
            pieces.push_back({nuts_.front().span, nuts_.front().part});
        }
        std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.span.from < b.span.from; });
        // The head of a countersunk screw fills the space at the start.
        const bool sunk = screw_.own.max.z < 1.0e-3;
        double reached = 0.0;
        const Part* before = sunk ? nullptr : &screw_;
        for (const auto& piece : pieces) {
            if (piece.span.from > stackEnd_ + kTouching) {
                break;
            }
            // A gap within one part, such as a clamp or a U-shape, is meant to be there.
            if (before && before != piece.part && piece.span.from > reached + kTouching) {
                Note(Kind::Gap, piece.span.from - reached, piece.part->id);
            }
            if (piece.span.to > reached) {
                reached = piece.span.to;
                before = piece.part;
            }
        }
    }

    const std::vector<Part>& parts_;
    const Part& screw_;
    Vec3 down_{};
    std::vector<Ring> nuts_{};
    std::vector<Ring> washers_{};
    std::vector<Held> held_{};
    double stackEnd_ = 0.0; // Where the nut or the part with the thread starts
    FastenerStack out_{};
};

} // namespace

std::vector<FastenerStack> AnalyzeFasteners(const ICommandSession& session) {
    const auto features = session.ListFeatures();
    const auto parts = PartsOf(session, features);
    std::vector<FastenerStack> out;
    for (const auto& part : parts) {
        if (HasThreadForNut(part)) {
            out.push_back(Analysis(parts, part).Run());
        }
    }
    return out;
}

std::map<std::string, Fastener> FastenersOf(const ICommandSession& session) {
    std::map<std::string, Fastener> out;
    for (const auto& part : PartsOf(session, session.ListFeatures())) {
        if (part.family) {
            out[part.id] = {part.family->group, part.axis.up};
        }
    }
    return out;
}

std::optional<double> LengthForParts(const ICommandSession& session, const generators::LibraryItem& item, const kernel::Plane3& place) {
    return LengthsForParts(session, item, {&place, 1}).front();
}

std::vector<std::optional<double>> LengthsForParts(const ICommandSession& session, const generators::LibraryItem& item,
                                                   std::span<const kernel::Plane3> places) {
    std::vector<std::optional<double>> out(places.size());
    Part screw;
    const FeatureNode component;
    screw.component = &component;
    screw.item = item;
    screw.family = generators::FindLibraryFamily(item.family);
    if (!screw.family) {
        return out;
    }
    const auto size = std::find_if(screw.family->sizes.begin(), screw.family->sizes.end(), [&](const auto& s) { return s.name == item.size; });
    if (size == screw.family->sizes.end() || size->lengths.empty()) {
        return out;
    }
    screw.size = &*size;
    screw.item.length = size->lengths.back();
    if (!HasThreadForNut(screw)) {
        return out;
    }
    const auto parts = PartsOf(session, session.ListFeatures());
    const double unit = screw.family->inch ? kInch : 1.0;
    for (std::size_t i = 0; i < places.size(); ++i) {
        screw.axis = {places[i].origin, places[i].normal * (1.0 / Length(places[i].normal))};
        const Span wanted = Analysis(parts, screw).Wanted();
        if (wanted.to <= 0.0) {
            continue;
        }
        for (const double length : size->lengths) {
            if (length * unit > wanted.to + 1.0e-6) {
                break;
            }
            out[i] = length;
            if (length * unit > wanted.from - 1.0e-6) {
                break;
            }
        }
    }
    return out;
}

int LeaveOutThreads(assembly::ClearanceReport& report, const ICommandSession& session) {
    std::map<std::pair<std::string, std::string>, double> threads; // The most that they may overlap
    for (const auto& stack : AnalyzeFasteners(session)) {
        // From the outside of the thread to a little inside its core
        const double core = stack.diameter - 1.3 * stack.pitch;
        const double ring = 0.25 * std::numbers::pi * (stack.diameter * stack.diameter - core * core);
        const auto isWrong = [&](const std::string& part) {
            return std::any_of(stack.notes.begin(), stack.notes.end(), [&](const StackNote& note) {
                return note.part == part && (note.kind == Kind::OtherNut || note.kind == Kind::HitsBottom || note.kind == Kind::NoHole);
            });
        };
        if (!stack.threadedPart.empty() && !isWrong(stack.threadedPart)) {
            threads[assembly::PairKey(stack.bodyId, stack.threadedPart)] = ring * stack.engagement;
        }
        for (const auto& nut : stack.nuts) {
            if (!isWrong(nut)) {
                threads[assembly::PairKey(stack.bodyId, nut)] = ring * std::max(stack.engagement, stack.diameter);
            }
        }
    }
    return static_cast<int>(std::erase_if(report.pairs, [&](const assembly::PairCheck& pair) {
        const auto thread = threads.find(assembly::PairKey(pair.a, pair.b));
        return thread != threads.end() && pair.state == assembly::PairState::Overlap && pair.volume > 0.0 && pair.volume < 1.02 * thread->second;
    }));
}

} // namespace spark3d::document
