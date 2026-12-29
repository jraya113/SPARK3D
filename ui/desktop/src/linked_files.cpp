// Parts that the shown document links from other files, and the copies that it keeps of them.
#include "app_options.hpp"
#include "document_address.hpp"
#include "file_contents.hpp"

#include <algorithm>
#include <map>

namespace spark3d::ui::desktop {

namespace {

void AddOnce(QStringList& names, const std::string& name) {
    if (const QString text = QString::fromStdString(name); !names.contains(text)) {
        names << text;
    }
}

} // namespace

document::LinkedCopies DesktopWorkspace::FileContents::CopiesFor(const QString& file) const {
    // A vault has the linked files itself, in the versions that belong to each release.
    return LoadAppOptions().keepLinked && !IsInVault(FileWith(file)) ? document::LinkedCopies::Keep : document::LinkedCopies::None;
}

QString DesktopWorkspace::FileContents::OldParts() const {
    QStringList missing;
    QStringList changed;
    for (const auto& f : workspace_.session_.ListFeatures()) {
        if (!f.component || f.notLoaded || f.component->copy.empty()) {
            continue;
        }
        AddOnce(workspace_.components_.HasChanged(*f.component) ? changed : missing, f.component->name);
    }
    QStringList texts;
    if (!missing.isEmpty()) {
        texts << tr("The files of these parts are missing, so it shows the copies that it keeps: %1.").arg(missing.join(QStringLiteral(", ")));
    }
    if (!changed.isEmpty()) {
        texts << tr("These parts have changed since it was saved: %1. Click Update Parts to take over the changes.")
                     .arg(changed.join(QStringLiteral(", ")));
    }
    return texts.join(QLatin1Char(' '));
}

bool DesktopWorkspace::FileContents::UpdateOwn() const {
    auto& w = workspace_;
    std::map<std::pair<std::string, std::string>, std::vector<std::string>> own; // The features by part and configuration
    bool others = false;
    for (const auto& f : w.session_.ListFeatures()) {
        if (!f.component || f.notLoaded || !w.components_.HasChanged(*f.component)) {
            continue;
        }
        if (FileWith(QString::fromStdString(f.componentFile)) != FileWith(w.documentPath_)) {
            others = true;
        } else if (f.type == document::FeatureType::Component) {
            own[{f.componentFile, f.componentConfiguration}].push_back(f.id);
        }
    }
    if (!others) {
        w.OnUpdateComponents(); // Also what is derived from another document of the file
        return false;
    }
    bool isChanged = false;
    for (const auto& [part, features] : own) {
        const auto now = w.components_.Load(part.first, part.second);
        isChanged = (document::IsUsable(*now) && w.session_.ReplaceComponents(features, now).ok) || isChanged;
    }
    if (isChanged) {
        emit w.DocumentMutated();
    }
    return true;
}

} // namespace spark3d::ui::desktop
