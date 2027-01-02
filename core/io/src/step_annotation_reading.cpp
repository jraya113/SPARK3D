#include "step_annotations.hpp"

#include "step_annotation_parts.hpp"
#include "step_callouts.hpp"
#include "step_completion.hpp"
#include "tolerance_signs.hpp"

#include <TCollection_AsciiString.hxx>
#include <TDataStd_Name.hxx>
#include <XCAFDimTolObjects_DatumObject.hxx>
#include <XCAFDoc_Datum.hxx>
#include <XCAFDoc_DimTolTool.hxx>
#include <XCAFDoc_Dimension.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_GeomTolerance.hxx>
#include <gp_Ax2.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::io {

namespace {

template <typename Object>
void ReadLook(const Object& object, const TopLoc_Location& place, StepAnnotation& to) {
    if (to.text.empty()) {
        to.text = FromText(object.GetPresentationName());
    }
    to.hasPlane = object.HasPlane();
    if (to.hasPlane) {
        const gp_Ax2 plane = object.GetPlane().Transformed(place.Transformation());
        to.at = From(plane.Location().XYZ());
        to.right = From(plane.XDirection().XYZ());
        to.up = From(plane.YDirection().XYZ());
    }
}

std::vector<kernel::Shape> ItemsOf(const Labels& labels, const Topology& topology, TopLoc_Location& place) {
    std::vector<kernel::Shape> out;
    for (const auto& label : labels) {
        const auto found = topology.ItemOf(XCAFDoc_ShapeTool::GetShape(label));
        if (found.part) {
            if (out.empty()) {
                place = found.part->place;
            }
            out.push_back(found.item);
        }
    }
    return out;
}

StepAnnotation ReadSize(const XCAFDimTolObjects_DimensionObject& object, StepAnnotation out) {
    const auto type = object.GetType();
    if (type == XCAFDimTolObjects_DimensionType_CommonLabel || type == XCAFDimTolObjects_DimensionType_DimensionPresentation) {
        out.kind = StepAnnotation::Kind::Text;
        return out;
    }
    auto& size = out.size;
    const auto known = std::find_if(kSizes.begin(), kSizes.end(), [&](const auto& entry) { return entry.second == type; });
    if (known != kSizes.end()) {
        size.kind = known->first;
    } else if (type == XCAFDimTolObjects_DimensionType_Size_Angular) {
        size.kind = StepSize::Kind::Angle;
    } else if (type == XCAFDimTolObjects_DimensionType_Size_Thickness) {
        size.kind = StepSize::Kind::Distance;
    } else if (XCAFDimTolObjects_DimensionObject::IsDimensionalLocation(type)) {
        size.kind = StepSize::Kind::Distance; // Such as the one from an outer to an inner side
    } else {
        size.kind = StepSize::Kind::Other;
    }
    out.kind = StepAnnotation::Kind::Size;
    size.value = object.GetValue();
    if (object.IsDimWithRange()) {
        const double low = object.GetLowerBound();
        const double high = object.GetUpperBound();
        size.value = 0.5 * (low + high); // Such a size has no other one
        size.upper = high - size.value;
        size.lower = low - size.value;
        size.asLimits = true;
    } else if (object.IsDimWithPlusMinusTolerance()) {
        size.upper = object.GetUpperTolValue();
        size.lower = -object.GetLowerTolValue();
    } else if (object.IsDimWithClassOfTolerance()) {
        size.fit = FitOf(object);
    }
    // The reader skips the number of decimals, so take as many as the numbers need.
    size.decimals = 0;
    for (const double number : {size.value + (size.asLimits ? *size.upper : 0.0), size.upper.value_or(0.0), size.lower.value_or(0.0)}) {
        while (size.decimals < 4 && std::abs(number - std::round(number * std::pow(10.0, size.decimals)) / std::pow(10.0, size.decimals)) > 1.0e-6) {
            ++size.decimals;
        }
    }
    for (int i = 0; i < object.NbDescriptions(); ++i) {
        const auto text = FromText(object.GetDescription(i));
        if (text == kExact || text == "basic") {
            size.exact = true;
        } else if (text == kReference || text == "reference") {
            size.reference = true;
        } else if (!text.empty()) {
            size.notes.push_back(text);
        }
    }
    for (auto& sign : SizeSigns(object)) {
        size.notes.push_back(std::move(sign));
    }
    return out;
}

bool HasFacesOf(const StepAnnotation& picture, const StepAnnotation& data) {
    const auto isThere = [&picture](const kernel::Shape& item) {
        return std::any_of(picture.on.begin(), picture.on.end(), [&](const auto& face) { return kernel::OcctShape(face).IsSame(kernel::OcctShape(item)); });
    };
    return !data.on.empty() && std::all_of(data.on.begin(), data.on.end(), isThere) && std::all_of(data.to.begin(), data.to.end(), isThere);
}

/// Nothing for a name without a mark
int NumberOfPicture(const std::string& name) {
    const auto marked = FromMark(name);
    return marked ? static_cast<int>(marked->first) : 0;
}

/// Gives sizes, tolerances and datums the place of their pictures, and texts their words. What is left
/// as a text without words is a picture of something unknown.
void JoinPictures(std::vector<StepAnnotation>& all, const std::map<std::string, Callout>& callouts) {
    using Kind = StepAnnotation::Kind;
    std::vector<StepAnnotation> pictures;
    std::vector<StepAnnotation> data;
    for (auto& one : all) {
        (one.kind == Kind::Text && callouts.contains(one.text) ? pictures : data).push_back(std::move(one));
    }
    const auto look = [](const StepAnnotation& from, StepAnnotation& to) {
        if (from.hasPlane && !to.hasPlane) {
            to.hasPlane = true;
            to.at = from.at;
            to.right = from.right;
            to.up = from.up;
        }
    };
    const auto datum = [&data](const std::string& letter) {
        return std::find_if(data.begin(), data.end(), [&](const auto& one) { return one.kind == Kind::Datum && one.text == letter; });
    };
    for (auto& picture : pictures) {
        const auto& means = callouts.at(picture.text);
        picture.number = NumberOfPicture(picture.text);
        switch (means.kind) {
        case Callout::Kind::Datum:
            if (const auto found = datum(means.text); found == data.end()) {
                picture.kind = Kind::Datum;
                picture.text = means.text;
                data.push_back(std::move(picture));
            } else {
                found->on = found->on.empty() ? picture.on : found->on;
                found->number = picture.number;
                look(picture, *found);
            }
            break;
        case Callout::Kind::Text:
            if (datum(means.text) == data.end()) { // Not only the letter once more
                picture.text = std::string(kNoteText) + means.text;
                data.push_back(std::move(picture));
            }
            break;
        case Callout::Kind::Size:
        case Callout::Kind::Tolerance: {
            const auto kind = means.kind == Callout::Kind::Size ? Kind::Size : Kind::Tolerance;
            const auto found = std::find_if(data.begin(), data.end(), [&](const auto& one) {
                return one.kind == kind && (one.text == picture.text || (one.text.empty() && !one.hasPlane && HasFacesOf(picture, one)));
            });
            if (found == data.end()) {
                data.push_back(std::move(picture));
            } else {
                found->text = picture.text;
                look(picture, *found);
            }
            break;
        }
        case Callout::Kind::Unknown:
            data.push_back(std::move(picture));
            break;
        }
    }
    all = std::move(data);
}

void PlaceTarget(const TopLoc_Location& place, StepTarget& target) {
    if (target.middle) {
        target.middle = From(Point(*target.middle).Transformed(place.Transformation()).XYZ());
    }
}

/// Adds a text without words, which counts as left out, for each tolerance and datum target of the file
/// that Open CASCADE did not read or read only in part. A picture that is alone already counts for one.
void AddMissing(std::vector<StepAnnotation>& all, const std::map<std::string, Callout>& callouts, const InFile& there, int tolerances, int targets) {
    const auto alone = std::count_if(all.begin(), all.end(), [&](const auto& one) {
        const auto means = one.kind == StepAnnotation::Kind::Text ? callouts.find(one.text) : callouts.end();
        return means != callouts.end() && (means->second.kind == Callout::Kind::Tolerance || means->second.kind == Callout::Kind::Unknown);
    });
    const int unread = std::max(0, there.tolerances - tolerances) + std::max(0, there.targets - targets);
    const int missing = std::max(0, unread - static_cast<int>(alone)) + there.partly;
    all.insert(all.end(), static_cast<std::size_t>(missing), StepAnnotation{});
}

/// Reads the annotations of a STEP file
class AnnotationReading {
public:
    AnnotationReading(const std::vector<PartInFile>& parts, const handle<Interface_InterfaceModel>& file,
                      std::vector<StepAnnotation>& out, const occ::handle<XCAFDoc_DimTolTool>& tool,
                      const std::map<int, ToleranceInFile>& details)
        : parts_(parts), file_(file), out_(out), tool_(tool), details_(details) {}

    std::vector<StepAnnotation> Run();

private:
    StepAnnotation Start(const TDF_Label& label, TopLoc_Location& place);
    void ReadDimensions();
    void ReadTolerances();
    void AddDetails(int number, StepTolerance& tolerance) const;
    void JoinRows();
    void TakeMarks();

    const std::vector<PartInFile>& parts_;
    const handle<Interface_InterfaceModel>& file_;
    std::vector<StepAnnotation>& out_;
    const occ::handle<XCAFDoc_DimTolTool>& tool_;
    const std::map<int, ToleranceInFile>& details_;
    Topology topology_{parts_};
    Labels labels_;
    std::map<std::string, std::size_t> datums_;
    std::set<std::pair<std::string, int>> targets_;
    int tolerances_ = 0;
};

std::vector<StepAnnotation> AnnotationReading::Run() {
    tool_->GetDatumLabels(labels_);
    ReadDimensions();

    labels_.Clear();
    tool_->GetGeomToleranceLabels(labels_);
    ReadTolerances();
    const auto callouts = ReadCallouts(file_);
    JoinPictures(out_, callouts);
    AddMissing(out_, callouts, CountInFile(file_), tolerances_, static_cast<int>(targets_.size()));
    JoinRows();
    TakeMarks();
    return out_;
}

/// The number that a tolerance has in the file. Open CASCADE keeps its name, which has a mark.
int NumberOf(const TDF_Label& label) {
    handle<TDataStd_Name> name;
    const auto marked = label.FindAttribute(TDataStd_Name::GetID(), name) ? FromMark(TCollection_AsciiString(name->Get()).ToCString()) : std::nullopt;
    return marked ? static_cast<int>(marked->first) : 0;
}

void AnnotationReading::AddDetails(int number, StepTolerance& tolerance) const {
    if (const auto found = details_.find(number); found != details_.end()) {
        tolerance.allAround = tolerance.allAround || found->second.allAround;
        tolerance.each = found->second.each;
        tolerance.outside = found->second.outside;
    }
}

/// A composite frame has one tolerance for each row.
void AnnotationReading::JoinRows() {
    std::set<int> joined;
    // The lowest row first, so that each one has those below it already.
    for (auto row = details_.rbegin(); row != details_.rend(); ++row) {
        const auto find = [&](int number) {
            return std::find_if(out_.begin(), out_.end(), [&](const auto& one) { return number > 0 && one.kind == StepAnnotation::Kind::Tolerance && one.number == number; });
        };
        const auto lower = find(row->first);
        const auto upper = find(row->second.upper);
        if (lower == out_.end() || upper == out_.end() || lower == upper || (!row->second.hasOwnSign && lower->tolerance.kind != upper->tolerance.kind)) {
            continue;
        }
        auto& rows = upper->tolerance.more;
        auto below = std::move(lower->tolerance.more);
        lower->tolerance.more.clear();
        lower->tolerance.hasOwnSign = row->second.hasOwnSign;
        rows.push_back(lower->tolerance);
        rows.insert(rows.end(), below.begin(), below.end());
        joined.insert(row->first);
    }
    std::erase_if(out_, [&](const auto& one) { return one.kind == StepAnnotation::Kind::Tolerance && joined.contains(one.number); });
}

void AnnotationReading::TakeMarks() {
    for (auto& one : out_) {
        if (one.kind == StepAnnotation::Kind::Tolerance) {
            one.number = 0; // Until here its own, and from here that of its picture
        }
        if (const auto marked = FromMark(one.text)) {
            one.number = static_cast<int>(marked->first);
            one.text = marked->second;
        }
    }
}

StepAnnotation AnnotationReading::Start(const TDF_Label& label, TopLoc_Location& place) {
    StepAnnotation annotation;
    Labels on;
    Labels to;
    XCAFDoc_DimTolTool::GetRefShapeLabel(label, on, to);
    TopLoc_Location other;
    annotation.to = ItemsOf(to, topology_, other);
    annotation.on = ItemsOf(on, topology_, place);
    return annotation;
}

void AnnotationReading::ReadDimensions() {
    for (const auto& label : labels_) {
        handle<XCAFDoc_Datum> attribute;
        const auto object = label.FindAttribute(XCAFDoc_Datum::GetID(), attribute) ? attribute->GetObject() : nullptr;
        if (object.IsNull() || object->GetName().IsNull()) {
            continue;
        }
        // Every tolerance has a copy of its datums, and only one of them may have a look.
        TopLoc_Location place;
        auto datum = Start(label, place);
        if (object->IsDatumTarget()) {
            datum.kind = StepAnnotation::Kind::Target;
            datum.target = ReadTarget(*object);
            if (targets_.emplace(datum.target.letter, datum.target.number).second) {
                ReadLook(*object, place, datum);
                PlaceTarget(place, datum.target);
                out_.push_back(std::move(datum));
            }
            continue;
        }
        datum.kind = StepAnnotation::Kind::Datum;
        datum.text = FromText(object->GetName());
        datum.number = NumberOfPicture(FromText(object->GetPresentationName()));
        ReadLook(*object, place, datum);
        const auto [known, isNew] = datums_.emplace(datum.text, out_.size());
        if (isNew) {
            out_.push_back(std::move(datum));
        } else if (out_[known->second].on.empty() || (!out_[known->second].hasPlane && datum.hasPlane && !datum.on.empty())) {
            out_[known->second] = std::move(datum);
        }
    }

    labels_.Clear();
    tool_->GetDimensionLabels(labels_);
    for (const auto& label : labels_) {
        handle<XCAFDoc_Dimension> attribute;
        const auto object = label.FindAttribute(XCAFDoc_Dimension::GetID(), attribute) ? attribute->GetObject() : nullptr;
        if (object.IsNull()) {
            continue;
        }
        TopLoc_Location place;
        auto size = ReadSize(*object, Start(label, place));
        ReadLook(*object, place, size);
        out_.push_back(std::move(size));
    }
}

void AnnotationReading::ReadTolerances() {
    for (const auto& label : labels_) {
        handle<XCAFDoc_GeomTolerance> attribute;
        const auto object = label.FindAttribute(XCAFDoc_GeomTolerance::GetID(), attribute) ? attribute->GetObject() : nullptr;
        const auto kind = object.IsNull() ? kKinds.end() : std::find_if(kKinds.begin(), kKinds.end(), [&](const auto& entry) {
            return entry.second == object->GetType();
        });
        if (kind == kKinds.end()) {
            continue;
        }
        if (const auto known = details_.find(NumberOf(label)); known != details_.end() && known->second.isMadeUp) {
            ++tolerances_;
            continue;
        }
        TopLoc_Location place;
        auto annotation = Start(label, place);
        annotation.kind = StepAnnotation::Kind::Tolerance;
        annotation.number = NumberOf(label);
        auto& tolerance = annotation.tolerance;
        tolerance.kind = kind->first;
        tolerance.diameter = object->GetTypeOfValue() == XCAFDimTolObjects_GeomToleranceTypeValue_Diameter;
        tolerance.value = object->GetValue();
        const auto condition = object->GetMaterialRequirementModifier();
        tolerance.condition = condition == XCAFDimTolObjects_GeomToleranceMatReqModif_M   ? MaterialCondition::Maximum
                              : condition == XCAFDimTolObjects_GeomToleranceMatReqModif_L ? MaterialCondition::Least
                                                                                          : MaterialCondition::None;
        ReadSigns(*object, tolerance);
        AddDetails(annotation.number, tolerance);
        if (tolerance.allOver) { // It belongs to the part, so any face of it will do.
            annotation.on = topology_.AnyFace();
        }
        Labels used;
        XCAFDoc_DimTolTool::GetDatumWithObjectOfTolerLabels(label, used);
        std::map<int, std::vector<StepDatum>> inOrder;
        for (const auto& datumLabel : used) {
            handle<XCAFDoc_Datum> datumAttribute;
            const auto datum = datumLabel.FindAttribute(XCAFDoc_Datum::GetID(), datumAttribute) ? datumAttribute->GetObject() : nullptr;
            if (datum.IsNull() || datum->GetName().IsNull()) {
                continue;
            }
            StepDatum one{FromText(datum->GetName()), MaterialCondition::None};
            ReadSigns(*datum, one);
            auto& together = inOrder[datum->GetPosition()];
            if (std::none_of(together.begin(), together.end(), [&](const auto& other) { return other.letter == one.letter; })) {
                together.push_back(std::move(one));
            }
        }
        for (auto& [position, together] : inOrder) {
            tolerance.datums.push_back(std::move(together));
        }
        ReadLook(*object, place, annotation);
        out_.push_back(std::move(annotation));
        ++tolerances_;
    }
}

} // namespace

std::vector<StepAnnotation> ReadAnnotations(const std::vector<PartInFile>& parts, const handle<TDocStd_Document>& document,
                                            const handle<Interface_InterfaceModel>& file, const std::map<int, ToleranceInFile>& details) {
    std::vector<StepAnnotation> out;
    const auto tool = XCAFDoc_DocumentTool::DimTolTool(document->Main());
    return AnnotationReading(parts, file, out, tool, details).Run();
}

} // namespace spark3d::io
