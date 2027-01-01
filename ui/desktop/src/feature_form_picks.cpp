// The fields of a form for faces and bodies.
#include "feature_form.hpp"

#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/fastener_places.hpp"

#include <QPushButton>

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::FeatureNode;

// --- Picks ---

PickField* FeatureForm::Pick(const char* name, const QString& label, const QString& request, std::vector<Kind> kinds,
                             bool many, bool optional) {
    PickField field;
    field.request = request;
    field.kinds = std::move(kinds);
    field.many = many;
    field.optional = optional;
    if (field.Takes(offered_.kind) && !optional) {
        for (const auto& item : offeredItems_) {
            if (field.Takes(item.kind) && item.bodyId == offered_.bodyId) {
                field.items.push_back(item);
            }
        }
        if (!many) {
            field.items = {offered_};
        }
        offered_ = {};
    }
    return panel_.AddPickField(QString::fromLatin1(name), label, std::move(field));
}

void FeatureForm::Fill(PickField* field, Kind kind, const std::string& bodyId, const std::vector<std::string>& ids) {
    std::vector<viewport::SelectionInfo> items = field->items;
    for (const auto& id : ids) {
        viewport::SelectionInfo item{kind, kind == Kind::Body ? id : bodyId, kind == Kind::Body ? std::string() : id, -1, id};
        if (kind != Kind::Body) {
            const auto index = kind == Kind::Face ? workspace_.session_.ResolveFaceIndex(bodyId, document::WithoutPoint(id))
                                                  : workspace_.session_.ResolveEdgeIndex(bodyId, document::WithoutPoint(id));
            if (!index) {
                continue; // The model has changed. The user can pick another one.
            }
            item.occtIndex = *index;
        } else if (!workspace_.session_.GetBodyShape(id)) {
            continue;
        }
        items.push_back(std::move(item));
    }
    panel_.SetItems(field, std::move(items));
}

void FeatureForm::AddEqualHoles(PickField* field, std::function<bool()> isUsed) {
    auto* button = panel_.AddButton(QStringLiteral("equalHoles"), Tr("Select Equal Holes"));
    button->setToolTip(Tr("Adds all holes of the same size that open on the same level"));
    connect(button, &QPushButton::clicked, this, [this, field]() {
        const auto picked = field->items;
        for (const auto& item : picked) {
            std::vector<std::string> added;
            for (const auto& equal : document::EqualPlaces(workspace_.session_, {item.bodyId, document::WithoutPoint(item.subId)})) {
                if (std::ranges::none_of(field->items, [&](const auto& known) { return known.subId == equal.itemId; })) {
                    added.push_back(equal.itemId);
                }
            }
            Fill(field, item.kind, item.bodyId, added);
        }
        panel_.Activate(field); // Shows them in the view, and takes more.
        emit panel_.ValueChanged();
    });
    OnChange([this, button, field, isUsed = std::move(isUsed)]() { panel_.SetShown(button, isUsed() && !field->items.empty()); });
}

PickField* FeatureForm::TargetFace(const QString& request) {
    auto* face = Pick("face", Tr("Face:"), request, {Kind::Face});
    if (!start_.targetFaceId.empty()) {
        Fill(face, Kind::Face, start_.targetBodyId, {start_.targetFaceId});
    }
    OnRead([face](FeatureNode& f) {
        if (face->shown) {
            f.targetBodyId = face->BodyId();
            f.targetFaceId = face->FirstId();
        } else {
            f.targetFaceId.clear();
        }
    });
    return face;
}

PickField* FeatureForm::TargetFaces(const QString& label, const QString& request) {
    auto* faces = Pick("faces", label, request, {Kind::Face}, true);
    Fill(faces, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    OnRead([faces](FeatureNode& f) {
        f.targetBodyId = faces->BodyId();
        f.targetFaceIds = faces->Ids(Kind::Face);
    });
    return faces;
}

PickField* FeatureForm::TargetBody(const QString& request) {
    auto* body = Pick("targetBody", Tr("Body:"), request, {Kind::Body});
    const auto bodies = workspace_.session_.ListBodies();
    if (!start_.targetBodyId.empty()) {
        Fill(body, Kind::Body, {}, {start_.targetBodyId});
    } else if (body->items.empty() && offered_.kind != Kind::None) {
        Fill(body, Kind::Body, {}, {offered_.bodyId}); // The body of the selected face or edge
        offered_ = {};
    } else if (body->items.empty() && bodies.size() == 1) {
        Fill(body, Kind::Body, {}, {bodies.front().id});
    }
    OnRead([body](FeatureNode& f) {
        if (body->shown) {
            f.targetBodyId = body->BodyId();
        }
    });
    return body;
}

PickField* FeatureForm::TargetBodies(const QString& request) {
    PickField wanted;
    wanted.request = request;
    wanted.kinds = {Kind::Body};
    wanted.many = wanted.manyBodies = true;
    std::ranges::copy_if(offeredItems_, std::back_inserter(wanted.items), [](const auto& item) { return item.kind == Kind::Body; });
    if (wanted.items.empty() && offered_.kind != Kind::None && !offered_.bodyId.empty()) {
        wanted.items = {{Kind::Body, offered_.bodyId, {}, -1, offered_.bodyId}}; // The body of the selected face or edge
    }
    offered_ = {};
    auto* bodies = panel_.AddPickField(QStringLiteral("targetBody"), Tr("Bodies:"), std::move(wanted));
    if (const auto all = workspace_.session_.ListBodies(); bodies->items.empty() && all.size() == 1) {
        Fill(bodies, Kind::Body, {}, {all.front().id});
    }
    OnRead([bodies](FeatureNode& f) { f.targetBodyId = bodies->BodyId(); });
    return bodies;
}

PickField* FeatureForm::ToolFace(const char* name, const QString& label, const QString& request, bool optional) {
    auto* face = Pick(name, label, request, {Kind::Face}, false, optional);
    if (!start_.toolFaceId.empty()) {
        Fill(face, Kind::Face, start_.toolBodyId, {start_.toolFaceId});
    }
    OnRead([face](FeatureNode& f) {
        f.toolBodyId = face->shown ? face->BodyId() : std::string();
        f.toolFaceId = face->shown ? face->FirstId() : std::string();
    });
    return face;
}

} // namespace spark3d::ui::desktop
