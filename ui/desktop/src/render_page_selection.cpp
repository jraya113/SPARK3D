// The selected parts and the materials on them.
#include "render_page.hpp"

#include "render_canvas.hpp"
#include "render_page_parts.hpp"

#include <QCheckBox>
#include <QFileInfo>
#include <QPushButton>
#include <QTreeWidget>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

constexpr const char* kMixed = "*"; // No material has this ID

} // namespace

// --- Selection ---

const RenderPage::Body* RenderPage::FindBody(const std::string& id) const {
    const auto body = std::find_if(bodies_.begin(), bodies_.end(), [&id](const Body& b) { return b.id == id; });
    return body == bodies_.end() ? nullptr : &*body;
}

RenderTarget RenderPage::PartWithFace(const Body& body, int face) {
    RenderTarget target{body.id};
    for (const auto& part : body.parts) { // The inner ones come later.
        if (face >= part.firstFace && face < part.endFace) {
            target.part = part.path;
        }
    }
    return target;
}

void RenderPage::OnClicked(double x, double y, bool add) {
    if (!prepared_) {
        return;
    }
    const QRectF place = canvas_->PictureRect();
    const auto hit = render::PickInPicture(*prepared_, CurrentCamera(), place.width() / place.height(), x, y);
    const auto* body = hit ? FindBody(hit->bodyId) : nullptr;
    if (!body) {
        if (!add) {
            Select({});
        }
        return;
    }
    RenderTarget target = PartWithFace(*body, hit->face);
    if (const auto index = static_cast<std::size_t>(std::max(0, hit->face)); singleFaces_->isChecked() && index < body->faces.size()) {
        target = {body->id, {}, body->faces[index]};
    }
    if (add || several_->isChecked()) {
        Toggle(target);
    } else {
        Select({target});
    }
}

void RenderPage::Toggle(const RenderTarget& target) {
    auto targets = selected_;
    if (targets.erase(target) == 0) {
        targets.insert(target);
    }
    Select(std::move(targets));
}

void RenderPage::Select(const std::string& bodyId, const std::string& faceId) {
    Select(bodyId.empty() ? std::set<RenderTarget>{} : std::set<RenderTarget>{{bodyId, {}, faceId}});
}

void RenderPage::Select(std::set<RenderTarget> targets) {
    selected_ = std::move(targets);
    ShowSettings();
    MarkSelection();
}

std::set<RenderTarget> RenderPage::CopiesOfSelection() const {
    std::set<std::string> kinds;
    const auto each = [this](const auto& use) {
        for (const auto& body : bodies_) {
            use(RenderTarget{body.id}, body.kind);
            for (const auto& part : body.parts) {
                use(RenderTarget{body.id, part.path}, part.kind);
            }
        }
    };
    each([&](const RenderTarget& target, const std::string& kind) {
        if (selected_.contains(target)) {
            kinds.insert(kind);
        }
    });
    std::set<RenderTarget> out;
    if (!kinds.empty()) {
        each([&](const RenderTarget& target, const std::string& kind) {
            if (kinds.contains(kind)) {
                out.insert(target);
            }
        });
    }
    return out;
}

void RenderPage::SelectCopies() {
    auto targets = selected_;
    targets.merge(CopiesOfSelection());
    Select(std::move(targets));
}

// --- The list of parts ---

void RenderPage::FillPartList() {
    const bool wasFilling = std::exchange(filling_, true);
    std::vector<std::pair<RenderTarget, QString>> rows{{{}, tr("All parts")}};
    std::vector<int> depths{0};
    for (const auto& body : bodies_) {
        rows.push_back({{body.id}, body.name});
        depths.push_back(0);
        for (const auto& part : body.parts) {
            rows.push_back({{body.id, part.path}, part.name});
            depths.push_back(part.depth + 1);
        }
    }
    const bool same = std::equal(rows.begin(), rows.end(), partItems_.begin(), partItems_.end(), [](const auto& row, const QTreeWidgetItem* item) {
        return row.first == TargetOf(*item) && row.second == item->text(0);
    });
    if (!same) {
        partItems_.clear();
        parts_->clear();
        std::vector<QTreeWidgetItem*> around; // The last row of each depth
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto depth = static_cast<std::size_t>(depths[i]);
            around.resize(std::min(around.size(), depth));
            auto* item = around.empty() ? new QTreeWidgetItem(parts_) : new QTreeWidgetItem(around.back());
            item->setText(0, rows[i].second);
            item->setToolTip(0, rows[i].second);
            item->setData(0, kBodyRole, QString::fromStdString(rows[i].first.body));
            item->setData(0, kPartRole, QString::fromStdString(rows[i].first.part));
            around.push_back(item);
            partItems_.push_back(item);
        }
    }
    // A single part needs no list.
    const bool several = rows.size() > 2;
    for (QWidget* input : {static_cast<QWidget*>(parts_), static_cast<QWidget*>(copies_), static_cast<QWidget*>(several_)}) {
        input->setVisible(several);
    }
    if (!several) {
        several_->setChecked(false);
    }
    filling_ = wasFilling;
}

void RenderPage::ShowPartList() {
    const bool wasFilling = std::exchange(filling_, true);
    QTreeWidgetItem* first = nullptr;
    for (auto* item : partItems_) {
        const RenderTarget target = TargetOf(*item);
        const QString material = NameOfMaterial(MaterialIdOf(settings_, target));
        if (item->text(1) != material) {
            item->setText(1, material);
            item->setToolTip(1, material);
        }
        const bool selected = target.body.empty() ? selected_.empty() : selected_.contains(target);
        if (item->isSelected() != selected) {
            item->setSelected(selected);
        }
        first = !first && selected ? item : first;
    }
    if (first && parts_->currentItem() && !parts_->currentItem()->isSelected()) {
        parts_->setCurrentItem(first, 0, QItemSelectionModel::NoUpdate);
        parts_->scrollToItem(first);
    }
    copies_->setEnabled(CopiesOfSelection().size() > selected_.size());
    filling_ = wasFilling;
}

void RenderPage::OnPartListClicked() {
    if (filling_) {
        return;
    }
    std::set<RenderTarget> targets;
    for (const auto* item : parts_->selectedItems()) {
        targets.insert(TargetOf(*item));
    }
    // "All parts" goes with nothing else. The row that was clicked last counts.
    const auto* current = parts_->currentItem();
    if (current && current->isSelected() && TargetOf(*current).body.empty()) {
        targets.clear();
    }
    targets.erase(RenderTarget{});
    Select(std::move(targets));
}

QString RenderPage::NameOfSelection() const {
    if (selected_.empty()) {
        return bodies_.size() > 1 ? tr("all parts. Select one in the list or the picture to change only that one")
                                  : tr("all bodies. Select one in the picture to change only that one");
    }
    if (selected_.size() > 1) {
        const bool faces = std::any_of(selected_.begin(), selected_.end(), [](const RenderTarget& t) { return !t.face.empty(); });
        return faces ? tr("%1 faces and parts").arg(selected_.size()) : tr("%1 parts").arg(selected_.size());
    }
    const auto& target = *selected_.begin();
    const auto* body = FindBody(target.body);
    if (!body) {
        return {};
    }
    const auto part = std::find_if(body->parts.begin(), body->parts.end(), [&](const RenderPart& p) { return p.path == target.part; });
    if (part != body->parts.end()) {
        return tr("%1 in %2").arg(part->name, body->name);
    }
    return target.face.empty() ? body->name : tr("one face of %1").arg(body->name);
}

std::string RenderPage::MaterialIdOf(const RenderSettings& settings, const RenderTarget& target) const {
    const auto usual = [](const std::string& id) { return id == kModelMaterial ? std::string() : id; };
    if (target.body.empty()) {
        return usual(settings.material);
    }
    std::string path = target.part;
    if (!target.face.empty()) {
        if (const auto face = settings.faceMaterials.find({target.body, target.face}); face != settings.faceMaterials.end()) {
            return usual(face->second);
        }
        const auto* body = FindBody(target.body);
        path = body ? PartWithFace(*body, IndexOf(body->faces, target.face)).part : std::string();
    }
    while (!path.empty()) {
        if (const auto part = settings.partMaterials.find({target.body, path}); part != settings.partMaterials.end()) {
            return usual(part->second);
        }
        const auto slash = path.rfind('/');
        path = slash == std::string::npos ? std::string() : path.substr(0, slash);
    }
    const auto body = settings.bodyMaterials.find(target.body);
    return usual(body == settings.bodyMaterials.end() ? settings.material : body->second);
}

std::string RenderPage::MaterialOfSelection() const {
    if (selected_.empty()) {
        return MaterialIdOf(settings_, {});
    }
    const std::string first = MaterialIdOf(settings_, *selected_.begin());
    const bool same = std::all_of(selected_.begin(), selected_.end(), [&](const RenderTarget& target) { return MaterialIdOf(settings_, target) == first; });
    return same ? first : kMixed;
}

QString RenderPage::NameOfMaterial(const std::string& id) const {
    if (id.starts_with(kFolderMaterial)) {
        return QFileInfo(QString::fromStdString(id.substr(std::string_view(kFolderMaterial).size()))).fileName();
    }
    const auto* known = id.empty() ? nullptr : render::FindMaterial(id);
    return known ? QString::fromStdString(known->name) : tr("As in the model");
}

void RenderPage::ApplyMaterial(const std::string& materialId) {
    RenderSettings changed = settings_;
    if (selected_.empty()) {
        changed.material = materialId;
        changed.bodyMaterials.clear();
        changed.partMaterials.clear();
        changed.faceMaterials.clear();
    }
    for (const auto& target : selected_) { // A part comes after what it is in.
        if (target.face.empty()) {
            const auto* body = FindBody(target.body);
            std::erase_if(changed.partMaterials, [&](const auto& entry) {
                return entry.first.first == target.body && (target.part.empty() || IsWithin(entry.first.second, target.part));
            });
            std::erase_if(changed.faceMaterials, [&](const auto& entry) {
                return entry.first.first == target.body &&
                       (target.part.empty() || (body && IsWithin(PartWithFace(*body, IndexOf(body->faces, entry.first.second)).part, target.part)));
            });
        }
        const auto set = [&](const std::string& id) {
            const auto put = [&id](auto& materials, const auto& key) {
                materials.erase(key);
                if (!id.empty()) {
                    materials[key] = id;
                }
            };
            if (!target.face.empty()) {
                put(changed.faceMaterials, std::pair(target.body, target.face));
            } else if (!target.part.empty()) {
                put(changed.partMaterials, std::pair(target.body, target.part));
            } else {
                put(changed.bodyMaterials, target.body);
            }
        };
        set(materialId);
        if (materialId.empty() && !MaterialIdOf(changed, target).empty()) {
            set(kModelMaterial); // Otherwise it would get the material of what is around it.
        }
    }
    Change(changed, {});
}

void RenderPage::MarkSelection() {
    if (selected_.empty() || !prepared_ || quick_) {
        canvas_->ShowMark({});
        return;
    }
    const QRectF place = canvas_->PictureRect();
    constexpr int kStep = 3;
    const int width = static_cast<int>(place.width()) / kStep;
    const int height = static_cast<int>(place.height()) / kStep;
    if (width < 3 || height < 3) {
        return;
    }
    // Which of the selected things each face belongs to, from 1
    std::map<std::string, std::vector<int>> wanted;
    int count = 0;
    for (const auto& target : selected_) {
        ++count;
        const auto* body = FindBody(target.body);
        if (!body) {
            continue;
        }
        auto& faces = wanted.try_emplace(body->id, body->faces.size(), 0).first->second;
        const auto fill = [&](int first, int end) { std::fill(faces.begin() + first, faces.begin() + end, count); };
        if (const int face = IndexOf(body->faces, target.face); face >= 0) {
            fill(face, face + 1);
        } else if (target.part.empty()) {
            fill(0, static_cast<int>(faces.size()));
        }
        for (const auto& part : body->parts) {
            if (part.path == target.part) {
                fill(part.firstFace, part.endFace);
            }
        }
    }
    std::vector<int> inside(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    const auto at = [width](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };
    const auto camera = CurrentCamera();
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto hit = render::PickInPicture(*prepared_, camera, place.width() / place.height(), (x + 0.5) / width, (y + 0.5) / height);
            if (const auto body = hit ? wanted.find(hit->bodyId) : wanted.end(); body != wanted.end() && hit->face >= 0) {
                const auto face = static_cast<std::size_t>(hit->face);
                inside[at(x, y)] = face < body->second.size() ? body->second[face] : 0;
            }
        }
    }
    QImage mark(width, height, QImage::Format_ARGB32_Premultiplied);
    mark.fill(Qt::transparent);
    const QRgb color = qPremultiply(qRgba(0x1e, 0x88, 0xff, 230));
    for (int y = 1; y + 1 < height; ++y) {
        for (int x = 1; x + 1 < width; ++x) {
            const int own = inside[at(x, y)];
            if (own != 0 && (inside[at(x - 1, y)] != own || inside[at(x + 1, y)] != own || inside[at(x, y - 1)] != own || inside[at(x, y + 1)] != own)) {
                mark.setPixel(x, y, color);
            }
        }
    }
    canvas_->ShowMark(mark);
}

} // namespace spark3d::ui::desktop
