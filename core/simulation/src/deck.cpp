#include "spark3d/simulation/deck.hpp"

#include "deck_writer.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

using meshing::VolumeMesh;

DeckWriter::DeckWriter(const Study& study, const VolumeMesh& mesh, const PrintMesh* printed, const FaceLookup& faceIndex, const std::vector<MeshPart>& parts)
    : study_(study),
      mesh_(mesh),
      print_(printed),
      faceIndex_(faceIndex),
      parts_(parts),
      nodeHeat_(mesh.nodes.size(), 0.0),
      nextNode_(mesh.nodes.size() + 1) {
    if (parts_.empty()) {
        parts_.push_back({study.bodyId, study.bodyId, {0, mesh.nodes.size()}, {0, mesh.elements.size()}, {0, mesh.faces.size()}});
    }
    for (auto* stream : {&out_, &boundaries_, &films_}) {
        stream->imbue(std::locale::classic());
        stream->precision(12);
    }
    deck_.nodeLoads.resize(mesh.nodes.size());
    warm_ = study.kind == StudyKind::Heat || study.kind == StudyKind::HeatStress;
    moves_ = study.kind != StudyKind::Heat;
    if (print_) {
        wedges_ = print_->wedges;
        const auto& printing = study.printing;
        fill_.reserve(mesh.elements.size());
        for (const auto& e : mesh.elements) {
            fill_.push_back(printing.IsSolid() ? 1.0 : printing.denser.DensityAt(MiddleOf(mesh, e), printing.infill));
        }
    }
}

kernel::Result<Deck> DeckWriter::Build() {
    using Out = kernel::Result<Deck>;
    std::string reason = MissingInput(study_);
    if (reason.empty() && mesh_.elements.empty()) {
        reason = "The body has no elements";
    }
    if (reason.empty() && parts_.size() > 1) {
        reason = FindContacts();
    }
    if (reason.empty() && moves_) {
        reason = AddSupports();
    }
    if (reason.empty() && parts_.size() > 1) {
        AddTies();
    }
    if (reason.empty()) {
        reason = AddLoads();
    }
    if (!reason.empty()) {
        return Out::Failure(reason);
    }
    ForEachPlastic([&](const Vec3&, double volume, const auto&, const auto&, double density) {
        deck_.massKg += volume * density * 1.0e-9;
    });
    for (const auto& f : deck_.nodeLoads) {
        deck_.totalForce = Plus(deck_.totalForce, f);
    }
    if (study_.kind == StudyKind::Impact) {
        return Out::Success(std::move(deck_)); // SPARK3D solves it, and only needs what is held and tied.
    }
    WriteModel();
    WriteStep();
    deck_.text = out_.str();
    return Out::Success(std::move(deck_));
}

kernel::Result<Deck> BuildDeck(const Study& study, const VolumeMesh& mesh, const FaceLookup& faceIndex, const std::vector<MeshPart>& parts) {
    const Printing& print = study.printing;
    if (!print.on || !UsesPrinting(study.kind) || !MissingInput(study).empty()) {
        return DeckWriter(study, mesh, nullptr, faceIndex, parts).Build();
    }
    PrintMesh printed;
    if (print.IsSolid()) {
        printed.mesh = mesh;
        printed.solid.assign(mesh.elements.size(), 1.0);
    } else {
        // Slicers measure the walls along the layers, and the top and the bottom across them.
        const Vec3 up = Unit(print.up);
        printed = MakePrintMesh(mesh, [&](const Vec3& normal) {
            const double steep = std::abs(Dot(normal, up));
            return std::max(print.topAndBottom * steep, print.wall * std::sqrt(std::max(0.0, 1.0 - steep * steep)));
        });
    }
    auto deck = DeckWriter(study, printed.mesh, &printed, faceIndex, {}).Build();
    if (deck) {
        deck.value.printed = std::move(printed);
    }
    return deck;
}

} // namespace spark3d::simulation
