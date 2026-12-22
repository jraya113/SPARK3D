#include "painter.hpp"

#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/template.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr std::size_t kLargestFile = 50U * 1024U * 1024U;
constexpr std::size_t kMostThings = 20000;

std::string_view Trimmed(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

double NumberIn(std::string_view text) {
    std::istringstream in{std::string(Trimmed(text))};
    in.imbue(std::locale::classic());
    double value = 0.0;
    if (!(in >> value) || !std::isfinite(value) || std::abs(value) > 1.0e9) {
        throw std::runtime_error("a number in it is damaged");
    }
    return value;
}

struct Group {
    int code = 0;
    std::string_view value;
};

/// A DXF file is a list of pairs of a code and a value, each on its own line.
std::vector<Group> GroupsIn(std::string_view text) {
    std::vector<Group> out;
    const auto nextLine = [&]() {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        return line.ends_with('\r') ? line.substr(0, line.size() - 1) : line;
    };
    while (!text.empty()) {
        const auto code = nextLine();
        if (Trimmed(code).empty() && text.empty()) {
            break;
        }
        const int number = static_cast<int>(NumberIn(code));
        out.push_back({number, nextLine()});
    }
    return out;
}

/// An entity or a table entry with its values in the order of the file.
class Entry {
public:
    explicit Entry(std::string_view type)
        : type_(type) {}
    void Take(const Group& group) { groups_.push_back(group); }
    [[nodiscard]] const std::string& Type() const { return type_; }
    [[nodiscard]] const std::vector<Group>& Groups() const { return groups_; }
    [[nodiscard]] std::optional<std::string_view> Find(int code) const {
        const auto it = std::find_if(groups_.begin(), groups_.end(), [&](const Group& g) { return g.code == code; });
        return it == groups_.end() ? std::nullopt : std::optional(it->value);
    }
    [[nodiscard]] double Number(int code, double usual = 0.0) const {
        const auto value = Find(code);
        return value ? NumberIn(*value) : usual;
    }
    [[nodiscard]] int Whole(int code) const { return static_cast<int>(Number(code)); }
    [[nodiscard]] Vec2 Point(int code) const { return {Number(code), Number(code + 10)}; }

private:
    std::string type_;
    std::vector<Group> groups_;
};

void AppendUtf8(std::string& out, unsigned code) {
    if (code < 0x80U) {
        out += static_cast<char>(code);
    } else if (code < 0x800U) {
        out += static_cast<char>(0xC0U | (code >> 6U));
        out += static_cast<char>(0x80U | (code & 0x3FU));
    } else {
        out += static_cast<char>(0xE0U | (code >> 12U));
        out += static_cast<char>(0x80U | ((code >> 6U) & 0x3FU));
        out += static_cast<char>(0x80U | (code & 0x3FU));
    }
}

/// Turns the special codes of a DXF text into characters.
std::string Decoded(std::string_view text, bool isUtf8) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text.substr(i).starts_with("%%") && i + 2 < text.size()) {
            const char kind = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i + 2])));
            const unsigned code = kind == 'c' ? 0xD8U : kind == 'd' ? 0xB0U
                                                    : kind == 'p'   ? 0xB1U
                                                                    : 0U;
            if (code != 0U || kind == 'u' || kind == 'o') { // The last two only draw a line at the text.
                if (code != 0U) {
                    AppendUtf8(out, code);
                }
                i += 2;
                continue;
            }
        }
        if (text.substr(i).starts_with("\\U+") && i + 7 <= text.size()) {
            const std::string hex(text.substr(i + 3, 4));
            if (std::all_of(hex.begin(), hex.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) {
                AppendUtf8(out, static_cast<unsigned>(std::stoul(hex, nullptr, 16)));
                i += 6;
                continue;
            }
        }
        const auto byte = static_cast<unsigned char>(text[i]);
        if (byte < 32U) {
            out += ' ';
        } else if (isUtf8 || byte < 0x80U) {
            out += text[i];
        } else {
            AppendUtf8(out, byte); // Older files have one byte for each letter.
        }
    }
    return out;
}

/// The lines of a text with formatting codes, without the codes.
std::vector<std::string> LinesOf(std::string_view text) {
    std::vector<std::string> lines(1);
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '{' || c == '}') {
            continue;
        }
        if (c != '\\' || i + 1 == text.size()) {
            lines.back() += c;
            continue;
        }
        const char code = text[++i];
        if (code == 'P' || code == 'n') {
            lines.emplace_back();
        } else if (code == '~') {
            lines.back() += ' ';
        } else if (code == '\\' || code == '{' || code == '}') {
            lines.back() += code;
        } else if (code == 'U') { // Decoded later
            lines.back() += "\\U";
        } else if (std::string_view("ACcFfHhQTWp").find(code) != std::string_view::npos) {
            i = std::min(text.find(';', i), text.size() - 1);
        } // The others, such as underlining, have no value.
    }
    return lines;
}

class Reader {
public:
    kernel::Result<ReadTitleBlock> Read(std::string_view text);

private:
    void ReadHeader(const std::vector<Group>& groups);
    void ReadEntity(const Entry& entry);
    void ReadText(const Entry& entry);
    void ReadParagraph(const Entry& entry);
    void AddLine(const Entry& entry, const Vec2& from, const Vec2& to, double bulge = 0.0);
    void AddCurve(const Entry& entry, Curve curve) { out_.block.strokes.push_back({std::move(curve), IsThick(entry)}); }
    void EndPolyline();
    [[nodiscard]] bool IsThick(const Entry& entry) const;
    void Finish();

    ReadTitleBlock out_;
    double unit_ = 1.0; // mm
    bool isUtf8_ = false;
    std::map<std::string, double> weights_; // Of the layers
    struct Corner {
        Vec2 at;
        double bulge;
    };
    std::vector<Corner> corners_; // Of a polyline whose corners are entities of their own
    std::optional<Entry> polyline_;
};

bool Reader::IsThick(const Entry& entry) const {
    constexpr double kThick = 35.0; // Hundredths of a millimetre
    const std::string layer(entry.Find(8).value_or(""));
    const double own = entry.Number(370, -1.0);
    if (own >= 0.0) {
        return own >= kThick;
    }
    if (const auto it = weights_.find(layer); it != weights_.end() && it->second >= 0.0) {
        return it->second >= kThick;
    }
    // Files from SPARK3D have no widths, but their layers have the names of the pens.
    return layer == StyleOf(Pen::Frame).name || layer == StyleOf(Pen::Outline).name;
}

void Reader::AddLine(const Entry& entry, const Vec2& from, const Vec2& to, double bulge) {
    if (Distance(from, to) < 1.0e-9) {
        return;
    }
    if (std::abs(bulge) < 1.0e-9) {
        AddCurve(entry, Line(from, to));
        return;
    }
    // The bulge is the tangent of a quarter of the angle, positive to the left.
    const double angle = 4.0 * std::atan(bulge);
    const Vec2 middle = Middle(from, to);
    const double half = 0.5 * Distance(from, to);
    const double up = half / std::tan(0.5 * angle);
    const Vec2 center = Add(middle, Mul(Left(Unit(Sub(to, from))), up));
    const Vec2 first = Sub(angle > 0.0 ? from : to, center);
    AddCurve(entry, Arc(center, Length(first), std::atan2(first.v, first.u), std::abs(angle)));
}

void Reader::EndPolyline() {
    if (!polyline_) {
        return;
    }
    const std::size_t count = corners_.size();
    const bool isClosed = (polyline_->Whole(70) & 1) != 0;
    for (std::size_t i = 0; i + (isClosed ? 0U : 1U) < count; ++i) {
        AddLine(*polyline_, corners_[i].at, corners_[(i + 1) % count].at, corners_[i].bulge);
    }
    corners_.clear();
    polyline_.reset();
}

void Reader::ReadText(const Entry& entry) {
    OwnTitleBlock::Text text;
    const auto written = entry.Type() == "ATTDEF" ? "<" + std::string(Trimmed(entry.Find(2).value_or(""))) + ">" : std::string(entry.Find(1).value_or(""));
    text.text = Decoded(written, isUtf8_);
    text.height = entry.Number(40, 2.5);
    text.angle = entry.Number(50) * kPi / 180.0;
    const int across = entry.Whole(72);
    const int above = entry.Whole(entry.Type() == "ATTDEF" ? 74 : 73);
    text.align = across == 1 || across == 4 ? Align::Center : across == 2 ? Align::Right
                                                                          : Align::Left;
    const bool usesSecond = (text.align != Align::Left || (across == 0 && above != 0)) && entry.Find(11);
    text.at = entry.Point(usesSecond ? 11 : 10);
    const double lower = across == 4 || above == 2 ? 0.5 : above == 3 ? 1.0
                                                                      : 0.0;
    text.at = Sub(text.at, Mul(Vec2{-std::sin(text.angle), std::cos(text.angle)}, lower * text.height));
    out_.block.texts.push_back(std::move(text));
}

void Reader::ReadParagraph(const Entry& entry) {
    std::string whole;
    for (const auto& group : entry.Groups()) {
        if (group.code == 3 || group.code == 1) {
            whole += group.value;
        }
    }
    OwnTitleBlock::Text text;
    text.height = entry.Number(40, 2.5);
    const Vec2 way = entry.Find(11) ? entry.Point(11) : Vec2{1.0, 0.0};
    text.angle = entry.Find(50) ? entry.Number(50) * kPi / 180.0 : std::atan2(way.v, way.u);
    const int place = std::clamp(entry.Whole(71), 1, 9) - 1; // From the upper left to the lower right
    constexpr std::array kAcross{Align::Left, Align::Center, Align::Right};
    text.align = kAcross[static_cast<std::size_t>(place % 3)];
    const auto lines = LinesOf(whole);
    const double step = text.height * 5.0 / 3.0;
    const double height = text.height + step * static_cast<double>(lines.size() - 1);
    const double top = place / 3 == 0 ? 0.0 : place / 3 == 1 ? 0.5 * height
                                                             : height;
    const Vec2 up{-std::sin(text.angle), std::cos(text.angle)};
    for (std::size_t i = 0; i < lines.size(); ++i) {
        text.text = Decoded(lines[i], isUtf8_);
        text.at = Add(entry.Point(10), Mul(up, top - text.height - step * static_cast<double>(i)));
        out_.block.texts.push_back(text);
    }
}

void Reader::ReadEntity(const Entry& entry) {
    const auto& type = entry.Type();
    if (type == "VERTEX" && polyline_) {
        corners_.push_back({entry.Point(10), entry.Number(42)});
        return;
    }
    EndPolyline(); // Also at SEQEND, and in files that leave it out
    if (type == "LINE") {
        AddLine(entry, entry.Point(10), entry.Point(11));
    } else if (type == "CIRCLE" || type == "ARC") {
        const double radius = entry.Number(40);
        const double start = type == "ARC" ? entry.Number(50) * kPi / 180.0 : 0.0;
        double sweep = type == "ARC" ? entry.Number(51) * kPi / 180.0 - start : 2.0 * kPi;
        sweep = std::fmod(sweep, 2.0 * kPi);
        sweep = sweep <= 0.0 ? sweep + 2.0 * kPi : sweep;
        if (radius > 0.0) {
            AddCurve(entry, Arc(entry.Point(10), radius, start, sweep));
        }
    } else if (type == "POLYLINE") {
        polyline_ = entry;
    } else if (type == "LWPOLYLINE") {
        for (const auto& group : entry.Groups()) {
            if (group.code == 10) {
                corners_.push_back({{NumberIn(group.value), 0.0}, 0.0});
            } else if (group.code == 20 && !corners_.empty()) {
                corners_.back().at.v = NumberIn(group.value);
            } else if (group.code == 42 && !corners_.empty()) {
                corners_.back().bulge = NumberIn(group.value);
            }
        }
        polyline_ = entry;
        EndPolyline();
    } else if (type == "TEXT" || type == "ATTDEF") {
        ReadText(entry);
    } else if (type == "MTEXT") {
        ReadParagraph(entry);
    } else if (type != "SEQEND" && type != "VIEWPORT") {
        ++out_.leftOut;
    }
    if (out_.block.strokes.size() + out_.block.texts.size() > kMostThings) {
        throw std::runtime_error("it holds too much for a title block");
    }
}

void Reader::ReadHeader(const std::vector<Group>& groups) {
    for (std::size_t i = 0; i + 1 < groups.size(); ++i) {
        if (groups[i].code == 0 && groups[i].value == "ENDSEC") {
            return;
        }
        if (groups[i].code != 9) {
            continue;
        }
        const auto& value = groups[i + 1].value;
        if (groups[i].value == "$ACADVER") {
            isUtf8_ = Trimmed(value) >= "AC1021";
        } else if (groups[i].value == "$INSUNITS") {
            const std::map<int, double> units{{1, 25.4}, {2, 304.8}, {5, 10.0}, {6, 1000.0}};
            const auto it = units.find(static_cast<int>(NumberIn(value)));
            unit_ = it == units.end() ? 1.0 : it->second;
        }
    }
}

/// Moves the lower left corner to zero and turns everything into millimetres.
void Reader::Finish() {
    auto& block = out_.block;
    std::erase_if(block.texts, [](const auto& text) { return Trimmed(text.text).empty() || text.height <= 0.0; });
    if (block.strokes.empty()) {
        throw std::runtime_error("it has no lines");
    }
    Vec2 low = block.strokes.front().curve.points.front();
    Vec2 high = low;
    for (const auto& stroke : block.strokes) { // Texts lie between the lines.
        for (const auto& p : stroke.curve.points) {
            low = {std::min(low.u, p.u), std::min(low.v, p.v)};
            high = {std::max(high.u, p.u), std::max(high.v, p.v)};
        }
    }
    const auto place = [&](const Vec2& p) { return Mul(Sub(p, low), unit_); };
    for (auto& stroke : block.strokes) {
        auto& curve = stroke.curve;
        curve.center = place(curve.center);
        curve.radius *= unit_;
        std::transform(curve.points.begin(), curve.points.end(), curve.points.begin(), place);
    }
    for (auto& text : block.texts) {
        text.at = place(text.at);
        text.height *= unit_;
    }
    block.width = (high.u - low.u) * unit_;
    block.height = (high.v - low.v) * unit_;
    if (block.width < 1.0 || block.height < 1.0) {
        throw std::runtime_error("it is too small for a title block");
    }
}

kernel::Result<ReadTitleBlock> Reader::Read(std::string_view text) {
    using Out = kernel::Result<ReadTitleBlock>;
    try {
        const auto groups = GroupsIn(text);
        ReadHeader(groups);
        std::string section;
        std::optional<Entry> entry;
        const auto finishEntry = [&]() {
            if (!entry) {
                return;
            }
            if (section == "ENTITIES") {
                ReadEntity(*entry);
            } else if (section == "TABLES" && entry->Type() == "LAYER" && entry->Find(2)) {
                weights_[std::string(*entry->Find(2))] = entry->Number(370, -1.0);
            }
            entry.reset();
        };
        for (std::size_t i = 0; i < groups.size(); ++i) {
            if (groups[i].code != 0) {
                if (entry) {
                    entry->Take(groups[i]);
                }
                continue;
            }
            finishEntry();
            const auto type = Trimmed(groups[i].value);
            if (type == "SECTION" && i + 1 < groups.size()) {
                section = Trimmed(groups[i + 1].value);
            } else if (type == "ENDSEC") {
                EndPolyline();
                section.clear();
            } else if (section == "ENTITIES" || section == "TABLES") {
                entry.emplace(type);
            }
        }
        finishEntry();
        EndPolyline();
        Finish();
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("This DXF file can't be a title block: ") + ex.what());
    }
    return Out::Success(std::move(out_));
}

} // namespace

kernel::Result<ReadTitleBlock> ReadTitleBlockDxf(const std::filesystem::path& path) {
    using Out = kernel::Result<ReadTitleBlock>;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return Out::Failure("The DXF file could not be opened");
    }
    std::error_code error;
    if (const auto size = std::filesystem::file_size(path, error); error || size > kLargestFile) {
        return Out::Failure("The DXF file is too large for a title block");
    }
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (text.starts_with("AutoCAD Binary DXF")) {
        return Out::Failure("This is a binary DXF file. Save it as an ASCII DXF file first");
    }
    return Reader().Read(text);
}

kernel::Result<bool> WriteTitleBlockDxf(const OwnTitleBlock* block, const std::filesystem::path& path) {
    return ExportDxf(PlainTitleBlock(block), path);
}

} // namespace spark3d::drawing
