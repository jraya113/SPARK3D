#include "pdf_parts.hpp"
#include "text_parsing.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <istream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// The objects and streams inside a PDF file.
namespace spark3d::io::pdf {

namespace {

constexpr std::size_t kLargestFile = 512U << 20U;
constexpr std::size_t kLargestStream = 128U << 20U; // After unpacking
constexpr std::size_t kMostUnpacked = 512U << 20U;  // Of the whole file
constexpr int kDeepest = 32; // Of lists in lists, of groups of pages, and of drawings in drawings
const Value kNothing{};

bool IsBreak(char c) {
    return IsBlank(c) || c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

int HexOf(char c) {
    return IsDigit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                              : c >= 'A' && c <= 'F'   ? c - 'A' + 10
                                                       : -1;
}

std::optional<std::string> Inflated(std::string_view packed) {
    z_stream stream{};
    if (inflateInit(&stream) != Z_OK) {
        return std::nullopt;
    }
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(packed.data())); // zlib only reads it.
    stream.avail_in = static_cast<uInt>(packed.size());
    std::string out;
    std::array<char, 65536> piece{};
    int state = Z_OK;
    while (state == Z_OK && out.size() <= kLargestStream) {
        stream.next_out = reinterpret_cast<Bytef*>(piece.data());
        stream.avail_out = static_cast<uInt>(piece.size());
        state = inflate(&stream, Z_NO_FLUSH);
        out.append(piece.data(), piece.size() - stream.avail_out);
    }
    inflateEnd(&stream);
    // Some programs leave out the end, and what came before it is still good.
    return out.size() > kLargestStream || (state != Z_STREAM_END && out.empty()) ? std::nullopt : std::optional(std::move(out));
}

std::string FromHex(std::string_view text) {
    std::string out;
    int high = -1;
    for (const char c : text) {
        if (c == '>') {
            break;
        }
        if (const int digit = HexOf(c); digit >= 0) {
            if (high < 0) {
                high = digit;
            } else {
                out += static_cast<char>(16 * high + digit);
                high = -1;
            }
        }
    }
    return out;
}

std::string FromAscii85(std::string_view text) {
    std::string out;
    std::array<std::uint32_t, 5> group{};
    std::size_t count = 0;
    const auto flush = [&](std::size_t bytes) {
        std::uint32_t all = 0;
        for (const auto digit : group) {
            all = all * 85U + digit;
        }
        for (std::size_t i = 0; i < bytes; ++i) {
            out += static_cast<char>((all >> (24U - 8U * i)) & 0xFFU);
        }
        count = 0;
    };
    for (const char c : text) {
        if (c == '~') {
            break;
        }
        if (c == 'z' && count == 0) {
            out.append(4, '\0');
        } else if (c >= '!' && c <= 'u') {
            group[count++] = static_cast<std::uint32_t>(c - '!');
            if (count == 5) {
                flush(4);
            }
        }
    }
    if (count > 1) {
        const auto bytes = count - 1;
        std::fill(group.begin() + static_cast<std::ptrdiff_t>(count), group.end(), 84U);
        flush(bytes);
    }
    return out;
}

} // namespace

void Scanner::SkipBlanks() {
    while (at_ < text_.size()) {
        if (text_[at_] == '%') {
            at_ = std::min(text_.find_first_of("\r\n", at_), text_.size());
        } else if (IsBlank(text_[at_])) {
            ++at_;
        } else {
            return;
        }
    }
}

bool Scanner::AtEnd() {
    SkipBlanks();
    return at_ >= text_.size();
}

Value Scanner::Next(bool references, int depth) {
    SkipBlanks();
    Value out;
    if (at_ >= text_.size() || depth > kDeepest) {
        at_ = text_.size();
        return out;
    }
    const char c = text_[at_];
    if (c == '/') {
        ++at_;
        out.kind = Kind::Name;
        out.text = NameHere();
    } else if (c == '(') {
        out.kind = Kind::Text;
        out.text = TextHere();
    } else if (text_.substr(at_, 2) == "<<") {
        at_ += 2;
        out.kind = Kind::Dictionary;
        while (!AtEnd()) {
            if (text_.substr(at_, 2) == ">>") {
                at_ += 2;
                break;
            }
            const Value key = Next(references, depth + 1);
            if (!key.Is(Kind::Name)) {
                continue; // Damaged, so look for the next name
            }
            out.entries.insert_or_assign(key.text, Next(references, depth + 1));
        }
    } else if (c == '<') {
        ++at_;
        out.kind = Kind::Text;
        int high = -1;
        for (; at_ < text_.size() && text_[at_] != '>'; ++at_) {
            if (const int digit = HexOf(text_[at_]); digit >= 0) {
                if (high < 0) {
                    high = digit;
                } else {
                    out.text += static_cast<char>(16 * high + digit);
                    high = -1;
                }
            }
        }
        MoveTo(at_ + 1); // The end can be missing.
    } else if (c == '[') {
        ++at_;
        out.kind = Kind::List;
        while (!AtEnd()) {
            if (text_[at_] == ']') {
                ++at_;
                break;
            }
            out.list.push_back(Next(references, depth + 1));
        }
    } else if (IsBreak(c)) {
        ++at_; // A bracket that belongs to nothing
        out.kind = Kind::Word;
    } else {
        const auto start = at_;
        while (at_ < text_.size() && !IsBreak(text_[at_])) {
            ++at_;
        }
        const auto word = text_.substr(start, at_ - start);
        if (const auto number = NumberOf(word)) {
            out.kind = Kind::Number;
            out.number = *number;
            if (references && IsDigit(word[0])) {
                TryReference(out);
            }
        } else {
            out.kind = Kind::Word;
            out.text = word;
        }
    }
    return out;
}

std::optional<double> Scanner::NumberOf(std::string_view word) {
    if (word.empty() || (!IsDigit(word[0]) && word[0] != '.' && word[0] != '-' && word[0] != '+')) {
        return std::nullopt;
    }
    std::string plain(word); // Numbers such as ".5" and "5." are allowed here.
    if (plain[0] == '+') {
        plain.erase(0, 1);
    }
    if (const auto dot = plain.find('.'); dot != std::string::npos) {
        if (dot + 1 == plain.size()) {
            plain.pop_back();
        } else if (dot == 0 || !IsDigit(plain[dot - 1])) {
            plain.insert(dot, 1, '0');
        }
    }
    return detail::ParseDouble(plain);
}

void Scanner::TryReference(Value& number) {
    const auto back = at_;
    std::size_t at = at_;
    while (at < text_.size() && IsBlank(text_[at])) {
        ++at;
    }
    const auto digits = at;
    while (at < text_.size() && IsDigit(text_[at])) {
        ++at;
    }
    const auto end = at;
    while (at < text_.size() && IsBlank(text_[at])) {
        ++at;
    }
    if (end > digits && at > end && at < text_.size() && text_[at] == 'R' && (at + 1 == text_.size() || IsBreak(text_[at + 1]))) {
        number.kind = Kind::Reference;
        at_ = at + 1;
    } else {
        at_ = back;
    }
}

std::string Scanner::NameHere() {
    std::string out;
    for (; at_ < text_.size() && !IsBreak(text_[at_]); ++at_) {
        if (text_[at_] == '#' && at_ + 2 < text_.size() && HexOf(text_[at_ + 1]) >= 0 && HexOf(text_[at_ + 2]) >= 0) {
            out += static_cast<char>(16 * HexOf(text_[at_ + 1]) + HexOf(text_[at_ + 2]));
            at_ += 2;
        } else {
            out += text_[at_];
        }
    }
    return out;
}

std::string Scanner::TextHere() {
    std::string out;
    int open = 0;
    for (; at_ < text_.size(); ++at_) {
        const char c = text_[at_];
        if (c == '\\' && at_ + 1 < text_.size()) {
            out += text_[++at_]; // Good enough for names of layers
            continue;
        }
        open += c == '(' ? 1 : c == ')' ? -1
                                        : 0;
        if (open == 0) {
            ++at_;
            break;
        }
        if (c != '(' || open > 1) {
            out += c;
        }
    }
    return out;
}

std::string File::Read(std::string text) {
    text_ = std::move(text);
    if (text_.substr(0, 1024).find("%PDF-") == std::string::npos) {
        return "The file is not a PDF file";
    }
    FindObjects();
    if (isProtected_) {
        return "The PDF file is protected with a password";
    }
    UnpackObjects();
    CollectPages();
    return pages_.empty() ? "The PDF file has no pages that can be read" : std::string();
}

const Value& File::Meaning(const Value& value) const {
    const Value* out = &value;
    for (int i = 0; out->Is(Kind::Reference); ++i) {
        const auto found = ObjectAt(out->number);
        if (found == objects_.end() || i > kDeepest) {
            return kNothing;
        }
        out = &found->second.value;
    }
    return *out;
}

const Value& File::Entry(const Value& of, std::string_view name) const {
    const Value& dictionary = Meaning(of);
    const auto found = dictionary.entries.find(name);
    return found == dictionary.entries.end() ? kNothing : Meaning(found->second);
}

std::optional<std::string> File::Stream(const Value& reference) {
    if (!reference.Is(Kind::Reference)) {
        return std::nullopt;
    }
    const auto found = ObjectAt(reference.number);
    return found == objects_.end() ? std::nullopt : Unpacked(found->second);
}

void File::FindObjects() {
    const std::string_view all(text_);
    std::size_t at = 0;
    while ((at = all.find("obj", at)) != std::string_view::npos) {
        const auto number = NumberBefore(at);
        at += 3;
        if (!number) {
            continue;
        }
        Scanner scanner(all, at);
        Object object;
        object.value = scanner.Next(true);
        scanner.SkipBlanks();
        at = std::max(at, scanner.At());
        if (object.value.Is(Kind::Dictionary) && all.substr(at, 6) == "stream") {
            at += 6;
            at += all.substr(at, 2) == "\r\n" ? 2 : all.substr(at, 1) == "\n" || all.substr(at, 1) == "\r" ? 1
                                                                                                           : 0;
            const auto length = object.value.entries.find("Length");
            auto end = std::string_view::npos;
            if (length != object.value.entries.end() && length->second.Is(Kind::Number) && length->second.number >= 0.0 &&
                length->second.number < static_cast<double>(all.size() - at)) {
                const auto told = at + static_cast<std::size_t>(length->second.number);
                if (const auto word = all.find("endstream", told); word != std::string_view::npos && word - told < 4) {
                    end = told;
                }
            }
            end = end == std::string_view::npos ? std::min(all.find("endstream", at), all.size()) : end;
            object.packed = all.substr(at, end - at);
            object.hasStream = true;
            at = end;
        }
        isProtected_ = isProtected_ || object.value.entries.contains("Encrypt");
        objects_.insert_or_assign(*number, std::move(object)); // The last one counts.
    }
    for (std::size_t trailer = 0; (trailer = all.find("trailer", trailer)) != std::string_view::npos;) {
        Scanner scanner(all, trailer + 7);
        const auto value = scanner.Next(true);
        isProtected_ = isProtected_ || value.entries.contains("Encrypt");
        if (const auto root = value.entries.find("Root"); root != value.entries.end()) {
            root_ = root->second;
        }
        trailer = std::max(trailer + 7, scanner.At());
    }
}

std::optional<int> File::NumberBefore(std::size_t at) const {
    const auto digitsBefore = [&](std::size_t& end) {
        while (end > 0 && IsBlank(text_[end - 1])) {
            --end;
        }
        auto start = end;
        while (start > 0 && IsDigit(text_[start - 1])) {
            --start;
        }
        const auto digits = std::string_view(text_).substr(start, end - start);
        end = start;
        return detail::ParseInt<int>(digits);
    };
    if (!digitsBefore(at)) {
        return std::nullopt;
    }
    return digitsBefore(at);
}

std::optional<std::string> File::Unpacked(const Object& object) {
    if (!object.hasStream) {
        return std::nullopt;
    }
    std::string out(object.packed);
    const Value& filter = Entry(object.value, "Filter");
    std::vector<std::string> names;
    if (filter.Is(Kind::Name)) {
        names.push_back(filter.text);
    }
    for (const auto& each : filter.list) {
        names.push_back(Meaning(each).text);
    }
    for (const auto& name : names) {
        if (name == "FlateDecode" || name == "Fl") {
            auto bytes = Inflated(out);
            if (!bytes) {
                return std::nullopt;
            }
            out = std::move(*bytes);
        } else if (name == "ASCIIHexDecode" || name == "AHx") {
            out = FromHex(out);
        } else if (name == "ASCII85Decode" || name == "A85") {
            out = FromAscii85(out);
        } else {
            return std::nullopt;
        }
    }
    const Value& how = Entry(object.value, "DecodeParms");
    if (Entry(how.list.empty() ? how : how.list.back(), "Predictor").number > 1.0) {
        return std::nullopt; // Only pictures and tables have this.
    }
    unpacked_ += out.size();
    return unpacked_ > kMostUnpacked ? std::nullopt : std::optional(std::move(out));
}

void File::UnpackObjects() {
    std::vector<int> stores;
    for (const auto& [number, object] : objects_) {
        if (object.hasStream && Entry(object.value, "Type").text == "ObjStm") {
            stores.push_back(number);
        }
        if (Entry(object.value, "Type").text == "XRef" && object.value.entries.contains("Root")) {
            root_ = object.value.entries.at("Root");
        }
    }
    for (const int store : stores) {
        const Object object = objects_.at(store);
        const auto text = Unpacked(object);
        const double count = Entry(object.value, "N").number;
        const double first = Entry(object.value, "First").number;
        if (!text || !(count >= 0.0) || !(first >= 0.0) || first > static_cast<double>(text->size())) {
            continue;
        }
        Scanner index(*text);
        for (int i = 0; i < static_cast<int>(std::min(count, 1.0e6)) && !index.AtEnd(); ++i) {
            const Value number = index.Next(false);
            const Value place = index.Next(false);
            if (!number.Is(Kind::Number) || !place.Is(Kind::Number) || std::abs(number.number) > kMostObjects || place.number < 0.0 ||
                place.number > static_cast<double>(text->size())) {
                break;
            }
            Scanner scanner(*text, static_cast<std::size_t>(first + place.number));
            if (first + place.number < static_cast<double>(text->size())) {
                objects_.try_emplace(static_cast<int>(number.number), Object{scanner.Next(true), {}, false});
            }
        }
    }
}

void File::CollectPages() {
    const Value* root = &Entry(root_, "Pages");
    if (!root->Is(Kind::Dictionary)) {
        for (const auto& [number, object] : objects_) {
            if (Entry(object.value, "Type").text == "Catalog") {
                root = &Entry(object.value, "Pages");
            }
        }
    }
    std::set<const Value*> seen;
    AddPages(*root, {}, seen, 0);
    if (pages_.empty()) { // The groups are damaged, but the pages may be there.
        for (const auto& [number, object] : objects_) {
            if (Entry(object.value, "Type").text == "Page") {
                pages_.push_back(object.value);
            }
        }
    }
}

void File::AddPages(const Value& node, Value inherited, std::set<const Value*>& seen, int depth) {
    if (!node.Is(Kind::Dictionary) || depth > kDeepest || pages_.size() > 10000 || !seen.insert(&node).second) {
        return;
    }
    for (const char* name : {"Resources", "MediaBox", "Rotate"}) {
        if (const auto found = node.entries.find(name); found != node.entries.end()) {
            inherited.entries.insert_or_assign(name, found->second);
        }
    }
    const Value& kids = Entry(node, "Kids");
    if (kids.Is(Kind::List)) {
        for (const auto& kid : kids.list) {
            AddPages(Meaning(kid), inherited, seen, depth + 1);
        }
        return;
    }
    Value page = node;
    page.entries.merge(inherited.entries);
    pages_.push_back(std::move(page));
}

kernel::Result<std::unique_ptr<File>> Open(const std::filesystem::path& path) {
    using Out = kernel::Result<std::unique_ptr<File>>;
    std::error_code failed;
    if (!std::filesystem::is_regular_file(path, failed) || std::filesystem::file_size(path, failed) > kLargestFile || failed) {
        return Out::Failure("The PDF file cannot be read");
    }
    std::ifstream in(path, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto file = std::make_unique<File>();
    if (auto error = file->Read(std::move(text)); !error.empty()) {
        return Out::Failure(std::move(error));
    }
    return Out::Success(std::move(file));
}

} // namespace spark3d::io::pdf
