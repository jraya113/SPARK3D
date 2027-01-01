#include "body_groups.hpp"

#include "bead_look.hpp"
#include "thread_look.hpp"

#include <vtkAbstractMapper.h>
#include <vtkActor.h>
#include <vtkCellArray.h>
#include <vtkDataArray.h>
#include <vtkFloatArray.h>
#include <vtkMath.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPlaneCollection.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkTexture.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace spark3d::viewport {

namespace {

/// A group holds no more points than this, so that a change of one body is quick to follow.
constexpr vtkIdType kMostPoints = 250000;
/// A body that changed twice within so many pictures is on the move.
constexpr std::uint64_t kRest = 12;

using Matrix = std::array<double, 16>;

/// Everything that has to be the same for actors that share one mesh.
struct Look {
    std::vector<double> numbers;
    std::vector<const void*> objects; // Clipping planes and textures

    friend auto operator<=>(const Look&, const Look&) = default;
};

/// What an actor shows now.
struct Seen {
    std::optional<Look> look; // None: it has to draw itself, or there is nothing to draw
    std::optional<Matrix> place;
    vtkPolyData* mesh = nullptr;
    vtkMTimeType meshTime = 0;

    friend bool operator==(const Seen&, const Seen&) = default;
};

/// A mapper looks for colors by default, but most bodies have none.
bool HasOwnColors(vtkMapper* mapper) {
    int isOfCells = 0;
    return mapper->GetScalarVisibility() != 0 && vtkAbstractMapper::GetAbstractScalars(mapper->GetInput(), mapper->GetScalarMode(), mapper->GetArrayAccessMode(),
                                                                                      mapper->GetArrayId(), mapper->GetArrayName(), isOfCells) != nullptr;
}

/// The color of each point, when the actor takes its colors from there as they are. Null otherwise.
vtkUnsignedCharArray* PointColors(vtkMapper* mapper, vtkPolyData* mesh) {
    if (mapper->GetScalarMode() != VTK_SCALAR_MODE_USE_POINT_FIELD_DATA || mapper->GetColorMode() != VTK_COLOR_MODE_DIRECT_SCALARS ||
        !mapper->GetArrayName()) {
        return nullptr;
    }
    auto* colors = vtkArrayDownCast<vtkUnsignedCharArray>(mesh->GetPointData()->GetArray(mapper->GetArrayName()));
    return colors && colors->GetNumberOfComponents() == 3 && colors->GetNumberOfTuples() == mesh->GetNumberOfPoints() ? colors : nullptr;
}

Seen See(FaceActor* actor) {
    Seen seen;
    auto* mapper = vtkPolyDataMapper::SafeDownCast(actor->GetMapper());
    if (!mapper || actor->GetVisibility() == 0 || !actor->IsDrawn()) {
        return seen;
    }
    vtkProperty* look = actor->GetProperty();
    if (look->GetOpacity() < 1.0 || look->GetRepresentation() != VTK_SURFACE || look->GetEdgeVisibility() != 0 || actor->GetTexture() ||
        actor->GetBackfaceProperty()) {
        return seen;
    }
    mapper->Update();
    vtkPolyData* mesh = mapper->GetInput();
    if (!mesh || mesh->GetNumberOfPoints() == 0 || mesh->GetNumberOfVerts() > 0 || mesh->GetNumberOfStrips() > 0) {
        return seen;
    }
    const bool hasColors = HasOwnColors(mapper);
    if (hasColors && !PointColors(mapper, mesh)) {
        return seen;
    }
    auto* normals = mesh->GetPointData()->GetNormals();
    if (normals && normals->GetNumberOfTuples() != mesh->GetNumberOfPoints()) {
        return seen;
    }
    seen.mesh = mesh;
    seen.meshTime = mesh->GetMTime();
    if (const vtkMatrix4x4* user = actor->GetUserMatrix()) {
        std::copy_n(user->GetData(), 16, seen.place.emplace().begin());
        const Matrix& m = *seen.place;
        const std::array<std::array<double, 3>, 3> turn{{{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}}};
        if (vtkMath::Determinant3x3(turn[0].data(), turn[1].data(), turn[2].data()) <= 0.0) {
            return seen; // A mirrored triangle would show its back.
        }
    }

    Look& same = seen.look.emplace();
    const auto add = [&same](const double* values) { same.numbers.insert(same.numbers.end(), values, values + 3); };
    add(look->GetAmbientColor());
    add(look->GetDiffuseColor());
    add(look->GetSpecularColor());
    add(look->GetEmissiveFactor());
    add(look->GetEdgeTint());
    std::array<double, 5> offsets{};
    mapper->GetRelativeCoincidentTopologyPolygonOffsetParameters(offsets[0], offsets[1]);
    mapper->GetRelativeCoincidentTopologyLineOffsetParameters(offsets[2], offsets[3]);
    mapper->GetRelativeCoincidentTopologyPointOffsetParameter(offsets[4]);
    same.numbers.insert(same.numbers.end(), offsets.begin(), offsets.end());
    same.numbers.insert(same.numbers.end(),
                        {look->GetAmbient(), look->GetDiffuse(), look->GetSpecular(), look->GetSpecularPower(), look->GetMetallic(), look->GetRoughness(),
                         look->GetAnisotropy(), look->GetAnisotropyRotation(), look->GetBaseIOR(), look->GetCoatIOR(), look->GetCoatStrength(),
                         look->GetCoatRoughness(), look->GetNormalScale(), look->GetOcclusionStrength(), static_cast<double>(look->GetInterpolation()),
                         static_cast<double>(look->GetLineWidth()), look->GetLighting() ? 1.0 : 0.0, look->GetBackfaceCulling() ? 1.0 : 0.0,
                         look->GetFrontfaceCulling() ? 1.0 : 0.0, hasColors ? 1.0 : 0.0, normals ? 1.0 : 0.0,
                         mesh->GetNumberOfPolys() > 0 ? 1.0 : 0.0, mesh->GetNumberOfLines() > 0 ? 1.0 : 0.0, HasThreads(mapper) ? 1.0 : HasRipples(mapper) ? 2.0
                                                                                                                                                           : 0.0});
    add(look->GetCoatColor());
    if (auto* planes = mapper->GetClippingPlanes()) {
        for (int i = 0; i < planes->GetNumberOfItems(); ++i) {
            same.objects.push_back(planes->GetItem(i));
        }
    }
    same.objects.push_back(nullptr);
    for (const auto& [name, texture] : look->GetAllTextures()) {
        same.objects.push_back(texture);
    }
    return seen;
}

/// The bits of a number, with two empty places after each.
std::uint32_t Spread(std::uint32_t bits) {
    bits &= 0x3FFU;
    bits = (bits | (bits << 16U)) & 0x030000FFU;
    bits = (bits | (bits << 8U)) & 0x0300F00FU;
    bits = (bits | (bits << 4U)) & 0x030C30C3U;
    return (bits | (bits << 2U)) & 0x09249249U;
}

struct Member {
    vtkSmartPointer<FaceActor> actor;
    Seen seen;
    vtkMTimeType time = 0;
    std::uint64_t changedAt = 0; // In pictures. 0: only just added
    int group = -1;              // -1: draws itself
    vtkIdType points = 0;        // That it has in the group
    bool waits = false;          // Goes into a group once it rests
};

struct Group {
    vtkSmartPointer<vtkActor> actor;
    std::vector<std::size_t> members;
    vtkIdType points = 0;
    bool changed = true;
};

} // namespace

struct BodyGroups::Impl {
    vtkRenderer* renderer = nullptr;
    std::vector<Member> members;
    std::vector<Group> groups;
    std::uint64_t picture = 0;

    void Free(Member& member) {
        if (member.group >= 0) {
            Group& group = groups[static_cast<std::size_t>(member.group)];
            group.changed = true;
            group.points -= member.points;
            member.group = -1;
        }
        member.actor->SetGrouped(false);
    }

    void Remove(Group& group) const {
        if (group.actor) {
            renderer->RemoveActor(group.actor);
            group.actor = nullptr;
        }
    }

    /// Puts bodies into groups, those that are close to each other together, so that the ones outside the
    /// window need not be drawn.
    void Join(std::vector<std::size_t> wanted) {
        std::array<double, 6> all{};
        std::vector<std::array<double, 3>> middles;
        for (const std::size_t index : wanted) {
            const double* box = members[index].actor->GetBounds();
            auto& middle = middles.emplace_back();
            for (std::size_t i = 0; i < 3; ++i) {
                middle[i] = 0.5 * (box[2 * i] + box[2 * i + 1]);
                all[2 * i] = middles.size() == 1 ? middle[i] : std::min(all[2 * i], middle[i]);
                all[2 * i + 1] = middles.size() == 1 ? middle[i] : std::max(all[2 * i + 1], middle[i]);
            }
        }
        std::map<Look, std::vector<std::pair<std::uint32_t, std::size_t>>> alike;
        for (std::size_t n = 0; n < wanted.size(); ++n) {
            std::uint32_t code = 0;
            for (std::size_t i = 0; i < 3; ++i) {
                const double size = all[2 * i + 1] - all[2 * i];
                const double share = size > 0.0 ? (middles[n][i] - all[2 * i]) / size : 0.0;
                code |= Spread(static_cast<std::uint32_t>(std::clamp(share, 0.0, 1.0) * 1023.0)) << i;
            }
            alike[*members[wanted[n]].seen.look].emplace_back(code, wanted[n]);
        }
        for (auto& [look, found] : alike) {
            std::sort(found.begin(), found.end());
            std::optional<std::size_t> open;
            // One that has room comes first, or each change would leave a small group behind.
            for (std::size_t g = 0; g < groups.size() && !open; ++g) {
                const auto first = std::find_if(groups[g].members.begin(), groups[g].members.end(),
                                                [&](std::size_t index) { return members[index].group == static_cast<int>(g); });
                if (first != groups[g].members.end() && groups[g].points < kMostPoints && members[*first].seen.look == look) {
                    open = g;
                }
            }
            for (const auto& [code, index] : found) {
                if (!open || groups[*open].points >= kMostPoints) {
                    const auto empty = std::find_if(groups.begin(), groups.end(), [](const Group& group) { return group.members.empty(); });
                    open = static_cast<std::size_t>(empty - groups.begin());
                    if (empty == groups.end()) {
                        groups.emplace_back();
                    }
                }
                Group& group = groups[*open];
                group.members.push_back(index);
                members[index].points = members[index].seen.mesh->GetNumberOfPoints();
                group.points += members[index].points;
                group.changed = true;
                members[index].group = static_cast<int>(*open);
                members[index].actor->SetGrouped(true);
            }
        }
    }

    void AddMember(const Group& group, float*& place, bool hasNormals, float*& normal, bool hasColors,
                   const vtkNew<vtkUnsignedCharArray>& colors, vtkIdType& start, bool hasThreads,
                   const vtkNew<vtkFloatArray>& threads, const char* shown, const vtkNew<vtkCellArray>& polygons,
                   const vtkNew<vtkCellArray>& lines, std::vector<vtkIdType>& corners) const {
        for (const std::size_t index : group.members) {
            const Member& member = members[index];
            vtkPolyData* mesh = member.seen.mesh;
            const vtkIdType count = mesh->GetNumberOfPoints();
            const Matrix* m = member.seen.place ? &*member.seen.place : nullptr;
            const auto write = [m](vtkDataArray* from, vtkIdType size, float*& to, double moves) {
                std::array<double, 3> p{};
                for (vtkIdType i = 0; i < size; ++i) {
                    from->GetTuple(i, p.data());
                    if (m) {
                        const auto row = [&](std::size_t r) {
                            return (*m)[4 * r] * p[0] + (*m)[4 * r + 1] * p[1] + (*m)[4 * r + 2] * p[2] + moves * (*m)[4 * r + 3];
                        };
                        p = {row(0), row(1), row(2)};
                    }
                    for (const double value : p) {
                        *to++ = static_cast<float>(value);
                    }
                }
            };
            write(mesh->GetPoints()->GetData(), count, place, 1.0);
            if (hasNormals) {
                write(mesh->GetPointData()->GetNormals(), count, normal, 0.0);
            }
            if (hasColors) {
                std::copy_n(PointColors(member.actor->GetMapper(), mesh)->GetPointer(0), 3 * count, colors->GetPointer(3 * start));
            }
            if (hasThreads) {
                threads->InsertTuples(start, count, 0, mesh->GetPointData()->GetArray(shown));
            }
            for (const auto& [from, to] : {std::pair{mesh->GetPolys(), polygons.Get()}, std::pair{mesh->GetLines(), lines.Get()}}) {
                const vtkIdType cells = from->GetNumberOfCells();
                for (vtkIdType cell = 0; cell < cells; ++cell) {
                    vtkIdType size = 0;
                    const vtkIdType* used = nullptr;
                    from->GetCellAtId(cell, size, used);
                    corners.assign(used, used + size);
                    for (vtkIdType& corner : corners) {
                        corner += start;
                    }
                    to->InsertNextCell(size, corners.data());
                }
            }
            start += count;
        }
    }

    [[nodiscard]] vtkSmartPointer<vtkPolyData> MeshOf(const Group& group) const {
        const Seen& first = members[group.members.front()].seen;
        const bool hasNormals = first.mesh->GetPointData()->GetNormals() != nullptr;
        const bool hasColors = HasOwnColors(members[group.members.front()].actor->GetMapper());
        std::array<vtkIdType, 5> counts{}; // Points, polygons, their corners, lines and their corners
        for (const std::size_t index : group.members) {
            vtkPolyData* mesh = members[index].seen.mesh;
            counts[0] += mesh->GetNumberOfPoints();
            counts[1] += mesh->GetNumberOfPolys();
            counts[2] += mesh->GetPolys()->GetNumberOfConnectivityIds();
            counts[3] += mesh->GetNumberOfLines();
            counts[4] += mesh->GetLines()->GetNumberOfConnectivityIds();
        }
        vtkNew<vtkFloatArray> places;
        places->SetNumberOfComponents(3);
        places->SetNumberOfTuples(counts[0]);
        vtkNew<vtkFloatArray> normals;
        normals->SetName("Normals");
        normals->SetNumberOfComponents(3);
        normals->SetNumberOfTuples(hasNormals ? counts[0] : 0);
        vtkNew<vtkUnsignedCharArray> colors;
        colors->SetName("FaceColors");
        colors->SetNumberOfComponents(3);
        colors->SetNumberOfTuples(hasColors ? counts[0] : 0);
        // Threads and the ripples of welds. A mesh has only one of them.
        const char* shown = first.mesh->GetPointData()->HasArray(kBeadPlaces) != 0 ? kBeadPlaces : kThreadPlaces;
        const bool hasThreads = first.mesh->GetPointData()->HasArray(shown) != 0;
        vtkNew<vtkFloatArray> threads;
        threads->SetName(shown);
        threads->SetNumberOfComponents(3);
        threads->SetNumberOfTuples(hasThreads ? counts[0] : 0);
        vtkNew<vtkCellArray> polygons;
        polygons->Use32BitStorage();
        polygons->AllocateExact(counts[1], counts[2]);
        vtkNew<vtkCellArray> lines;
        lines->Use32BitStorage();
        lines->AllocateExact(counts[3], counts[4]);

        float* place = places->GetPointer(0);
        float* normal = hasNormals ? normals->GetPointer(0) : nullptr;
        vtkIdType start = 0;
        std::vector<vtkIdType> corners;
        AddMember(group, place, hasNormals, normal, hasColors, colors, start, hasThreads, threads, shown, polygons, lines, corners);
        vtkNew<vtkPoints> points;
        points->SetData(places);
        auto mesh = vtkSmartPointer<vtkPolyData>::New();
        mesh->SetPoints(points);
        if (counts[1] > 0) {
            mesh->SetPolys(polygons);
        }
        if (counts[3] > 0) {
            mesh->SetLines(lines);
        }
        if (hasNormals) {
            mesh->GetPointData()->SetNormals(normals);
        }
        if (hasColors) {
            mesh->GetPointData()->AddArray(colors);
        }
        if (hasThreads) {
            mesh->GetPointData()->SetTCoords(threads);
        }
        return mesh;
    }

    void Build(std::size_t number) {
        Group& group = groups[number];
        group.changed = false;
        std::erase_if(group.members, [&](std::size_t index) { return members[index].group != static_cast<int>(number); });
        // A body can have left and come back in one picture.
        std::sort(group.members.begin(), group.members.end());
        group.members.erase(std::unique(group.members.begin(), group.members.end()), group.members.end());
        Remove(group);
        if (group.members.empty()) {
            return;
        }
        FaceActor* first = members[group.members.front()].actor;
        auto* from = vtkPolyDataMapper::SafeDownCast(first->GetMapper());
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(MeshOf(group));
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        std::array<double, 2> offset{};
        from->GetRelativeCoincidentTopologyPolygonOffsetParameters(offset[0], offset[1]);
        mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(offset[0], offset[1]);
        from->GetRelativeCoincidentTopologyLineOffsetParameters(offset[0], offset[1]);
        mapper->SetRelativeCoincidentTopologyLineOffsetParameters(offset[0], offset[1]);
        if (HasOwnColors(from)) {
            mapper->SetScalarModeToUsePointFieldData();
            mapper->SelectColorArray("FaceColors");
            mapper->SetColorModeToDirectScalars();
            mapper->ScalarVisibilityOn();
        } else {
            mapper->ScalarVisibilityOff();
        }
        if (auto* planes = from->GetClippingPlanes()) {
            for (int i = 0; i < planes->GetNumberOfItems(); ++i) {
                mapper->AddClippingPlane(planes->GetItem(i));
            }
        }
        group.actor = vtkSmartPointer<vtkActor>::New();
        group.actor->SetMapper(mapper);
        // The same objects, so that shaders and shadows reach the group too.
        group.actor->SetProperty(first->GetProperty());
        group.actor->SetShaderProperty(first->GetShaderProperty());
        group.actor->PickableOff();
        group.actor->UseBoundsOff();
        renderer->AddActor(group.actor);
    }
};

BodyGroups::BodyGroups(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    impl_->renderer = renderer;
}

BodyGroups::~BodyGroups() {
    for (auto& group : impl_->groups) {
        impl_->Remove(group);
    }
}

void BodyGroups::Set(const std::vector<vtkSmartPointer<FaceActor>>& actors) {
    auto& own = *impl_;
    if (std::equal(actors.begin(), actors.end(), own.members.begin(), own.members.end(),
                   [](const auto& actor, const Member& member) { return actor == member.actor; })) {
        return;
    }
    std::unordered_map<FaceActor*, std::size_t> before;
    for (std::size_t i = 0; i < own.members.size(); ++i) {
        before.emplace(own.members[i].actor, i);
    }
    std::vector<Member> now;
    now.reserve(actors.size());
    std::vector<std::size_t> movedTo(own.members.size(), actors.size());
    for (const auto& actor : actors) {
        if (const auto known = before.find(actor); known != before.end()) {
            movedTo[known->second] = now.size();
            now.push_back(std::move(own.members[known->second]));
        } else {
            now.push_back({actor, {}, 0, 0, -1, 0, false});
        }
    }
    for (Group& group : own.groups) {
        for (std::size_t& index : group.members) {
            if (movedTo[index] == actors.size()) {
                own.members[index].actor->SetGrouped(false);
                group.points -= own.members[index].points;
                group.changed = true;
            }
            index = movedTo[index];
        }
        std::erase(group.members, actors.size());
    }
    own.members = std::move(now);
}

void BodyGroups::BeforeRender() {
    auto& own = *impl_;
    ++own.picture;
    if (own.members.size() < kFewest) {
        if (!own.groups.empty()) {
            for (Member& member : own.members) {
                own.Free(member);
                member.time = 0;
                member.changedAt = 0;
                member.waits = false;
            }
            for (Group& group : own.groups) {
                own.Remove(group);
            }
            own.groups.clear();
        }
        return;
    }
    std::vector<std::size_t> joining;
    for (std::size_t i = 0; i < own.members.size(); ++i) {
        Member& member = own.members[i];
        if (const auto time = member.actor->ShownTime(); time != member.time) {
            Seen seen = See(member.actor);
            member.time = member.actor->ShownTime(); // Looking can update the mesh.
            if (!(seen == member.seen)) {
                own.Free(member);
                member.seen = std::move(seen);
                const bool moves = member.changedAt > 0 && own.picture - member.changedAt <= kRest;
                member.changedAt = own.picture;
                member.waits = member.seen.look && moves;
                if (member.seen.look && !moves) {
                    joining.push_back(i);
                }
            }
        }
        if (member.waits && own.picture - member.changedAt > kRest) {
            member.waits = false;
            joining.push_back(i);
        }
    }
    // Gaps are closed first, so that a body can go back to where it was.
    if (!joining.empty()) {
        own.Join(std::move(joining));
    }
    for (std::size_t i = 0; i < own.groups.size(); ++i) {
        if (own.groups[i].changed) {
            own.Build(i);
        }
    }
}

std::size_t BodyGroups::GroupCount() const noexcept {
    return static_cast<std::size_t>(std::count_if(impl_->groups.begin(), impl_->groups.end(), [](const Group& group) { return group.actor != nullptr; }));
}

std::size_t BodyGroups::GroupedActors() const noexcept {
    return static_cast<std::size_t>(std::count_if(impl_->members.begin(), impl_->members.end(), [](const Member& member) { return member.group >= 0; }));
}

} // namespace spark3d::viewport
