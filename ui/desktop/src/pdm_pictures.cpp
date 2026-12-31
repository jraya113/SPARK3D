#include "pdm_pictures.hpp"

#include "file_path.hpp"
#include "file_preview.hpp"
#include "pdm_copies.hpp"
#include "settings.hpp"

#include <QBuffer>
#include <QByteArray>
#include <QHeaderView>
#include <QPainter>
#include <QPixmap>
#include <QTableWidget>
#include <QTemporaryDir>

#include <algorithm>
#include <exception>
#include <system_error>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr const char* kSetting = "pdm/pictures";
constexpr int kSize = 96;  // Pixels, enough for sharp screens
constexpr int kShown = 40;
constexpr int kRow = 44;
constexpr std::uintmax_t kLargestFile = 40 * 1024 * 1024;  // Bytes. Reading a larger one holds the user up.
constexpr std::int64_t kMostToFetch = 20 * 1024 * 1024;    // Bytes, of a file and all its parts
constexpr std::size_t kMostMissing = 40;                   // In one list
constexpr std::size_t kMostAtOnce = 200;                   // In one question to the vault
constexpr uint kStackSize = 64 * 1024 * 1024;              // Reading a model can go deep.

QIcon IconOf(const QPixmap& picture) {
    QIcon icon(picture);
    icon.addPixmap(picture, QIcon::Selected); // Without the color of the selection over it
    return icon;
}

} // namespace

std::string SmallPicture(const std::filesystem::path& file, const std::filesystem::path& from) {
    std::error_code failed;
    const auto size = std::filesystem::file_size(file, failed);
    if (failed || size > kLargestFile || !HasPreview(QString::fromStdU16String(file.filename().u16string()))) {
        return {};
    }
    QByteArray bytes;
    try {
        QString problem;
        const QImage picture = PreviewOf(file, kSize, problem, kBestPage, from);
        QBuffer buffer(&bytes);
        if (picture.isNull() || !buffer.open(QIODevice::WriteOnly) || !picture.save(&buffer, "PNG")) {
            return {};
        }
    } catch (const std::exception&) {
        return {}; // The file goes into the vault without a picture.
    }
    return bytes.toBase64().toStdString();
}

PdmListPictures::PdmListPictures(PdmSession& session, QTableWidget& table, int idRole, QObject* parent)
    : QObject(parent), session_(session), table_(table), idRole_(idRole) {
    QPixmap nothing(kSize, kSize);
    nothing.fill(Qt::transparent);
    none_ = IconOf(nothing); // Keeps the names in line
    painter_.setMaxThreadCount(1);
    painter_.setStackSize(kStackSize);
    painter_.setThreadPriority(QThread::LowPriority);
    table_.setIconSize(QSize(kShown, kShown));
}

PdmListPictures::~PdmListPictures() {
    painter_.clear();
    painter_.waitForDone();
}

bool PdmListPictures::IsOn() { return Settings().value(QLatin1String(kSetting), true).toBool(); }

void PdmListPictures::SetOn(bool on) {
    Settings().setValue(QLatin1String(kSetting), on);
    missing_.clear();
    Place();
    FitRows();
    Ask();
}

void PdmListPictures::Clear() {
    ++visit_;
    files_.clear();
    missing_.clear();
    made_.clear();
    known_.clear();
    asked_.clear();
    isMaking_ = false;
}

void PdmListPictures::FitRows() {
    if (!IsOn()) {
        return; // The page has set the usual height.
    }
    auto* rows = table_.verticalHeader();
    rows->setDefaultSectionSize(std::max(rows->defaultSectionSize(), kRow));
    for (int i = 0; i < table_.rowCount(); ++i) {
        table_.setRowHeight(i, rows->defaultSectionSize());
    }
}

void PdmListPictures::Show(const std::vector<FileInfo>& files, bool mayStore) {
    files_ = files;
    mayStore_ = mayStore;
    missing_.clear(); // Of the list before
    Place();
    Ask();
}

void PdmListPictures::Place() {
    std::map<Id, const std::string*> contents;
    for (const auto& file : files_) {
        contents.emplace(file.id, &file.content);
    }
    const bool on = IsOn();
    for (int i = 0; i < table_.rowCount(); ++i) {
        auto* name = table_.item(i, 0);
        const auto file = contents.find(name->data(idRole_).toLongLong());
        const auto picture = file == contents.end() ? known_.end() : known_.find(*file->second);
        name->setIcon(!on ? QIcon() : picture == known_.end() ? none_ : picture->second);
    }
}

void PdmListPictures::Ask() {
    if (!IsOn()) {
        return;
    }
    std::vector<FileInfo> wanted;
    for (const auto& file : files_) {
        if (!file.deleted && HasPreview(QString::fromStdString(file.name)) && asked_.insert(file.content).second) {
            wanted.push_back(file);
        }
    }
    for (std::size_t from = 0; from < wanted.size(); from += kMostAtOnce) {
        const std::vector<FileInfo> some(wanted.begin() + static_cast<std::ptrdiff_t>(from),
                                         wanted.begin() + static_cast<std::ptrdiff_t>(std::min(wanted.size(), from + kMostAtOnce)));
        std::vector<Id> ids;
        for (const auto& file : some) {
            ids.push_back(file.id);
        }
        using Pictures = std::map<Id, std::string>;
        session_.Run<Pictures>(
            {}, [ids](PdmSession::Access& access) { return access.client->Pictures(ids); },
            [this, some, visit = visit_](const Pictures& pictures) {
                if (visit != visit_) {
                    return;
                }
                for (const auto& file : some) {
                    if (const auto picture = pictures.find(file.id); picture != pictures.end()) {
                        Add(file.content, picture->second);
                    } else if (missing_.size() < kMostMissing) {
                        missing_.push_back(file);
                    }
                }
                Place();
                MakeNext();
            },
            [](const PdmSession::Problem&) {}); // An older server knows no pictures. The list works without them.
    }
}

void PdmListPictures::Add(const std::string& content, const std::string& picture) {
    QPixmap shown;
    if (!shown.loadFromData(QByteArray::fromBase64(QByteArray::fromStdString(picture)), "PNG") || shown.isNull()) {
        return;
    }
    QPixmap square(kSize, kSize); // Icons of other shapes would not stand in the middle.
    square.fill(Qt::transparent);
    const QPixmap fitted = shown.width() > kSize || shown.height() > kSize ? shown.scaled(kSize, kSize, Qt::KeepAspectRatio, Qt::SmoothTransformation) : shown;
    QPainter painter(&square);
    painter.drawPixmap((kSize - fitted.width()) / 2, (kSize - fitted.height()) / 2, fitted);
    painter.end();
    known_[content] = IconOf(square);
}

void PdmListPictures::MakeNext() {
    if (isMaking_) {
        return;
    }
    if (missing_.empty()) {
        Store();
        return;
    }
    isMaking_ = true;
    const FileInfo file = missing_.front();
    missing_.pop_front();
    Paint(file, visit_);
}

void PdmListPictures::Paint(const FileInfo& file, int visit) {
    const auto done = [this, visit, content = file.content](const std::string& picture) {
        if (visit != visit_) {
            return;
        }
        isMaking_ = false;
        if (!picture.empty()) {
            Add(content, picture);
            made_.emplace(content, picture);
            Place();
        }
        MakeNext();
    };
    session_.Run<PdmCopies>(
        {},
        [id = file.id](PdmSession::Access& access) {
            const auto list = access.client->FetchList({id});
            std::int64_t size = 0;
            for (const auto& item : list) {
                size += item.size;
            }
            return list.empty() || size > kMostToFetch ? PdmCopies{} : CopyAside(*access.files, list);
        },
        [this, done](const PdmCopies& copies) {
            if (!copies.folder) {
                done({});
                return;
            }
            painter_.start([this, copies, done]() {
                const std::string picture = SmallPicture(copies.file, ToPath(copies.folder->path()));
                QMetaObject::invokeMethod(this, [done, picture]() { done(picture); }, Qt::QueuedConnection);
            });
        },
        [done](const PdmSession::Problem&) { done({}); });
}

void PdmListPictures::Store() {
    if (made_.empty() || !mayStore_) {
        return;
    }
    session_.Run<bool>(
        {},
        [pictures = std::exchange(made_, {})](PdmSession::Access& access) {
            access.client->StorePictures(pictures);
            return true;
        },
        [](bool) {}, [](const PdmSession::Problem&) {}); // They are made again next time.
}

} // namespace spark3d::ui::desktop
