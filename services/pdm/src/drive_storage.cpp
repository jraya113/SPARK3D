#include "drive_storage.hpp"

#include <QDateTime>
#include <QString>

#include <map>
#include <set>

namespace spark3d::services::pdm {

DriveStorage LookAtStorage(const Vault& lists, const std::vector<GoogleDrive::Item>& contents, std::int64_t now) {
    DriveStorage storage;
    auto& report = storage.report;
    report.lastCheck = now;
    std::map<std::string, const GoogleDrive::Item*> there;
    for (const auto& item : contents) {
        there[item.id] = &item;
    }
    std::set<std::string> needed;
    std::set<std::string> wanted; // What could repair a damaged or missing file
    for (const auto& content : lists.NeededContents()) {
        ++report.files;
        report.bytes += content.size;
        needed.insert(content.remote);
        const auto found = there.find(content.remote);
        const bool isMissing = found == there.end();
        if (isMissing || found->second->size != content.size || (!found->second->hash.empty() && found->second->hash != content.content)) {
            report.problems.push_back(lists.ProblemWith(content, isMissing));
            wanted.insert(content.content);
        }
    }
    for (const auto& item : contents) {
        const auto made = QDateTime::fromString(QString::fromStdString(item.created), Qt::ISODateWithMs);
        if (needed.contains(item.id) || wanted.contains(item.hash) || !made.isValid() || made.toSecsSinceEpoch() > now - std::int64_t{86400} * kDaysUnused) {
            continue;
        }
        ++report.unused;
        report.unusedBytes += item.size;
        storage.unused.push_back(item.id);
    }
    return storage;
}

} // namespace spark3d::services::pdm
