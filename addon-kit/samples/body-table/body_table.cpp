// SPDX-FileCopyrightText: 2026 The SPARK3D contributors
// SPDX-License-Identifier: MIT
// A sample add-on: a table in a panel, a file, and a feature in the part.
#include "spark3d/addon/addon.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using spark3d::addon::Error;

const std::array<const char*, 5> kColumns{"Body", "Volume in cm³", "X in mm", "Y in mm", "Z in mm"};

std::string Rounded(double number, int digits) {
    std::array<char, 400> text{};
    std::snprintf(text.data(), text.size(), "%.*f", digits, number);
    return text.data();
}

class BodyTable final : public spark3d::addon::Addon {
public:
    using Addon::Addon;

    void Run(const std::string& command, const Json& values) override {
        if (command == "show") {
            isShown_ = true;
            ShowTable(false);
        } else if (command == "block") {
            AddBlock(values["room"].Number());
        }
    }
    void Pressed(const std::string&, const std::string& button, const Json&) override {
        if (button == "save") {
            Save();
        }
    }
    void Changed(const std::string& what) override {
        if (what == "document" && isShown_) {
            ShowTable(true);
        }
    }

private:
    Json::List Bodies() {
        const auto kind = spark3d.Call("document.info")["kind"].Text();
        return kind == "part" || kind == "assembly" ? spark3d.Call("model.list_bodies").Items() : Json::List();
    }
    Json::List Rows() {
        Json::List rows;
        for (const auto& body : Bodies()) {
            const auto& size = body["box"]["size"];
            rows.emplace_back(Json::List{body["name"], Rounded(body["volume"].Number() / 1000.0, 2), Rounded(size[0].Number(), 1),
                                         Rounded(size[1].Number(), 1), Rounded(size[2].Number(), 1)});
        }
        return rows;
    }

    /// `quietly` leaves a panel closed that the person has closed.
    void ShowTable(bool quietly) {
        const Json table{{"kind", "table"}, {"name", "bodies"}, {"columns", Json::List(kColumns.begin(), kColumns.end())}, {"rows", Rows()}};
        const Json save{{"kind", "button"}, {"name", "save"}, {"label", "Save as Table..."}};
        spark3d.Call("panel.show", {{"id", "table"}, {"title", "Body Table"}, {"quietly", quietly}, {"items", Json::List{table, save}}});
    }

    void Save() {
        const auto file = spark3d.Call("ui.choose_file", {{"kind", "save"}, {"title", "Save as Table"}, {"name", "bodies.csv"}, {"filter", "Tables (*.csv)"}})["file"].Text();
        if (file.empty()) {
            return;
        }
        std::ofstream out(std::filesystem::path(std::u8string(file.begin(), file.end())), std::ios::binary);
        const auto write = [&out](const auto& cells) {
            std::string line;
            for (const auto& cell : cells) {
                line += line.empty() ? "\"" : ";\"";
                for (const char c : Json(cell).Text()) {
                    line += c == '"' ? "\"\"" : std::string(1, c);
                }
                line += '"';
            }
            out << line << '\n';
        };
        write(kColumns);
        for (const auto& row : Rows()) {
            write(row.Items());
        }
        out.close();
        if (!out) {
            throw Error("The table was not saved.");
        }
        spark3d.Call("ui.status", {{"text", "Saved " + file}});
    }

    void AddBlock(double room) {
        const auto bodies = Bodies();
        if (bodies.empty()) {
            throw Error("There is no body yet.");
        }
        std::array<double, 3> low{};
        std::array<double, 3> high{};
        for (int axis = 0; axis < 3; ++axis) {
            const auto at = static_cast<std::size_t>(axis);
            low[at] = bodies.front()["box"]["min"][axis].Number();
            high[at] = bodies.front()["box"]["max"][axis].Number();
            for (const auto& body : bodies) {
                low[at] = std::min(low[at], body["box"]["min"][axis].Number());
                high[at] = std::max(high[at], body["box"]["max"][axis].Number());
            }
        }
        spark3d.Call("model.add_feature", {{"type", "Box"}, {"name", "Block"},
                                           {"dx", high[0] - low[0] + 2 * room}, {"dy", high[1] - low[1] + 2 * room}, {"dz", high[2] - low[2] + 2 * room},
                                           {"origin", Json::List{low[0] - room, low[1] - room, low[2] - room}}});
    }

    bool isShown_ = false;
};

} // namespace

SPARK3D_ADDON(BodyTable)
