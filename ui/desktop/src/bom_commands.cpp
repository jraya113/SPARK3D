// The bill of materials of the document.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "bom_dialog.hpp"
#include "material_catalog.hpp"
#include "picked_file.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#include <QFileInfo>

#include <string>
#include <vector>

namespace spark3d::ui::desktop {

using document::BomLine;

std::vector<BomLine> DesktopWorkspace::PartLines() const {
    const auto& plain = *materials::Find("Generic");
    return sheets::PartLines(session_, activeMaterial_.name, [&](const std::string& name, const document::ComponentPart* part) {
        if (!part) {
            return MaterialNamed(name).density;
        }
        const auto material = MaterialOf(part->properties, name); // Can be one that only the file of the part has
        return material ? material->density : plain.density;
    });
}

QString DesktopWorkspace::PartNumberOf(const BomLine& line) {
    return sheets::PartNumberOf(line);
}

QString DesktopWorkspace::PartNameOf(const BomLine& line) {
    return sheets::PartNameOf(line);
}

void DesktopWorkspace::OnShowBom() {
    BomDialog dialog({.session = session_,
                      .lines = [this]() { return PartLines(); },
                      .report = [this](const document::CommandResult& result, const QString& success) { return Report(result, success); },
                      .refuse = [this](const QString& reason) { Refuse(reason); },
                      .tell = [this](const QString& text) { emit StatusMessage(text); },
                      .unit = Unit(),
                      .documentName = documentName_,
                      .folder = documentPath_.isEmpty() || IsFileAddress(documentPath_) ? QString() : QFileInfo(documentPath_).path()},
                     this);
    dialog.exec();
}

} // namespace spark3d::ui::desktop
