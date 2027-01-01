#include "spark3d/document/sheet_file.hpp"

#include "file_bytes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/json_texts.hpp"

#include <nlohmann/json.hpp>

#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr const char* kFormatName = "SPARK3D drawing";

} // namespace

kernel::Result<bool> SaveSheetFile(const SheetFile& sheets, const std::filesystem::path& path) {
    using Out = kernel::Result<bool>;
    std::string text;
    try {
        json models = json::array();
        for (const auto& [id, file] : sheets.models) {
            models.push_back({{"id", id}, {"file", NameFrom(path, file)}});
        }
        const json j{{"format", kFormatName},
                     {"version", kSheetFileVersion},
                     {"models", std::move(models)},
                     {"records", package::ValuesFor<json>(sheets.records)},
                     {"properties", package::ValuesFor<json>(sheets.properties)}};
        text = j.dump(1);
    } catch (const std::exception& ex) { // Text that is not UTF-8
        return Out::Failure(std::string("Cannot save: ") + ex.what());
    }
    return SaveEntries(path, package::Kind::Drawing, {{std::string(package::kDrawingEntry), std::move(text), kSheetFileVersion}}, "drawing");
}

kernel::Result<SheetFile> LoadSheetFile(const std::filesystem::path& path) {
    using Out = kernel::Result<SheetFile>;
    const auto opened = OpenEntries(path, package::kDrawingEntry, "drawing");
    if (!opened) {
        return Out::Failure(opened.error);
    }
    const json j = json::parse(opened.value.text, nullptr, false);
    if (!j.is_object() || j.value("format", json()) != kFormatName) {
        return Out::Failure("This file is not a Spark Designer drawing, or it is damaged");
    }
    try {
        if (package::WholeNumber(j.at("version")) > kSheetFileVersion) {
            return Out::Failure("This drawing was saved by a newer version of Spark Designer");
        }
        SheetFile out;
        for (const auto& model : j.at("models")) {
            const int id = package::WholeNumber(model.at("id"));
            if (id < 0 || !out.models.emplace(id, LinkedFile(path, model.at("file").get<std::string>())).second) {
                throw std::runtime_error("two models have the same number");
            }
        }
        out.records = package::TextsFrom(j.at("records"));
        out.properties = package::TextsFrom(j.at("properties"));
        return Out::Success(std::move(out));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The drawing is damaged: ") + ex.what());
    }
}

} // namespace spark3d::document
