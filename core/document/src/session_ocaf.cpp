#include "document_session_impl.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <NCollection_IndexedMap.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDF_Label.hxx>
#include <TDataStd_Integer.hxx>
#include <TDataStd_Name.hxx>
#include <TDataStd_Real.hxx>
#include <TNaming_Builder.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <cstddef>

namespace spark3d::document {

void DocumentSession::Impl::SyncToOcaf() {
    const TDF_Label root = doc->Main();
    // OCAF records no undo step for a command that leaves its labels alone, such as a
    // global parameter edit. The revision keeps its undo list in step with ours.
    TDataStd_Integer::Set(root, ++ocafRevision);

    const TDF_Label featuresLabel = root.FindChild(1, true);
    const TDF_Label bodiesLabel = root.FindChild(2, true);

    featuresLabel.ForgetAllAttributes(true);
    bodiesLabel.ForgetAllAttributes(true);

    TDataStd_Name::Set(featuresLabel, TCollection_ExtendedString("Features"));
    TDataStd_Name::Set(bodiesLabel, TCollection_ExtendedString("Bodies"));

    for (std::size_t i = 0; i < features.size(); ++i) {
        const auto& f = features[i];
        const TDF_Label fLabel =
            featuresLabel.FindChild(static_cast<int>(i + 1), true);
        TDataStd_Name::Set(fLabel, TCollection_ExtendedString(f.id.c_str()));

        const TDF_Label paramsLabel = fLabel.FindChild(1, true);
        int tag = 1;
        for (const auto& [k, v] : f.parameters) {
            const TDF_Label pLabel = paramsLabel.FindChild(tag++, true);
            TDataStd_Name::Set(pLabel, TCollection_ExtendedString(k.c_str()));
            TDataStd_Real::Set(pLabel, v);
        }
    }

    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto& b = bodies[i];
        const TDF_Label bLabel =
            bodiesLabel.FindChild(static_cast<int>(i + 1), true);
        TDataStd_Name::Set(bLabel, TCollection_ExtendedString(b.id.c_str()));

        const TopoDS_Shape& occtShape = kernel::OcctShape(b.shape);
        if (!occtShape.IsNull()) {
            TNaming_Builder nb(bLabel);
            nb.Generated(occtShape);

            using ShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
            ShapeMap faceMap;
            ShapeMap edgeMap;
            TopExp::MapShapes(occtShape, TopAbs_FACE, faceMap);
            TopExp::MapShapes(occtShape, TopAbs_EDGE, edgeMap);

            const TDF_Label facesRoot = bLabel.FindChild(1, true);
            TDataStd_Name::Set(facesRoot, TCollection_ExtendedString("Faces"));
            for (std::size_t fi = 0; fi < b.faces.size(); ++fi) {
                const auto& fRef = b.faces[fi];
                const TDF_Label fl = facesRoot.FindChild(static_cast<int>(fi + 1), true);
                TDataStd_Name::Set(fl, TCollection_ExtendedString(fRef.id.c_str()));
                if (fRef.currentIndex >= 0 && fRef.currentIndex < faceMap.Extent()) {
                    const TopoDS_Shape& sub = faceMap.FindKey(fRef.currentIndex + 1);
                    TNaming_Builder fnb(fl);
                    if (fRef.role == TopoRole::Generated) {
                        fnb.Generated(sub);
                    } else {
                        fnb.Modify(sub, sub);
                    }
                }
            }

            const TDF_Label edgesRoot = bLabel.FindChild(2, true);
            TDataStd_Name::Set(edgesRoot, TCollection_ExtendedString("Edges"));
            for (std::size_t ei = 0; ei < b.edges.size(); ++ei) {
                const auto& eRef = b.edges[ei];
                const TDF_Label el = edgesRoot.FindChild(static_cast<int>(ei + 1), true);
                TDataStd_Name::Set(el, TCollection_ExtendedString(eRef.id.c_str()));
                if (eRef.currentIndex >= 0 && eRef.currentIndex < edgeMap.Extent()) {
                    const TopoDS_Shape& sub = edgeMap.FindKey(eRef.currentIndex + 1);
                    TNaming_Builder enb(el);
                    if (eRef.role == TopoRole::Generated) {
                        enb.Generated(sub);
                    } else {
                        enb.Modify(sub, sub);
                    }
                }
            }
        }
    }
}

int DocumentSession::OcafUndoCount() const {
    return impl_->doc->GetAvailableUndos();
}

int DocumentSession::OcafRedoCount() const {
    return impl_->doc->GetAvailableRedos();
}

} // namespace spark3d::document
