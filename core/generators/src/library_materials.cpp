// What the parts of the library are sold in, as IDs of the materials library. The first is the usual one.
#include "library_tables.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::generators::tables {

namespace {

using Ids = std::vector<std::string>;

struct Rule {
    std::vector<std::string_view> families; // How their IDs start
    Ids materials;
};

const std::vector<Rule>& Rules() {
    static const std::vector<Rule> kRules{
        // Bolts and screws
        {{"iso-4762", "din-7984", "iso-7380-1", "iso-10642", "iso-7379"},
         {"bolt-steel-class-12-9", "bolt-steel-class-10-9", "bolt-steel-class-8-8", "bolt-stainless-a2-70", "bolt-stainless-a4-80",
          "titanium-ti-6al-4v"}},
        {{"iso-1207", "iso-2009", "iso-7045", "iso-7046-1"},
         {"bolt-steel-class-4-6", "bolt-steel-class-8-8", "bolt-stainless-a2-70", "bolt-stainless-a4-80", "brass-c36000-free-cutting",
          "nylon-66-pa66"}},
        {{"en-14399-4"}, {"bolt-steel-class-10-9", "bolt-steel-class-8-8"}},
        {{"din-580"}, {"steel-mild-a36", "bolt-stainless-a2-70", "bolt-stainless-a4-80"}},
        {{"din-571", "din-603"}, {"bolt-steel-class-4-6", "bolt-steel-class-8-8", "bolt-stainless-a2-70", "bolt-stainless-a4-80"}},
        {{"din-976"},
         {"bolt-steel-class-4-6", "bolt-steel-class-8-8", "bolt-steel-class-10-9", "bolt-stainless-a2-70", "bolt-stainless-a4-80",
          "brass-c36000-free-cutting", "nylon-66-pa66"}},
        {{"iso-4026", "iso-4027", "iso-4028", "iso-4029"}, {"bolt-steel-class-12-9", "bolt-stainless-a2-70", "bolt-stainless-a4-80"}},
        {{"astm-f3125"}, {"bolt-steel-a325", "bolt-steel-a490"}},
        {{"asme-b18.3-set"}, {"bolt-steel-class-12-9", "stainless-steel-304", "stainless-steel-316"}},
        {{"asme-b18.3"}, {"bolt-steel-class-12-9", "stainless-steel-304", "stainless-steel-316"}},
        {{"asme-b18.6.3", "asme-b18.2.1-lag", "asme-b18.5", "asme-b18.31.3"},
         {"bolt-steel-grade-2", "bolt-steel-grade-5", "bolt-steel-grade-8", "stainless-steel-304", "stainless-steel-316", "brass-c36000-free-cutting"}},
        {{"asme-b18.2.1"},
         {"bolt-steel-grade-5", "bolt-steel-grade-8", "bolt-steel-grade-2", "stainless-steel-304", "stainless-steel-316",
          "brass-c36000-free-cutting"}},
        // Washers that spring or carry high loads
        {{"din-127", "asme-b18.21.1-lock"}, {"steel-1075-spring-strip", "stainless-steel-302", "bronze-c51000-phosphor-bronze"}},
        {{"astm-f436"}, {"steel-1045-cold-drawn"}},
        // Pins
        {{"iso-8734", "iso-8735", "asme-b18.8.2-dowel"},
         {"steel-4140-quenched-and-tempered-up-to-16-mm", "stainless-steel-420-hardened", "stainless-steel-316"}},
        {{"iso-2338", "iso-2339", "asme-b18.8.2-taper", "iso-8740", "iso-8739", "iso-8744", "iso-8745", "iso-8746"},
         {"steel-1018-cold-drawn", "steel-1045-cold-drawn", "stainless-steel-303", "stainless-steel-316"}},
        {{"iso-8752", "iso-8750", "asme-b18.8.2-spring", "asme-b18.8.2-coiled"},
         {"steel-1075-spring-strip", "stainless-steel-420-hardened", "stainless-steel-302"}},
        {{"iso-234", "asme-b18.8.1-clevis", "clevis-pin", "detent-pin"},
         {"steel-1018-cold-drawn", "steel-1045-cold-drawn", "stainless-steel-303", "stainless-steel-316"}},
        {{"iso-1234", "asme-b18.8.1-cotter"}, {"steel-mild-a36", "stainless-steel-304", "stainless-steel-316", "brass-c36000-free-cutting"}},
        {{"hitch-pin", "spring-cotter", "din-11024", "din-11023"}, {"steel-music-wire-a228", "stainless-steel-302"}},
        // Rivets
        {{"iso-15977", "ifi-114"}, {"aluminum-5052-h32", "steel-mild-a36", "stainless-steel-304", "monel-400"}},
        // Bearings
        {{"bearing-unit"}, {"cast-iron-gray-class-30", "cast-iron-ductile-65-45-12", "stainless-steel-304"}},
        {{"bushing-sintered"}, {"bronze-c93200-bearing-bronze", "bronze"}},
        {{"bushing-plastic"}, {"nylon-66-pa66", "acetal-copolymer-pom-c", "ptfe", "polyethylene-ultra-high-molecular-weight-uhmw-pe"}},
        {{"bushing"}, {"bronze-c93200-bearing-bronze", "bronze", "steel-mild-a36", "acetal-copolymer-pom-c"}},
        {{"linear-shaft"}, {"steel-1045-cold-drawn", "steel-52100-bearing-steel", "stainless-steel-440c-hardened", "stainless-steel-303", "aluminum-6061-t6"}},
        {{"linear-support"}, {"aluminum-6061-t6", "aluminum-6063-t6"}},
        // Steel sections, by what they are rolled or drawn from
        {{"steel-us-w", "steel-us-wt"}, {"steel-a992", "steel-a572-grade-50", "steel-mild-a36"}},
        {{"steel-us-square-tube", "steel-us-rectangular-tube"},
         {"steel-a500-grade-b", "steel-a500-grade-c", "stainless-steel-304", "aluminum-6061-t6"}},
        {{"steel-us-pipe"}, {"steel-a53-grade-b-pipe", "steel-a500-grade-b", "stainless-steel-304", "stainless-steel-316", "aluminum-6061-t6"}},
        {{"steel-us-round-bar", "steel-us-square-bar", "steel-us-flat-bar"},
         {"steel-mild-a36", "steel-1018-cold-drawn", "steel-1045-cold-drawn", "stainless-steel-304", "stainless-steel-316", "aluminum-6061-t6",
          "brass-c36000-free-cutting"}},
        {{"steel-us"}, {"steel-mild-a36", "steel-a572-grade-50", "stainless-steel-304", "aluminum-6061-t6"}},
        {{"steel-round-bar", "steel-square-bar", "steel-flat-bar"},
         {"steel-s235jr", "steel-s355jr", "steel-1045-cold-drawn", "stainless-steel-304", "stainless-steel-316", "aluminum-6061-t6",
          "brass-c36000-free-cutting"}},
        // Extrusions and what goes with them
        {{"extrusion-end-cap", "extrusion-slot-cover"}, {"nylon-6-pa6", "abs", "polypropylene-pp"}},
        {{"extrusion-wheel"}, {"acetal-copolymer-pom-c", "polycarbonate"}},
        {{"extrusion-corner", "extrusion-cube", "extrusion-hinge", "extrusion-handle"},
         {"aluminum-casting-a380-0", "zinc-alloy-zamak-3", "aluminum-6061-t6", "stainless-steel-304"}},
        {{"extrusion-plate", "extrusion-gantry", "extrusion-spacer", "extrusion-angle"}, {"aluminum-6061-t6", "steel-mild-a36", "stainless-steel-304"}},
        {{"extrusion-eccentric"}, {"stainless-steel-303", "steel-1018-cold-drawn"}},
        {{"extrusion-low-profile"}, {"bolt-steel-class-8-8", "bolt-stainless-a2-70"}},
        {{"extrusion-shim"}, {"stainless-steel-304", "steel-mild-a36"}},
        {{"extrusion-foot", "extrusion-caster", "extrusion-t-bolt"}, {"steel-mild-a36", "stainless-steel-304"}},
        // Keys
        {{"key-"}, {"steel-1045-cold-drawn", "steel-1018-cold-drawn", "stainless-steel-304", "stainless-steel-316"}},
        // Lumber
        {{"lumber-plywood"}, {"plywood", "plywood-dense", "plywood-light"}},
        {{"lumber-osb"}, {"oriented-strand-board-osb"}},
        {{"lumber-mdf"}, {"fiberboard-medium-density-mdf", "particleboard"}},
        {{"lumber-decking"},
         {"lumber-southern-pine-no-2", "lumber-western-cedar-no-2", "lumber-douglas-fir-larch-no-2", "lumber-hem-fir-no-2"}},
        // Hobby parts, by their outside. Their weight comes from the maker.
        {{"hobby-speed-controller"}, {"glass-epoxy-laminate-fr-4-g10"}},
        {{"hobby-power-plug", "hobby-switch"}, {"nylon-66-pa66"}},
        {{"hobby-carbon-tube"}, {"carbon-fiber-epoxy-one-direction"}},
    };
    return kRules;
}

Ids UsualFor(LibraryGroup group) {
    switch (group) {
    case LibraryGroup::Bolts:
    case LibraryGroup::SetScrews:
        return {"bolt-steel-class-8-8", "bolt-steel-class-10-9", "bolt-steel-class-12-9", "bolt-steel-class-4-6",
                "bolt-stainless-a2-70", "bolt-stainless-a4-80", "brass-c36000-free-cutting", "titanium-ti-6al-4v"};
    case LibraryGroup::Nuts:
    case LibraryGroup::Washers:
    case LibraryGroup::Pins:
        return {"steel-mild-a36", "steel-1045-cold-drawn", "stainless-steel-304", "stainless-steel-316", "brass-c36000-free-cutting", "nylon-66-pa66"};
    case LibraryGroup::Rivets:
        return {"steel-mild-a36", "aluminum-1100-h14", "aluminum-2017-t4", "stainless-steel-304", "copper-c11000-annealed", "brass-c36000-free-cutting"};
    case LibraryGroup::Rings: return {"steel-1075-spring-strip", "stainless-steel-ph15-7mo-th1050", "stainless-steel-302", "bronze-c51000-phosphor-bronze"};
    case LibraryGroup::Steel: return {"steel-s235jr", "steel-s355jr", "stainless-steel-304", "stainless-steel-316", "aluminum-6061-t6"};
    case LibraryGroup::Bearings:
    case LibraryGroup::LinearMotion: return {"steel-52100-bearing-steel", "stainless-steel-440c-hardened"};
    case LibraryGroup::Extrusions: return {"aluminum-6063-t6", "aluminum-6063-t5", "aluminum-6060-t6", "aluminum-6005a-t6"};
    case LibraryGroup::ExtrusionHardware: return {"steel-mild-a36", "stainless-steel-304"};
    case LibraryGroup::Keys: return {"steel-1045-cold-drawn"};
    case LibraryGroup::Seals:
        return {"nitrile-rubber-nbr", "viton-fkm", "epdm-rubber", "silicone-filled", "neoprene-cr", "hydrogenated-nitrile-rubber-hnbr",
                "polyurethane-cast-elastomer-90-shore-a", "ptfe"};
    case LibraryGroup::Lumber:
        return {"lumber-spruce-pine-fir-no-2", "lumber-douglas-fir-larch-no-2", "lumber-hem-fir-no-2", "lumber-southern-pine-no-2",
                "lumber-western-cedar-no-2"};
    case LibraryGroup::HobbyMotors: return {"aluminum-6061-t6"};
    case LibraryGroup::HobbyServos: return {"nylon-66-with-30-glass-fiber"};
    case LibraryGroup::HobbyPower: return {"polypropylene-pp"};
    case LibraryGroup::HobbyAirframe: return {"nylon-66-with-30-glass-fiber"};
    case LibraryGroup::HobbyElectronics: return {"glass-epoxy-laminate-fr-4-g10"};
    }
    return {};
}

} // namespace

std::vector<std::string> MaterialsFor(const LibraryFamily& family) {
    const auto isMeant = [&](std::string_view start) { return family.id.starts_with(start); };
    for (const auto& rule : Rules()) {
        if (std::any_of(rule.families.begin(), rule.families.end(), isMeant)) {
            return rule.materials;
        }
    }
    return UsualFor(family.group);
}

} // namespace spark3d::generators::tables
