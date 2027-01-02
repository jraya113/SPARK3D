#include "advice_list.hpp"

#include "annotation_commands.hpp"
#include "parameter_dialog.hpp"
#include "sign_form.hpp"

#include <QListWidget>
#include <QSignalBlocker>

#include <algorithm>
#include <utility>
#include <variant>

namespace spark3d::ui::desktop {

namespace {

/// Such as "Position" or "Size"
QString KindOf(const mbd::Annotation& item, drawing::DimensionStandard standard) {
    const auto* sign = std::get_if<drawing::Sign>(&item.content);
    const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
    return tolerance ? CharacteristicTitle(tolerance->characteristic, standard) : sign ? SignTitle(*sign)
                                                                                       : AnnotationCommands::tr("Size");
}

QString TextOf(const mbd::Advice& advice, const mbd::PartFeatures& part, drawing::DimensionStandard standard) {
    const auto kind = KindOf(advice.item, standard);
    const auto text = QString::fromStdString(mbd::Describe(advice.item, part, standard)).simplified();
    const auto before = QString::fromStdString(advice.before).simplified();
    const auto reason = QString::fromStdString(advice.reason);
    if (advice.kind == mbd::Advice::Kind::Remove) {
        return AnnotationCommands::tr("Remove: %1 %2. %3").arg(kind, text, reason);
    }
    if (advice.kind == mbd::Advice::Kind::Add) {
        return AnnotationCommands::tr("%1 %2. %3").arg(kind, text, reason);
    }
    if (advice.byHand) {
        return AnnotationCommands::tr("Written by hand: %1 %2. The rules ask for %3. %4").arg(kind, before, text, reason);
    }
    return before == text ? AnnotationCommands::tr("Change: %1 %2, for other faces. %3").arg(kind, text, reason)
                          : AnnotationCommands::tr("Change: %1 %2 to %3. %4").arg(kind, before, text, reason);
}

} // namespace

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
        auto* row = new QListWidgetItem(TextOf(each, part, standard), list_);
        row->setCheckState(each.byHand ? Qt::Unchecked : Qt::Checked);
    }
}

int AdviceList::Count() const {
    int count = 0;
    for (int i = 0; i < list_->count(); ++i) {
        count += list_->item(i)->checkState() == Qt::Checked ? 1 : 0;
    }
    return count;
}

bool AdviceList::HasOnlyByHand() const {
    return !advice_.empty() && std::all_of(advice_.begin(), advice_.end(), [](const auto& each) { return each.byHand; });
}

mbd::AnnotationSet AdviceList::With(mbd::AnnotationSet set) const {
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->checkState() == Qt::Checked) {
            mbd::Apply(set, advice_[static_cast<std::size_t>(i)]);
        }
    }
    return set;
}

} // namespace spark3d::ui::desktop
