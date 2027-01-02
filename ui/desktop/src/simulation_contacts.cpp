#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QComboBox>
#include <QLabel>
#include <QSignalBlocker>

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

namespace spark3d::ui::desktop {

using simulation::Contact;
using simulation::ContactKind;

namespace {

constexpr std::array kKinds{ContactKind::Glued, ContactKind::Sliding, ContactKind::Touching, ContactKind::None};

QString Meaning(ContactKind kind) {
    switch (kind) {
    case ContactKind::Glued: return Simulation::tr("They move together over the whole area, as when they are bonded.");
    case ContactKind::Sliding: return Simulation::tr("They slide along each other without friction, but stay together.");
    case ContactKind::Touching: return Simulation::tr("They press on each other, rub, and can come apart. Takes longer.");
    case ContactKind::None: return Simulation::tr("They go through each other as if the other one was not there.");
    }
    return {};
}

bool AreClose(const kernel::BoundingBox& a, const kernel::BoundingBox& b, double gap) {
    return a.min.x <= b.max.x + gap && b.min.x <= a.max.x + gap && a.min.y <= b.max.y + gap && b.min.y <= a.max.y + gap &&
           a.min.z <= b.max.z + gap && b.min.z <= a.max.z + gap;
}

} // namespace

/// The panel for what happens where parts touch
class ContactPanel {
public:
    ContactPanel(Simulation& workspace, int contactId, std::optional<simulation::Study>& study,
                 const std::vector<std::string>& bodies, std::vector<kernel::BoundingBox>& boxes)
        : workspace_(workspace), contactId_(contactId), study_(study), bodies_(bodies), boxes_(boxes) {}

    void Run();

private:
    /// A row of the list: all parts first, then the pairs.
    struct Entry {
        Contact contact;
        bool own = true; // False for a pair that follows the first row
    };

    void FindPairs();
    /// The pairs have one more choice, at the top.
    int Offset();
    void Show();
    void Fill();

    Simulation& workspace_;
    int contactId_;
    std::optional<simulation::Study>& study_;
    const std::vector<std::string>& bodies_;
    std::vector<kernel::BoundingBox>& boxes_;
    std::vector<Entry> entries_;
    QStringList names_;
    std::size_t shown_ = 0;
    int next_ = 0;
    std::optional<ParameterDialog> panel_;
    QComboBox* kind_ = nullptr;
    ValueBox* friction_ = nullptr;
    ValueBox* gap_ = nullptr;
    QLabel* note_ = nullptr;
};

void ContactPanel::Run() {
    entries_ = std::vector<Entry>(1);
    entries_[0].contact.kind = study_->contact;
    entries_[0].contact.friction = study_->friction;
    names_ = QStringList{QObject::tr("All parts that touch")};
    next_ = workspace_.editor_.Get().nextId;
    FindPairs();

    panel_.emplace(QObject::tr("Contacts"), &workspace_.workspace_);
    auto* between = panel_->AddChoice(QStringLiteral("contactBetween"), QObject::tr("Between:"), names_);
    between->setCurrentIndex(static_cast<int>(shown_));
    kind_ = panel_->AddChoice(QStringLiteral("contactKind"), QObject::tr("They are:"), {});
    friction_ = panel_->AddNumber(QStringLiteral("contactFriction"), QObject::tr("Friction:"), {}, 0.0, 0.0, 2.0, 3);
    friction_->setToolTip(QObject::tr("About 0.15 for steel on steel with oil, 0.5 to 0.8 when it is dry"));
    gap_ = panel_->AddLength(QStringLiteral("contactGap"), QObject::tr("Touch up to a gap of:"), study_->contactGap, 0.0, 1000.0);
    gap_->setSpecialValueText(QObject::tr("Automatic"));
    note_ = panel_->AddNote(QStringLiteral("contactNote"));

    QObject::connect(between, &QComboBox::currentIndexChanged, &(*panel_), [&](int row) {
        shown_ = static_cast<std::size_t>(std::max(row, 0));
        Fill();
    });
    QObject::connect(kind_, &QComboBox::currentIndexChanged, &(*panel_), [&](int row) {
        auto& entry = entries_[shown_];
        entry.own = row >= Offset();
        if (entry.own) {
            entry.contact.kind = kKinds.at(static_cast<std::size_t>(row - Offset()));
        }
        Show();
    });
    QObject::connect(friction_, &QDoubleSpinBox::valueChanged, &(*panel_), [&](double value) { entries_[shown_].contact.friction = value; });
    Fill();
    const bool accepted = panel_->Run();
    const double distance = gap_->value();
    workspace_.EndPanel();
    if (!accepted) {
        return;
    }
    study_->contact = entries_[0].contact.kind;
    study_->friction = entries_[0].contact.friction;
    study_->contactGap = distance;
    study_->contacts.clear();
    for (std::size_t i = 1; i < entries_.size(); ++i) {
        if (entries_[i].own) {
            study_->contacts.push_back(entries_[i].contact);
        }
    }
    workspace_.Store(std::move(*study_), next_, QObject::tr("Changed what happens where the parts touch."));
}

void ContactPanel::FindPairs() {
    for (std::size_t a = 0; a < bodies_.size(); ++a) {
        for (std::size_t b = a + 1; b < bodies_.size(); ++b) {
            auto contact = simulation::ContactBetween(*study_, a, b);
            const bool own = std::ranges::find(study_->contacts, contact.id, &Contact::id) != study_->contacts.end();
            if (!own && !AreClose(boxes_[a], boxes_[b], std::max(study_->contactGap, 1.0))) {
                continue;
            }
            if (own && contact.id == contactId_) {
                shown_ = entries_.size();
            }
            contact.id = own ? contact.id : next_++;
            entries_.push_back({contact, own});
            names_ << QObject::tr("%1 and %2").arg(workspace_.workspace_.NameOfPart(bodies_[a]), workspace_.workspace_.NameOfPart(bodies_[b]));
        }
    }
}

int ContactPanel::Offset() {
    return shown_ == 0 ? 0 : 1;
}

void ContactPanel::Show() {
    const auto& entry = entries_[shown_];
    const auto& now = entry.own ? entry.contact : entries_[0].contact;
    panel_->SetShown(friction_, entry.own && now.kind == ContactKind::Touching);
    panel_->SetShown(gap_, shown_ == 0);
    note_->setText(Meaning(now.kind));
}

void ContactPanel::Fill() {
    const QSignalBlocker quietKind(kind_);
    const QSignalBlocker quietFriction(friction_);
    const auto& entry = entries_[shown_];
    kind_->clear();
    if (shown_ > 0) {
        kind_->addItem(QObject::tr("Like all parts that touch"));
    }
    for (const auto each : kKinds) {
        kind_->addItem(QObject::tr(simulation::TitleOf(each)));
    }
    kind_->setCurrentIndex(entry.own ? Offset() + static_cast<int>(std::ranges::find(kKinds, entry.contact.kind) - kKinds.begin()) : 0);
    friction_->setValue(entry.contact.friction);
    Show();
}

void Simulation::OnContacts(int contactId) {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (study->others.empty()) {
        workspace_.Refuse(tr("%1 is about one body only. Add the bodies that it touches with Edit Study.").arg(QString::fromStdString(study->name)));
        return;
    }
    const auto bodies = simulation::BodiesOf(*study);
    std::vector<kernel::BoundingBox> boxes;
    for (const auto& id : bodies) {
        const auto shape = ShapeOfPart(*study, id);
        const auto box = shape ? kernel::KernelAdapter::ComputeBoundingBox(shape.value) : kernel::Result<kernel::BoundingBox>::Failure({});
        boxes.push_back(box ? box.value : kernel::BoundingBox{});
    }
    ContactPanel(*this, contactId, study, bodies, boxes).Run();
}

} // namespace spark3d::ui::desktop
