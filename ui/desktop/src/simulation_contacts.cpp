#include "parameter_dialog.hpp"
#include "simulation.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QComboBox>
#include <QLabel>
#include <QSignalBlocker>

#include <algorithm>
#include <array>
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

    /// A row of the list: all parts first, then the pairs.
    struct Entry {
        Contact contact;
        bool own = true; // False for a pair that follows the first row
    };
    std::vector<Entry> entries(1);
    entries[0].contact.kind = study->contact;
    entries[0].contact.friction = study->friction;
    QStringList names{tr("All parts that touch")};
    std::size_t shown = 0;
    int next = editor_.Get().nextId;
    for (std::size_t a = 0; a < bodies.size(); ++a) {
        for (std::size_t b = a + 1; b < bodies.size(); ++b) {
            auto contact = simulation::ContactBetween(*study, a, b);
            const bool own = std::ranges::find(study->contacts, contact.id, &Contact::id) != study->contacts.end();
            if (!own && !AreClose(boxes[a], boxes[b], std::max(study->contactGap, 1.0))) {
                continue;
            }
            if (own && contact.id == contactId) {
                shown = entries.size();
            }
            contact.id = own ? contact.id : next++;
            entries.push_back({contact, own});
            names << tr("%1 and %2").arg(workspace_.NameOfPart(bodies[a]), workspace_.NameOfPart(bodies[b]));
        }
    }

    ParameterDialog panel(tr("Contacts"), &workspace_);
    auto* between = panel.AddChoice(QStringLiteral("contactBetween"), tr("Between:"), names);
    between->setCurrentIndex(static_cast<int>(shown));
    auto* kind = panel.AddChoice(QStringLiteral("contactKind"), tr("They are:"), {});
    auto* friction = panel.AddNumber(QStringLiteral("contactFriction"), tr("Friction:"), {}, 0.0, 0.0, 2.0, 3);
    friction->setToolTip(tr("About 0.15 for steel on steel with oil, 0.5 to 0.8 when it is dry"));
    auto* gap = panel.AddLength(QStringLiteral("contactGap"), tr("Touch up to a gap of:"), study->contactGap, 0.0, 1000.0);
    gap->setSpecialValueText(tr("Automatic"));
    auto* note = panel.AddNote(QStringLiteral("contactNote"));

    // The pairs have one more choice, at the top.
    const auto offset = [&]() { return shown == 0 ? 0 : 1; };
    const auto show = [&]() {
        const auto& entry = entries[shown];
        const auto& now = entry.own ? entry.contact : entries[0].contact;
        panel.SetShown(friction, entry.own && now.kind == ContactKind::Touching);
        panel.SetShown(gap, shown == 0);
        note->setText(Meaning(now.kind));
    };
    const auto fill = [&]() {
        const QSignalBlocker quietKind(kind);
        const QSignalBlocker quietFriction(friction);
        const auto& entry = entries[shown];
        kind->clear();
        if (shown > 0) {
            kind->addItem(tr("Like all parts that touch"));
        }
        for (const auto each : kKinds) {
            kind->addItem(tr(simulation::TitleOf(each)));
        }
        kind->setCurrentIndex(entry.own ? offset() + static_cast<int>(std::ranges::find(kKinds, entry.contact.kind) - kKinds.begin()) : 0);
        friction->setValue(entry.contact.friction);
        show();
    };
    connect(between, &QComboBox::currentIndexChanged, &panel, [&](int row) {
        shown = static_cast<std::size_t>(std::max(row, 0));
        fill();
    });
    connect(kind, &QComboBox::currentIndexChanged, &panel, [&](int row) {
        auto& entry = entries[shown];
        entry.own = row >= offset();
        if (entry.own) {
            entry.contact.kind = kKinds.at(static_cast<std::size_t>(row - offset()));
        }
        show();
    });
    connect(friction, &QDoubleSpinBox::valueChanged, &panel, [&](double value) { entries[shown].contact.friction = value; });
    fill();
    const bool accepted = panel.Run();
    const double distance = gap->value();
    EndPanel();
    if (!accepted) {
        return;
    }
    study->contact = entries[0].contact.kind;
    study->friction = entries[0].contact.friction;
    study->contactGap = distance;
    study->contacts.clear();
    for (std::size_t i = 1; i < entries.size(); ++i) {
        if (entries[i].own) {
            study->contacts.push_back(entries[i].contact);
        }
    }
    Store(std::move(*study), next, tr("Changed what happens where the parts touch."));
}

} // namespace spark3d::ui::desktop
