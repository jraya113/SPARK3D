#include "spark3d/render/trees.hpp"

#include "noise.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

namespace spark3d::render {

namespace {

/// Random numbers that are the same on every computer
class Dice {
public:
    explicit Dice(std::uint32_t seed) : state_(HashOf(seed, 0x9e37U)) {}
    float Next() {
        state_ = HashOf(state_, ++count_);
        return Unit(state_);
    }
    float Between(float low, float high) { return low + (high - low) * Next(); }

private:
    std::uint32_t state_;
    std::uint32_t count_ = 0;
};

void AddTriangle(Mesh& mesh, std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    mesh.triangles.push_back({a, b, c});
    mesh.faceOfTriangle.push_back(0);
}

/// A round limb that gets thinner
void AddLimb(Mesh& mesh, const Vec3f& from, const Vec3f& to, float thick, float thin) {
    constexpr int kSides = 9;
    const Vec3f way = Normalized(to - from);
    const Vec3f side = Normalized(Cross(way, std::abs(way.x) < 0.8F ? Vec3f{1.0F, 0.0F, 0.0F} : Vec3f{0.0F, 1.0F, 0.0F}));
    const Vec3f up = Cross(way, side);
    const auto first = static_cast<std::uint32_t>(mesh.positions.size());
    for (int i = 0; i < kSides; ++i) {
        const float angle = 2.0F * kPi * static_cast<float>(i) / static_cast<float>(kSides);
        const Vec3f out = side * std::cos(angle) + up * std::sin(angle);
        for (const auto& [at, radius] : {std::pair{from, thick}, std::pair{to, thin}}) {
            mesh.positions.push_back(at + out * radius);
            mesh.normals.push_back(out);
        }
    }
    for (std::uint32_t i = 0; i < kSides; ++i) {
        const std::uint32_t a = first + 2 * i;
        const std::uint32_t b = first + 2 * ((i + 1) % kSides);
        AddTriangle(mesh, a, b, b + 1);
        AddTriangle(mesh, a, b + 1, a + 1);
    }
}

/// A round bunch of leaves. Its leaves are thickest near its outside.
void AddLeaves(Mesh& mesh, const Vec3f& middle, float radius, float leaf, int count, Dice& dice) {
    for (int i = 0; i < count; ++i) {
        const float z = dice.Between(-1.0F, 1.0F);
        const float angle = dice.Between(0.0F, 2.0F * kPi);
        const float level = std::sqrt(std::max(0.0F, 1.0F - z * z));
        const Vec3f out{level * std::cos(angle), level * std::sin(angle), z};
        const Vec3f at = middle + out * (radius * std::sqrt(dice.Between(0.35F, 1.0F)));
        const Vec3f lean = Normalized(out + Vec3f{dice.Between(-0.8F, 0.8F), dice.Between(-0.8F, 0.8F), dice.Between(-0.3F, 0.9F)});
        const Vec3f right = Normalized(Cross(lean, Vec3f{dice.Between(-1.0F, 1.0F), dice.Between(-1.0F, 1.0F), 0.3F}));
        const Vec3f up = Cross(lean, right);
        const float size = leaf * dice.Between(0.7F, 1.3F);
        const auto first = static_cast<std::uint32_t>(mesh.positions.size());
        for (const auto& corner : {up * size, right * (0.45F * size), up * -size, right * (-0.45F * size)}) {
            mesh.positions.push_back(at + corner);
            mesh.normals.push_back(lean);
        }
        AddTriangle(mesh, first, first + 2, first + 1);
        AddTriangle(mesh, first, first + 3, first + 2);
    }
}

} // namespace

std::vector<Object> MakeTree(const Vec3f& foot, float height, std::uint32_t kind) {
    Dice dice(kind + 11U);
    auto wood = std::make_shared<Mesh>();
    auto leaves = std::make_shared<Mesh>();
    const float thick = 0.022F * height;
    const float crown = dice.Between(0.24F, 0.32F) * height; // Half its width
    const Vec3f fork = foot + Vec3f{dice.Between(-0.02F, 0.02F) * height, dice.Between(-0.02F, 0.02F) * height, 0.34F * height};
    const Vec3f top = foot + Vec3f{0.0F, 0.0F, 0.80F * height};
    AddLimb(*wood, foot - Vec3f{0.0F, 0.0F, 0.02F * height}, fork, thick, 0.7F * thick);
    AddLimb(*wood, fork, top, 0.7F * thick, 0.15F * thick);
    constexpr int kBranches = 13;
    const float turn = dice.Between(0.0F, 2.0F * kPi);
    for (int i = 0; i < kBranches; ++i) {
        const float up = static_cast<float>(i) / static_cast<float>(kBranches - 1);
        const float angle = turn + 2.4F * static_cast<float>(i);
        // Widest a third of the way up
        const float wide = crown * (up < 0.35F ? 0.75F + 0.7F * up : 1.0F - 1.05F * (up - 0.35F)) * dice.Between(0.6F, 0.8F);
        const Vec3f from = fork + (top - fork) * (0.8F * up);
        const Vec3f to{foot.x + wide * std::cos(angle), foot.y + wide * std::sin(angle), foot.z + (0.42F + 0.46F * up) * height};
        AddLimb(*wood, from, to, 0.35F * thick * (1.2F - up), 0.08F * thick);
        AddLeaves(*leaves, to, crown * dice.Between(0.40F, 0.52F), 0.017F * height, 420, dice);
    }
    wood->bodyId = "tree";
    leaves->bodyId = "tree";
    return {{std::move(wood), *FindMaterial("bark"), {}}, {std::move(leaves), *FindMaterial("leaves"), {}}};
}

std::vector<Object> MakeTrees(const TreePlaces& places, float ground) {
    std::vector<Object> out;
    const Vec3f middle = (places.low + places.high) * 0.5F;
    const float half = 0.5F * std::sqrt((places.high.x - places.low.x) * (places.high.x - places.low.x) + (places.high.y - places.low.y) * (places.high.y - places.low.y));
    const int count = std::clamp(places.count, 0, kMostTrees);
    std::vector<float> angles;
    constexpr int kAngles = 720;
    for (int i = 0; i < kAngles; ++i) {
        const float angle = 2.0F * kPi * static_cast<float>(i) / static_cast<float>(kAngles);
        if (std::none_of(places.cameras.begin(), places.cameras.end(), [&](const Vec3f& camera) {
                const float free = places.cameras.size() > 1 ? 0.45F : 0.6F;
                return std::cos(angle - std::atan2(camera.y - middle.y, camera.x - middle.x)) > std::cos(free);
            })) {
            angles.push_back(angle);
        }
    }
    if (angles.empty()) {
        return out;
    }
    for (int i = 0; i < count; ++i) {
        Dice dice(static_cast<std::uint32_t>(i) * 131U + 5U);
        const float along = (static_cast<float>(i) + dice.Between(0.15F, 0.85F)) / static_cast<float>(count);
        const float angle = angles[std::min(angles.size() - 1, static_cast<std::size_t>(along * static_cast<float>(angles.size())))];
        const float height = dice.Between(6000.0F, 11000.0F);
        const float away = half + 0.45F * height + dice.Between(1000.0F, 0.6F * half + 6000.0F);
        const float x = middle.x + away * std::cos(angle);
        const float y = middle.y + away * std::sin(angle);
        for (auto& each : MakeTree({x, y, places.heightAt ? places.heightAt(x, y) : ground}, height, static_cast<std::uint32_t>(i))) {
            out.push_back(std::move(each));
        }
    }
    return out;
}

} // namespace spark3d::render
