#pragma once

#include "google_stand_in.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/package/writer.hpp"
#include "spark3d/services/pdm/drive_vault.hpp"
#include "spark3d/services/pdm/vault_client.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <QFile>
#include <QTemporaryDir>

#include <memory>
#include <string>
#include <vector>

/// A vault that several devices share, and small models for it.
namespace spark3d::test {

using namespace spark3d::services::pdm;
using nlohmann::json;
namespace fs = std::filesystem;

inline fs::path ToPath(const QString& text) {
    return fs::path(text.toStdU16String());
}

inline void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    QFile file(QString::fromStdU16String(path.u16string()));
    ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path;
    file.write(QByteArray::fromStdString(text));
}

template <typename Run>
std::string ErrorOf(Run&& run) {
    try {
        run();
    } catch (const VaultError& error) {
        return error.what();
    }
    return {};
}

/// A part, or an assembly of the parts at these places
inline json Model(double size, const std::vector<std::string>& parts = {}) {
    json features = json::array({{{"type", "Box"}, {"size", size}}});
    for (const auto& part : parts) {
        features.push_back({{"type", "Component"}, {"component", part}});
    }
    return {{"version", 3}, {"features", features}, {"properties", json::object()}, {"nextFeature", 2}};
}

inline void SaveModel(const fs::path& address, const json& document) {
    const auto place = package::PlaceOf(address);
    fs::create_directories(place.file.parent_path());
    const auto kind = document["features"].size() > 1 ? package::Kind::Assembly : package::Kind::Part;
    ASSERT_EQ(package::SaveAt(address, kind, {{"document.json", document.dump(1), 3}}), "");
}

inline const std::string kPicture = "iVBORw0KGgoAAAA";

class SharedVaultTest : public testing::Test {
protected:
    struct Device {
        std::unique_ptr<VaultClient> client;
        std::unique_ptr<Workspace> files;
        fs::path root;
    };
    void SetUp() override {
        qputenv("SPARK3D_GOOGLE_STAND_IN", google.Address().toLatin1());
        vault = DriveVault::Make(*Drive(), "Models");
    }
    void TearDown() override { qunsetenv("SPARK3D_GOOGLE_STAND_IN"); }
    static std::unique_ptr<GoogleDrive> Drive() {
        return std::make_unique<GoogleDrive>(GoogleClient{"client.apps.example", "not a secret"}, "1//lasting+token", GoogleAddresses::Current());
    }
    fs::path Home(const std::string& name) const { return ToPath(folder.path()) / name; }
    Device Open(const std::string& name) {
        Device device;
        device.client = std::make_unique<VaultClient>(std::make_unique<DriveVault>(Drive(), vault, Home(name) / "lists", name));
        const auto about = device.client->Connect();
        device.client->SignIn("Ada", {});
        device.root = Home(name) / "copies";
        device.files = std::make_unique<Workspace>(*device.client, about, device.root, name);
        device.files->SetPainter([](const fs::path&) { return kPicture; });
        return device;
    }
    static void Add(Device& device, const std::vector<fs::path>& files) { device.files->Add(device.files->PlanAdd(files, {}), {}, false); }
    static std::string NumberOf(Device& device, const std::string& path) {
        const auto files = device.client->FilesAt({path});
        return files.empty() || !files[0].properties.contains(kNumberProperty) ? std::string() : files[0].properties.at(kNumberProperty);
    }
    /// What the copy in the vault's folder says of itself
    static std::string NumberIn(Device& device, const std::string& path) { return package::PartNumbersIn(device.root / path)[""]; }

    GoogleStandIn google;
    QTemporaryDir folder;
    DriveVault::Found vault;
};

} // namespace spark3d::test
