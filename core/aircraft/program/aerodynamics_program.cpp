// Calculates the flow around an airplane with flow5: spark3d-aerodynamics <job.json> <result.json>
//
// It is a program of its own for three reasons. flow5 keeps everything in global variables. Its class
// names, such as Surface and Node, are so general that they could clash with those of other libraries.
// And it stops the whole program when something inside it goes wrong.

#include <api.h>
#include <foil.h>
#include <objects2d.h>
#include <objects3d.h>
#include <panelanalysis.h>
#include <planeopp.h>
#include <planepolar.h>
#include <planetask.h>
#include <planexfl.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using nlohmann::json;

constexpr double kDegreesPerRadian = 180.0 / std::numbers::pi;

void AddFoil(const std::string& name, const json& station) {
    auto* foil = new Foil; // flow5 deletes it
    std::vector<Node2d> nodes;
    for (const auto& p : station.at("airfoil")) {
        nodes.emplace_back(p.at(0).get<double>(), p.at(1).get<double>());
    }
    foil->setName(name);
    foil->setBaseNodes(nodes);
    foil->initGeometry();
    foil->rePanel(150, 0.7);
    if (const double hinge = station.at("hinge").get<double>(); hinge > 0.0) {
        foil->setTEFlapData(true, hinge, 0.5, 0.0);
    }
    Objects2d::insertThisFoil(foil);
}

/// Adds a wing, and to `turns` how far each of its flaps turns for each control.
void AddWing(PlaneXfl& plane, const json& wing, std::size_t index, std::vector<std::vector<double>>& turns) {
    const auto& stations = wing.at("stations");
    const bool fin = wing.at("fin").get<bool>();
    const int count = static_cast<int>(stations.size());
    WingXfl* out = plane.addWing();
    fin ? out->makeDefaultFin() : index == 0 ? out->makeDefaultWing() : out->makeDefaultStab();
    out->setName("Wing " + std::to_string(index + 1));
    out->setTwoSided(!fin);
    while (out->nSections() < count) {
        out->insertSection(1);
    }
    while (out->nSections() > count) {
        out->removeSection(1);
    }
    const double span = stations.back().at("span").get<double>();
    for (int i = 0; i < count; ++i) {
        const auto& s = stations.at(static_cast<std::size_t>(i));
        const std::string foil = "Foil " + std::to_string(index + 1) + "." + std::to_string(i + 1);
        AddFoil(foil, s);
        WingSection& section = out->section(i);
        section.setFoilNames(foil, foil);
        section.setYPosition(s.at("span").get<double>());
        section.setChord(s.at("chord").get<double>());
        section.setXOffset(s.at("leadingEdge").get<double>());
        section.setTwist(s.at("twist").get<double>());
        section.setDihedral(s.at("dihedral").get<double>());
        section.setNX(index == 0 ? 13 : 9);
        section.setXDistType(xfl::TANH);
        section.setYDistType(xfl::UNIFORM);
        if (i + 1 < count) {
            const double length =
                stations.at(static_cast<std::size_t>(i) + 1).at("span").get<double>() - s.at("span").get<double>();
            section.setNY(std::max(3, static_cast<int>(std::lround((index == 0 ? 30.0 : 12.0) * length / span))));
        }
    }
    const auto& at = wing.at("at");
    out->setPosition({at.at(0).get<double>(), at.at(1).get<double>(), at.at(2).get<double>()});
    out->setRx(fin ? -90.0 : 0.0);
    out->setRy(0.0);
    out->setClosedInnerSide(fin);

    // flow5 counts the flaps from the left tip to the right one. A wing on one side is a left one.
    const auto addTurns = [&](int piece, const char* side) {
        const auto& inner = stations.at(static_cast<std::size_t>(piece));
        const auto& outer = stations.at(static_cast<std::size_t>(piece) + 1);
        if (inner.at("hinge").get<double>() > 0.0 && outer.at("hinge").get<double>() > 0.0) {
            turns.push_back(inner.at(side).get<std::vector<double>>());
        }
    };
    for (int i = count - 2; i >= 0; --i) {
        addTurns(i, "left");
    }
    for (int i = 0; !fin && i < count - 1; ++i) {
        addTurns(i, "right");
    }
}

json Point(const PlaneOpp& flow, const json& names) {
    const AeroForces& f = flow.aeroForces();
    const StabDerivatives& d = flow.m_SD;
    json out{{"angle", flow.alpha()},
             {"lift", f.CL()},
             {"drag", f.CD()},
             {"inducedDrag", f.CDi()},
             {"pitch", f.Cm()},
             {"liftByAngle", -d.CZa},
             {"pitchByAngle", d.Cma},
             {"sideBySlip", d.CYb},
             {"rollBySlip", d.Clb},
             {"yawBySlip", d.Cnb},
             {"liftByPitchRate", -d.CZq},
             {"pitchByPitchRate", d.Cmq},
             {"sideByRollRate", d.CYp},
             {"rollByRollRate", d.Clp},
             {"yawByRollRate", d.Cnp},
             {"sideByYawRate", d.CYr},
             {"rollByYawRate", d.Clr},
             {"yawByYawRate", d.Cnr},
             {"neutralPoint", d.XNP},
             {"controls", json::array()}};
    for (std::size_t i = 0; i < names.size(); ++i) {
        out["controls"].push_back({{"name", names[i]},
                                   {"lift", -d.CZe.at(i) * kDegreesPerRadian},
                                   {"side", d.CYe.at(i) * kDegreesPerRadian},
                                   {"roll", d.CLe.at(i) * kDegreesPerRadian},
                                   {"pitch", d.CMe.at(i) * kDegreesPerRadian},
                                   {"yaw", d.CNe.at(i) * kDegreesPerRadian}});
    }
    return out;
}

json Analyze(const json& job) {
    auto* plane = new PlaneXfl; // flow5 deletes it
    plane->setName("Airplane");
    Objects3d::insertPlane(plane);
    std::vector<std::vector<double>> turns;
    const auto& wings = job.at("wings");
    for (std::size_t i = 0; i < wings.size(); ++i) {
        AddWing(*plane, wings[i], i, turns);
    }
    plane->makePlane(false, false, false); // Thin wings, no triangles
    if (plane->nFlaps() != static_cast<int>(turns.size())) {
        throw std::runtime_error("the control surfaces do not fit on the wings");
    }

    auto* polar = new PlanePolar; // flow5 deletes it
    polar->setName("Analysis");
    polar->setPlaneName(plane->name());
    polar->setType(xfl::T1POLAR);
    // The vortex lattice agrees with AVL. The triangles give a fifth too little damping in turns.
    polar->setAnalysisMethod(xfl::VLM2);
    polar->setReferenceDim(xfl::CUSTOM);
    polar->setReferenceArea(job.at("area").get<double>());
    polar->setReferenceSpanLength(job.at("span").get<double>());
    polar->setReferenceChordLength(job.at("chord").get<double>());
    polar->setVelocity(job.at("speed").get<double>());
    polar->setDensity(job.at("density").get<double>());
    polar->setViscosity(job.at("viscosity").get<double>());
    polar->setThinSurfaces(true);
    polar->setViscous(true);
    polar->setViscOnTheFly(true);
    polar->setAutoInertia(false);
    const auto& center = job.at("center");
    polar->setCoG({center.at(0).get<double>(), center.at(1).get<double>(), center.at(2).get<double>()});
    polar->setMass(0.0);
    polar->resizeFlapCtrls(plane);
    const auto& names = job.at("controls");
    for (std::size_t c = 0; c < names.size(); ++c) {
        AngleControl control;
        control.setName(names[c].get<std::string>());
        control.resizeValues(static_cast<int>(turns.size()));
        for (std::size_t i = 0; i < turns.size(); ++i) {
            control.setValue(static_cast<int>(i), turns[i].at(c)); // Degrees
        }
        polar->addAVLControl(control);
    }
    Objects3d::insertPlPolar(polar);

    PanelAnalysis::setMaxThreadCount(static_cast<int>(std::max(1U, std::thread::hardware_concurrency())));
    PlaneTask task;
    task.outputToStdIO(false);
    task.setKeepOpps(true);
    task.setObjects(plane, polar);
    task.setComputeDerivatives(true);
    task.setOppList(job.at("angles").get<std::vector<double>>());
    task.run();

    json points = json::array();
    for (const PlaneOpp* flow : task.planeOppList()) {
        if (flow && !flow->isOut()) {
            points.push_back(Point(*flow, names));
        }
    }
    if (points.empty() && task.hasErrors()) {
        throw std::runtime_error("flow5 found no solution");
    }
    return {{"points", points}};
}

int Run(const std::filesystem::path& job, const std::filesystem::path& result) {
    json out;
    try {
        std::ifstream in(job, std::ios::binary);
        out = Analyze(json::parse(in));
    } catch (const std::exception& e) {
        out = {{"error", e.what()}};
    }
    globals::deleteObjects();
    const bool failed = out.contains("error");
    // Numbers that are not finite become null, which the reader refuses.
    std::ofstream file(result, std::ios::binary);
    file << out.dump(-1, ' ', false, json::error_handler_t::replace);
    file.close();
    return !file || failed ? 1 : 0;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[]) {
#else
int main(int argc, char* argv[]) {
#endif
    return argc == 3 ? Run(argv[1], argv[2]) : 2;
}
