// Bodies, sketches and parameters that come from another document and follow it.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "feature_form.hpp"
#include "file_contents.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QSignalBlocker>

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using document::ComponentPart;
using document::FeatureNode;
using document::FeatureType;

namespace {

/// `wanted`, or with a number behind it when it is taken.
std::string FreeName(const std::string& wanted, const std::set<std::string>& taken) {
    std::string name = wanted;
    for (int number = 2; taken.contains(name); ++number) {
        name = wanted + "_" + std::to_string(number);
    }
    return name;
}

/// The file name as the end of a parameter name.
std::string AsSuffix(const std::string& fileName) {
    std::string out = "_";
    for (const char c : fileName) {
        out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    }
    return out;
}

std::set<QString> Ticked(const QListWidget* list) {
    std::set<QString> out;
    for (int i = 0; i < list->count(); ++i) {
        if (list->item(i)->checkState() == Qt::Checked) {
            out.insert(list->item(i)->data(Qt::UserRole).toString());
        }
    }
    return out;
}

} // namespace

std::optional<FeatureNode> DesktopWorkspace::SelectedDerived() const {
    if (const auto f = session_.GetFeature(FocusedFeature().toStdString()); f && document::IsDerived(*f)) {
        return f;
    }
    for (const auto& f : session_.ListFeatures()) {
        if (document::IsDerived(f) && !f.outputBodyId.empty() && f.outputBodyId == selection_.bodyId) {
            return f;
        }
    }
    return std::nullopt;
}

/// Takes bodies, sketches, and parameters of another part
class Deriving {
public:
    Deriving(DesktopWorkspace& workspace, const std::string& file, std::shared_ptr<const document::ComponentPart>& part,
             std::vector<FeatureNode>& added, QStringList& renamed)
        : workspace_(workspace), file_(file), part_(part), added_(added), renamed_(renamed) {}

    void Run();

private:
    void BuildPanel();
    void Fill(bool isFirst);
    void TakeChosen();

    DesktopWorkspace& workspace_;
    const std::string& file_;
    std::shared_ptr<const document::ComponentPart>& part_;
    std::vector<FeatureNode>& added_;
    QStringList& renamed_;
    std::optional<ParameterDialog> panel_;
    QComboBox* version_ = nullptr;
    QListWidget* bodies_ = nullptr;
    QListWidget* sketches_ = nullptr;
    QListWidget* parameters_ = nullptr;
};

void Deriving::Run() {
    {
        BuildPanel();
        Fill(true);
        if (version_) {
            QObject::connect(version_, &QComboBox::currentTextChanged, &(*panel_), [&](const QString& name) {
                const auto other = workspace_.components_.Load(file_, name.toStdString());
                panel_->SetMessage(document::IsUsable(*other) ? QString() : QString::fromStdString(other->error));
                if (document::IsUsable(*other)) {
                    part_ = other;
                    Fill(false);
                }
            });
        }
        panel_->SetCheck([&]() {
            if (version_ && version_->currentText().toStdString() != part_->shownConfiguration) {
                return QString::fromStdString(workspace_.components_.Load(file_, version_->currentText().toStdString())->error);
            }
            return Ticked(bodies_).empty() && Ticked(sketches_).empty() && Ticked(parameters_).empty()
                       ? DesktopWorkspace::tr("Choose what to take over.")
                       : QString();
        });
        if (!panel_->Run()) {
            return;
        }

        TakeChosen();
    }
    QString done = DesktopWorkspace::tr("Derived from %1. It follows that file.").arg(QString::fromStdString(part_->name));
    if (!renamed_.isEmpty()) {
        done += QLatin1Char(' ') + renamed_.join(QStringLiteral(", ")) + QLatin1Char('.');
    }
    workspace_.Report(workspace_.session_.AddFeatures(added_), done);
}

void Deriving::BuildPanel() {
    panel_.emplace(DesktopWorkspace::tr("Derive from %1").arg(QString::fromStdString(part_->name)), &workspace_);
    if (!part_->configurations.empty()) {
        version_ = panel_->AddChoice(QStringLiteral("version"), DesktopWorkspace::tr("Version:"), {});
        for (const auto& name : part_->configurations) {
            version_->addItem(QString::fromStdString(name));
        }
        version_->setCurrentText(QString::fromStdString(part_->shownConfiguration));
    }
    bodies_ = panel_->AddList(QStringLiteral("bodies"), DesktopWorkspace::tr("Bodies:"), false);
    sketches_ = panel_->AddList(QStringLiteral("sketches"), DesktopWorkspace::tr("Sketches:"), false);
    parameters_ = panel_->AddList(QStringLiteral("parameters"), DesktopWorkspace::tr("Parameters:"), false);
}

void Deriving::Fill(bool isFirst) {
    const auto put = [&](QListWidget* list, const std::vector<std::pair<std::string, QString>>& items, bool on) {
        const QSignalBlocker quiet(list);
        const auto before = Ticked(list);
        list->clear();
        for (const auto& [id, text] : items) {
            auto* item = new QListWidgetItem(text, list);
            const QString key = QString::fromStdString(id);
            item->setData(Qt::UserRole, key);
            item->setCheckState((isFirst ? on : before.contains(key)) ? Qt::Checked : Qt::Unchecked);
        }
    };
    std::vector<std::pair<std::string, QString>> items;
    for (const auto& body : part_->bodies) {
        items.emplace_back(body.id, QString::fromStdString(body.name.empty() ? body.id : body.name));
    }
    put(bodies_, items, true);
    items.clear();
    for (const auto& sketch : part_->sketches) {
        items.emplace_back(sketch.id, QString::fromStdString(sketch.name.empty() ? sketch.id : sketch.name));
    }
    put(sketches_, items, false);
    items.clear();
    for (const auto& [name, value] : part_->parameters) {
        items.emplace_back(name, QStringLiteral("%1 = %2").arg(QString::fromStdString(name), QString::number(value, 'g', 8)));
    }
    put(parameters_, items, false);
}

void Deriving::TakeChosen() {
    std::set<std::string> names;
    for (const auto& f : workspace_.session_.ListFeatures()) {
        names.insert(f.name);
    }
    const auto start = [&](FeatureType type, const std::string& what) {
        auto f = workspace_.NewFeature(type, "");
        f.name = FreeName(part_->name + " " + what, names);
        names.insert(f.name);
        f.componentFile = file_;
        f.componentConfiguration = version_ ? version_->currentText().toStdString() : std::string();
        f.component = workspace_.components_.Load(f);
        return f;
    };
    if (const auto wanted = Ticked(parameters_); !wanted.empty()) {
        auto f = start(FeatureType::DerivedParameters, DesktopWorkspace::tr("Parameters").toStdString());
        std::set<std::string> taken;
        for (const auto& p : workspace_.session_.ListGlobalParameters()) {
            taken.insert(p.name);
        }
        for (const auto& each : wanted) {
            const std::string source = each.toStdString();
            const std::string name = taken.contains(source) ? FreeName(source + AsSuffix(part_->name), taken) : source;
            if (name != source) {
                renamed_ << DesktopWorkspace::tr("%1 is called %2 here").arg(each, QString::fromStdString(name));
            }
            taken.insert(name);
            f.derivedParameters[name] = source;
        }
        added_.push_back(std::move(f));
    }
    const auto takeEach = [&](const auto& items, const std::set<QString>& wanted, FeatureType type) {
        for (const auto& item : items) {
            if (wanted.contains(QString::fromStdString(item.id))) {
                auto f = start(type, item.name.empty() ? item.id : item.name);
                f.sourceId = item.id;
                added_.push_back(std::move(f));
            }
        }
    };
    takeEach(part_->sketches, Ticked(sketches_), FeatureType::Sketch);
    takeEach(part_->bodies, Ticked(bodies_), FeatureType::Derive);
    panel_.reset();
}

void DesktopWorkspace::OnDerive() {
    const QString chosen = FileContents(*this).AskForModel(tr("Derive"), documentPath_);
    if (chosen.isEmpty()) {
        return;
    }
    const std::string file = document::ComponentFileName(ToPath(chosen));
    auto part = LoadPart(file, {}, false);
    if (!part) {
        return;
    }
    if (part->bodies.empty() && part->sketches.empty() && part->parameters.empty()) {
        Refuse(tr("%1 has no bodies, sketches or parameters to derive.").arg(QString::fromStdString(part->name)));
        return;
    }

    std::vector<FeatureNode> added;
    QStringList renamed;
    Deriving(*this, file, part, added, renamed).Run();
}

QComboBox* FeatureForm::Version() {
    if (!start_.component || start_.component->configurations.empty()) {
        return nullptr;
    }
    auto* choice = panel_.AddChoice(QStringLiteral("version"), Tr("Version:"), {});
    choice->setToolTip(Tr("Which row of the table of sizes in the file of the part"));
    for (const auto& name : start_.component->configurations) {
        choice->addItem(QString::fromStdString(name));
    }
    const QString shown = QString::fromStdString(start_.component->shownConfiguration);
    choice->setCurrentText(shown);
    OnRead([this, choice, shown](FeatureNode& f) {
        // A new part keeps its version when somebody shows another one in its file.
        if (!IsNew() && choice->currentText() == shown) {
            return;
        }
        f.componentConfiguration = choice->currentText().toStdString();
        f.component = workspace_.components_.Load(f);
    });
    return choice;
}

void FeatureForm::Derived() {
    panel_.AddNote(QStringLiteral("source"))->setText(Tr("Comes from %1. Change it there, with Open Part.")
                                                          .arg(QFileInfo(QString::fromStdString(start_.componentFile)).fileName()));
    Version();
}

} // namespace spark3d::ui::desktop
