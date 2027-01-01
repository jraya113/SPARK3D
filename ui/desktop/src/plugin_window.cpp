#include "plugin_window.hpp"

#include "addon_host.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "picked_file.hpp"
#include "plugin_controller.hpp"
#include "plugin_panel.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitPluginSamples() {
    Q_INIT_RESOURCE(plugin_samples);
    Q_INIT_RESOURCE(bundled_addons);
}

namespace spark3d::ui::desktop {

using services::plugins::Plugin;

namespace {

/// From one folder of the resources for each
std::vector<services::plugins::PluginFolder::Entry> ReadResources(const QString& place, bool isBuiltIn) {
    InitPluginSamples();
    std::vector<services::plugins::PluginFolder::Entry> all;
    const QDir folder(place);
    for (const QString& name : folder.entryList(QDir::Dirs, QDir::Name)) {
        auto plugin = services::plugins::ReadPlugin([&](const std::string& file, std::size_t most) -> std::optional<std::string> {
            QFile source(folder.filePath(name + QLatin1Char('/') + QString::fromStdString(file)));
            if (!source.open(QIODevice::ReadOnly) || static_cast<std::size_t>(source.size()) > most) {
                return std::nullopt;
            }
            return source.readAll().toStdString();
        }, isBuiltIn);
        all.push_back({name.toStdString(), std::move(plugin)});
    }
    return all;
}

} // namespace

std::vector<Plugin> PluginSamples() {
    std::vector<Plugin> samples;
    for (auto& entry : ReadResources(QStringLiteral(":/spark3d/plugins"), false)) {
        if (entry.plugin) {
            samples.push_back(std::move(entry.plugin.value));
        }
    }
    return samples;
}

std::vector<services::plugins::PluginFolder::Entry> BundledPlugins() {
    return ReadResources(QStringLiteral(":/spark3d/addons"), true);
}

PluginWindow::PluginWindow(PluginController& plugins, QWidget* parent)
    : QDialog(parent),
      plugins_(plugins) {
    setObjectName(QStringLiteral("pluginWindow"));
    setWindowTitle(tr("Add-On Manager"));
    resize(640, 420);
    auto* layout = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Add-ons add commands to the Addons tab. An add-on works only while its box is checked. Those with scripts can "
                                "change nothing but the open part. Those with a program of their own can do everything that you can do on this "
                                "computer, so Spark Designer asks before you use one."),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* middle = new QHBoxLayout;
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("pluginList"));
    list_->setSpacing(2);
    details_ = new QLabel(this);
    details_->setObjectName(QStringLiteral("pluginDetails"));
    details_->setTextFormat(Qt::PlainText); // The texts come from the plugin.
    details_->setWordWrap(true);
    details_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    details_->setContentsMargins(8, 0, 0, 0);
    middle->addWidget(list_, 1);
    middle->addWidget(details_, 1);
    layout->addLayout(middle, 1);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("pluginMessage"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    layout->addWidget(message_);
    AddButtons();

    connect(list_, &QListWidget::currentRowChanged, this, &PluginWindow::ShowDetails);
    connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) { Switch(*item); });
    Show();
}

void PluginWindow::Switch(QListWidgetItem& item) {
    const auto id = item.data(Qt::UserRole).toString().toStdString();
    const bool on = item.checkState() == Qt::Checked;
    const Plugin* plugin = plugins_.Find(id);
    QString problem;
    if (on && plugin && plugin->HasProgram()) {
        problem = AddonHost::WhyNotOnThisComputer(*plugin);
        if (!problem.isEmpty() || !AskForTrust(*plugin)) {
            const QSignalBlocker quiet(list_);
            item.setCheckState(Qt::Unchecked);
            message_->setText(problem);
            return;
        }
    }
    plugins_.SetOn(id, on);
    message_->setText(on ? tr("Its commands are in the Addons tab.") : QString());
}

bool PluginWindow::AskForTrust(const Plugin& plugin) {
    QMessageBox question(QMessageBox::Warning, windowTitle(), tr("Do you trust the author of %1?").arg(PlainText(plugin.name)),
                         QMessageBox::NoButton, this);
    question.setObjectName(QStringLiteral("trustAddon"));
    question.setInformativeText(
        tr("%1\n\nThis add-on is a program of its own. It can read, change and delete your files and use the internet, like every program "
           "that you start. Spark Designer has not checked it.")
            .arg(plugin.author.empty() ? tr("It does not say who made it.") : tr("It says that it was made by %1.").arg(PlainText(plugin.author))));
    auto* use = question.addButton(tr("Use It"), QMessageBox::AcceptRole);
    use->setObjectName(QStringLiteral("useAddon"));
    question.setDefaultButton(question.addButton(QMessageBox::Cancel));
    question.exec();
    return question.clickedButton() == use;
}

void PluginWindow::AddButtons() {
    auto* row = new QHBoxLayout;
    const auto button = [&](const char* name, const QString& text) {
        auto* made = new QPushButton(text, this);
        made->setObjectName(QString::fromLatin1(name));
        made->setAutoDefault(false);
        row->addWidget(made);
        return made;
    };
    auto* add = button("addPlugin", tr("Add"));
    remove_ = button("removePlugin", tr("Remove"));
    auto* create = button("newPlugin", tr("New Add-On"));
    create->setToolTip(tr("Makes a small add-on with a script, to write one of your own"));
    auto* reload = button("reloadPlugins", tr("Reload"));
    reload->setToolTip(tr("Reads the add-ons again, after you changed their files"));
    auto* files = button("pluginFiles", tr("Show Files"));
    row->addStretch();
    auto* close = button("closePlugins", tr("Close"));
    static_cast<QVBoxLayout*>(layout())->addLayout(row);

    auto* menu = new QMenu(add);
    connect(menu->addAction(tr("From a ZIP File...")), &QAction::triggered, this, [this]() {
        AddFrom(files::OpenFileName(this, tr("Add an Add-On"), {}, tr("Add-ons (*.zip)")));
    });
    if (kCoreCanOpenPickedFiles) {
        connect(menu->addAction(tr("From a Folder...")), &QAction::triggered, this, [this]() {
            AddFrom(files::ExistingDirectory(this, tr("Add an Add-On")));
        });
    }
    menu->addSeparator();
    for (const auto& sample : PluginSamples()) {
        auto* action = menu->addAction(tr("Sample: %1").arg(QString::fromStdString(sample.name)));
        action->setObjectName(QStringLiteral("sample.") + QString::fromStdString(sample.id));
        connect(action, &QAction::triggered, this, [this, sample]() { Add(sample); });
    }
    add->setMenu(menu);
    connect(remove_, &QPushButton::clicked, this, &PluginWindow::Remove);
    connect(create, &QPushButton::clicked, this, &PluginWindow::AskForNew);
    connect(reload, &QPushButton::clicked, this, &PluginWindow::Reload);
    for (auto* own : {create, reload, files}) { // Elsewhere, nobody can get at the files.
        own->setVisible(kCoreCanOpenPickedFiles);
    }
    connect(files, &QPushButton::clicked, this, []() {
        QDir().mkpath(PluginController::Folder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(PluginController::Folder()));
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
}

std::string PluginWindow::Chosen() const {
    const auto* item = list_->currentItem();
    return item ? item->data(Qt::UserRole).toString().toStdString() : std::string();
}

void PluginWindow::Show() {
    const auto chosen = Chosen();
    {
        const QSignalBlocker quiet(list_);
        list_->clear();
        for (const auto& entry : plugins_.All()) {
            auto* item = new QListWidgetItem(QString::fromStdString(entry.plugin ? entry.plugin.value.name : entry.id), list_);
            item->setData(Qt::UserRole, QString::fromStdString(entry.id));
            item->setFlags(entry.plugin ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable : Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            item->setCheckState(plugins_.IsOn(entry.id) ? Qt::Checked : Qt::Unchecked);
            if (entry.plugin && entry.plugin.value.isBuiltIn) {
                item->setToolTip(tr("Comes with Spark Designer"));
            }
            if (entry.id == chosen || list_->count() == 1) {
                list_->setCurrentItem(item);
            }
        }
    }
    ShowDetails();
}

void PluginWindow::ShowDetails() {
    const auto chosen = Chosen();
    const Plugin* found = plugins_.Find(chosen);
    remove_->setEnabled(!chosen.empty() && !(found && found->isBuiltIn));
    QStringList lines;
    for (const auto& entry : plugins_.All()) {
        if (entry.id != chosen) {
            continue;
        }
        if (!entry.plugin) {
            lines << tr("This add-on is damaged. Remove it, or add it again.") << QString::fromStdString(entry.plugin.error);
            break;
        }
        const Plugin& plugin = entry.plugin.value;
        lines << tr("%1, version %2").arg(QString::fromStdString(plugin.name), QString::fromStdString(plugin.version));
        if (!plugin.author.empty()) {
            lines << tr("By %1").arg(QString::fromStdString(plugin.author)); // Nobody has checked it.
        }
        lines << (plugin.isBuiltIn      ? tr("Comes with Spark Designer. It cannot be removed, only switched off.")
                  : plugin.HasProgram() ? tr("Runs a program of its own, which can do everything that you can do.")
                                        : tr("Changes nothing but the open part."));
        lines << QString() << QString::fromStdString(plugin.description) << QString() << tr("Commands:");
        for (const auto& command : plugin.commands) {
            lines << QStringLiteral("• ") + QString::fromStdString(command.title);
        }
    }
    details_->setText(lines.isEmpty() ? tr("There are no add-ons yet. Add has two samples.") : lines.join(QLatin1Char('\n')));
}

void PluginWindow::AddFrom(const QString& place) {
    if (place.isEmpty()) {
        return;
    }
    const PickedFile picked(place);
    if (!picked.Error().isEmpty()) {
        message_->setText(picked.Error());
        return;
    }
    const auto plugin = services::plugins::OpenPlugin(ToPath(picked.ReadablePath()));
    if (!plugin) {
        message_->setText(tr("This add-on was not added. %1").arg(QString::fromStdString(plugin.error)));
        return;
    }
    Add(plugin.value);
}

void PluginWindow::Add(const Plugin& plugin) {
    if (const Plugin* old = plugins_.Find(plugin.id);
        old && QMessageBox::question(this, windowTitle(),
                                     tr("Replace %1, version %2, with %3, version %4?")
                                         .arg(PlainText(old->name), PlainText(old->version), PlainText(plugin.name), PlainText(plugin.version))) !=
                   QMessageBox::Yes) {
        return;
    }
    const auto added = plugins_.Add(plugin);
    Show();
    Choose(plugin.id);
    message_->setText(added ? tr("%1 was added. Check its box to use it.").arg(QString::fromStdString(plugin.name))
                            : QString::fromStdString(added.error));
}

void PluginWindow::Choose(const std::string& id) {
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->data(Qt::UserRole).toString().toStdString() == id) {
            list_->setCurrentRow(i);
        }
    }
}

void PluginWindow::AskForNew() {
    bool isOk = false;
    const QString name = QInputDialog::getText(this, tr("New Add-On"), tr("Name:"), QLineEdit::Normal, tr("My Add-On"), &isOk).simplified();
    if (!isOk || name.isEmpty()) {
        return;
    }
    const auto made = plugins_.MakeNew(name.toStdString());
    if (!made) {
        message_->setText(QString::fromStdString(made.error));
        return;
    }
    Show();
    Choose(made.value);
    message_->setText(tr("%1 is ready and makes a plate. Show Files opens the folder with its script %2/script.js. Change it, and click Reload.")
                          .arg(name, QString::fromStdString(made.value)));
}

void PluginWindow::Reload() {
    plugins_.Refresh();
    Show();
    QStringList damaged;
    for (const auto& entry : plugins_.All()) {
        if (!entry.plugin) {
            damaged << tr("%1: %2").arg(QString::fromStdString(entry.id), QString::fromStdString(entry.plugin.error));
        }
    }
    message_->setText(damaged.isEmpty() ? tr("All add-ons were read again.") : damaged.join(QLatin1Char('\n')));
}

void PluginWindow::Remove() {
    const auto chosen = Chosen();
    const auto* item = list_->currentItem();
    if (!item || QMessageBox::question(this, windowTitle(), tr("Remove %1? The parts that were made with it stay as they are.")
                                                                .arg(PlainText(item->text().toStdString()))) != QMessageBox::Yes) {
        return;
    }
    const auto removed = plugins_.Remove(chosen);
    Show();
    message_->setText(removed ? QString() : QString::fromStdString(removed.error));
}

} // namespace spark3d::ui::desktop
