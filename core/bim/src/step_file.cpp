#include "step_file.hpp"

#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr std::string_view kIfcLetters = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_$";
constexpr int kDeepest = 32; // Lists in lists. IFC needs 3

bool IsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool IsNameLetter(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
}

void AddUtf8(std::string& out, std::uint32_t code) {
    if (code >= 0xD800 && code < 0xE000) {
        code = 0xFFFD; // Half a letter without its other half
    }
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x110000) {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

std::optional<std::uint32_t> Hex(std::string_view text, std::size_t at, std::size_t digits) {
    if (at + digits > text.size()) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    const char* end = text.data() + at + digits;
    const auto [stop, error] = std::from_chars(text.data() + at, end, value, 16);
    return error == std::errc{} && stop == end ? std::optional(value) : std::nullopt;
}

/// How many bytes the UTF-8 letter at the start of the text has, or 0 when they are none.
std::size_t LetterLength(std::string_view text) {
    const auto at = [text](std::size_t i) { return i < text.size() ? static_cast<unsigned char>(text[i]) : 0U; };
    const std::uint32_t lead = at(0);
    if (lead < 0x80) {
        return 1;
    }
    const std::size_t length = lead >= 0xC2 && lead < 0xE0 ? 2 : lead >= 0xE0 && lead < 0xF0 ? 3 : lead >= 0xF0 && lead < 0xF5 ? 4 : 0;
    for (std::size_t i = 1; i < length; ++i) {
        if ((at(i) & 0xC0) != 0x80) {
            return 0;
        }
    }
    const bool isTooLong = (lead == 0xE0 && at(1) < 0xA0) || (lead == 0xF0 && at(1) < 0x90);
    const bool isNoLetter = (lead == 0xED && at(1) >= 0xA0) || (lead == 0xF4 && at(1) >= 0x90);
    return isTooLong || isNoLetter ? 0 : length;
}

/// Takes the codes for letters out of a text. What is no code stays as it is. The answer is always UTF-8.
std::string Decode(std::string_view raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size();) {
        const auto rest = raw.substr(i);
        const bool two = rest.starts_with("\\X2\\");
        if (two || rest.starts_with("\\X4\\")) {
            const std::size_t digits = two ? 4 : 8;
            i += 4;
            while (i < raw.size() && raw[i] != '\\') {
                auto code = Hex(raw, i, digits);
                if (!code) {
                    break;
                }
                i += digits;
                if (two && *code >= 0xD800 && *code < 0xDC00) { // Half of a letter
                    const auto low = Hex(raw, i, 4);
                    if (!low || *low < 0xDC00 || *low > 0xDFFF) {
                        continue;
                    }
                    code = 0x10000 + ((*code - 0xD800) << 10) + (*low - 0xDC00);
                    i += 4;
                }
                AddUtf8(out, *code);
            }
            if (raw.substr(std::min(i, raw.size())).starts_with("\\X0\\")) {
                i += 4;
            }
        } else if (rest.starts_with("\\X\\") && Hex(raw, i + 3, 2)) {
            AddUtf8(out, *Hex(raw, i + 3, 2));
            i += 5;
        } else if (rest.starts_with("\\S\\") && rest.size() > 3) {
            AddUtf8(out, static_cast<unsigned char>(rest[3]) + 128U);
            i += 4;
        } else if (rest.starts_with("\\\\")) {
            out += '\\';
            i += 2;
        } else if (const std::size_t length = LetterLength(rest)) {
            out += rest.substr(0, length);
            i += length;
        } else { // Older programs write their letters as Latin-1.
            AddUtf8(out, static_cast<unsigned char>(rest.front()));
            ++i;
        }
    }
    return out;
}

/// Goes through the text of a file from one mark to the next.
class Scanner {
public:
    explicit Scanner(std::string_view text, std::size_t at = 0) : text_(text), at_(at) {}

    [[nodiscard]] std::size_t At() const { return at_; }
    char Peek() {
        SkipSpace();
        return at_ < text_.size() ? text_[at_] : '\0';
    }
    bool Take(char wanted) {
        if (Peek() != wanted) {
            return false;
        }
        ++at_;
        return true;
    }
    std::string_view Name() {
        SkipSpace();
        const auto from = at_;
        while (at_ < text_.size() && IsNameLetter(text_[at_])) {
            ++at_;
        }
        return text_.substr(from, at_ - from);
    }
    std::optional<int> Whole() {
        SkipSpace();
        int value = 0;
        const auto [stop, error] = std::from_chars(text_.data() + at_, text_.data() + text_.size(), value);
        if (error != std::errc{}) {
            return std::nullopt;
        }
        at_ = static_cast<std::size_t>(stop - text_.data());
        return value;
    }
    /// The text between quotes, still with its codes. The scanner stands on the first quote.
    std::optional<std::string> Quoted() {
        std::string out;
        for (++at_; at_ < text_.size(); ++at_) {
            if (text_[at_] != '\'') {
                out += text_[at_];
            } else if (at_ + 1 < text_.size() && text_[at_ + 1] == '\'') {
                out += '\'';
                ++at_;
            } else {
                ++at_;
                return out;
            }
        }
        return std::nullopt;
    }
    /// Goes behind the next semicolon that is in no text. False when the brackets before it do not fit together.
    bool SkipStatement() {
        int depth = 0;
        while (Peek() != '\0') {
            const char c = text_[at_];
            if (c == '\'') {
                if (!Quoted()) {
                    return false;
                }
                continue;
            }
            ++at_;
            if (c == ';') {
                return depth == 0;
            }
            depth += c == '(' ? 1 : c == ')' ? -1 : 0;
            if (depth < 0) {
                return false;
            }
        }
        return false;
    }

    StepValue Value(int depth = 0) {
        StepValue out;
        const char c = Peek();
        if (c == '(') {
            out.kind = StepValue::Kind::List;
            ++at_;
            while (depth < kDeepest && Peek() != ')' && Peek() != '\0') {
                const auto before = at_;
                out.items.push_back(Value(depth + 1));
                if (!Take(',') && at_ == before) {
                    ++at_; // Something unknown. Without this it would stand still
                }
            }
            Take(')');
        } else if (c == '\'') {
            out.kind = StepValue::Kind::Text;
            out.text = Decode(Quoted().value_or(""));
        } else if (c == '#') {
            ++at_;
            out.kind = StepValue::Kind::Reference;
            out.id = Whole().value_or(0);
        } else if (c == '.' && at_ + 1 < text_.size() && IsNameLetter(text_[at_ + 1]) && (text_[at_ + 1] < '0' || text_[at_ + 1] > '9')) {
            ++at_;
            out.kind = StepValue::Kind::Word;
            out.text = Name();
            Take('.');
        } else if (c == '$' || c == '*') {
            ++at_;
        } else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            const auto type = Name();
            if (Peek() == '(' && depth < kDeepest) {
                out = Value(depth + 1);
                if (out.items.size() == 1) {
                    out = StepValue(std::move(out.items.front()));
                }
                if (out.kind == StepValue::Kind::List) {
                    out.text = type;
                } else {
                    out.measure = type;
                }
            }
        } else {
            Number(out);
        }
        return out;
    }

private:
    void SkipSpace() {
        while (at_ < text_.size()) {
            if (IsSpace(text_[at_])) {
                ++at_;
            } else if (text_.substr(at_).starts_with("/*")) {
                const auto end = text_.find("*/", at_ + 2);
                at_ = end == std::string_view::npos ? text_.size() : end + 2;
            } else {
                return;
            }
        }
    }
    void Number(StepValue& out) {
        const std::size_t from = at_ < text_.size() && text_[at_] == '+' ? at_ + 1 : at_;
        double value = 0.0;
        if (const char* stop = ReadNumber(text_.data() + from, text_.data() + text_.size(), value)) {
            out.kind = StepValue::Kind::Number;
            out.number = std::isfinite(value) ? value : 0.0;
            at_ = static_cast<std::size_t>(stop - text_.data());
        }
    }

    std::string_view text_;
    std::size_t at_ = 0;
};

} // namespace

Result<StepFile> StepFile::Read(std::string text) {
    StepFile file;
    file.text_ = std::move(text);
    const std::string_view all = file.text_;
    const auto start = all.find("ISO-10303-21;");
    const auto data = all.find("DATA;");
    if (start == std::string_view::npos || data == std::string_view::npos) {
        return Result<StepFile>::Failure("This is not an IFC file: its beginning is missing.");
    }
    if (const auto schema = all.find("FILE_SCHEMA"); schema < data) {
        Scanner scanner(all, schema + 11);
        StepValue value = scanner.Value();
        while (value.kind == StepValue::Kind::List && !value.items.empty()) {
            value = StepValue(std::move(value.items.front()));
        }
        file.schema_ = value.text;
    }
    if (const auto name = all.find("FILE_NAME"); name < data) {
        Scanner scanner(all, name + 9);
        const StepValue values = scanner.Value(); // Name, time, authors, organizations, converter, program, permission
        if (values.items.size() > 5) {
            file.program_ = values.items[5].text;
        }
    }

    Scanner scanner(all, data + 5);
    while (scanner.Peek() == '#') {
        const auto statement = scanner.At();
        scanner.Take('#');
        const auto id = scanner.Whole();
        if (!id || !scanner.Take('=')) {
            return Result<StepFile>::Failure("The file is damaged near character " + std::to_string(statement) + ".");
        }
        scanner.Peek();
        Place place;
        place.type = scanner.At();
        place.typeLength = scanner.Name().size();
        scanner.Peek();
        place.values = scanner.At();
        if (!scanner.SkipStatement()) {
            return Result<StepFile>::Failure("Entity #" + std::to_string(*id) + " of the file is damaged or cut off.");
        }
        if (file.places_.emplace(*id, place).second) {
            file.ids_.push_back(*id);
        }
    }
    if (scanner.Name() != "ENDSEC") {
        return Result<StepFile>::Failure("The end of the file is missing.");
    }
    if (file.ids_.empty()) {
        return Result<StepFile>::Failure("The file has no entities.");
    }
    return Result<StepFile>::Success(std::move(file));
}

std::string_view StepFile::TypeOf(int id) const {
    const auto found = places_.find(id);
    return found == places_.end() ? std::string_view{} : std::string_view(text_).substr(found->second.type, found->second.typeLength);
}

std::vector<StepValue> StepFile::ValuesOf(int id) const {
    const auto found = places_.find(id);
    if (found == places_.end()) {
        return {};
    }
    return Scanner(text_, found->second.values).Value().items;
}

StepValue StepFile::ValueOf(int id, std::size_t index) const {
    auto values = ValuesOf(id);
    return index < values.size() ? StepValue(std::move(values[index])) : StepValue{};
}

std::string StepText(std::string_view utf8) {
    std::string out = "'";
    static constexpr std::string_view kHex = "0123456789ABCDEF";
    const auto addCode = [&out](std::uint32_t half) {
        for (int shift = 12; shift >= 0; shift -= 4) {
            out += kHex[(half >> shift) & 0xF];
        }
    };
    for (std::size_t i = 0; i < utf8.size();) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        if (lead < 0x80) {
            out += lead < 0x20 ? ' ' : utf8[i];
            if (lead == '\'' || lead == '\\') {
                out += utf8[i]; // Both are written twice
            }
            ++i;
            continue;
        }
        const std::size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
        std::uint32_t code = lead & (0xFFU >> (length + 1));
        for (std::size_t k = 1; k < length && i + k < utf8.size(); ++k) {
            code = (code << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3F);
        }
        i += length;
        out += "\\X2\\";
        if (code >= 0x10000) {
            addCode(0xD800 + ((code - 0x10000) >> 10));
            addCode(0xDC00 + ((code - 0x10000) & 0x3FF));
        } else {
            addCode(code);
        }
        out += "\\X0\\";
    }
    return out + "'";
}

bool IsIfcId(std::string_view id) {
    return id.size() == 22 && id.front() >= '0' && id.front() <= '3' &&
           std::all_of(id.begin(), id.end(), [](char c) { return kIfcLetters.find(c) != std::string_view::npos; });
}

std::string IfcIdFor(std::string_view name) {
    // Two different FNV-1a sums. The ID only has to differ from the others in the file.
    std::uint64_t high = 14695981039346656037ULL;
    std::uint64_t low = 1099511628211ULL;
    for (const char c : name) {
        high = (high ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
        low = (low ^ (static_cast<unsigned char>(c) + 97U)) * 6364136223846793005ULL;
    }
    // 128 bits: 2 in the first letter, and 6 in each of the other 21
    std::string out(22, '0');
    for (std::size_t i = 22; i-- > 0;) {
        out[i] = kIfcLetters[low & (i == 0 ? 3 : 63)];
        low = (low >> 6) | (high << 58);
        high >>= 6;
    }
    return out;
}

} // namespace spark3d::bim
