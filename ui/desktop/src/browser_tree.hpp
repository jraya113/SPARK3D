#pragma once

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/datums.hpp"

#include <QString>
#include <QStringList>

#include <map>
#include <string>
#include <utility>
#include <vector>

class QTreeWidgetItem;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Makes the rows of the model browser anew. It lives only while it does that.
class BrowserTree {
public:
    explicit BrowserTree(DesktopWorkspace& workspace);

    void Fill();

private:
    /// Which rows are open and selected, before they are made again
    void Remember();
    /// The document itself, and what the other rows are made from
    void AddRoot();
    /// The views of a presentation
    void AddViews();
    QTreeWidgetItem* AddBody(QTreeWidgetItem* parent, const document::BodySummary& body);
    void AddBodies();
    void AddConfigurations();
    void AddAnnotations();
    void AddOrigin();
    /// A sketch moves below the feature that uses it.
    void FindConsumedSketches();
    QTreeWidgetItem* AddFeature(QTreeWidgetItem* parent, const document::FeatureNode& f);
    void AddRelationships();
    /// The parts inside a placed assembly
    void AddChildren(QTreeWidgetItem* parent, const document::ComponentPart& part);
    /// The origin of a placed part, and its relationships
    void AddBelowPart(QTreeWidgetItem* item, const document::FeatureNode& f);
    /// The row "End of Part"
    void AddMarker();
    void AddFeatures();
    /// Opens and selects the same rows as before
    void Finish();

    DesktopWorkspace& workspace_;
    QTreeWidgetItem* root_ = nullptr;
    bool byParts_ = false; ///< The browser lists parts, not the history.
    std::vector<document::FeatureNode> features_;
    std::vector<document::BodySummary> bodies_;
    std::map<std::string, std::string> bodyMaterials_;
    document::BrowserNotes notes_;
    std::vector<document::Datum> datums_;
    std::map<std::string, std::pair<QString, const char*>> originRows_; ///< Names and icons by the ID of the datum
    std::map<std::string, std::string> consumedBy_;                     ///< The feature that uses a sketch
    document::AssemblyState motion_;
    std::map<QString, bool> wasOpen_;
    std::vector<QStringList> wasSelected_;
    QStringList wasCurrent_;
};

} // namespace spark3d::ui::desktop
