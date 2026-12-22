#include "spark3d/ui/phone/phone_model.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QFileDialog>
#include <QFileInfo>
#include <QLocale>
#include <QTimer>

#include <algorithm>
#include <memory>
#include <set>
#include <utility>

namespace spark3d::ui::phone {

namespace {

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

std::filesystem::path NameAsPath(const QString& file) {
    return std::filesystem::path(QFileInfo(file).fileName().toStdU16String());
}

QString KindOf(const QString& file) {
    return QFileInfo(file).suffix().toUpper();
}

/// "420 g" or "1.35 kg"
QString WeightText(double grams) {
    return grams < 1000.0 ? PhoneModel::tr("%1 g").arg(QLocale().toString(grams, 'g', 3))
                          : PhoneModel::tr("%1 kg").arg(QLocale().toString(grams / 1000.0, 'g', 4));
}

} // namespace

PhoneModel::PhoneModel(document::DocumentSession& session, const QString& folder, QObject* parent)
    : QObject(parent),
      session_(session),
      shelf_(folder) {
    // One job at a time. The geometry code needs a deeper stack than Android gives a thread.
    worker_.setMaxThreadCount(1);
    worker_.setStackSize(16U * 1024U * 1024U);
    ReadShelf();
}

PhoneModel::~PhoneModel() {
    worker_.waitForDone();
}

void PhoneModel::ReadShelf() {
    recents_.clear();
    for (const auto& entry : shelf_.Entries()) {
        recents_ << QVariantMap{{QStringLiteral("id"), entry.id},
                                {QStringLiteral("name"), QFileInfo(entry.file).completeBaseName()},
                                {QStringLiteral("kind"), KindOf(entry.file)},
                                {QStringLiteral("opened"), QLocale().toString(entry.opened.toLocalTime().date(), QLocale::ShortFormat)}};
    }
}

void PhoneModel::Run(const QString& text, std::function<Outcome()> job) {
    if (busy_) {
        return;
    }
    busy_ = true;
    busyText_ = text;
    error_.clear();
    emit Changed();
    worker_.start([this, job = std::move(job)]() {
        auto outcome = std::make_shared<Outcome>(job());
        QMetaObject::invokeMethod(this, [this, outcome]() { Take(*outcome); }, Qt::QueuedConnection);
    });
}

PhoneModel::Outcome PhoneModel::Load(const ModelShelf::Entry& entry) {
    Outcome out;
    out.entry = entry;
    out.title = QFileInfo(entry.file).completeBaseName();
    out.model = LoadModel(entry.path);
    for (const auto& part : MissingParts(entry.path)) {
        const QString name = QString::fromStdU16String(part.filename().u16string());
        if (!out.missing.contains(name)) {
            out.missing << name;
        }
    }
    if (*out.model && out.model->value.failedSteps > 0) {
        out.message = tr("Some steps of this model could not be rebuilt, so it may look incomplete.");
    }
    return out;
}

void PhoneModel::Take(Outcome& outcome) {
    busy_ = false;
    ReadShelf();
    if (outcome.model && !*outcome.model) {
        const QString reason = Text(outcome.model->error);
        error_ = outcome.title.isEmpty() ? reason : tr("%1 was not opened. %2").arg(outcome.title, reason);
        if (outcome.entry && (!entry_ || entry_->id != outcome.entry->id)) {
            shelf_.Remove(outcome.entry->id); // It would fail again.
            ReadShelf();
        }
    } else {
        if (outcome.model) {
            auto& model = outcome.model->value;
            session_ = std::move(model.session);
            entry_ = std::move(outcome.entry);
            title_ = outcome.title;
            material_ = Text(model.material);
            materialData_ = std::move(model.materialData);
            missing_ = outcome.missing;
            opened_ = true;
            emit loaded(model.bodies, model.finish);
        }
        if (!outcome.message.isEmpty()) {
            emit Message(outcome.message);
        }
    }
    emit Changed();
    if (!waiting_.isEmpty()) {
        Open(std::exchange(waiting_, {}));
    }
}

void PhoneModel::Open(const QStringList& files) {
    if (files.isEmpty()) {
        return;
    }
    if (busy_) {
        waiting_ = files;
        return;
    }
    Run(files.size() == 1 ? tr("Opening %1").arg(QFileInfo(files.front()).fileName()) : tr("Opening %1 files").arg(files.size()), [this, files]() {
        Outcome out;
        const auto fail = [&out](const std::string& reason) {
            out.model = kernel::Result<LoadedModel>::Failure(reason);
            return std::move(out);
        };
        QStringList documents;
        std::vector<FoundFile> parts;
        for (const auto& file : files) {
            if (IsDocument(NameAsPath(file))) {
                documents << file;
                parts.push_back({file, QFileInfo(file).fileName(), {}});
            }
        }
        if (documents.size() < 2) {
            const auto entry = shelf_.Add(documents.isEmpty() ? files.front() : documents.front());
            if (!entry) {
                return fail(entry.error);
            }
            out = Load(entry.value);
            if (files.size() > 1 && out.message.isEmpty()) {
                out.message = tr("Opened %1. Several files open together only when they are SPARK3D documents.").arg(entry.value.file);
            }
            return out;
        }
        // The assembly is the document that no other one uses.
        std::vector<ModelShelf::Entry> entries;
        std::set<QString> used;
        for (const auto& file : documents.first(std::min<qsizetype>(documents.size(), ModelShelf::kMost))) {
            auto entry = shelf_.Add(file);
            if (!entry) {
                return fail(entry.error);
            }
            for (const auto& part : PartFiles(entry.value.path)) {
                used.insert(QString::fromStdU16String(part.filename().u16string()).toLower());
            }
            entries.push_back(std::move(entry.value));
        }
        auto top = std::find_if(entries.begin(), entries.end(), [&](const auto& e) {
            return !used.contains(e.file.toLower()) && !PartFiles(e.path).empty();
        });
        if (top == entries.end()) {
            top = entries.begin();
        }
        shelf_.AddParts(*top, parts);
        for (const auto& entry : entries) {
            if (entry.id != top->id && used.contains(entry.file.toLower())) {
                shelf_.Remove(entry.id); // It is inside the assembly now.
            }
        }
        shelf_.Touch(*top);
        return Load(*top);
    });
}

void PhoneModel::FindPartsIn(const QString& folder) {
    if (folder.isEmpty() || !entry_) {
        return;
    }
    Run(tr("Looking for the parts"), [this, folder, entry = *entry_]() {
        const int found = shelf_.AddParts(entry, ModelShelf::DocumentsIn(folder));
        if (found == 0) {
            Outcome out;
            out.message = tr("None of the missing parts are in this folder.");
            return out;
        }
        auto out = Load(entry);
        if (out.message.isEmpty()) {
            out.message = found == 1 ? tr("Added one part file.") : tr("Added %1 part files.").arg(found);
        }
        return out;
    });
}

void PhoneModel::pickFiles() {
    // The picker runs its own event loop, which must not start inside the tap that asked for it.
    QTimer::singleShot(0, this, [this]() {
        // Android knows few of these endings, so a filter would grey out files that open well.
        Open(QFileDialog::getOpenFileNames(nullptr, tr("Open a model")));
    });
}

void PhoneModel::pickPartFolder() {
    QTimer::singleShot(0, this, [this]() {
        FindPartsIn(QFileDialog::getExistingDirectory(nullptr, tr("Choose the folder with the parts")));
    });
}

void PhoneModel::openRecent(const QString& id) {
    if (busy_) {
        return;
    }
    for (const auto& entry : shelf_.Entries()) {
        if (entry.id == id) {
            Run(tr("Opening %1").arg(entry.file), [this, entry]() {
                shelf_.Touch(entry);
                return Load(entry);
            });
            return;
        }
    }
    ReadShelf();
    error_ = tr("The phone has cleared this model away. Open the file again.");
    emit Changed();
}

void PhoneModel::removeRecent(const QString& id) {
    if (!busy_) {
        shelf_.Remove(id);
        ReadShelf();
        emit Changed();
    }
}

void PhoneModel::openExample() {
    Run(tr("Building the example"), []() {
        Outcome out;
        out.title = tr("Example");
        out.model = LoadExample();
        return out;
    });
}

void PhoneModel::close() {
    if (!opened_ || busy_) {
        return;
    }
    opened_ = false;
    entry_.reset();
    title_.clear();
    missing_.clear();
    session_ = document::DocumentSession();
    emit Closed();
    emit Changed();
}

void PhoneModel::dismissError() {
    error_.clear();
    emit Changed();
}

QVariantList PhoneModel::facts(const QString& bodyId) const {
    QVariantList out;
    const auto add = [&out](const QString& label, const QString& value) {
        out << QVariantMap{{QStringLiteral("label"), label}, {QStringLiteral("value"), value}};
    };
    const std::string id = bodyId.toStdString();
    const auto bodies = session_.ListBodies();
    const auto body = std::find_if(bodies.begin(), bodies.end(), [&id](const auto& b) { return b.id == id; });
    if (body == bodies.end()) {
        return out;
    }
    const auto unit = document::UnitOf(session_);
    add(tr("Size"), viewport::SizeText({body->bounds.SizeX(), body->bounds.SizeY(), body->bounds.SizeZ()}, unit, 2));
    if (body->volume > 0.0) {
        add(tr("Volume"), unit == document::LengthUnit::Inch ? viewport::VolumeText(body->volume, unit)
                                                              : tr("%1 cm³").arg(QLocale().toString(body->volume / 1000.0, 'g', 4)));
    }
    std::string material = material_.toStdString();
    std::string values = materialData_;
    const auto features = session_.ListFeatures();
    if (const auto placed = document::ComponentOfBody(features, id); placed.component) {
        material.clear();
        values.clear();
        if (const auto& part = placed.component->component) {
            const auto property = [&part](const char* name) {
                const auto it = part->properties.find(name);
                return it == part->properties.end() ? std::string() : it->second;
            };
            material = property("material");
            values = property("materialData");
            add(tr("Part"), Text(part->name));
        }
    }
    if (!material.empty() && material != "Generic") {
        add(tr("Material"), Text(material));
        // The values that the document was designed with come first. Older ones only have the name.
        auto known = materials::ReadCsv(values, material);
        if (const auto* library = materials::Find(material); !known && library) {
            known = *library;
        }
        if (known && known->density > 0.0 && body->volume > 0.0) {
            add(tr("Weight"), WeightText(body->volume * known->density * 1.0e-6)); // mm3 times kg/m3
        }
    }
    return out;
}

} // namespace spark3d::ui::phone
