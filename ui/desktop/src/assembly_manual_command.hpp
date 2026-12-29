#pragma once

#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#include <QString>

#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QWidget;

namespace spark3d::ui::desktop {

/// What a manual is made from.
struct ManualSource {
    const document::ICommandSession& session;
    QString title;
    std::vector<document::BomLine> lines;
    sheets::Spread spread; // Of the exploded view
    std::set<std::string> hidden;
    std::map<std::string, std::array<double, 3>> colors;
    std::optional<document::PresentationCamera> camera; // Where its pictures look from. Without one, the usual side
    std::vector<document::PresentationStep> steps;      // From the last time. Empty to propose some
};

struct MadeManual {
    bool isAccepted = false; // Otherwise the steps stay as they were
    std::vector<document::PresentationStep> steps;
    QString file;
    std::optional<kernel::Result<bool>> written; // Nothing when no file was chosen, or it was stopped
};

/// Proposes the steps, lets the user change them, and writes the PDF file.
[[nodiscard]] MadeManual MakeAssemblyManual(QWidget* parent, const ManualSource& source);

} // namespace spark3d::ui::desktop
