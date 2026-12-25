// Bodies, sketches and parameters that come from another document and follow it.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "feature_form.hpp"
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

void DesktopWorkspace::OnDerive() {
    const QString folder = documentPath_.isEmpty() ? QString() : QFileInfo(documentPath_).absolutePath();
    const QString chosen = files::OpenFileName(this, tr("Derive"), folder, ModelFilter());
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
    {
        ParameterDialog panel(tr("Derive from %1").arg(QString::fromStdString(part->name)), this);
        QComboBox* version = nullptr;
        if (!part->configurations.empty()) {
            version = panel.AddChoice(QStringLiteral("version"), tr("Version:"), {});
            for (const auto& name : part->configurations) {
                version->addItem(QString::fromStdString(name));
            }
            version->setCurrentText(QString::fromStdString(part->shownConfiguration));
        }
        auto* bodies = panel.AddList(QStringLiteral("bodies"), tr("Bodies:"), false);
        auto* sketches = panel.AddList(QStringLiteral("sketches"), tr("Sketches:"), false);
        auto* parameters = panel.AddList(QStringLiteral("parameters"), tr("Parameters:"), false);
        const auto fill = [&](bool isFirst) {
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
            for (const auto& body : part->bodies) {
                items.emplace_back(body.id, QString::fromStdString(body.name.empty() ? body.id : body.name));
            }
            put(bodies, items, true);
            items.clear();
            for (const auto& sketch : part->sketches) {
                items.emplace_back(sketch.id, QString::fromStdString(sketch.name.empty() ? sketch.id : sketch.name));
            }
            put(sketches, items, false);
            items.clear();
            for (const auto& [name, value] : part->parameters) {
                items.emplace_back(name, QStringLiteral("%1 = %2").arg(QString::fromStdString(name), QString::number(value, 'g', 8)));
            }
            put(parameters, items, false);
        };
        fill(true);
        if (version) {
            connect(version, &QComboBox::currentTextChanged, &panel, [&](const QString& name) {
                const auto other = components_.Load(file, name.toStdString());
                panel.SetMessage(document::IsUsable(*other) ? QString() : QString::fromStdString(other->error));
                if (document::IsUsable(*other)) {
                    part = other;
                    fill(false);
                }
            });
        }
        panel.SetCheck([&]() {
            if (version && version->currentText().toStdString() != part->shownConfiguration) {
                return QString::fromStdString(components_.Load(file, version->currentText().toStdString())->error);
            }
            return Ticked(bodies).empty() && Ticked(sketches).empty() && Ticked(parameters).empty()
                       ? tr("Choose what to take over.")
                       : QString();
        });
        if (!panel.Run()) {
            return;
        }

        std::set<std::string> names;
        for (const auto& f : session_.ListFeatures()) {
            names.insert(f.name);
        }
        const auto start = [&](FeatureType type, const std::string& what) {
            auto f = NewFeature(type, "");
            f.name = FreeName(part->name + " " + what, names);
            names.insert(f.name);
            f.componentFile = file;
            f.componentConfiguration = version ? version->currentText().toStdString() : std::string();
            f.component = components_.Load(f);
            return f;
        };
        if (const auto wanted = Ticked(parameters); !wanted.empty()) {
            auto f = start(FeatureType::DerivedParameters, tr("Parameters").toStdString());
            std::set<std::string> taken;
            for (const auto& p : session_.ListGlobalParameters()) {
                taken.insert(p.name);
            }
            for (const auto& each : wanted) {
                const std::string source = each.toStdString();
                const std::string name = taken.contains(source) ? FreeName(source + AsSuffix(part->name), taken) : source;
                if (name != source) {
                    renamed << tr("%1 is called %2 here").arg(each, QString::fromStdString(name));
                }
                taken.insert(name);
                f.derivedParameters[name] = source;
            }
            added.push_back(std::move(f));
        }
        const auto takeEach = [&](const auto& items, const std::set<QString>& wanted, FeatureType type) {
            for (const auto& item : items) {
                if (wanted.contains(QString::fromStdString(item.id))) {
                    auto f = start(type, item.name.empty() ? item.id : item.name);
                    f.sourceId = item.id;
                    added.push_back(std::move(f));
                }
            }
        };
        takeEach(part->sketches, Ticked(sketches), FeatureType::Sketch);
        takeEach(part->bodies, Ticked(bodies), FeatureType::Derive);
    }
    QString done = tr("Derived from %1. It follows that file.").arg(QString::fromStdString(part->name));
    if (!renamed.isEmpty()) {
        done += QLatin1Char(' ') + renamed.join(QStringLiteral(", ")) + QLatin1Char('.');
    }
    Report(session_.AddFeatures(added), done);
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
