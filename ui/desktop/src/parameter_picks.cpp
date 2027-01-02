// The fields of a panel that hold parts of the model.
#include "parameter_dialog.hpp"

#include "parameter_dialog_parts.hpp"

#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QToolButton>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

/// What a field holds, such as "3 edges of Solid1".
QString Describe(const PickField& field, const QWidget* panel) {
    const auto nameOf = [panel](const std::string& body) {
        const auto* workspace = WorkspaceOf(panel);
        return workspace ? workspace->NameOfPart(body) : QString::fromStdString(body);
    };
    using viewport::SelectionKind;
    const auto count = [&](SelectionKind kind) {
        return static_cast<int>(std::count_if(field.items.begin(), field.items.end(),
                                              [kind](const auto& item) { return item.kind == kind; }));
    };
    const auto tr = [](const char* text, int n) { return ParameterDialog::tr(text, nullptr, n).arg(n); };
    if (field.mixed && field.manyBodies && field.kinds.size() > 1) {
        const int all = static_cast<int>(field.items.size());
        return all == 1 ? ParameterDialog::tr("1 item") : tr("%1 items", all);
    }
    if (const int areas = count(SelectionKind::Area); areas > 0) {
        return areas == 1 ? ParameterDialog::tr("1 profile") : tr("%1 profiles", areas);
    }
    if (count(SelectionKind::Datum) > 0) {
        return QString::fromStdString(field.items.back().label);
    }
    if (const std::string& id = field.FirstId(); field.items.size() == 1 && id.find('#') != std::string::npos) {
        return (id.ends_with(":center")   ? ParameterDialog::tr("Center on %1")
                : id.ends_with(":middle") ? ParameterDialog::tr("Middle of an edge of %1")
                                          : ParameterDialog::tr("Corner of %1"))
            .arg(nameOf(field.BodyId()));
    }
    QStringList parts;
    if (const int bodies = count(SelectionKind::Body); bodies > 0) {
        QStringList names;
        for (const auto& item : field.items) {
            names << nameOf(item.bodyId);
        }
        return bodies <= 3 ? names.join(QStringLiteral(", ")) : tr("%1 bodies", bodies);
    }
    if (const int faces = count(SelectionKind::Face); faces > 0) {
        parts << (faces == 1 ? ParameterDialog::tr("1 face") : tr("%1 faces", faces));
    }
    if (const int edges = count(SelectionKind::Edge); edges > 0) {
        parts << (edges == 1 ? ParameterDialog::tr("1 edge") : tr("%1 edges", edges));
    }
    const QString all = parts.join(ParameterDialog::tr(" and "));
    if (std::ranges::any_of(field.items, [&](const auto& item) { return item.bodyId != field.BodyId(); })) {
        return all;
    }
    return ParameterDialog::tr("%1 of %2").arg(all,
                                               nameOf(field.BodyId()));
}

/// Shortens its text to the room there is, so that a long request does not push fields out of the panel.
class PickButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
    [[nodiscard]] QSize minimumSizeHint() const override { return {60, QToolButton::minimumSizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override {
        constexpr int kEdges = 20; // Of the style sheet
        QStylePainter painter(this);
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.text = option.fontMetrics.elidedText(option.text, Qt::ElideRight, width() - kEdges);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }
};

/// When one item has come to those of the field and means the same as one of them, both go. True when they did.
bool TakeOutTwin(const PickField& field, std::vector<viewport::SelectionInfo>& taken) {
    if (!field.sameAs || taken.size() != field.items.size() + 1 || !std::equal(field.items.begin(), field.items.end(), taken.begin())) {
        return false;
    }
    const auto twin = field.sameAs(field.items, taken.back());
    if (twin) {
        taken.pop_back();
        taken.erase(taken.begin() + static_cast<std::ptrdiff_t>(*twin));
    }
    return twin.has_value();
}

} // namespace

bool PickField::Takes(viewport::SelectionKind kind) const {
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

std::vector<std::string> PickField::Ids(viewport::SelectionKind kind) const {
    std::vector<std::string> ids;
    for (const auto& item : items) {
        if (item.kind == kind) {
            ids.push_back(kind == viewport::SelectionKind::Body ? item.bodyId : item.subId);
        }
    }
    return ids;
}

void ParameterDialog::AddPick(
    const QString& label, const QString& request, std::function<QString()> current) {
    const Section before = std::exchange(section_, Section::Input);
    auto* value = new QLabel(this);
    value->setObjectName(QStringLiteral("pick"));
    value->setWordWrap(true);
    Form()->addRow(label, value);
    section_ = before;
    picks_.push_back({value, request, std::move(current)});
    RefreshPicks();
}

void ParameterDialog::RefreshPicks() {
    for (const auto& pick : picks_) {
        const QString name = pick.current();
        pick.value->setText(name.isEmpty() ? pick.request : name);
        pick.value->setProperty("missing", name.isEmpty());
        pick.value->style()->unpolish(pick.value);
        pick.value->style()->polish(pick.value);
    }
    UpdateButtons();
}

void ParameterDialog::UpdateButtons() {
    ok_->setEnabled(IsComplete());
    repeat_->setEnabled(IsComplete());
}

bool ParameterDialog::IsComplete() const {
    return std::all_of(picks_.begin(), picks_.end(), [](const auto& pick) { return !pick.current().isEmpty(); }) &&
           std::all_of(fields_.begin(), fields_.end(), [](const auto& field) {
               return field->optional || !field->shown || !field->items.empty();
           });
}

QString ParameterDialog::Prompt() const {
    if (active_ && active_->shown && (active_->items.empty() || borrowed_)) {
        return active_->request;
    }
    for (const auto& field : fields_) {
        if (field->shown && !field->optional && field->items.empty()) {
            return field->request;
        }
    }
    for (const auto& pick : picks_) {
        if (pick.current().isEmpty()) {
            return pick.request;
        }
    }
    return {};
}

PickField* ParameterDialog::AddPickField(const QString& name, const QString& label, PickField field) {
    const Section before = std::exchange(section_, Section::Input);
    fields_.push_back(std::make_unique<PickField>(std::move(field)));
    auto* added = fields_.back().get();
    added->button = new PickButton(this);
    added->button->setObjectName(name);
    added->button->setProperty("pickField", true);
    added->button->setCheckable(true);
    added->button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    added->button->setFocusPolicy(Qt::NoFocus);
    connect(added->button, &QToolButton::clicked, this, [this, added]() { Activate(added); });
    Form()->addRow(label, added->button);
    section_ = before;
    ShowField(*added);
    if (!active_ && added->items.empty()) {
        Activate(added);
    }
    UpdateButtons();
    return added;
}

void ParameterDialog::SetItems(PickField* field, std::vector<viewport::SelectionInfo> items) {
    field->items = std::move(items);
    ShowField(*field);
    if (active_ == field && !field->items.empty()) {
        Activate(nullptr); // The next empty field, or else the first one, takes over.
    }
    UpdateButtons();
}

void ParameterDialog::ShowField(PickField& field) {
    const bool empty = field.items.empty();
    field.button->setText(empty ? field.request : Describe(field, this));
    field.button->setToolTip(field.request);
    field.button->setProperty("missing", empty && !field.optional);
    field.button->style()->unpolish(field.button);
    field.button->style()->polish(field.button);
}

void ParameterDialog::Borrow(PickField field, std::function<void(const std::vector<viewport::SelectionInfo>&)> taken) {
    if (!borrowed_) {
        before_ = active_;
    }
    borrowed_ = std::make_unique<PickField>(std::move(field));
    taken_ = std::move(taken);
    active_ = borrowed_.get();
    for (const auto& other : fields_) {
        other->button->setChecked(false);
    }
}

void ParameterDialog::GiveBack() {
    if (borrowed_) {
        Activate(before_);
        if (!active_) {
            emit PickingEnded();
        }
    }
}

void ParameterDialog::Activate(PickField* field) {
    borrowed_.reset();
    active_ = field;
    for (const auto& other : fields_) {
        other->button->setChecked(other.get() == field);
    }
    if (field) {
        emit FieldActivated();
    }
}

void ParameterDialog::TakeSelection(const std::vector<viewport::SelectionInfo>& items) {
    if (!active_) {
        return;
    }
    std::vector<viewport::SelectionInfo> taken;
    for (const auto& item : items) {
        // One feature changes one body.
        if (active_->Takes(item.kind) && (active_->manyBodies || item.bodyId == items.back().bodyId)) {
            taken.push_back(item);
        }
    }
    if (!active_->many && taken.size() > 1) {
        taken = {taken.back()};
    }
    if (taken == active_->items) {
        return;
    }
    const bool isTakenOut = TakeOutTwin(*active_, taken);
    if (items.empty() && !active_->many && !active_->optional && !borrowed_) {
        emit FieldActivated(); // A click beside the model leaves what the command needs, and shows it again.
        return;
    }
    active_->items = std::move(taken);
    if (borrowed_) {
        const auto tell = taken_; // It may give the field back.
        const auto now = active_->items;
        tell(now);
        return;
    }
    ShowField(*active_);
    UpdateButtons();
    if ((!active_->many || active_->goesOn) && !active_->items.empty()) {
        const auto next = std::find_if(fields_.begin(), fields_.end(), [](const auto& field) {
            return field->shown && !field->optional && field->items.empty();
        });
        if (next != fields_.end()) {
            Activate(next->get());
        }
    }
    emit ValueChanged();
    if (isTakenOut && active_) {
        emit FieldActivated(); // The view still shows both.
    }
}

} // namespace spark3d::ui::desktop
