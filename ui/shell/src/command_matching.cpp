#include "spark3d/ui/shell/command_matching.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace spark3d::ui::shell {

namespace {

struct OtherWords {
    std::string_view label;
    std::string_view words; // Separated by spaces
};

/// What people call a command who know it from another program or from the workshop.
constexpr OtherWords kOtherWords[] = {
    {"Sketch on Face", "start 2d new create draw plane"},
    {"Extrude", "pad pull push protrude boss pocket cut"},
    {"Revolve", "lathe turn spin rotate"},
    {"Sweep", "pipe tube path"},
    {"Loft", "transition blend"},
    {"Hole Wizard", "drill bore tap counterbore countersink"},
    {"Fillet", "round radius blend"},
    {"Chamfer", "bevel edge break"},
    {"Connect", "pdm vault"},
    {"Shell", "hollow wall"},
    {"Thread", "screw tap"},
    {"Rib", "web stiffener"},
    {"Coil", "helix spiral spring"},
    {"Emboss", "engrave text lettering raise"},
    {"Decal", "sticker logo picture image label"},
    {"Offset Face", "direct"},
    {"Press Pull", "push drag move face"},
    {"Combine", "boolean join union subtract cut intersect"},
    {"Split Body", "divide slice cut"},
    {"Delete/Heal", "remove"},
    {"Move", "translate rotate position"},
    {"Scale Body", "resize"},
    {"Rectangular Pattern", "array grid linear copy repeat"},
    {"Circular Pattern", "array polar around copy repeat"},
    {"Mirror", "symmetric flip reflect"},
    {"Work Plane", "datum reference construction"},
    {"Work Axis", "datum reference construction"},
    {"Work Point", "datum reference construction"},
    {"Boss", "standoff screw post"},
    {"Snap Fit", "clip hook latch"},
    {"Lip", "groove rim seal"},
    {"Grill", "vent slots"},
    {"Teardrop Holes", "overhang support"},
    {"Lightening", "pocket weight window"},
    {"Knurl", "grip handle"},
    {"Edge Joint", "dovetail finger box tab slot"},
    {"Body Joint", "dovetail finger box tab slot"},
    {"Twist Lock", "bayonet"},
    {"Bolt Pocket", "nut trap tbolt slot"},
    {"Print Hinge", "pivot"},
    {"Split for Bed", "cut slice pieces printer"},
    {"Fit Coupon", "tolerance test clearance"},
    {"Check Profile", "gap open closed outline"},
    {"Fix Conflict", "overconstrained repair"},
    {"Lattice", "infill honeycomb gyroid"},
    {"Geometric Pattern", "honeycomb hexagon perforate texture"},
    {"Form", "sculpt freeform subdivision"},
    {"Find Features", "recognize recognise"},
    {"Flange", "tab wall"},
    {"Convert to Sheet Metal", "folded"},
    {"Unfold", "flatten"},
    {"Patch", "fill cap"},
    {"Stitch", "sew knit join"},
    {"Thicken", "solidify"},
    {"Measure", "distance length angle size dimension"},
    {"Interference", "clearance collision overlap clash gap"},
    {"Half Section View", "cut cross clip slice"},
    {"Bolted Joint", "screw bolt nut washer fastener"},
    {"Gears", "spur cog tooth"},
    {"Belt or Chain", "pulley sprocket"},
    {"Track", "crawler tank caterpillar tread"},
    {"Vehicle", "rover robot car wheel motor torque speed range"},
    {"Shaft", "axle"},
    {"Spring", "compression coil"},
    {"Frame", "weldment steel beam tube profile structural"},
    {"Weld", "fillet bead groove butt mig tig"},
    {"Weld All Joints", "weldment frame bead"},
    {"Gusset", "bracket stiffener"},
    {"Pipe", "tube hose"},
    {"Harness", "cable wire"},
    {"Dimension", "size smart"},
    {"Project Geometry", "convert entities include edges"},
    {"Rectangle", "square box"},
    {"Offset", "parallel"},
    {"Fit All", "zoom extents"},
    {"Home View", "isometric"},
    {"Constrain", "mate align flush assemble"},
    {"Joint", "hinge slider ball pivot mate"},
    {"Place", "insert component part add"},
    {"Milling Setup", "cam cnc mill router gcode machining"},
    {"Cut Sheets", "cam laser plasma router nesting dxf"},
    {"Roughing", "cam adaptive clearing pocket mill"},
    {"Waterline", "cam contour finishing mill"},
    {"Raster", "cam parallel zigzag finishing mill"},
    {"Tool Table", "cam end mill cutter library"},
    {"Simulate Program", "cam gcode check verify"},
    {"Save Program", "cam gcode nc post processor"},
    {"New Study", "stress analysis fea fem fatigue s-n life cycles plastic yield permanent set buckling modal thermal"},
    {"Contacts", "friction slip bonded separation"},
    {"Bolt Preload", "pretension tighten clamp torque bolted joint"},
    {"AI Chat", "assistant claude gpt chatgpt gemini ollama prompt text to cad ask copilot"},
    {"Refine", "convergence mesh h-refinement singularity peak stress"},
    {"Study Guide", "simulation guide help next step checklist"},
    {"Lighter Shapes", "topology optimization shape generator generative lightweight"},
    {"New Motion Study", "dynamic simulation kinematics dynamics mechanism multibody"},
    {"Motor", "drive torque rpm servo actuator dynamic simulation"},
    {"Spring Between Parts", "damper shock dynamic simulation motion"},
    {"Moving Force", "push load dynamic simulation motion"},
    {"Run Motion Study", "play simulate dynamic simulation"},
    {"Output Grapher", "plot chart graph results reaction force speed motion"},
    {"Free Mode", "physics gravity fall swing drag play collisions"},
    {"Add-On Manager", "plugins plug-ins extensions macros scripts"},
    {"New Circuit", "schematic wiring diagram electronics kicad pcb esp32 microcontroller resistor connector library symbol"},
    {"Edit Circuit", "schematic wiring diagram electronics kicad pcb"},
    {"KiCad Tools", "libraries symbols footprints parts components sparkfun espressif esp32 shared folder vault"},
    {"Cabinet", "cupboard shelf carcass furniture woodworking"},
    {"Kitchen", "cabinets worktop base units furniture"},
    {"Bin", "gridfinity box storage tray drawer organizer"},
    {"Baseplate", "gridfinity grid storage drawer organizer"},
    {"Brick", "studs toy block building"},
    {"Brick Model", "studs toy blocks wall tower building instructions"},
    {"Fan Guard", "grille finger cover ventilation"},
    {"Fan Opening", "grille vent cutout cooling mount"},
    {"Fan Wheel", "propeller impeller rotor blades"},
    {"Base Plate", "column anchor foot steel connection"},
    {"End Plates", "splice bolted beam steel connection"},
    {"Fin Plate", "shear tab bolted beam steel connection"},
    {"Open Building in Other Program", "spark build spark3d designer"},
    {"Open Building for Work Instructions", "spark assembler instructor steps"},
    {"New Building", "bim building house architecture revit floor plan"},
    {"Open Building", "bim building ifc revit dwg dxf plan import"},
    {"Save Building As", "bim building ifc pdf sheets gltf export"},
    {"Level", "bim building story floor height"},
    {"Wall", "bim building partition room"},
    {"Door or Window", "bim building opening"},
    {"Floor, Roof or Room", "bim building slab ceiling space"},
    {"Columns", "bim building footing pillar foundation grid"},
    {"Beam", "bim building girder joist"},
    {"Stair", "bim building steps stairs"},
    {"Duct or Pipe", "bim building hvac ventilation plumbing mep"},
    {"Types of Building Parts", "bim building layers wall type family material"},
    {"Edit Part of Building", "bim building change wall"},
    {"Copy Part of Building", "bim building duplicate wall level"},
    {"Delete Part of Building", "bim building remove wall"},
    {"Move or Turn Part of Building", "bim building rotate shift stretch wall"},
    {"Plan View of Building", "bim building floor plan top level cut"},
    {"Show Parts of Building", "bim building hide levels trades"},
    {"Collisions", "bim building clash coordination"},
    {"Schedules", "bim building quantity takeoff doors windows rooms"},
    {"Check Building", "bim building audit code ada warnings"},
    {"Stress in Building", "bim building structure fea load wind"},
    {"Check for Updates", "new version upgrade download release"},
    {"Undo", "back"},
    {"Export", "step stl 3mf save"},
};

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

/// The words of a text in small letters. Bytes of other alphabets count as letters.
std::vector<std::string> WordsOf(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) || byte >= 0x80) {
            word += static_cast<char>(byte < 0x80 ? std::tolower(byte) : byte);
        } else if (!word.empty()) {
            out.push_back(std::move(word));
            word.clear();
        }
    }
    if (!word.empty()) {
        out.push_back(std::move(word));
    }
    return out;
}

std::string Joined(const std::vector<std::string>& words) {
    std::string out;
    for (const auto& word : words) {
        out += word;
    }
    return out;
}

/// Letters to change, add, leave out or swap to make one word of the other.
int Slips(std::string_view a, std::string_view b) {
    std::vector<int> before;
    std::vector<int> last(b.size() + 1);
    std::vector<int> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) {
        last[j] = static_cast<int>(j);
    }
    for (std::size_t i = 1; i <= a.size(); ++i) {
        row[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const int other = a[i - 1] == b[j - 1] ? 0 : 1;
            row[j] = std::min({last[j] + 1, row[j - 1] + 1, last[j - 1] + other});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                row[j] = std::min(row[j], before[j - 2] + 1);
            }
        }
        before = last;
        last = row;
    }
    return last[b.size()];
}

int AllowedSlips(std::string_view word) {
    return word.size() <= 3 ? 0 : word.size() <= 5 ? 1 : 2;
}

/// True for "chmf" in "chamfer": the same first letter, and the others in the same order.
bool IsAbbreviation(std::string_view typed, std::string_view word) {
    if (typed.size() < 3 || typed.front() != word.front()) {
        return false;
    }
    std::size_t next = 0;
    for (const char c : word) {
        if (next < typed.size() && typed[next] == c) {
            ++next;
        }
    }
    return next == typed.size();
}

/// From 0 to 1, for the best of the words.
double WordScore(std::string_view typed, const std::vector<std::string>& words) {
    double best = 0.0;
    for (const auto& word : words) {
        if (word == typed) {
            return 1.0;
        }
        if (word.starts_with(typed)) {
            best = std::max(best, 0.9);
        } else if (typed.size() > 2 && word.find(typed) != std::string::npos) {
            best = std::max(best, 0.6);
        } else if (const int allowed = AllowedSlips(typed); allowed > 0) {
            // The word may not be finished yet, so its beginning counts too.
            const double whole = Slips(typed, word);
            const double begun = word.size() > typed.size() ? Slips(typed, std::string_view(word).substr(0, typed.size())) + 0.5 : whole;
            if (const double slips = std::min(whole, begun); slips <= allowed) {
                best = std::max(best, 0.75 - 0.15 * slips);
            }
        }
        if (IsAbbreviation(typed, word)) {
            best = std::max(best, 0.4);
        }
    }
    return best;
}

std::vector<std::string> OtherWordsFor(std::string_view label) {
    const auto known = std::find_if(std::begin(kOtherWords), std::end(kOtherWords), [&](const auto& entry) { return entry.label == label; });
    return known == std::end(kOtherWords) ? std::vector<std::string>{} : WordsOf(known->words);
}

/// For what is typed in one piece: the keys, "snapfit" for Snap Fit, or "rp" for Rectangular Pattern.
double WholeScore(std::string_view typed, const std::string& typedTogether, const std::vector<std::string>& name, std::string_view keys) {
    const std::string together = Joined(name);
    if (typedTogether == together) {
        return 100.0;
    }
    if (!keys.empty() && Lower(typed) == Lower(keys)) {
        return 80.0;
    }
    if (name.size() > 1 && typedTogether.size() >= 4 &&
        (together.starts_with(typedTogether) || Slips(typedTogether, together) <= AllowedSlips(typedTogether))) {
        return 60.0;
    }
    if (name.size() == 1) { // "filet" is Fillet before it is Rule Fillet, but "drill" is another word for Hole before it is Grill.
        if (const int slips = Slips(typedTogether, together); slips <= AllowedSlips(typedTogether)) {
            return 7.0 - 0.5 * slips;
        }
    }
    std::string initials;
    for (const auto& word : name) {
        initials += word.front();
    }
    return initials.size() > 1 && typedTogether == initials ? 8.0 : 0.0;
}

} // namespace

double MatchScore(std::string_view typed, const SearchableCommand& command) {
    const auto wanted = WordsOf(typed);
    if (wanted.empty()) {
        return 0.0;
    }
    const auto name = WordsOf(command.label);
    const double whole = WholeScore(typed, Joined(wanted), name, command.keys);
    if (whole >= 60.0) {
        return whole;
    }
    const auto other = OtherWordsFor(command.label);
    const auto tip = WordsOf(command.tip);
    const auto place = WordsOf(command.place);
    double total = !name.empty() && name.front().starts_with(wanted.front()) ? 5.0 : 0.0;
    for (const auto& word : wanted) {
        const double best = std::max({WordScore(word, name) * 10.0, WordScore(word, other) * 7.0,
                                      word.size() > 2 ? WordScore(word, tip) * 4.0 : 0.0, WordScore(word, place) * 3.0});
        if (best <= 0.0) {
            return whole;
        }
        total += best;
    }
    return std::max(total, whole);
}

std::vector<std::size_t> FindCommands(std::string_view typed, const std::vector<SearchableCommand>& commands, std::size_t limit) {
    struct Hit {
        double score;
        std::size_t index;
    };
    std::vector<Hit> hits;
    for (std::size_t i = 0; i < commands.size(); ++i) {
        if (const double score = MatchScore(typed, commands[i]); score > 0.0) {
            hits.push_back({score, i});
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        return a.score != b.score ? a.score > b.score : commands[a.index].usable && !commands[b.index].usable;
    });
    std::vector<std::size_t> out;
    for (const auto& hit : hits) {
        if (out.size() == limit) {
            break;
        }
        out.push_back(hit.index);
    }
    return out;
}

std::vector<std::string_view> CommandsWithOtherWords() {
    std::vector<std::string_view> out;
    for (const auto& entry : kOtherWords) {
        out.push_back(entry.label);
    }
    return out;
}

} // namespace spark3d::ui::shell
