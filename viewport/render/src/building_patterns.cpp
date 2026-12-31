#include "building_patterns.hpp"

#include "noise.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::render {

namespace {

constexpr float kBrickJoint = 10.0F; // Millimeters

/// A point on a wall, a roof or a floor: to the side along the horizon, and up
struct Laid {
    float u = 0.0F;
    float v = 0.0F;
    Vec3f right;
    Vec3f up;
};
Laid LaidOnFace(const Vec3f& point, const Vec3f& flat) {
    Laid at;
    const float level = std::sqrt(flat.x * flat.x + flat.y * flat.y);
    // Of two walls that face each other, both have their rows start at the same place.
    const float side = flat.x > 1.0e-3F || (std::abs(flat.x) <= 1.0e-3F && flat.y < 0.0F) ? 1.0F : -1.0F;
    at.right = level > 0.02F ? Vec3f{-flat.y / level * side, flat.x / level * side, 0.0F} : Vec3f{1.0F, 0.0F, 0.0F};
    at.up = level > 0.02F ? Cross(flat, at.right) * side : Vec3f{0.0F, 1.0F, 0.0F};
    at.u = Dot(point, at.right);
    at.v = Dot(point, at.up);
    return at;
}

/// A brick, a tile or a board, and where the point is on it
struct Piece {
    float x = 0.0F; // From its left side, in millimeters
    float y = 0.0F; // From its lower side
    std::uint32_t hash = 0;
};
Piece PieceAt(const Laid& at, float length, float height, float shiftPerRow, bool isRandom) {
    const float row = std::floor(at.v / height);
    const auto rowNumber = static_cast<int>(row);
    float shift = isRandom ? Unit(CellHash(rowNumber, 71, 3)) : shiftPerRow * static_cast<float>(((rowNumber % 2) + 2) % 2);
    shift *= length;
    const float column = std::floor((at.u + shift) / length);
    return {at.u + shift - column * length, at.v - row * height, CellHash(static_cast<int>(column), rowNumber, 17)};
}

/// How far the point is inside the piece: 0 on its border, 1 from `rim` on. The slope at the border tilts the normal.
float Inside(const Piece& piece, float length, float height, float joint, float rim, const Laid& at, float tilt, Surface& s) {
    const float half = 0.5F * joint;
    const float toSide = std::min(piece.x, length - piece.x) - half;
    const float toEnd = std::min(piece.y, height - piece.y) - half;
    const float inside = SmoothStep(0.0F, rim, std::min(toSide, toEnd));
    if (inside > 0.0F && inside < 1.0F) {
        const Vec3f way = toSide < toEnd ? at.right * (piece.x < length * 0.5F ? -1.0F : 1.0F) : at.up * (piece.y < height * 0.5F ? -1.0F : 1.0F);
        s.normal = Normalized(s.normal + way * (tilt * (1.0F - std::abs(2.0F * inside - 1.0F))));
    }
    return inside;
}

void Brick(const Material& m, const Vec3f& point, const Laid& at, Surface& s) {
    const float depth = m.patternDepth;
    const Piece piece = PieceAt(at, m.patternSize, m.patternHeight, 0.5F, false);
    const float inside = Inside(piece, m.patternSize, m.patternHeight, kBrickJoint, 4.0F, at, 0.55F * depth, s);
    const float cloud = Rough(point * 0.03F, 3);
    const float kind = Unit(piece.hash);
    const Vec3f brick = s.color * (1.0F + depth * (0.75F * (kind - 0.5F) + 0.5F * (cloud - 0.5F)));
    const Vec3f joint = m.patternColor * (0.85F + 0.3F * Noise(point * 0.2F));
    s.color = Mix(joint, brick, inside);
    s.normal = Bumped(s.normal, point * 0.25F, 0.2F, 0.10F * depth, [](const Vec3f& q) { return Rough(q, 2); });
}

void RoofTiles(const Material& m, const Vec3f& point, const Laid& at, Surface& s) {
    const float depth = m.patternDepth;
    const Piece piece = PieceAt(at, m.patternSize, m.patternHeight, 0.5F, false);
    const float across = piece.x / m.patternSize; // From 0 to 1
    const float up = piece.y / m.patternHeight;
    // Each tile is a little round, and its lower edge stands above the row below, which lies in its shadow.
    s.normal = Normalized(s.normal + at.right * (depth * 0.9F * (across - 0.5F) * std::abs(2.0F * across - 1.0F)) - at.up * (0.12F * depth));
    if (up < 0.05F) {
        s.normal = Normalized(s.normal - at.up * 0.8F);
    }
    const float shade = SmoothStep(0.90F, 1.0F, up) * 0.55F + (1.0F - SmoothStep(0.0F, 0.03F, std::min(across, 1.0F - across))) * 0.35F;
    s.color = Mix(s.color, m.patternColor, std::clamp(1.1F * depth * (Unit(piece.hash) - 0.35F), 0.0F, 1.0F));
    s.color = s.color * ((1.0F - std::min(0.8F, shade)) * (0.85F + 0.3F * Rough(point * 0.01F, 3)));
}

void Tiles(const Material& m, const Vec3f& point, const Laid& at, Surface& s) {
    const float depth = m.patternDepth;
    const float joint = std::clamp(0.012F * m.patternSize, 2.0F, 8.0F);
    const Piece piece = PieceAt(at, m.patternSize, m.patternHeight, 0.0F, false);
    const float inside = Inside(piece, m.patternSize, m.patternHeight, joint, 0.3F * joint, at, 0.4F, s);
    const Vec3f tile = s.color * (1.0F + depth * (0.5F * (Unit(piece.hash) - 0.5F) + 0.6F * (Rough(point * 0.02F, 4) - 0.5F)));
    s.color = Mix(m.patternColor, tile, inside);
    s.roughness = std::clamp(s.roughness + 0.5F * (1.0F - inside), 0.02F, 1.0F);
}

void Planks(const Material& m, const Laid& at, Surface& s) {
    const float depth = m.patternDepth;
    const Piece piece = PieceAt(at, m.patternSize, m.patternHeight, 0.0F, true);
    const float inside = Inside(piece, m.patternSize, m.patternHeight, 1.5F, 1.5F, at, 0.5F, s);
    // Growth rings that are cut along the board, different on each one
    const float place = 40.0F * Unit(HashOf(piece.hash, 1));
    const Vec3f q{piece.x * 0.0012F + place, piece.y * 0.03F, place};
    const float ring = 6.0F * (piece.y * 0.022F + 1.6F * Rough(q, 3) + place);
    const float line = std::abs(2.0F * (ring - std::floor(ring)) - 1.0F);
    const float fiber = Noise({piece.x * 0.02F + place, piece.y * 1.3F, place});
    s.color = Mix(s.color, m.patternColor, std::clamp(depth * (0.35F * line * line + 0.4F * (fiber - 0.4F) + 0.45F * (Unit(HashOf(piece.hash, 2)) - 0.4F)), 0.0F, 1.0F));
    s.color = s.color * (0.35F + 0.65F * inside);
    s.roughness = std::clamp(s.roughness + 0.15F * (fiber - 0.5F), 0.05F, 1.0F);
}

void Grass(const Material& m, const Vec3f& point, Surface& s) {
    const float depth = m.patternDepth;
    const Vec3f p = point / std::max(1.0e-3F, m.patternSize);
    const float wide = Rough(p * 0.012F, 4); // Spots that got more or less water
    const float tuft = Rough(p, 3);
    const float blade = Noise(p * 9.0F);
    s.color = Mix(s.color, m.patternColor, std::clamp(depth * (1.5F * (wide - 0.35F) + 0.5F * (tuft - 0.5F)), 0.0F, 1.0F));
    s.color = s.color * (1.0F + depth * (0.9F * (tuft - 0.5F) + 0.8F * (blade - 0.5F)));
    s.normal = Bumped(s.normal, p, 0.1F, 0.45F * depth, [](const Vec3f& q) { return Noise(q * 3.0F); });
}

} // namespace

void ApplyBuildingPattern(const Material& material, const Vec3f& point, const Vec3f& flat, Surface& surface) {
    if (material.pattern == Pattern::Grass) {
        Grass(material, point, surface);
        return;
    }
    if (material.patternSize < 1.0F || material.patternHeight < 1.0F) {
        return;
    }
    const Laid at = LaidOnFace(point, flat);
    switch (material.pattern) {
    case Pattern::Brick: Brick(material, point, at, surface); return;
    case Pattern::RoofTiles: RoofTiles(material, point, at, surface); return;
    case Pattern::Tiles: Tiles(material, point, at, surface); return;
    case Pattern::Planks: Planks(material, at, surface); return;
    default: return;
    }
}

} // namespace spark3d::render
