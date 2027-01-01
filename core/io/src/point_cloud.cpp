#include "spark3d/io/point_cloud.hpp"

#include "text_parsing.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace spark3d::io {

namespace {

using kernel::Vec3;
using Out = kernel::Result<PointCloud>;
using Color = std::array<std::uint8_t, 3>;

constexpr std::size_t kLongestLine = 4096;
constexpr std::uint64_t kAskAfter = 65536; // Points

/// Takes one point after the other, and keeps no more than wanted, evenly spread.
class Collector {
public:
    Collector(const PointCloudOptions& options, const std::function<bool(double)>& goesOn)
        : unit_(options.unit), most_(std::max<std::size_t>(2, options.mostPoints)), goesOn_(goesOn) {}

    /// False when the reading has to stop.
    bool Add(const Vec3& p, const std::optional<Color>& color, double share) {
        const auto index = cloud_.pointsInFile++;
        if (goesOn_ && index % kAskAfter == 0 && !goesOn_(std::clamp(share, 0.0, 1.0))) {
            wasStopped_ = true;
            return false;
        }
        const Vec3 at{p.x * unit_, p.y * unit_, p.z * unit_};
        if (index % every_ != 0 || !std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z)) {
            return true;
        }
        if (cloud_.points.empty()) {
            cloud_.origin = {std::round(at.x), std::round(at.y), std::round(at.z)};
            hasColors_ = color.has_value();
        }
        if (cloud_.points.size() == most_) { // Every second one goes, and from now on half as many come.
            Halve(cloud_.points);
            Halve(cloud_.colors);
            every_ *= 2;
            if (index % every_ != 0) {
                return true;
            }
        }
        cloud_.points.push_back({static_cast<float>(at.x - cloud_.origin.x), static_cast<float>(at.y - cloud_.origin.y),
                                 static_cast<float>(at.z - cloud_.origin.z)});
        if (hasColors_) {
            cloud_.colors.push_back(color.value_or(Color{}));
        }
        return true;
    }

    [[nodiscard]] bool WasStopped() const { return wasStopped_; }

    Out Finish(const std::string& damage = {}) {
        if (wasStopped_) {
            return Out::Failure("The reading was stopped");
        }
        if (!damage.empty()) {
            return Out::Failure(damage);
        }
        if (cloud_.points.empty()) {
            return Out::Failure("The file has no points");
        }
        constexpr float kFar = std::numeric_limits<float>::max();
        std::array<float, 3> low{kFar, kFar, kFar};
        std::array<float, 3> high{-kFar, -kFar, -kFar};
        for (const auto& p : cloud_.points) {
            for (std::size_t i = 0; i < 3; ++i) {
                low[i] = std::min(low[i], p[i]);
                high[i] = std::max(high[i], p[i]);
            }
        }
        const auto& o = cloud_.origin;
        cloud_.bounds = {{o.x + low[0], o.y + low[1], o.z + low[2]}, {o.x + high[0], o.y + high[1], o.z + high[2]}};
        return Out::Success(std::move(cloud_));
    }

private:
    template <class Item>
    static void Halve(std::vector<Item>& items) {
        for (std::size_t i = 0; 2 * i < items.size(); ++i) {
            items[i] = items[2 * i];
        }
        items.resize((items.size() + 1) / 2);
    }

    PointCloud cloud_;
    double unit_;
    std::size_t most_;
    std::uint64_t every_ = 1;
    bool hasColors_ = false;
    bool wasStopped_ = false;
    const std::function<bool(double)>& goesOn_;
};

std::uint8_t ToByte(double value) {
    return static_cast<std::uint8_t>(std::clamp(std::isfinite(value) ? value : 0.0, 0.0, 255.0));
}

/// The numbers of a line, apart from each other by blanks, commas or semicolons. Nothing for a line with
/// something else in it.
std::optional<std::vector<double>> NumbersOf(std::string_view line) {
    std::vector<double> out;
    const auto parts = [](char c) { return c == ' ' || c == '\t' || c == ',' || c == ';' || c == '\r'; };
    std::size_t at = 0;
    while (at < line.size()) {
        if (parts(line[at])) {
            ++at;
            continue;
        }
        const auto end = static_cast<std::size_t>(std::find_if(line.begin() + static_cast<std::ptrdiff_t>(at), line.end(), parts) - line.begin());
        const auto value = detail::ParseDouble(line.substr(at, end - at));
        if (!value || out.size() == 32) {
            return std::nullopt;
        }
        out.push_back(*value);
        at = end;
    }
    return out;
}

/// The next line, or nothing at the end. Sets `damage` for one that is far too long to be text.
bool NextLine(std::istream& in, std::string& line, std::string& damage) {
    line.clear();
    std::array<char, kLongestLine> buffer{};
    in.getline(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    if (in.fail() && !in.eof()) {
        damage = "The file is not a list of points";
        return false;
    }
    if (in.eof() && in.gcount() == 0) {
        return false;
    }
    line = buffer.data();
    return true;
}

/// Which of the numbers of a line is what
struct Columns {
    int color = -1;
};

Columns ColumnsOf(const std::vector<double>& numbers) {
    const auto isColor = [&](std::size_t from) {
        for (std::size_t i = from; i < from + 3; ++i) {
            if (numbers[i] < 0.0 || numbers[i] > 255.0 || numbers[i] != std::floor(numbers[i])) {
                return false; // More likely a normal
            }
        }
        return true;
    };
    if (numbers.size() >= 7 && isColor(4)) {
        return {4}; // After the brightness
    }
    if (numbers.size() >= 6 && isColor(3)) {
        return {3};
    }
    return {};
}

std::optional<Color> ColorIn(const std::vector<double>& numbers, const Columns& columns) {
    const auto at = static_cast<std::size_t>(columns.color);
    return columns.color < 0 || numbers.size() < at + 3 ? std::nullopt
                                                        : std::optional(Color{ToByte(numbers[at]), ToByte(numbers[at + 1]), ToByte(numbers[at + 2])});
}

Out ReadText(std::istream& in, double size, Collector& points) {
    std::string line;
    std::string damage;
    std::optional<Columns> columns;
    int others = 0;
    double read = 0.0;
    while (NextLine(in, line, damage)) {
        read += static_cast<double>(line.size()) + 1.0;
        const auto numbers = NumbersOf(line);
        if (!numbers || numbers->size() < 3) {
            // A title, a remark or the number of points
            if (++others > 1000 && !columns) {
                return Out::Failure("The file is not a list of points");
            }
            continue;
        }
        columns = columns ? columns : ColumnsOf(*numbers);
        if (!points.Add({(*numbers)[0], (*numbers)[1], (*numbers)[2]}, ColorIn(*numbers, *columns), read / size)) {
            break;
        }
    }
    return points.Finish(damage);
}

/// One or more scans, each with the place of the scanner in front.
Out ReadPtx(std::istream& in, double size, Collector& points) {
    std::string line;
    std::string damage;
    double read = 0.0;
    const auto next = [&](std::size_t count) -> std::optional<std::vector<double>> {
        if (!NextLine(in, line, damage)) {
            return std::nullopt;
        }
        read += static_cast<double>(line.size()) + 1.0;
        auto numbers = NumbersOf(line);
        return numbers && numbers->size() >= count ? numbers : std::nullopt;
    };
    while (const auto columns = next(1)) {
        const auto rows = next(1);
        std::array<std::vector<double>, 8> header; // The scanner and its axes, and then the same as a matrix
        bool isComplete = rows.has_value();
        for (std::size_t i = 0; i < header.size() && isComplete; ++i) {
            const auto numbers = next(i < 4 ? 3 : 4);
            isComplete = numbers.has_value();
            header[i] = numbers.value_or(std::vector<double>{});
        }
        if (!isComplete || columns->front() < 0.0 || rows->front() < 0.0 || columns->front() * rows->front() > 1.0e12) {
            return points.Finish(damage.empty() ? "The file is damaged" : damage);
        }
        const auto count = static_cast<std::uint64_t>(columns->front() * rows->front());
        std::optional<Columns> which;
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto p = next(3);
            if (!p) {
                return points.Finish(damage.empty() ? "The file ends too early" : damage);
            }
            if ((*p)[0] == 0.0 && (*p)[1] == 0.0 && (*p)[2] == 0.0) {
                continue; // Nothing came back from there.
            }
            which = which ? which : p->size() >= 7 ? Columns{4} : Columns{};
            const auto sum = [&](std::size_t c) { return (*p)[0] * header[4][c] + (*p)[1] * header[5][c] + (*p)[2] * header[6][c] + header[7][c]; };
            if (!points.Add({sum(0), sum(1), sum(2)}, ColorIn(*p, *which), read / size)) {
                return points.Finish();
            }
        }
    }
    return points.Finish(damage);
}

template <class Number>
Number Load(const char* from, bool isBig) {
    std::array<char, sizeof(Number)> bytes{};
    std::memcpy(bytes.data(), from, bytes.size());
    if (isBig != (std::endian::native == std::endian::big)) {
        std::reverse(bytes.begin(), bytes.end());
    }
    return std::bit_cast<Number>(bytes);
}

struct Property {
    char kind = 'f'; // i or u for whole numbers
    std::size_t size = 4;
    std::string name;

    [[nodiscard]] double Read(const char* from, bool isBig) const {
        switch (size) {
        case 1: return kind == 'i' ? static_cast<double>(Load<std::int8_t>(from, isBig)) : static_cast<double>(Load<std::uint8_t>(from, isBig));
        case 2: return kind == 'i' ? static_cast<double>(Load<std::int16_t>(from, isBig)) : static_cast<double>(Load<std::uint16_t>(from, isBig));
        case 8: return Load<double>(from, isBig);
        default: break;
        }
        return kind == 'f'   ? static_cast<double>(Load<float>(from, isBig))
               : kind == 'i' ? static_cast<double>(Load<std::int32_t>(from, isBig))
                             : static_cast<double>(Load<std::uint32_t>(from, isBig));
    }
};

std::optional<Property> PropertyOf(const std::string& type, const std::string& name) {
    static const std::vector<std::pair<std::string_view, Property>> kTypes{
        {"char", {'i', 1, {}}}, {"int8", {'i', 1, {}}}, {"uchar", {'u', 1, {}}}, {"uint8", {'u', 1, {}}},
        {"short", {'i', 2, {}}}, {"int16", {'i', 2, {}}}, {"ushort", {'u', 2, {}}}, {"uint16", {'u', 2, {}}},
        {"int", {'i', 4, {}}}, {"int32", {'i', 4, {}}}, {"uint", {'u', 4, {}}}, {"uint32", {'u', 4, {}}},
        {"float", {'f', 4, {}}}, {"float32", {'f', 4, {}}}, {"double", {'f', 8, {}}}, {"float64", {'f', 8, {}}}};
    const auto found = std::find_if(kTypes.begin(), kTypes.end(), [&](const auto& known) { return known.first == type; });
    if (found == kTypes.end()) {
        return std::nullopt;
    }
    Property out = found->second;
    out.name = name;
    return out;
}

std::string ReadHeader(std::istream& in, std::string& line, std::string& damage, std::string& format, bool& inPoints,
                       std::uint64_t& count, std::vector<Property>& properties, bool& isFirst) {
    for (int i = 0;; ++i) {
        if (i > 1000 || !NextLine(in, line, damage)) {
            return "The file is damaged";
        }
        std::vector<std::string> words;
        for (std::size_t at = 0; at < line.size();) {
            const auto end = std::min(line.find_first_of(" \t\r", at), line.size());
            if (end > at) {
                words.push_back(line.substr(at, end - at));
            }
            at = end + 1;
        }
        if (words.empty()) {
            continue;
        }
        if (words[0] == "end_header") {
            break;
        }
        if (words[0] == "format" && words.size() > 1) {
            format = words[1];
        } else if (words[0] == "element" && words.size() > 2) {
            inPoints = words[1] == "vertex";
            if (inPoints) {
                const auto number = detail::ParseDouble(words[2]);
                if (!number || *number < 0.0 || *number > 1.0e12) {
                    return "The file is damaged";
                }
                count = static_cast<std::uint64_t>(*number);
            } else if (properties.empty()) {
                isFirst = false;
            }
        } else if (words[0] == "property" && inPoints && words.size() > 2) {
            const auto property = PropertyOf(words[1], words[2]);
            if (!property) {
                return "The points of this PLY file cannot be read";
            }
            properties.push_back(*property);
        }
    }
    return {};
}

Out ReadPly(std::istream& in, Collector& points) {
    std::string line;
    std::string damage;
    std::string format;
    std::vector<Property> properties;
    std::uint64_t count = 0;
    bool inPoints = false;
    bool isFirst = true; // No other element came before the points.
    if (!NextLine(in, line, damage) || !line.starts_with("ply")) {
        return Out::Failure("The file is not a PLY file");
    }
    if (const std::string problem = ReadHeader(in, line, damage, format, inPoints, count, properties, isFirst); !problem.empty()) {
        return Out::Failure(problem);
    }
    const auto find = [&](std::initializer_list<std::string_view> names) {
        for (std::size_t i = 0; i < properties.size(); ++i) {
            if (std::find(names.begin(), names.end(), properties[i].name) != names.end()) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    const std::array<int, 6> places{find({"x"}), find({"y"}), find({"z"}), find({"red", "r", "diffuse_red"}),
                                    find({"green", "g", "diffuse_green"}), find({"blue", "b", "diffuse_blue"})};
    if (!isFirst || places[0] < 0 || places[1] < 0 || places[2] < 0) {
        return Out::Failure("The points of this PLY file cannot be read");
    }
    const bool hasColor = places[3] >= 0 && places[4] >= 0 && places[5] >= 0;
    std::vector<double> values(properties.size());
    const auto add = [&](std::uint64_t i) {
        const auto at = [&](std::size_t which) { return values[static_cast<std::size_t>(places[which])]; };
        std::optional<Color> color;
        if (hasColor) {
            const auto& type = properties[static_cast<std::size_t>(places[3])];
            const double scale = type.kind == 'f' ? 255.0 : type.size == 2 ? 1.0 / 257.0 : 1.0;
            color = Color{ToByte(scale * at(3)), ToByte(scale * at(4)), ToByte(scale * at(5))};
        }
        return points.Add({at(0), at(1), at(2)}, color, static_cast<double>(i) / static_cast<double>(count));
    };
    if (format == "ascii") {
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto numbers = NextLine(in, line, damage) ? NumbersOf(line) : std::nullopt;
            if (!numbers || numbers->size() < values.size()) {
                return points.Finish(damage.empty() ? "The file ends too early" : damage);
            }
            std::copy_n(numbers->begin(), values.size(), values.begin());
            if (!add(i)) {
                break;
            }
        }
        return points.Finish();
    }
    const bool isBig = format == "binary_big_endian";
    if (!isBig && format != "binary_little_endian") {
        return Out::Failure("The points of this PLY file cannot be read");
    }
    std::size_t length = 0;
    for (const auto& property : properties) {
        length += property.size;
    }
    std::vector<char> record(length);
    for (std::uint64_t i = 0; i < count; ++i) {
        if (!in.read(record.data(), static_cast<std::streamsize>(length))) {
            return points.Finish("The file ends too early");
        }
        std::size_t at = 0;
        for (std::size_t k = 0; k < properties.size(); ++k) {
            values[k] = properties[k].Read(record.data() + at, isBig);
            at += properties[k].size;
        }
        if (!add(i)) {
            break;
        }
    }
    return points.Finish();
}

Out ReadLas(std::istream& in, Collector& points) {
    std::array<char, 375> header{};
    in.read(header.data(), static_cast<std::streamsize>(header.size()));
    if (in.gcount() < 227 || std::string_view(header.data(), 4) != "LASF") {
        return Out::Failure("The file is not a LAS file");
    }
    in.clear();
    const auto start = Load<std::uint32_t>(header.data() + 96, false);
    const auto format = Load<std::uint8_t>(header.data() + 104, false);
    const auto length = Load<std::uint16_t>(header.data() + 105, false);
    std::uint64_t count = Load<std::uint32_t>(header.data() + 107, false);
    if (Load<std::uint8_t>(header.data() + 25, false) >= 4 && Load<std::uint16_t>(header.data() + 94, false) >= 375) {
        count = std::max(count, Load<std::uint64_t>(header.data() + 247, false));
    }
    if ((format & 0xC0U) != 0) {
        return Out::Failure("The points are compressed (LAZ). Save the file as LAS first");
    }
    constexpr std::array<std::size_t, 11> kLengths{20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67};
    constexpr std::array<std::size_t, 11> kColors{0, 0, 20, 28, 0, 28, 0, 30, 30, 0, 30};
    if (format >= kLengths.size() || length < kLengths[format]) {
        return Out::Failure("The points of this LAS file cannot be read");
    }
    const auto number = [&](std::size_t at) { return Load<double>(header.data() + at, false); };
    const Vec3 scale{number(131), number(139), number(147)};
    const Vec3 offset{number(155), number(163), number(171)};
    const std::size_t color = kColors[format];
    std::vector<char> record(length);
    const auto channel = [&](std::size_t i) { return Load<std::uint16_t>(record.data() + color + 2 * i, false); };
    // Colors have 16 bits, but many programs write only 8 of them.
    bool isWide = false;
    in.seekg(static_cast<std::streamoff>(start));
    for (std::uint64_t i = 0; color > 0 && i < std::min<std::uint64_t>(count, 20000) && in.read(record.data(), length); ++i) {
        isWide = isWide || channel(0) > 255 || channel(1) > 255 || channel(2) > 255;
    }
    in.clear();
    in.seekg(static_cast<std::streamoff>(start));
    for (std::uint64_t i = 0; i < count; ++i) {
        if (!in.read(record.data(), length)) {
            return points.Finish("The file ends too early");
        }
        const Vec3 at{Load<std::int32_t>(record.data(), false) * scale.x + offset.x, Load<std::int32_t>(record.data() + 4, false) * scale.y + offset.y,
                      Load<std::int32_t>(record.data() + 8, false) * scale.z + offset.z};
        std::optional<Color> its;
        if (color > 0) {
            const auto byte = [&](std::size_t k) { return static_cast<std::uint8_t>(isWide ? channel(k) >> 8U : std::min<unsigned>(channel(k), 255U)); };
            its = Color{byte(0), byte(1), byte(2)};
        }
        if (!points.Add(at, its, static_cast<double>(i) / static_cast<double>(count))) {
            break;
        }
    }
    return points.Finish();
}

} // namespace

const std::vector<std::string>& PointCloudEndings() {
    static const std::vector<std::string> kEndings{".xyz", ".txt", ".csv", ".asc", ".pts", ".ptx", ".ply", ".las"};
    return kEndings;
}

kernel::Result<PointCloud> ReadPointCloud(const std::filesystem::path& path, const PointCloudOptions& options,
                                          const std::function<bool(double)>& goesOn) {
    if (!(options.unit > 0.0) || !std::isfinite(options.unit)) {
        return Out::Failure("The unit of the points is not known");
    }
    std::ifstream in(path, std::ios::binary);
    std::error_code failed;
    const auto size = static_cast<double>(std::filesystem::file_size(path, failed));
    if (!in || failed) {
        return Out::Failure("The file cannot be read");
    }
    const auto text = path.extension().u8string();
    std::string ending(text.begin(), text.end());
    std::transform(ending.begin(), ending.end(), ending.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    Collector points(options, goesOn);
    const double whole = std::max(1.0, size);
    if (ending == ".ply") {
        return ReadPly(in, points);
    }
    if (ending == ".las") {
        return ReadLas(in, points);
    }
    if (ending == ".laz") {
        return Out::Failure("The points are compressed (LAZ). Save the file as LAS first");
    }
    return ending == ".ptx" ? ReadPtx(in, whole, points) : ReadText(in, whole, points);
}

} // namespace spark3d::io
