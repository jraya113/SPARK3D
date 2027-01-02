#pragma once

#include "spark3d/drawing/sheet_graphics.hpp"

#include <map>
#include <vector>

namespace spark3d::drawing {

/// How far the sizes and notes of a view reach beyond it on each side, in mm on the sheet
struct Margins {
    Vec2 low{};
    Vec2 high{};
};

/// What a first drawing takes up on its sheet, measured on the finished lines and texts.
class SheetRoom {
public:
    /// Nothing may lie on `taken`.
    SheetRoom(const Drawing& drawing, std::size_t sheet, const Model& model, const DocumentInfo& info, const std::vector<Area>& taken);

    /// How many texts lie on each other, on another view, on what is taken or outside the frame.
    [[nodiscard]] int Conflicts() const;
    /// By the IDs of the views.
    [[nodiscard]] const std::map<int, Margins>& MarginsOfViews() const { return margins_; }

private:
    struct Item {
        int owner = 0;
        int view = 0;
        Area area{};
    };
    const Sheet& sheet_;
    std::vector<Area> taken_;
    std::vector<Item> texts_;
    std::vector<Item> lines_; // One for each size, note and symbol
    std::map<int, Area> views_;
    std::map<int, Margins> margins_;
};

} // namespace spark3d::drawing
