#include "kicad_library_table.hpp"

#include <algorithm>

namespace spark3d::electronics {

namespace {

constexpr int kDepthOfRow = 2;   // (sym_lib_table (lib
constexpr int kDepthOfValue = 3; // (sym_lib_table (lib (name

const char* HeadOf(KicadLibraryKind kind) {
    return kind == KicadLibraryKind::Symbols ? "sym_lib_table" : "fp_lib_table";
}

std::string Quoted(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        out += c;
    }
    return out + '"';
}

/// Goes through the brackets and words of the text.
class Scanner {
public:
    explicit Scanner(std::string_view text)
        : text_(text) {}

    /// A bracket, a word, or nothing at the end. A text in quotes that does not end is an error.
    bool Next() {
        at_ = text_.find_first_not_of(" \t\r\n", at_);
        if (at_ == std::string_view::npos) {
            at_ = text_.size();
            return false;
        }
        begin_ = at_;
        word_.clear();
        isQuoted_ = text_[at_] == '"';
        if (isQuoted_) {
            return Quote();
        }
        if (text_[at_] == '(' || text_[at_] == ')') {
            word_ = text_[at_++];
            return true;
        }
        at_ = std::min(text_.find_first_of(" \t\r\n()\"", at_), text_.size());
        word_ = text_.substr(begin_, at_ - begin_);
        return true;
    }

    [[nodiscard]] bool Is(char bracket) const { return !isQuoted_ && word_.size() == 1 && word_.front() == bracket; }
    [[nodiscard]] const std::string& Word() const { return word_; }
    [[nodiscard]] std::size_t Begin() const { return begin_; }
    [[nodiscard]] std::size_t End() const { return at_; }
    [[nodiscard]] bool HasFailed() const { return failed_; }

private:
    bool Quote() {
        for (++at_; at_ < text_.size(); ++at_) {
            if (text_[at_] == '"') {
                ++at_;
                return true;
            }
            if (text_[at_] == '\\' && at_ + 1 < text_.size()) {
                ++at_;
            }
            word_ += text_[at_];
        }
        failed_ = true;
        return false;
    }

    std::string_view text_;
    std::string word_;
    std::size_t begin_ = 0;
    std::size_t at_ = 0;
    bool isQuoted_ = false;
    bool failed_ = false;
};

} // namespace

std::optional<LibraryTable> ReadLibraryTable(std::string_view text, KicadLibraryKind kind) {
    LibraryTable table;
    Scanner scan(text);
    if (!scan.Next() || !scan.Is('(') || !scan.Next() || scan.Word() != HeadOf(kind)) {
        return std::nullopt;
    }
    int depth = 1;
    bool isRow = false;
    std::string key; // Of the value that comes next
    bool isHead = false;
    while (depth > 0 && scan.Next()) {
        if (scan.Is('(')) {
            ++depth;
            isHead = true;
            key.clear();
            if (depth == kDepthOfRow) {
                table.rows.push_back({{}, {}, {}, scan.Begin(), 0});
            }
        } else if (scan.Is(')')) {
            if (depth == kDepthOfRow) {
                table.rows.back().end = scan.End();
                if (!isRow) {
                    table.rows.pop_back(); // Such as the version
                }
                isRow = false;
            }
            table.end = scan.Begin();
            --depth;
        } else if (isHead) {
            isHead = false;
            if (depth == kDepthOfRow) {
                isRow = scan.Word() == "lib";
            } else {
                key = scan.Word();
            }
        } else if (isRow && depth == kDepthOfValue) {
            auto& row = table.rows.back();
            if (key == "name") {
                row.name = scan.Word();
            } else if (key == "type") {
                row.type = scan.Word();
            } else if (key == "uri") {
                row.uri = scan.Word();
            }
        }
    }
    if (depth > 0 || scan.HasFailed() || scan.Next() || scan.HasFailed()) {
        return std::nullopt;
    }
    return table;
}

std::string LibraryLine(std::string_view name, std::string_view type, std::string_view uri, std::string_view description) {
    return "(lib (name " + Quoted(name) + ")(type " + Quoted(type) + ")(uri " + Quoted(uri) + ")(options \"\")(descr " + Quoted(description) + "))";
}

std::string LibraryTableText(KicadLibraryKind kind, const std::vector<std::string>& lines) {
    std::string text = std::string("(") + HeadOf(kind) + "\n  (version 7)\n";
    for (const auto& line : lines) {
        text += "  " + line + "\n";
    }
    return text + ")\n";
}

const char* LibraryTableName(KicadLibraryKind kind) {
    return kind == KicadLibraryKind::Symbols ? "sym-lib-table" : "fp-lib-table";
}

} // namespace spark3d::electronics
