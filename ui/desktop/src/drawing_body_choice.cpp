#include "drawing_body_choice.hpp"

#include "parameter_dialog.hpp"

#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>
#include <set>

namespace spark3d::ui::desktop {

BodyChoice::BodyChoice(ParameterDialog& panel, const Bodies& bodies, const std::vector<std::string>& chosen)
    : panel_(panel) {
    which_ = panel.AddChoice(QStringLiteral("bodies"), DesktopWorkspace::tr("Bodies:"), {DesktopWorkspace::tr("All"), DesktopWorkspace::tr("Only checked")});
    find_ = panel.AddText(QStringLiteral("findBody"), DesktopWorkspace::tr("Find by name:"), {});
    list_ = panel.AddList(QStringLiteral("bodyList"), DesktopWorkspace::tr("Checked bodies are shown:"), false);
    check_ = panel.AddButton(QStringLiteral("checkBodies"), DesktopWorkspace::tr("Check All in the List"));
    uncheck_ = panel.AddButton(QStringLiteral("uncheckBodies"), DesktopWorkspace::tr("Uncheck All in the List"));
    SetBodies(bodies, chosen);
    QObject::connect(which_, &QComboBox::currentIndexChanged, &panel, [this]() { Show(); });
    QObject::connect(find_, &QLineEdit::textChanged, &panel, [this]() { Filter(); });
    QObject::connect(check_, &QPushButton::clicked, &panel, [this]() { CheckListed(true); });
    QObject::connect(uncheck_, &QPushButton::clicked, &panel, [this]() { CheckListed(false); });
}

void BodyChoice::SetBodies(const Bodies& bodies, const std::vector<std::string>& chosen) {
    const QSignalBlocker quietList(list_);
    const QSignalBlocker quietChoice(which_);
    const QSignalBlocker quietText(find_);
    std::set<std::string> left(chosen.begin(), chosen.end());
    list_->clear();
    for (const auto& body : bodies) {
        auto* row = new QListWidgetItem(body.Label(), list_);
        row->setData(Qt::UserRole, QString::fromStdString(body.id));
        row->setCheckState(left.erase(body.id) > 0 ? Qt::Checked : Qt::Unchecked);
    }
    gone_.assign(left.begin(), left.end());
    which_->setCurrentIndex(chosen.empty() ? 0 : 1);
    find_->clear();
    Show();
}

std::vector<std::string> BodyChoice::Chosen() const {
    if (!IsLimited()) {
        return {};
    }
    std::vector<std::string> out;
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->checkState() == Qt::Checked) {
            out.push_back(list_->item(i)->data(Qt::UserRole).toString().toStdString());
        }
    }
    out.insert(out.end(), gone_.begin(), gone_.end());
    return out;
}

bool BodyChoice::IsLimited() const {
    return which_->currentIndex() == 1;
}

bool BodyChoice::IsMissing() const {
    return IsLimited() && Chosen().empty();
}

QString BodyChoice::Help() {
    return DesktopWorkspace::tr("Check at least one body that the view shows.");
}

void BodyChoice::Filter() {
    const QString text = find_->text().trimmed();
    for (int i = 0; i < list_->count(); ++i) {
        list_->item(i)->setHidden(!list_->item(i)->text().contains(text, Qt::CaseInsensitive));
    }
}

void BodyChoice::CheckListed(bool on) {
    {
        const QSignalBlocker quiet(list_); // One change for all of them
        for (int i = 0; i < list_->count(); ++i) {
            if (!list_->item(i)->isHidden()) {
                list_->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
            }
        }
    }
    list_->viewport()->update();
    emit panel_.ValueChanged();
}

void BodyChoice::Show() {
    Filter();
    panel_.SetShown(which_, list_->count() > 1 || IsLimited());
    for (QWidget* field : {static_cast<QWidget*>(find_), static_cast<QWidget*>(list_), static_cast<QWidget*>(check_), static_cast<QWidget*>(uncheck_)}) {
        panel_.SetShown(field, IsLimited());
    }
}

} // namespace spark3d::ui::desktop
