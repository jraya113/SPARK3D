#include "spark3d/document/sheet_file.hpp"

#include "file_bytes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/package.hpp"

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
        const auto folder = std::filesystem::absolute(path).parent_path();
        json models = json::array();
        for (const auto& [id, file] : sheets.models) {
            models.push_back({{"id", id}, {"file", NameFrom(folder, file)}});
        }
        const json j{{"format", kFormatName},
                     {"version", kSheetFileVersion},
                     {"models", std::move(models)},
                     {"records", sheets.records},
                     {"properties", sheets.properties}};
        text = j.dump(1);
    } catch (const std::exception& ex) { // Text that is not UTF-8
        return Out::Failure(std::string("Cannot save: ") + ex.what());
    }
    const package::Entry entry{std::string(package::kDrawingEntry), std::move(text)};
    const auto bytes = package::Write({&entry, 1});
    return bytes ? WriteBytes(path, *bytes, "drawing") : Out::Failure("The drawing is too large to save");
}

kernel::Result<SheetFile> LoadSheetFile(const std::filesystem::path& path) {
    using Out = kernel::Result<SheetFile>;
    const auto bytes = ReadBytes(path);
    if (!bytes) {
        return Out::Failure(bytes.error);
    }
    const auto package = package::Reader::Open(bytes.value);
    const auto text = package ? package->Read(package::kDrawingEntry) : std::nullopt;
    const json j = json::parse(text.value_or(std::string()), nullptr, false);
    if (!j.is_object() || j.value("format", json()) != kFormatName) {
        return Out::Failure("This file is not a SPARK3D drawing, or it is damaged");
    }
    try {
        if (package::WholeNumber(j.at("version")) > kSheetFileVersion) {
            return Out::Failure("This drawing was saved by a newer version of SPARK3D");
        }
        SheetFile out;
        for (const auto& model : j.at("models")) {
            const int id = package::WholeNumber(model.at("id"));
            if (id < 0 || !out.models.emplace(id, LinkedFile(path, model.at("file").get<std::string>())).second) {
                throw std::runtime_error("two models have the same number");
            }
        }
        out.records = j.at("records").get<std::map<std::string, std::string>>();
        out.properties = j.at("properties").get<std::map<std::string, std::string>>();
        return Out::Success(std::move(out));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The drawing is damaged: ") + ex.what());
    }
}

} // namespace spark3d::document
