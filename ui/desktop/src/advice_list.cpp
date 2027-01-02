#include "advice_list.hpp"

#include "annotation_commands.hpp"
#include "parameter_dialog.hpp"
#include "sign_form.hpp"

#include <QListWidget>
#include <QSignalBlocker>

#include <utility>
#include <variant>

namespace spark3d::ui::desktop {

AdviceList::AdviceList(ParameterDialog& panel, const QString& label, int height, std::function<void()> changed)
    : list_(panel.AddList(QStringLiteral("suggestions"), label, false)) {
    list_->setWordWrap(true);
    list_->setFixedHeight(height);
    // A check mark changes what is added, and not the suggestions. They would all be checked again.
    QObject::disconnect(list_, &QListWidget::itemChanged, &panel, &ParameterDialog::ValueChanged);
    QObject::connect(list_, &QListWidget::itemChanged, &panel, std::move(changed));
}

void AdviceList::Fill(std::vector<mbd::Advice> advice, const mbd::PartFeatures& part, drawing::DimensionStandard standard) {
    advice_ = std::move(advice);
    const QSignalBlocker quiet(list_);
    list_->clear();
    for (const auto& each : advice_) {
        const auto* sign = std::get_if<drawing::Sign>(&each.item.content);
        const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
        QString kind = AnnotationCommands::tr("Size");
        if (tolerance) {
            kind = CharacteristicTitle(tolerance->characteristic, standard);
        } else if (sign) {
            kind = SignTitle(*sign);
        }
        const QString text = QString::fromStdString(mbd::Describe(each.item, part, standard)).simplified();
        auto* row = new QListWidgetItem(AnnotationCommands::tr("%1 %2. %3").arg(kind, text, QString::fromStdString(each.reason)), list_);
        row->setCheckState(Qt::Checked);
    }
}

mbd::AnnotationSet AdviceList::With(mbd::AnnotationSet set) const {
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->checkState() == Qt::Checked) {
            auto item = advice_[static_cast<std::size_t>(i)].item;
            item.id = set.nextId++;
            set.items.push_back(std::move(item));
        }
    }
    return set;
}

} // namespace spark3d::ui::desktop
