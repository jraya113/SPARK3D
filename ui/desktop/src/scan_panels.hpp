#pragma once

// What the panels for the mesh of a 3D scanner share.
#include "parameter_dialog.hpp"
#include "surface_painting.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/scan_regions.hpp"
#include "spark3d/scan/regions.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QString>

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

/// The scan that a panel works on.
struct OpenScan {
    std::string id;
    std::unique_ptr<scan::ScanMesh> mesh;
    document::ScanRegions stored;
    scan::Regions regions;
    QString problem; // Why there is no mesh

    [[nodiscard]] bool HasRegions() const { return mesh && !regions.regions.empty(); }
    /// The regions as the document keeps them.
    [[nodiscard]] document::ScanRegions ToStore() const {
        auto out = stored;
        out.of = regions.of;
        out.kinds.clear();
        for (const auto& region : regions.regions) {
            out.kinds.push_back(static_cast<int>(region.shape.kind));
        }
        return out;
    }
};

/// Does something that takes a while with a large scan. Returns false when the user stopped it.
bool Work(QWidget* parent, const QString& title, const QString& text, std::size_t triangles, const std::function<void(const std::atomic<bool>&)>& work);

/// Opens the body of a pick field, unless it is open.
void Follow(OpenScan& open, const document::ICommandSession& session, const PickField& field, QWidget* parent, const QString& title);

/// Finds the regions when there are none yet. When that fails, `open` has no mesh any more and says why.
bool FindMissing(OpenScan& open, QWidget* parent, const QString& title);

[[nodiscard]] viewport::Painting Surface(const scan::ScanMesh& mesh);
[[nodiscard]] QString NameOf(scan::RegionKind kind);
[[nodiscard]] QString Describe(const scan::Region& region, document::LengthUnit unit);
/// The colors of the regions, each kind counted on its own.
[[nodiscard]] std::vector<Color> ColorsOf(const scan::Regions& regions);
/// So pale that something else stands out
[[nodiscard]] Color Pale(const Color& color);

/// The first body that is a mesh, or that is not one, when there is only one of them.
[[nodiscard]] std::string OnlyBody(const document::ICommandSession& session, const std::string& selected, bool isMesh);
PickField* AddBody(ParameterDialog& panel, const QString& name, const QString& label, const QString& request, const std::string& id);

/// Sends clicks on the scan to a panel while there are regions, and draws no selection over the colors.
void TakeClicks(viewport::ViewportWidget* view, bool on);

} // namespace spark3d::ui::desktop
