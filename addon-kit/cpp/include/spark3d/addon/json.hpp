// SPDX-FileCopyrightText: 2026 The SPARK3D contributors
// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace spark3d::addon {

/// A JSON value, as large as add-ons need it. A member or an entry that is missing reads as null, and a value of
/// another kind reads as an empty text, 0 or false, so `body["box"]["size"][0].Number()` never fails.
class Json {
public:
    using List = std::vector<Json>;
    using Object = std::map<std::string, Json, std::less<>>;

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool value) : value_(value) {}
    template <typename Value, std::enable_if_t<std::is_arithmetic_v<Value> && !std::is_same_v<Value, bool>, int> = 0>
    Json(Value value) : value_(static_cast<double>(value)) {}
    Json(const char* text) : value_(std::string(text)) {}
    Json(std::string_view text) : value_(std::string(text)) {}
    Json(std::string text) : value_(std::move(text)) {}
    Json(List list) : value_(std::move(list)) {}
    Json(Object object) : value_(std::move(object)) {}
    /// An object, as in {{"type", "Box"}, {"dx", 60}}. A list needs its name: Json::List{1, 2, 3}.
    Json(std::initializer_list<Object::value_type> members) : value_(Object(members)) {}

    [[nodiscard]] bool IsNull() const { return std::holds_alternative<std::nullptr_t>(value_); }
    [[nodiscard]] bool IsObject() const { return std::holds_alternative<Object>(value_); }
    [[nodiscard]] std::string Text() const { return Get<std::string>(); }
    [[nodiscard]] double Number() const { return Get<double>(); }
    [[nodiscard]] bool Yes() const { return Get<bool>(); }
    [[nodiscard]] const List& Items() const { return Shared<List>(); }
    [[nodiscard]] const Object& Members() const { return Shared<Object>(); }

    const Json& operator[](std::string_view name) const {
        const auto found = Members().find(name);
        return found == Members().end() ? Nothing() : found->second;
    }
    const Json& operator[](const char* name) const { return (*this)[std::string_view(name)]; }
    const Json& operator[](int place) const {
        return place >= 0 && static_cast<std::size_t>(place) < Items().size() ? Items()[static_cast<std::size_t>(place)] : Nothing();
    }

    /// In one line
    [[nodiscard]] std::string Write() const {
        std::string out;
        WriteTo(out);
        return out;
    }
    /// Throws a std::runtime_error when the text is not JSON.
    [[nodiscard]] static Json Parse(std::string_view text) {
        Reader reader{text};
        Json value = reader.Value(0);
        reader.SkipSpace();
        if (reader.at != text.size()) {
            reader.Fail();
        }
        return value;
    }

private:
    template <typename Kind>
    [[nodiscard]] Kind Get() const {
        const Kind* value = std::get_if<Kind>(&value_);
        return value ? *value : Kind();
    }
    template <typename Kind>
    [[nodiscard]] const Kind& Shared() const {
        static const Kind none;
        const Kind* value = std::get_if<Kind>(&value_);
        return value ? *value : none;
    }
    static const Json& Nothing() {
        static const Json nothing;
        return nothing;
    }

    static void WriteText(const std::string& text, std::string& out) {
        constexpr std::string_view kDigits = "0123456789abcdef";
        out += '"';
        for (const char c : text) {
            const auto code = static_cast<unsigned char>(c);
            if (c == '"' || c == '\\') {
                out += '\\';
                out += c;
            } else if (code < 0x20) {
                out += "\\u00";
                out += kDigits[code >> 4];
                out += kDigits[code & 15];
            } else {
                out += c;
            }
        }
        out += '"';
    }
    void WriteTo(std::string& out) const {
        if (const auto* text = std::get_if<std::string>(&value_)) {
            WriteText(*text, out);
        } else if (const auto* number = std::get_if<double>(&value_); number && std::isfinite(*number)) {
            char digits[40];
            out.append(digits, std::to_chars(digits, digits + sizeof(digits), *number).ptr); // The same in every language
        } else if (const auto* yes = std::get_if<bool>(&value_)) {
            out += *yes ? "true" : "false";
        } else if (const auto* list = std::get_if<List>(&value_)) {
            out += '[';
            for (const auto& each : *list) {
                out += &each == list->data() ? "" : ",";
                each.WriteTo(out);
            }
            out += ']';
        } else if (const auto* object = std::get_if<Object>(&value_)) {
            out += '{';
            for (auto each = object->begin(); each != object->end(); ++each) {
                out += each == object->begin() ? "" : ",";
                WriteText(each->first, out);
                out += ':';
                each->second.WriteTo(out);
            }
            out += '}';
        } else {
            out += "null"; // JSON has no infinite numbers.
        }
    }

    struct Reader {
        std::string_view text;
        std::size_t at = 0;

        [[noreturn]] void Fail() const { throw std::runtime_error("This is not JSON, from character " + std::to_string(at + 1)); }
        void SkipSpace() {
            while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) {
                ++at;
            }
        }
        bool Take(std::string_view what) {
            const bool isHere = text.substr(at).substr(0, what.size()) == what;
            at += isHere ? what.size() : 0;
            return isHere;
        }
        void Need(std::string_view what) {
            SkipSpace();
            if (!Take(what)) {
                Fail();
            }
        }
        /// Calls `entry` for each one up to `end`.
        template <typename Entry>
        void Each(std::string_view end, const Entry& entry) {
            SkipSpace();
            if (Take(end)) {
                return;
            }
            for (;;) {
                entry();
                SkipSpace();
                if (Take(end)) {
                    return;
                }
                Need(",");
            }
        }
        Json Value(int depth) {
            constexpr int kDeepest = 200;
            SkipSpace();
            if (depth > kDeepest || at == text.size()) {
                Fail();
            }
            if (Take("{")) {
                Object object;
                Each("}", [&]() {
                    SkipSpace();
                    std::string name = Text();
                    Need(":");
                    object.insert_or_assign(std::move(name), Value(depth + 1));
                });
                return object;
            }
            if (Take("[")) {
                List list;
                Each("]", [&]() { list.push_back(Value(depth + 1)); });
                return list;
            }
            if (text[at] == '"') {
                return Text();
            }
            if (Take("true")) {
                return true;
            }
            if (Take("false")) {
                return false;
            }
            return Take("null") ? Json() : Json(Number());
        }
        double Number() {
            double value = 0.0;
            const auto read = std::from_chars(text.data() + at, text.data() + text.size(), value);
            if (read.ec != std::errc() || !std::isfinite(value)) {
                Fail();
            }
            at = static_cast<std::size_t>(read.ptr - text.data());
            return value;
        }
        std::string Text() {
            Need("\"");
            std::string out;
            for (;;) {
                const std::size_t end = std::min(text.find_first_of("\"\\", at), text.size());
                out += text.substr(at, end - at);
                at = end;
                if (Take("\"")) {
                    return out;
                }
                if (!Take("\\") || at == text.size()) {
                    Fail();
                }
                Escaped(out);
            }
        }
        void Escaped(std::string& out) {
            constexpr std::string_view kNames = "\"\\/bfnrt";
            constexpr std::string_view kMeanings = "\"\\/\b\f\n\r\t";
            const char name = text[at++];
            if (const auto known = kNames.find(name); known != kNames.npos) {
                out += kMeanings[known];
                return;
            }
            if (name != 'u') {
                Fail();
            }
            std::uint32_t code = Hex();
            if (code >= 0xD800 && code < 0xDC00 && Take("\\u")) { // The first half of a rare letter
                code = 0x10000 + ((code - 0xD800) << 10) + ((Hex() - 0xDC00) & 0x3FF);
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
            } else {
                out += static_cast<char>(0xF0 | (code >> 18));
                out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
        }
        std::uint32_t Hex() {
            std::uint32_t code = 0;
            const auto digits = text.substr(at, 4);
            const auto read = std::from_chars(digits.data(), digits.data() + digits.size(), code, 16);
            if (digits.size() != 4 || read.ptr != digits.data() + 4) {
                Fail();
            }
            at += 4;
            return code;
        }
    };

    std::variant<std::nullptr_t, bool, double, std::string, List, Object> value_{nullptr};
};

} // namespace spark3d::addon
