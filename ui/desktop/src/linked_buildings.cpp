#include "linked_buildings.hpp"

#include "document_address.hpp"
#include "file_path.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim_engines/building_files.hpp"
#include "spark3d/document/linked_file.hpp"

#include <QDir>
#include <QFileInfo>
#include <QMetaObject>

#include <exception>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kStackSize = 16 * 1024 * 1024;

} // namespace

LinkedBuildings::LinkedBuildings(std::function<std::filesystem::path()> dwgProgram, QObject* parent) : QObject(parent), dwgProgram_(std::move(dwgProgram)) {
    worker_.setMaxThreadCount(1);
    worker_.setStackSize(kStackSize);
}

LinkedBuildings::~LinkedBuildings() {
    worker_.clear();
    worker_.waitForDone();
}

void LinkedBuildings::SetDocument(const QString& document) {
    if (document_ != document) {
        document_ = document;
        Forget();
    }
}

void LinkedBuildings::Forget() {
    ++round_;
    files_.clear();
    placed_.clear();
}

const LinkedBuildings::Entry& LinkedBuildings::Get(const std::string& file) {
    if (!files_.contains(file)) {
        Read(file);
    }
    return files_[file];
}

QString LinkedBuildings::PlaceOf(const std::string& file) const {
    // The document may come from someone else, so a file on another computer needs a yes first.
    const auto document = ToPath(document_.isEmpty() ? QDir::home().filePath(QStringLiteral("unsaved.SPARK")) : document_);
    return QString::fromStdString(document::LinkedFile(document, file));
}

bool LinkedBuildings::IsThere(const std::string& file) const {
    return QFileInfo::exists(PlaceOf(file));
}

void LinkedBuildings::Read(const std::string& file) {
    const QString found = PlaceOf(file);
    auto& entry = files_[file];
    if (!QFileInfo::exists(found)) {
        entry.error = tr("The file is not there");
        return;
    }
    entry.isReading = true;
    worker_.start([this, file, path = ToPath(found), program = dwgProgram_(), round = round_]() {
        auto read = std::make_shared<bim::Result<bim::IfcDocument>>();
        try {
            *read = bim_engines::OpenBuilding(path, program);
            if (*read) {
                read->value = bim::WithOptions(read->value);
            }
        } catch (const std::exception& ex) { // Nothing else would catch it on this thread.
            *read = bim::Result<bim::IfcDocument>::Failure(ex.what());
        }
        // The destructor waits for this thread, so the object is still there. Qt drops the call if it goes afterwards.
        QMetaObject::invokeMethod(this, [this, file, read, round]() {
            if (round != round_) {
                return;
            }
            Entry done;
            if (*read) {
                done.building = std::shared_ptr<const bim::IfcDocument>(read, &read->value);
            } else {
                done.error = QString::fromStdString(read->error);
            }
            files_[file] = std::move(done);
            emit Changed();
        }, Qt::QueuedConnection);
    });
}

std::string LinkedBuildings::NameOf(const QString& file) const {
    return (document_.isEmpty() ? QDir::cleanPath(file) : QDir(FolderWith(document_)).relativeFilePath(file)).toStdString();
}

void LinkedBuildings::AddTo(bim::IfcDocument& building, const bim::LinkedBuilding& link) {
    const auto from = Get(link.file).building;
    if (!from) {
        return;
    }
    auto known = placed_.find(link.id);
    if (known == placed_.end() || known->second.from != from || !(known->second.link == link)) {
        Placed placed{link, from, bim::IfcDocument()};
        bim::AddLinkedParts(placed.parts, *from, link);
        known = placed_.insert_or_assign(link.id, std::move(placed)).first;
    }
    for (const auto& part : known->second.parts.Elements()) {
        building.AddElement(part);
    }
}

} // namespace spark3d::ui::desktop
