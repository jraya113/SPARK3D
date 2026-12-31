// LibreDWG can write DXF files itself, but the header for that is not part of what it installs.
#include "dwg_reading.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <locale>
#include <map>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

// After the standard headers, because dwg.h defines the word "restrict", which those of Windows use.
#include <libredwg/dwg.h>
#include <libredwg/dwg_api.h>

namespace {

constexpr BITCODE_BL kMostPoints = 1000000; // Of one curve. A damaged file can ask for billions.

using Entities = std::vector<const Dwg_Object*>;

class DxfWriter {
public:
    DxfWriter(Dwg_Data& dwg, std::ostream& out) : dwg_(dwg), out_(out) {
        out_.imbue(std::locale::classic());
        out_.precision(17);
        Sort();
    }

    void Write() {
        Text(0, "SECTION");
        Text(2, "HEADER");
        Text(9, "$INSUNITS");
        Whole(70, dwg_.header_vars.INSUNITS);
        Text(0, "ENDSEC");
        Text(0, "SECTION");
        Text(2, "BLOCKS");
        for (BITCODE_BL i = 0; i < dwg_.num_objects; ++i) {
            const auto& object = dwg_.object[i];
            if (IsBlock(&object) && object.handle.value != modelSpace_) {
                WriteBlock(object);
            }
        }
        Text(0, "ENDSEC");
        Text(0, "SECTION");
        Text(2, "ENTITIES");
        WriteAll(modelSpace_);
        Text(0, "ENDSEC");
        Text(0, "EOF");
    }

private:
    static bool IsBlock(const Dwg_Object* object) {
        return object && object->fixedtype == DWG_TYPE_BLOCK_HEADER && object->tio.object && object->tio.object->tio.BLOCK_HEADER;
    }

    static BITCODE_RLL Target(const Dwg_Object_Ref* ref) { return ref ? ref->absolute_ref : 0; }

    /// Puts each entity to the block, or the polyline, that it belongs to
    void Sort() {
        const auto* space = dwg_model_space_object(&dwg_);
        modelSpace_ = space ? space->handle.value : 0;
        if (dwg_.header.version < R_13b1) {
            SortOld();
            return;
        }
        for (BITCODE_BL i = 0; i < dwg_.num_objects; ++i) {
            const auto& object = dwg_.object[i];
            if (object.supertype != DWG_SUPERTYPE_ENTITY || !object.tio.entity) {
                continue;
            }
            const auto& entity = *object.tio.entity;
            if (entity.entmode == 2) {
                owned_[modelSpace_].push_back(&object);
            } else if (entity.entmode != 1) { // 1 is on a sheet
                owned_[Target(entity.ownerhandle)].push_back(&object);
            }
        }
    }

    /// Before release 13 entities don't name their owner.
    void SortOld() {
        for (BITCODE_BL i = 0; i < dwg_.num_objects; ++i) {
            const auto& block = dwg_.object[i];
            if (!IsBlock(&block)) {
                continue;
            }
            auto& list = owned_[block.handle.value];
            for (const auto* each = get_first_owned_entity(&block); each && list.size() < dwg_.num_objects; each = get_next_owned_entity(&block, each)) {
                if (each->supertype == DWG_SUPERTYPE_ENTITY && each->tio.entity) {
                    list.push_back(each);
                }
            }
        }
    }

    void Code(int code) { out_ << code << '\n'; }
    void Text(int code, std::string_view text) {
        Code(code);
        for (const char letter : text) {
            out_ << (letter == '\n' || letter == '\r' ? ' ' : letter);
        }
        out_ << '\n';
    }
    void Whole(int code, long long value) {
        Code(code);
        out_ << value << '\n';
    }
    void Number(int code, double value) {
        Code(code);
        out_ << (std::isfinite(value) ? value : 0.0) << '\n';
    }
    template <typename Point>
    void Place(int code, const Point& p) {
        Number(code, p.x);
        Number(code + 10, p.y);
    }
    void Up(const BITCODE_BE& direction) {
        if (direction.x != 0.0 || direction.y != 0.0 || direction.z != 0.0) {
            Number(210, direction.x);
            Number(220, direction.y);
            Number(230, direction.z);
        }
    }
    static double Degrees(double radians) { return radians * 180.0 / std::numbers::pi; }

    /// The names of blocks can hold any letters, so they get new ones.
    static std::string NameOfBlock(BITCODE_RLL handle) { return "B" + std::to_string(handle); }

    const std::string& LayerOf(const Dwg_Object_Entity& entity) {
        const auto [found, isNew] = layers_.try_emplace(Target(entity.layer), "0");
        if (isNew) {
            int error = 0;
            if (const char* name = dwg_ent_get_layer_name(&entity, &error); name && error == 0) {
                found->second = name;
            }
        }
        return found->second;
    }

    void WriteBlock(const Dwg_Object& object) {
        Text(0, "BLOCK");
        Text(2, NameOfBlock(object.handle.value));
        Place(10, object.tio.object->tio.BLOCK_HEADER->base_pt);
        WriteAll(object.handle.value);
        Text(0, "ENDBLK");
    }

    void WriteAll(BITCODE_RLL owner) {
        const auto found = owned_.find(owner);
        if (found == owned_.end()) {
            return;
        }
        for (const auto* object : found->second) {
            WriteEntity(*object);
        }
    }

    /// As in a DXF file. LibreDWG has a name for each kind of dimension.
    static const char* NameOf(const Dwg_Object& object) {
        const std::string_view name = object.dxfname ? object.dxfname : "UNKNOWN";
        return name.starts_with("DIMENSION") ? "DIMENSION" : name.data();
    }

    void Start(const char* kind, const Dwg_Object& object) {
        Text(0, kind);
        Text(8, LayerOf(*object.tio.entity));
    }

    void WriteEntity(const Dwg_Object& object) {
        const auto& any = object.tio.entity->tio;
        if (!any.LINE) { // Whichever it is
            return;
        }
        switch (object.fixedtype) {
        case DWG_TYPE_LINE:
            Start("LINE", object);
            Place(10, any.LINE->start);
            Place(11, any.LINE->end);
            break;
        case DWG_TYPE_CIRCLE:
            Start("CIRCLE", object);
            Place(10, any.CIRCLE->center);
            Number(40, any.CIRCLE->radius);
            Up(any.CIRCLE->extrusion);
            break;
        case DWG_TYPE_ARC:
            Start("ARC", object);
            Place(10, any.ARC->center);
            Number(40, any.ARC->radius);
            Number(50, Degrees(any.ARC->start_angle));
            Number(51, Degrees(any.ARC->end_angle));
            Up(any.ARC->extrusion);
            break;
        case DWG_TYPE_ELLIPSE:
            Start("ELLIPSE", object);
            Place(10, any.ELLIPSE->center);
            Place(11, any.ELLIPSE->sm_axis);
            Number(40, any.ELLIPSE->axis_ratio);
            Number(41, any.ELLIPSE->start_angle);
            Number(42, any.ELLIPSE->end_angle);
            Up(any.ELLIPSE->extrusion);
            break;
        case DWG_TYPE_LWPOLYLINE:
            WriteFlatPolyline(object, *any.LWPOLYLINE);
            break;
        case DWG_TYPE_POLYLINE_2D:
            WritePolyline(object, any.POLYLINE_2D->flag & 1);
            Up(any.POLYLINE_2D->extrusion);
            WriteCorners(object);
            break;
        case DWG_TYPE_POLYLINE_3D:
            WritePolyline(object, 8 | (any.POLYLINE_3D->flag & 1));
            WriteCorners(object);
            break;
        case DWG_TYPE_SPLINE:
            WriteSpline(object, *any.SPLINE);
            break;
        case DWG_TYPE_INSERT:
            WriteInsert(object, *any.INSERT);
            break;
        case DWG_TYPE_MINSERT:
            WriteInsert(object, *any.MINSERT);
            Whole(70, any.MINSERT->num_cols);
            Whole(71, any.MINSERT->num_rows);
            Number(44, any.MINSERT->col_spacing);
            Number(45, any.MINSERT->row_spacing);
            break;
        case DWG_TYPE_BLOCK:
        case DWG_TYPE_ENDBLK:
        case DWG_TYPE_SEQEND:
            break;
        default:
            Start(NameOf(object), object);
            break;
        }
    }

    void WriteFlatPolyline(const Dwg_Object& object, const Dwg_Entity_LWPOLYLINE& line) {
        Start("LWPOLYLINE", object);
        Whole(70, (line.flag & 512) != 0 ? 1 : 0);
        for (BITCODE_BL i = 0; line.points && i < std::min(line.num_points, kMostPoints); ++i) {
            Place(10, line.points[i]);
            if (line.bulges && i < line.num_bulges && line.bulges[i] != 0.0) {
                Number(42, line.bulges[i]);
            }
        }
        Up(line.extrusion);
    }

    void WritePolyline(const Dwg_Object& object, int flags) {
        Start("POLYLINE", object);
        Whole(70, flags);
    }

    /// The corners are objects of their own, which name the polyline as their owner.
    void WriteCorners(const Dwg_Object& object) {
        const auto found = owned_.find(object.handle.value);
        const Entities none;
        for (const auto* corner : found == owned_.end() ? none : found->second) {
            const auto& any = corner->tio.entity->tio;
            if (corner->fixedtype == DWG_TYPE_VERTEX_2D && any.VERTEX_2D) {
                Text(0, "VERTEX");
                Whole(70, any.VERTEX_2D->flag);
                Place(10, any.VERTEX_2D->point);
                Number(42, any.VERTEX_2D->bulge);
            } else if (corner->fixedtype == DWG_TYPE_VERTEX_3D && any.VERTEX_3D) {
                Text(0, "VERTEX");
                Whole(70, any.VERTEX_3D->flag);
                Place(10, any.VERTEX_3D->point);
            }
        }
        Text(0, "SEQEND");
    }

    void WriteSpline(const Dwg_Object& object, const Dwg_Entity_SPLINE& spline) {
        Start("SPLINE", object);
        Whole(71, spline.degree);
        for (BITCODE_BL i = 0; spline.knots && i < std::min(spline.num_knots, kMostPoints); ++i) {
            Number(40, spline.knots[i]);
        }
        for (BITCODE_BL i = 0; spline.ctrl_pts && i < std::min(spline.num_ctrl_pts, kMostPoints); ++i) {
            Place(10, spline.ctrl_pts[i]);
            if (spline.weighted) {
                Number(41, spline.ctrl_pts[i].w);
            }
        }
        for (BITCODE_BL i = 0; spline.fit_pts && i < spline.num_fit_pts; ++i) {
            Place(11, spline.fit_pts[i]);
        }
    }

    template <typename Insert>
    void WriteInsert(const Dwg_Object& object, const Insert& insert) {
        Start("INSERT", object);
        Text(2, NameOfBlock(Target(insert.block_header)));
        Place(10, insert.ins_pt);
        Number(41, insert.scale.x);
        Number(42, insert.scale.y);
        Number(50, Degrees(insert.rotation));
        Up(insert.extrusion);
    }

    Dwg_Data& dwg_;
    std::ostream& out_;
    BITCODE_RLL modelSpace_ = 0;
    std::map<BITCODE_RLL, Entities> owned_; // By the owner
    std::map<BITCODE_RLL, std::string> layers_;
};

} // namespace

const char* WriteDwgAsDxf(const char* dwgFile, const char* dxfFile) {
    static Dwg_Data dwg{}; // Freed when the program ends
    if (dwg_read_file(dwgFile, &dwg) >= DWG_ERR_CRITICAL || dwg.num_objects == 0) {
        return "LibreDWG could not read the drawing";
    }
    std::ofstream out(dxfFile, std::ios::binary);
    DxfWriter(dwg, out).Write();
    out.close();
    return out ? nullptr : "The DXF file could not be written";
}
