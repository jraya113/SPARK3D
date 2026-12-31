// Edit Properties of the Spark Vault tab.
#include "pdm_property_edit.hpp"

#include "spark3d/package/property_texts.hpp"

#include <QApplication>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputMethod>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QTableWidget>

#include <algorithm>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using namespace services::pdm;

namespace {

constexpr int kFile = 0;                          // The first column. The others are properties
constexpr int kBeforeRole = Qt::UserRole + 2;     // What the file says now
constexpr int kColumnWidth = 130;

QString Q(const std::string& text) { return QString::fromStdString(text); }

/// Those that most lists of parts have. The others appear when a file has them or the user asks for them.
const char* const kUsual[] = {"Part Number", "Title", "Description", "Stock Number", "Vendor", "Cost", "Project", "Designer"};

} // namespace

PdmPropertyDialog::PdmPropertyDialog(PdmSession& session, const std::vector<Id>& files, Store save, QWidget* parent)
    : PdmListDialog("pdmPropertyDialog", tr("Edit Properties"), session, parent), store_(std::move(save)) {
    auto* about = new QLabel(tr("Click a cell and type. Each file that changes gets a new version. Files that you have checked out are changed on this "
                                "computer, and go into the vault when you check them in."), this);
    about->setWordWrap(true);
    form_->addRow(about);
    AddFill();
    files_ = AddTable("pdmPropertyFiles", {tr("File")});
    files_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    files_->setSelectionBehavior(QAbstractItemView::SelectItems);
    files_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    files_->setWordWrap(false);
    files_->setMinimumHeight(120); // Leaves room for Save above the keyboard of a tablet.
    form_->addRow(files_);
    connect(files_, &QTableWidget::itemClicked, this, [this](QTableWidgetItem* item) { StartTyping(*item); });
    connect(qApp, &QApplication::focusChanged, this, [this]() { UpdateButtons(); }); // See IsTyping
    connect(files_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) { Edited(*item); });
    comment_ = new QLineEdit(this);
    comment_->setObjectName(QStringLiteral("pdmPropertyComment"));
    comment_->setText(tr("Changed properties"));
    auto* row = new QHBoxLayout;
    row->addWidget(comment_, 1);
    AddButton(*row, "pdmPropertySave", tr("Save"), [this]() { return IsTyping() || !Changed().empty(); }, [this]() { SaveAll(); });
    form_->addRow(tr("Comment"), row);
    AddState("pdmPropertyState");
    Finish();
    resize(1040, 600);
    Load<std::vector<Workspace::PropertyFile>>([files](PdmSession::Access& access) { return access.files->PropertiesIn(files); },
                                               [this](const auto& found) { Show(found); }, {});
}

PdmPropertyDialog::~PdmPropertyDialog() {
    disconnect(qApp, nullptr, this, nullptr); // The focus also changes while the cells are deleted.
}

void PdmPropertyDialog::AddFill() {
    property_ = new QComboBox(this);
    property_->setObjectName(QStringLiteral("pdmPropertyName"));
    property_->setEditable(true);
    for (const auto& [shown, key] : package::kPropertyNames) {
        property_->addItem(QString::fromUtf8(shown.data(), static_cast<qsizetype>(shown.size())));
    }
    property_->setCurrentText(QStringLiteral("Vendor"));
    property_->setToolTip(tr("Type another name for a property of your own"));
    value_ = new QLineEdit(this);
    value_->setObjectName(QStringLiteral("pdmPropertyValue"));
    value_->setPlaceholderText(tr("The same text for all files"));
    auto* line = new QHBoxLayout;
    line->addWidget(property_, 1);
    line->addWidget(value_, 2);
    AddButton(*line, "pdmPropertyFill", tr("Fill In"), [this]() { return !found_.empty() && !property_->currentText().trimmed().isEmpty(); }, [this]() { Fill(); });
    form_->addRow(tr("Property"), line);
    connect(property_, &QComboBox::editTextChanged, this, [this]() { UpdateButtons(); });
}

void PdmPropertyDialog::Show(const std::vector<Workspace::PropertyFile>& files) {
    found_ = files;
    int locked = 0;
    {
        const QSignalBlocker quiet(files_);
        files_->setRowCount(0);
        files_->setColumnCount(1);
        for (const auto& [file, problem, texts] : found_) {
            AddLine(*files_, {Q(file.path)}, file.id);
            auto* cell = files_->item(files_->rowCount() - 1, kFile);
            cell->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            if (!problem.empty()) {
                cell->setText(tr("%1 (%2)").arg(Q(file.path), Q(problem)));
                ++locked;
            }
        }
    }
    for (const char* name : kUsual) {
        ColumnFor(QString::fromLatin1(name));
    }
    for (const auto& file : found_) {
        for (const auto& text : file.texts) {
            ColumnFor(Q(text.first));
        }
    }
    files_->resizeColumnToContents(kFile);
    files_->setColumnWidth(kFile, std::min(files_->columnWidth(kFile) + 12, 360));
    if (locked > 0) {
        QMetaObject::invokeMethod(this, [this, locked]() { Say(tr("%n of these files cannot be changed now.", nullptr, locked), false); }, Qt::QueuedConnection);
    }
}

int PdmPropertyDialog::ColumnFor(const QString& property) {
    for (int column = 1; column < files_->columnCount(); ++column) {
        if (files_->horizontalHeaderItem(column)->text().compare(property, Qt::CaseInsensitive) == 0) {
            return column;
        }
    }
    const QSignalBlocker quiet(files_);
    const int column = files_->columnCount();
    files_->insertColumn(column);
    files_->setHorizontalHeaderItem(column, new QTableWidgetItem(property));
    files_->setColumnWidth(column, kColumnWidth);
    for (int row = 0; row < files_->rowCount(); ++row) {
        AddCell(row, column);
    }
    return column;
}

void PdmPropertyDialog::AddCell(int row, int column) {
    const auto& [file, problem, texts] = found_.at(static_cast<std::size_t>(row));
    const auto text = texts.find(files_->horizontalHeaderItem(column)->text().toStdString());
    auto* cell = new QTableWidgetItem(text == texts.end() ? QString() : Q(text->second));
    cell->setData(kBeforeRole, cell->text().trimmed()); // Spaces at the ends alone are no change by the user.
    if (!problem.empty()) {
        cell->setFlags(Qt::ItemIsSelectable);
    }
    files_->setItem(row, column, cell);
}

void PdmPropertyDialog::Edited(QTableWidgetItem& item) {
    if (item.column() == kFile) {
        return;
    }
    const QSignalBlocker quiet(files_);
    auto font = files_->font();
    font.setBold(item.text().trimmed() != item.data(kBeforeRole).toString()); // Shows what Save stores
    item.setFont(font);
    UpdateButtons();
}

/// A click with Ctrl or Shift, or one that ends a drag, chooses files for Fill In.
void PdmPropertyDialog::StartTyping(QTableWidgetItem& item) {
    constexpr auto kNeeded = Qt::ItemIsEditable | Qt::ItemIsEnabled;
    if ((item.flags() & kNeeded) != kNeeded || files_->selectedItems().size() != 1 || QGuiApplication::keyboardModifiers() != Qt::NoModifier) {
        return;
    }
    files_->editItem(&item);
#ifdef Q_OS_ANDROID
    QGuiApplication::inputMethod()->show(); // It comes by itself only for a tap into a field that is there already.
#endif
}

/// Whether a cell is open. Its text counts only when it closes, so Save has to work before.
bool PdmPropertyDialog::IsTyping() const {
    const auto* field = qobject_cast<const QLineEdit*>(QApplication::focusWidget());
    return field && files_ && files_->viewport()->isAncestorOf(field);
}

void PdmPropertyDialog::reject() {
    files_->setCurrentItem(nullptr); // Ends typing
    if (!Changed().empty() &&
        QMessageBox::question(this, windowTitle(), tr("Close without saving what you typed?"), QMessageBox::Discard | QMessageBox::Cancel,
                              QMessageBox::Cancel) != QMessageBox::Discard) {
        return;
    }
    PdmListDialog::reject();
}

void PdmPropertyDialog::Fill() {
    const int column = ColumnFor(property_->currentText().trimmed());
    std::set<int> rows;
    for (const auto* item : files_->selectedItems()) {
        rows.insert(item->row());
    }
    for (int row = 0; row < files_->rowCount(); ++row) {
        // With a single cell chosen, the user was typing there and did not choose files.
        if (found_.at(static_cast<std::size_t>(row)).problem.empty() && (rows.size() < 2 || rows.contains(row))) {
            files_->item(row, column)->setText(value_->text().trimmed());
        }
    }
    files_->scrollToItem(files_->item(0, column));
}

PdmPropertyDialog::Changes PdmPropertyDialog::Changed() const {
    Changes changes;
    for (int row = 0; row < files_->rowCount(); ++row) {
        for (int column = 1; column < files_->columnCount(); ++column) {
            const auto* cell = files_->item(row, column);
            if (const QString text = cell->text().trimmed(); text != cell->data(kBeforeRole).toString()) {
                changes[found_.at(static_cast<std::size_t>(row)).file.id][files_->horizontalHeaderItem(column)->text().toStdString()] = text.toStdString();
            }
        }
    }
    return changes;
}

void PdmPropertyDialog::SaveAll() {
    files_->setCurrentItem(nullptr); // Ends typing
    if (Changed().empty()) {
        Say(tr("Nothing has changed."), false);
        return;
    }
    if (const QString problem = store_(Changed(), comment_->text().trimmed().toStdString()); !problem.isEmpty()) {
        Say(problem, true); // What was typed stays.
        return;
    }
    accept();
}

} // namespace spark3d::ui::desktop
