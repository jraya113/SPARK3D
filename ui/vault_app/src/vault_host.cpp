#include "vault_host.hpp"

#include <utility>
#include <vector>

namespace spark3d::ui::vault_app {

desktop::PdmHost HostWithoutDocument(std::function<void(const QString& file)> open) {
    // There is never an open document here, and no program that has one says so. The vault itself refuses to replace a
    // file that was changed on this computer.
    desktop::PdmHost host;
    host.documentFile = []() { return QString(); };
    host.isModified = []() { return false; };
    host.save = []() { return false; };
    host.newName = []() { return QString(); };
    host.withEnding = [](const QString& name) { return name; };
    host.saveAs = [](const QString&) { return false; };
    host.usedFiles = []() { return std::vector<QString>(); };
    host.openFiles = [](bool) { return std::vector<QString>(); };
    host.saveFile = [](const QString&) { return true; };
    host.open = std::move(open);
    host.place = [](const QString&) {};
    host.reload = [](const QString&, const QString&) {};
    host.updateParts = []() {};
    host.moved = [](const QString&, const QString&) {};
    host.viewName = []() { return QString(); };
    host.makeView = [](QString&) { return QByteArray(); };
    return host;
}

} // namespace spark3d::ui::vault_app
