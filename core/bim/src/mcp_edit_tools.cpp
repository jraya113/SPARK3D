#include "mcp_tools.hpp"
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/auto_classifier.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/engineering_advanced.hpp"
#include "spark3d/bim/mep_routing.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <string>

// Tools that change the building.
namespace spark3d::bim::mcp {

namespace {

std::string RouteAroundClash(const ToolCall& call) {
    const std::string cid = call.args.value("clash_id", "");
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::RouteAroundClash(call.session.Document(), cid, 0.08);
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Re-routed clash " + cid + " into " + std::to_string(res.value.size()) + " segments.").dump();
}

std::string AlignElements(const ToolCall& call) {
    const std::string mv = call.args.value("moving_id", "");
    const std::string tg = call.args.value("target_id", "");
    const std::string fc = call.args.value("face", "MinX");
    AlignFace face = AlignFace::MinX;
    if (fc == "MaxX")
        face = AlignFace::MaxX;
    else if (fc == "MinY")
        face = AlignFace::MinY;
    else if (fc == "MaxY")
        face = AlignFace::MaxY;
    else if (fc == "MinZ")
        face = AlignFace::MinZ;
    else if (fc == "MaxZ")
        face = AlignFace::MaxZ;
    else if (fc == "CenterX")
        face = AlignFace::CenterX;
    else if (fc == "CenterY")
        face = AlignFace::CenterY;
    call.session.PushUndoSnapshot();
    if (!BimConstraints::AlignElements(call.session.Document(), mv, tg, face)) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, "Align failed for " + mv + " -> " + tg, true).dump();
    }
    return MakeToolResult(call.id, "Aligned " + mv + " to " + tg + " (" + fc + ")").dump();
}

std::string MoveElement(const ToolCall& call) {
    const std::string eid = call.args.value("element_id", "");
    auto el = call.session.Document().FindElement(eid);
    if (!el) return MakeToolResult(call.id, "Element not found: " + eid, true).dump();
    const double dx = call.args.value("dx", 0.0);
    const double dy = call.args.value("dy", 0.0);
    const double dz = call.args.value("dz", 0.0);
    call.session.PushUndoSnapshot();
    el->bounds.min.x += dx;
    el->bounds.max.x += dx;
    el->bounds.min.y += dy;
    el->bounds.max.y += dy;
    el->bounds.min.z += dz;
    el->bounds.max.z += dz;
    (void)call.session.Document().UpdateElement(*el);
    return MakeToolResult(call.id, "Moved " + eid + " by (" + NumberText(dx) + ", " + NumberText(dy) + ", " + NumberText(dz) + ") m.").dump();
}

std::string AddMepFixture(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AddMepFixture(
        call.session.Document(),
        call.args.value("id", "FIX_MCP"),
        call.args.value("fixture_kind", "Diffuser"),
        call.args.value("level_id", "LVL_1"),
        call.args.value("fixture_kind", "Diffuser"),
        {call.args.value("x", 3.0), call.args.value("y", 3.0), call.args.value("z", 2.8)});
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Placed MEP fixture " + res.value).dump();
}

std::string ArrayRoomFixtures(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AutoArrayRoomFixtures(
        call.session.Document(),
        call.args.value("space_id", ""),
        call.args.value("fixture_kind", "Diffuser"),
        call.args.value("spacing_x", 3.0),
        call.args.value("spacing_y", 3.0));
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Arrayed " + std::to_string(res.value.size()) + " fixtures.").dump();
}

std::string GenerateBayGrid(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::GenerateBayGrid(
        call.session.Document(), call.args.value("bays_x", 2), call.args.value("bays_y", 2),
        call.args.value("span_x", 6.0), call.args.value("span_y", 6.0), call.args.value("stories", 2));
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Generated bay grid with " + std::to_string(res.value) + " elements.").dump();
}

std::string OffsetWall(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::OffsetWall(
        call.session.Document(), call.args.value("wall_id", ""), call.args.value("new_id", "WALL_OFF"), call.args.value("offset_m", 2.0));
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Offset wall created: " + res.value).dump();
}

std::string AddRamp(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AddRamp(
        call.session.Document(), call.args.value("id", "RAMP_1"), "ADA Ramp", call.args.value("level_id", "LVL_1"),
        {0.0, 0.0, 0.0}, call.args.value("length_m", 6.0), call.args.value("width_m", 1.5), call.args.value("rise_m", 0.45));
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Created ramp: " + res.value).dump();
}

std::string PurgeUnusedTypes(const ToolCall& call) {
    const int n = BimEngineeringAdvanced::PurgeUnusedFamilyTypes(call.session.Document());
    return MakeToolResult(call.id, "Unused FamilyType count: " + std::to_string(n)).dump();
}

std::string AddXBrace(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AddXBrace(
        call.session.Document(), call.args.value("id_prefix", "XB1"), call.args.value("level_id", "LVL_1"), {0, 0, 0}, {6, 0, 0});
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Created X-brace pair.").dump();
}

std::string SeedCatalog(const ToolCall& call) {
    const auto s = BimEngineeringAdvanced::SeedAndAuditCatalog(call.session.Document());
    return MakeToolResult(call.id, json{{"steelSeeded", s.steelShapesSeeded}, {"concreteSeeded", s.concreteSectionsSeeded}, {"unused", s.unusedTypeCount}}.dump(2)).dump();
}

std::string AutofixClash(const ToolCall& call) {
    const std::string cid = call.args.value("clash_id", "");
    call.session.PushUndoSnapshot();
    const bool fixed = call.session.Document().AutoFixClash(cid, 0.05);
    if (!fixed) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, "Clash not found or could not be auto-fixed: " + cid, true).dump();
    }
    return MakeToolResult(call.id, "Auto-fixed clash " + cid + ". Remaining clashes: " +
                                       std::to_string(call.session.Document().DetectClashes(true, 0.0).size()))
        .dump();
}

std::string AddWall(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AddWallBetween(
        call.session.Document(),
        call.args.value("id", "WALL_MCP"),
        call.args.value("name", "AI Wall"),
        call.args.value("level_id", "LVL_1"),
        {call.args.value("x0", 0.0), call.args.value("y0", 0.0), 0.0},
        {call.args.value("x1", 4.0), call.args.value("y1", 0.0), 0.0});
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Created wall " + res.value).dump();
}

std::string AddColumn(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AddStructuralColumn(
        call.session.Document(),
        call.args.value("id", "COL_MCP"),
        call.args.value("name", "AI Column"),
        call.args.value("base_level", "LVL_1"),
        call.args.value("top_level", "LVL_3"),
        call.args.value("x", 3.0),
        call.args.value("y", 3.0));
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Created column " + res.value).dump();
}

std::string AddBeam(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AddStructuralBeam(
        call.session.Document(),
        call.args.value("id", "BEAM_MCP"),
        call.args.value("name", "AI Beam"),
        call.args.value("level_id", "LVL_2"),
        {call.args.value("x0", 0.5), call.args.value("y0", 3.0), 0.0},
        {call.args.value("x1", 11.5), call.args.value("y1", 3.0), 0.0});
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Created beam " + res.value).dump();
}

std::string AddStair(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto res = BimAuthoring::AddStair(
        call.session.Document(),
        call.args.value("id", "STAIR_MCP"),
        call.args.value("name", "AI Stair"),
        call.args.value("base_level", "LVL_1"),
        call.args.value("top_level", "LVL_2"),
        call.args.value("min_x", 1.0),
        call.args.value("min_y", 7.0),
        1.4, 4.2, call.args.value("steps", 12));
    if (!res.ok) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, res.error, true).dump();
    }
    return MakeToolResult(call.id, "Created stair " + res.value).dump();
}

std::string Undo(const ToolCall& call) {
    return MakeToolResult(call.id, call.session.Undo() ? "Undid last operation." : "Nothing to undo.").dump();
}

std::string AdjustLevel(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const int n = BimConstraints::AdjustLevelElevation(
        call.session.Document(),
        call.args.value("level_id", "LVL_2"),
        call.args.value("new_elevation_m", 4.0));
    return MakeToolResult(call.id, "Adjusted level elevation. Updated " + std::to_string(n) + " constrained element(s).").dump();
}

std::string ArrayLinear(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const auto ids = BimConstraints::CopyArrayLinear(
        call.session.Document(),
        call.args.value("element_id", ""),
        call.args.value("count", 1),
        call.args.value("dx", 1.5),
        call.args.value("dy", 0.0),
        call.args.value("dz", 0.0));
    return MakeToolResult(call.id, "Created " + std::to_string(ids.size()) + " arrayed copy(ies).").dump();
}

std::string MirrorElement(const ToolCall& call) {
    call.session.PushUndoSnapshot();
    const std::string ax = call.args.value("axis", "X");
    const std::string mId = BimConstraints::MirrorElement(
        call.session.Document(),
        call.args.value("element_id", ""),
        ax.empty() ? 'X' : ax[0],
        call.args.value("plane_coord", 6.0));
    if (mId.empty()) {
        (void)call.session.Undo();
        return MakeToolResult(call.id, "Mirror failed.", true).dump();
    }
    return MakeToolResult(call.id, "Mirrored element -> " + mId).dump();
}

std::string Bimify(const ToolCall& call) {
    const bool onlyGen = call.args.value("only_generic", false);
    call.session.PushUndoSnapshot();
    const auto rep = BimAutoClassifier::ClassifyDocument(call.session.Document(), onlyGen);
    json out = {{"scanned", rep.scannedCount}, {"classified", rep.classifiedCount}, {"avgConfidence", rep.averageConfidence}};
    return MakeToolResult(call.id, out.dump(2)).dump();
}

std::string RouteMep(const ToolCall& call) {
    const std::string pfx = call.args.value("prefix", "MCP_MEP");
    const std::string lvl = call.args.value("level_id", "LVL_1");
    call.session.PushUndoSnapshot();
    const auto res = MepRouter::RouteOrthogonal(
        call.session.Document(), pfx, lvl, IfcElementType::Duct,
        {call.args.value("x0", 1.0), call.args.value("y0", 1.0), call.args.value("z0", 2.8)},
        {call.args.value("x1", 9.0), call.args.value("y1", 6.0), call.args.value("z1", 2.8)}, 0.25);
    if (!res.ok) return MakeToolResult(call.id, res.error, true).dump();
    json out = {{"segments", res.value.segmentIds.size()}, {"elbows", res.value.elbowCount}, {"lengthM", res.value.totalLengthM}, {"pressureDropPa", res.value.estimatedPressureDropPa}};
    return MakeToolResult(call.id, out.dump(2)).dump();
}

} // namespace

const ToolTable& EditingTools() {
    static const ToolTable tools{
        {"bim_route_around_clash", &RouteAroundClash},
        {"bim_align_elements", &AlignElements},
        {"bim_move_element", &MoveElement},
        {"bim_add_mep_fixture", &AddMepFixture},
        {"bim_array_room_fixtures", &ArrayRoomFixtures},
        {"bim_generate_bay_grid", &GenerateBayGrid},
        {"bim_offset_wall", &OffsetWall},
        {"bim_add_ramp", &AddRamp},
        {"bim_purge_unused_types", &PurgeUnusedTypes},
        {"bim_add_x_brace", &AddXBrace},
        {"bim_seed_catalog", &SeedCatalog},
        {"bim_autofix_clash", &AutofixClash},
        {"bim_add_wall", &AddWall},
        {"bim_add_column", &AddColumn},
        {"bim_add_beam", &AddBeam},
        {"bim_add_stair", &AddStair},
        {"bim_undo", &Undo},
        {"bim_adjust_level", &AdjustLevel},
        {"bim_array_linear", &ArrayLinear},
        {"bim_mirror_element", &MirrorElement},
        {"bim_bimify", &Bimify},
        {"bim_route_mep", &RouteMep},
    };
    return tools;
}

} // namespace spark3d::bim::mcp
