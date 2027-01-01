#include "spark3d/simulation/deck.hpp"

#include "bolt_cut.hpp"
#include "contact_search.hpp"
#include "integrate.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <locale>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <utility>

namespace spark3d::simulation {

namespace {

using meshing::VolumeMesh;

constexpr double kTonPerMm3 = 1.0e-12; // From kg/m3
constexpr double kMmPerM = 1000.0;
constexpr double kMilliwatt = 1000.0;  // From W
constexpr int kTemperatureDof = 11;
constexpr double kUnknownHardening = 1.0e-3; // Of Young's modulus
constexpr double kWeakSpring = 1.0e-8;     // Compared with the stiffness of the part
constexpr double kContactStiffness = 20.0; // Of the surfaces that press on each other, compared with one element
constexpr double kPullBeforeOpening = 1.0e-7; // Smooths the moment at which a contact opens, compared with Young's modulus
constexpr double kStickStiffness = 0.1;    // Against sliding before friction gives way, compared with that
constexpr int kLevels = 10; // Of tetrahedra that lie in the solid walls in part

/// The directions in which a node cannot move freely, at right angles to each other.
struct Hold {
    std::vector<Vec3> directions;
    std::vector<double> distances;
    std::vector<std::vector<Deck::Term>> follows; // What is added to the distance: the movement of other nodes

    /// False when it is held in this direction already, for example by the next face of a smooth surface.
    bool Add(const Vec3& along, double distance, std::vector<Deck::Term> terms = {}) {
        Vec3 d = Unit(along);
        for (std::size_t i = 0; i < directions.size(); ++i) {
            const double shared = Dot(d, directions[i]);
            d = Minus(d, Times(directions[i], shared));
            distance -= shared * distances[i];
            AddTerms(terms, follows[i], -shared);
        }
        const double left = Length(d);
        if (left < 0.05) {
            return false;
        }
        for (auto& term : terms) {
            term.factor /= left;
        }
        directions.push_back(Times(d, 1.0 / left));
        distances.push_back(distance / left);
        follows.push_back(std::move(terms));
        return true;
    }

    static void AddTerms(std::vector<Deck::Term>& to, const std::vector<Deck::Term>& from, double factor) {
        if (factor == 0.0) {
            return;
        }
        for (const auto& term : from) {
            const auto it = std::find_if(to.begin(), to.end(), [&](const Deck::Term& t) { return t.node == term.node && t.axis == term.axis; });
            if (it == to.end()) {
                to.push_back({term.node, term.axis, factor * term.factor});
            } else {
                it->factor += factor * term.factor;
            }
        }
    }
};

/// Finds a direction in which a matrix without negative eigenvalues is zero, or nothing.
std::vector<double> FreeDirection(std::vector<std::vector<double>> a) {
    const std::size_t n = a.size();
    std::vector<double> first(n);
    for (std::size_t i = 0; i < n; ++i) {
        first[i] = a[i][i];
    }
    std::vector<std::size_t> order; // The rows that have been taken away
    std::vector<bool> done(n, false);
    while (order.size() < n) {
        std::size_t best = n;
        double most = 1.0e-8;
        for (std::size_t i = 0; i < n; ++i) {
            const double share = first[i] > 0.0 ? a[i][i] / first[i] : 0.0;
            if (!done[i] && share > most) {
                most = share;
                best = i;
            }
        }
        if (best == n) {
            break;
        }
        done[best] = true;
        order.push_back(best);
        for (std::size_t i = 0; i < n; ++i) {
            if (!done[i] && a[i][best] != 0.0) {
                const double factor = a[i][best] / a[best][best];
                for (std::size_t k = 0; k < n; ++k) {
                    if (!done[k]) {
                        a[i][k] -= factor * a[best][k];
                    }
                }
            }
        }
    }
    const auto open = std::find(done.begin(), done.end(), false);
    if (open == done.end()) {
        return {};
    }
    std::vector<double> x(n, 0.0);
    x[static_cast<std::size_t>(open - done.begin())] = 1.0;
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        double sum = 0.0;
        for (std::size_t k = 0; k < n; ++k) {
            sum += k == *it ? 0.0 : a[*it][k] * x[k];
        }
        x[*it] = -sum / a[*it][*it];
    }
    return x;
}

Vec3 DirectionOf(const Load& load, const FaceFrame& frame) {
    return Unit(load.along == LoadDirection::Vector ? load.direction : frame.axis);
}

std::string AxisName(const Vec3& d) {
    constexpr const char* names[] = {"X", "Y", "Z"};
    const auto v = Values(Unit(d));
    for (std::size_t i = 0; i < 3; ++i) {
        if (std::abs(v[i]) > 0.95) {
            return std::string("the ") + names[i] + " direction";
        }
    }
    return "a slanted direction";
}

/// The number of the separate piece that each node belongs to.
std::vector<int> PiecesOf(const VolumeMesh& mesh, const std::vector<PrintMesh::Wedge>& wedges, int& count) {
    std::vector<int> parent(mesh.nodes.size());
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&parent](int n) {
        while (parent[static_cast<std::size_t>(n)] != n) {
            auto& up = parent[static_cast<std::size_t>(n)];
            up = parent[static_cast<std::size_t>(up)];
            n = up;
        }
        return n;
    };
    const auto join = [&](const auto& elements) {
        for (const auto& e : elements) {
            for (const int n : e) {
                parent[static_cast<std::size_t>(root(n))] = root(e[0]);
            }
        }
    };
    join(mesh.elements);
    join(wedges);
    std::vector<int> number(parent.size(), -1);
    std::vector<int> piece(parent.size());
    count = 0;
    for (std::size_t n = 0; n < parent.size(); ++n) {
        auto& id = number[static_cast<std::size_t>(root(static_cast<int>(n)))];
        if (id < 0) {
            id = count++;
        }
        piece[n] = id;
    }
    return piece;
}

/// Tells how the part can still move as a whole, or nothing when the supports hold it.
std::string FreeMovement(const VolumeMesh& mesh, const std::vector<PrintMesh::Wedge>& wedges, const std::map<int, Hold>& holds) {
    int pieces = 0;
    const auto pieceOf = PiecesOf(mesh, wedges, pieces);
    for (int piece = 0; piece < pieces; ++piece) {
        Vec3 center;
        double count = 0.0;
        double reach = 0.0;
        for (std::size_t n = 0; n < mesh.nodes.size(); ++n) {
            if (pieceOf[n] == piece) {
                center = Plus(center, mesh.nodes[n]);
                count += 1.0;
            }
        }
        center = Times(center, 1.0 / count);
        for (std::size_t n = 0; n < mesh.nodes.size(); ++n) {
            if (pieceOf[n] == piece) {
                reach = std::max(reach, Length(Minus(mesh.nodes[n], center)));
            }
        }
        Matrix<6> held{};
        double rows = 0.0;
        for (const auto& [node, hold] : holds) {
            if (pieceOf[static_cast<std::size_t>(node)] != piece) {
                continue;
            }
            const Vec3 arm = Times(Minus(mesh.nodes[static_cast<std::size_t>(node)], center), 1.0 / reach);
            for (const auto& d : hold.directions) {
                const Vec3 turn = Cross(arm, d);
                const std::array<double, 6> row{d.x, d.y, d.z, turn.x, turn.y, turn.z};
                for (std::size_t i = 0; i < 6; ++i) {
                    for (std::size_t k = 0; k < 6; ++k) {
                        held[i][k] += row[i] * row[k];
                    }
                }
                rows += 1.0;
            }
        }
        const std::string who = pieces > 1 ? "One of the separate pieces of the body" : "The part";
        if (rows == 0.0) {
            return who + " is not held by any support";
        }
        const auto modes = EigenOf(held);
        if (modes.values[0] > 1.0e-9 * rows) {
            continue;
        }
        const auto& m = modes.vectors[0];
        const Vec3 slide{m[0], m[1], m[2]};
        const Vec3 turn{m[3], m[4], m[5]};
        return Length(turn) > 0.3 ? who + " can still turn around " + AxisName(turn) + ". Add a support that stops it"
                                  : who + " can still slide in " + AxisName(slide) + ". Add a support that stops it";
    }
    return {};
}

/// The same for several parts, where parts that touch count as fixed to each other. A part that is
/// left free to slide or lift off must still be stopped by something.
std::string FreeMovement(const VolumeMesh& mesh, const std::map<int, Hold>& holds, const std::vector<TouchingParts>& touching,
                         const std::vector<MeshPart>& parts) {
    int count = 0;
    const auto pieceOf = PiecesOf(mesh, {}, count);
    const auto pieces = static_cast<std::size_t>(count);
    std::vector<Vec3> centers(pieces);
    std::vector<double> nodes(pieces, 0.0);
    std::vector<double> reaches(pieces, 0.0);
    std::vector<std::string> names(pieces);
    const auto piece = [&pieceOf](std::size_t node) { return static_cast<std::size_t>(pieceOf[node]); };
    for (const auto& part : parts) {
        for (std::size_t n = part.nodes.begin; n < part.nodes.end; ++n) {
            centers[piece(n)] = Plus(centers[piece(n)], mesh.nodes[n]);
            nodes[piece(n)] += 1.0;
            names[piece(n)] = part.name;
        }
    }
    for (std::size_t p = 0; p < pieces; ++p) {
        centers[p] = Times(centers[p], 1.0 / nodes[p]);
    }
    for (std::size_t n = 0; n < mesh.nodes.size(); ++n) {
        reaches[piece(n)] = std::max(reaches[piece(n)], Length(Minus(mesh.nodes[n], centers[piece(n)])));
    }
    std::vector<std::vector<double>> held(6 * pieces, std::vector<double>(6 * pieces, 0.0));
    // How far a node moves in a direction when its piece moves or turns by one
    using Row = std::vector<std::pair<std::size_t, double>>;
    const auto take = [&](Row& row, int node, const Vec3& d, double factor) {
        const auto n = static_cast<std::size_t>(node);
        const auto p = piece(n);
        const Vec3 turn = Cross(Times(Minus(mesh.nodes[n], centers[p]), 1.0 / reaches[p]), d);
        const std::array<double, 6> values{d.x, d.y, d.z, turn.x, turn.y, turn.z};
        for (std::size_t i = 0; i < 6; ++i) {
            row.emplace_back(6 * p + i, factor * values[i]);
        }
    };
    const auto add = [&held](const Row& row, double weight) {
        for (const auto& [i, a] : row) {
            for (const auto& [k, b] : row) {
                held[i][k] += weight * a * b;
            }
        }
    };
    std::vector<bool> supported(pieces, false);
    for (const auto& [node, hold] : holds) {
        for (const auto& d : hold.directions) {
            Row row;
            take(row, node, d, 1.0);
            add(row, 1.0 / nodes[piece(static_cast<std::size_t>(node))]);
            supported[piece(static_cast<std::size_t>(node))] = true;
        }
    }
    for (const auto& pair : touching) {
        for (const auto& touch : pair.nodes) {
            for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                Row row;
                take(row, touch.node, axis, 1.0);
                for (std::size_t i = 0; i < 6; ++i) {
                    take(row, (*touch.on)[i], axis, -touch.shape[i]);
                }
                add(row, 1.0 / static_cast<double>(pair.nodes.size()));
            }
            supported[piece(static_cast<std::size_t>(touch.node))] = true;
            supported[piece(static_cast<std::size_t>((*touch.on)[0]))] = true;
        }
    }
    for (std::size_t p = 0; p < pieces; ++p) {
        if (!supported[p]) {
            return names[p] + " touches no other part and is not held by any support. Move it against another part, make the contact distance larger, or take it out of the study";
        }
    }
    const auto free = FreeDirection(std::move(held));
    if (free.empty()) {
        return {};
    }
    std::size_t most = 0;
    for (std::size_t i = 0; i < free.size(); ++i) {
        most = std::abs(free[i]) > std::abs(free[most]) ? i : most;
    }
    const std::size_t p = most / 6;
    const Vec3 slide{free[6 * p], free[6 * p + 1], free[6 * p + 2]};
    const Vec3 turn{free[6 * p + 3], free[6 * p + 4], free[6 * p + 5]};
    return Length(turn) > 0.3 * Length(slide) ? names[p] + " can still turn around " + AxisName(turn) + ". Add a support that stops it"
                                              : names[p] + " can still slide in " + AxisName(slide) + ". Add a support that stops it";
}

class Writer {
public:
    Writer(const Study& study, const VolumeMesh& mesh, const PrintMesh* printed, const FaceLookup& faceIndex, const std::vector<MeshPart>& parts)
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

    kernel::Result<Deck> Build() {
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

private:
    /// The share of a tetrahedron that is plastic.
    [[nodiscard]] double PlasticIn(std::size_t element) const {
        return print_ ? fill_[element] + (1.0 - fill_[element]) * print_->solid[element] : 1.0;
    }

    [[nodiscard]] std::size_t PartOfElement(std::size_t element) const {
        std::size_t part = 0;
        while (part + 1 < parts_.size() && element >= parts_[part].elements.end) {
            ++part;
        }
        return part;
    }

    /// Calls `use` with places that are spread in the plastic, the volume that each stands for, the
    /// nodes around it with their shares, and the density there.
    template <typename Use>
    void ForEachPlastic(const Use& use) const {
        ForEachPoint(mesh_, [&](const VolumePoint& p) {
            const auto element = static_cast<std::size_t>(p.element - mesh_.elements.data());
            use(p.at, p.volume * PlasticIn(element), *p.element, p.shape, MaterialOf(study_, PartOfElement(element)).densityKgM3);
        });
        for (const auto& wedge : wedges_) {
            for (const auto& p : PointsOf(mesh_, wedge)) {
                Vec3 at;
                for (std::size_t i = 0; i < wedge.size(); ++i) {
                    at = Plus(at, Times(mesh_.nodes[static_cast<std::size_t>(wedge[i])], p.shape[i]));
                }
                use(at, p.volume, wedge, p.shape, study_.material.densityKgM3);
            }
        }
    }

    /// Where the faces are in the mesh. Nothing, with a reason, when the body lost one of them.
    std::optional<std::vector<int>> FacesOf(const std::string& owner, const std::vector<std::string>& ids, std::string& reason) const {
        std::vector<int> faces;
        for (const auto& id : ids) {
            const int index = faceIndex_(id);
            if (index < 0 || static_cast<std::size_t>(index) >= mesh_.faces.size() ||
                mesh_.faces[static_cast<std::size_t>(index)].triangles.empty()) {
                reason = "A face of \"" + owner + "\" no longer exists. Edit it and pick the face again";
                return std::nullopt;
            }
            faces.push_back(index);
        }
        if (faces.empty()) {
            reason = "\"" + owner + "\" has no face";
            return std::nullopt;
        }
        return faces;
    }

    std::string AddSupports() {
        std::vector<bool> counted(mesh_.nodes.size(), false);
        for (const auto& support : study_.supports) {
            if (!Accepts(study_.kind, support.kind)) {
                continue;
            }
            std::string reason;
            const auto faces = FacesOf(support.name, support.faceIds, reason);
            if (!faces) {
                return reason;
            }
            const FaceFrame frame = FrameOf(mesh_, *faces);
            if (support.kind == SupportKind::Pin && !frame.round) {
                return "\"" + support.name + "\" needs round faces around one axis";
            }
            Deck::SupportNodes own{support.id, {}};
            for (const int f : *faces) {
                const auto& face = mesh_.faces[static_cast<std::size_t>(f)];
                for (std::size_t i = 0; i < face.nodes.size(); ++i) {
                    const int node = face.nodes[i];
                    HoldNode(support, frame, face.normals[i], node);
                    if (!counted[static_cast<std::size_t>(node)]) {
                        counted[static_cast<std::size_t>(node)] = true;
                        own.nodes.push_back(node);
                    }
                }
            }
            deck_.supports.push_back(std::move(own));
        }
        for (const auto& [node, hold] : holds_) {
            if (std::all_of(hold.follows.begin(), hold.follows.end(), [](const auto& terms) { return terms.empty(); })) {
                deck_.held.push_back({node, hold.directions, hold.distances});
            }
        }
        if (study_.kind == StudyKind::Vibration || study_.kind == StudyKind::Impact) {
            return {};
        }
        return parts_.size() > 1 ? FreeMovement(mesh_, holds_, touching_, parts_) : FreeMovement(mesh_, wedges_, holds_);
    }

    // --- Parts that touch ---

    std::string FindContacts() {
        bool slides = false;
        for (auto& pair : FindTouchingParts(mesh_, parts_, study_.contactGap)) {
            auto contact = ContactBetween(study_, pair.follower, pair.leader);
            if (contact.kind == ContactKind::None) {
                continue;
            }
            if (contact.kind == ContactKind::Touching && study_.kind != StudyKind::Stress && study_.kind != StudyKind::Heat && study_.kind != StudyKind::Impact) {
                contact.kind = ContactKind::Sliding; // These studies are about small movements, in which contacts stay as they are.
                slides = true;
            }
            deck_.pairs.push_back({pair.follower, pair.leader, contact.kind, contact.kind == ContactKind::Touching && moves_, pair.followerFaces});
            friction_.push_back(contact.friction);
            touching_.push_back(std::move(pair));
        }
        if (study_.kind == StudyKind::Stress && study_.largeMovement &&
            std::any_of(deck_.pairs.begin(), deck_.pairs.end(), [](const Deck::Pair& p) { return p.kind == ContactKind::Sliding; })) {
            return "Parts that slide cannot make large movements. Set the contact to Touching, or turn off large movements";
        }
        if (slides) {
            deck_.warnings.push_back("Parts that can come apart were calculated as sliding, because only stress studies can open a contact");
        }
        return {};
    }

    /// Lets the nodes of one part follow the surface of the other.
    void AddTies() {
        for (std::size_t i = 0; i < touching_.size(); ++i) {
            const auto& pair = deck_.pairs[i];
            for (const auto& touch : touching_[i].nodes) {
                if (warm_) {
                    warmTies_.push_back(&touch);
                }
                if (!moves_ || pair.solved) {
                    continue;
                }
                auto& hold = holds_[touch.node];
                const auto follow = [&](const Vec3& d) {
                    std::vector<Deck::Term> terms;
                    const auto v = Values(d);
                    for (std::size_t n = 0; n < 6; ++n) {
                        for (int axis = 0; axis < 3; ++axis) {
                            const double factor = touch.shape[n] * v[static_cast<std::size_t>(axis)];
                            if (std::abs(factor) > 1.0e-9) {
                                terms.push_back({(*touch.on)[n], axis, factor});
                            }
                        }
                    }
                    if (hold.Add(d, 0.0, std::move(terms))) {
                        deck_.ties.push_back({touch.node, i, hold.directions.back(), hold.follows.back()});
                    }
                };
                if (pair.kind == ContactKind::Sliding) {
                    follow(touch.normal);
                } else {
                    for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                        follow(axis);
                    }
                }
            }
        }
    }

    /// Weak springs at the ends of each part that contacts leave free to move. Without them, the
    /// smallest push along a contact without friction has no answer.
    void WriteSprings() {
        std::vector<bool> loose(parts_.size(), false);
        for (const auto& pair : deck_.pairs) {
            if (moves_ && pair.kind != ContactKind::Glued) {
                loose[pair.follower] = loose[pair.leader] = true;
            }
        }
        std::size_t next = mesh_.elements.size() + 1;
        for (std::size_t p = 0; p < parts_.size(); ++p) {
            if (!loose[p]) {
                continue;
            }
            const auto& nodes = parts_[p].nodes;
            std::array<std::size_t, 6> ends{};
            ends.fill(nodes.begin);
            for (std::size_t n = nodes.begin; n < nodes.end; ++n) {
                const auto v = Values(mesh_.nodes[n]);
                for (std::size_t i = 0; i < 3; ++i) {
                    ends[2 * i] = v[i] < Values(mesh_.nodes[ends[2 * i]])[i] ? n : ends[2 * i];
                    ends[2 * i + 1] = v[i] > Values(mesh_.nodes[ends[2 * i + 1]])[i] ? n : ends[2 * i + 1];
                }
            }
            double size = 0.0;
            for (std::size_t i = 0; i < 3; ++i) {
                size = std::max(size, Length(Minus(mesh_.nodes[ends[2 * i]], mesh_.nodes[ends[2 * i + 1]])));
            }
            const double stiffness = kWeakSpring * MaterialOf(study_, p).youngMPa * size / static_cast<double>(ends.size());
            for (int axis = 1; axis <= 3; ++axis) {
                const std::string name = "WEAK" + std::to_string(p + 1) + "X" + std::to_string(axis);
                out_ << "*ELEMENT, TYPE=SPRING1, ELSET=" << name << '\n';
                for (const auto n : ends) {
                    out_ << next++ << ", " << n + 1 << '\n';
                }
                out_ << "*SPRING, ELSET=" << name << '\n' << axis << '\n' << std::scientific << stiffness << std::defaultfloat << '\n';
            }
        }
    }

    /// The surfaces that press on each other, for contacts that CalculiX solves. Nodes that press on a
    /// surface give the same results as surfaces that press on each other, in a tenth of the time.
    void WriteContacts() {
        for (std::size_t i = 0; i < touching_.size(); ++i) {
            if (!deck_.pairs[i].solved) {
                continue;
            }
            const auto& pair = touching_[i];
            const std::string number = std::to_string(i + 1);
            const auto surface = [&](const std::string& name, const std::vector<int>& faces) {
                out_ << "*SURFACE, NAME=" << name << number << ", TYPE=ELEMENT\n";
                ForEachSide(faces, [&](std::size_t element, std::size_t side) { out_ << element << ", S" << side << '\n'; });
            };
            surface("FOLLOW", pair.followerFaces);
            surface("LEAD", pair.leaderFaces);
            const double young = std::min(MaterialOf(study_, pair.follower).youngMPa, MaterialOf(study_, pair.leader).youngMPa);
            const double stiffness = kContactStiffness * young / pair.edge;
            out_ << "*SURFACE INTERACTION, NAME=PRESS" << number << "\n*SURFACE BEHAVIOR, PRESSURE-OVERCLOSURE=LINEAR\n" << std::scientific
                 << stiffness << ", " << kPullBeforeOpening * young << '\n';
            if (friction_[i] > 0.0) {
                out_ << "*FRICTION\n" << friction_[i] << ", " << kStickStiffness * stiffness << '\n';
            }
            out_ << std::defaultfloat << "*CONTACT PAIR, INTERACTION=PRESS" << number << ", TYPE=NODE TO SURFACE\nFOLLOW" << number << ", LEAD"
                 << number << '\n';
        }
    }

    [[nodiscard]] bool SolvesContacts() const {
        return std::any_of(deck_.pairs.begin(), deck_.pairs.end(), [](const Deck::Pair& p) { return p.solved; });
    }

    /// The temperature of a node follows that of the surface it touches.
    void WriteWarmTies() {
        std::set<int> done;
        for (const auto* touch : warmTies_) {
            if (temperatures_.contains(touch->node) || !done.insert(touch->node).second) {
                continue;
            }
            std::vector<std::size_t> used;
            for (std::size_t n = 0; n < 6; ++n) {
                if (std::abs(touch->shape[n]) > 1.0e-9) {
                    used.push_back(n);
                }
            }
            out_ << "*EQUATION\n" << used.size() + 1 << '\n' << touch->node + 1 << ", " << kTemperatureDof << ", 1.0\n";
            for (const auto n : used) {
                out_ << (*touch->on)[n] + 1 << ", " << kTemperatureDof << ", " << -touch->shape[n] << '\n';
            }
        }
    }

    void HoldNode(const Support& support, const FaceFrame& frame, const Vec3& normal, int node) {
        auto& hold = holds_[node];
        constexpr Vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        switch (support.kind) {
        case SupportKind::Fixed:
            for (const auto& axis : axes) {
                hold.Add(axis, 0.0);
            }
            break;
        case SupportKind::Frictionless: hold.Add(normal, 0.0); break;
        case SupportKind::Pin: {
            const Vec3 radial = Minus(normal, Times(frame.axis, Dot(normal, frame.axis)));
            if (support.holdsRadial) {
                hold.Add(radial, 0.0);
            }
            if (support.holdsAxial) {
                hold.Add(frame.axis, 0.0);
            }
            if (support.holdsTurning) {
                hold.Add(Cross(frame.axis, radial), 0.0);
            }
            break;
        }
        case SupportKind::Displacement:
            for (std::size_t i = 0; i < 3; ++i) {
                if (support.displacement[i]) {
                    hold.Add(axes[i], *support.displacement[i]);
                }
            }
            break;
        }
        if (hold.directions.empty()) {
            holds_.erase(node);
        }
    }

    std::string AddLoads() {
        for (const auto& load : study_.loads) {
            if (!Accepts(study_.kind, load.kind)) {
                continue;
            }
            std::vector<int> faces;
            FaceFrame frame;
            if (NeedsFaces(load.kind)) {
                std::string reason;
                auto found = FacesOf(load.name, load.faceIds, reason);
                if (!found) {
                    return reason;
                }
                faces = std::move(*found);
                frame = FrameOf(mesh_, faces);
            }
            const Vec3 along = DirectionOf(load, frame);
            const bool needsDirection = load.kind == LoadKind::Force || load.kind == LoadKind::Bearing ||
                                        load.kind == LoadKind::Moment || load.kind == LoadKind::Gravity ||
                                        load.kind == LoadKind::Spin;
            if (needsDirection && Length(along) == 0.0) {
                return "\"" + load.name + "\" needs a direction";
            }
            switch (load.kind) {
            case LoadKind::Force: {
                if (load.along == LoadDirection::Face && Length(frame.normal) < 0.5) {
                    return "\"" + load.name + "\" is on a round face, so it needs a direction";
                }
                const Vec3 pull = load.along == LoadDirection::Face ? Times(Unit(frame.normal), -1.0) : along;
                Pull(faces, [&](const Vec3&, const Vec3&) { return Times(pull, load.magnitude / frame.area); });
                break;
            }
            case LoadKind::Pressure:
                Pull(faces, [&](const Vec3&, const Vec3& normal) { return Times(normal, -load.magnitude); });
                break;
            case LoadKind::Bearing: {
                if (load.along == LoadDirection::Face) {
                    return "\"" + load.name + "\" needs a direction";
                }
                const auto touch = [&](const Vec3& normal) { return std::max(0.0, -Dot(normal, along)); };
                double sum = 0.0;
                ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) { sum += touch(p.normal) * touch(p.normal) * p.area; });
                if (sum < 1.0e-6 * frame.area) {
                    return "\"" + load.name + "\" points along its face. Choose a direction across the axis";
                }
                Pull(faces, [&](const Vec3&, const Vec3& normal) { return Times(normal, -load.magnitude * touch(normal) / sum); });
                break;
            }
            case LoadKind::Moment: {
                const auto arm = [&](const Vec3& at) {
                    const Vec3 r = Minus(at, frame.center);
                    return Minus(r, Times(along, Dot(r, along)));
                };
                double sum = 0.0;
                ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) { sum += Dot(arm(p.at), arm(p.at)) * p.area; });
                if (!(sum > 0.0)) {
                    return "\"" + load.name + "\" cannot turn its face";
                }
                Pull(faces, [&](const Vec3& at, const Vec3&) {
                    return Times(Cross(along, arm(at)), load.magnitude * kMmPerM / sum);
                });
                break;
            }
            case LoadKind::Gravity:
                PullBody([&](const Vec3&, double density) { return Times(along, load.magnitude * kMmPerM * density * kTonPerMm3); });
                break;
            case LoadKind::Spin: {
                const double speed = load.magnitude * 2.0 * 3.14159265358979323846 / 60.0;
                PullBody([&](const Vec3& at, double density) {
                    const Vec3 r = Minus(at, frame.center);
                    return Times(Minus(r, Times(along, Dot(r, along))), speed * speed * density * kTonPerMm3);
                });
                break;
            }
            case LoadKind::Warming: warming_ += load.magnitude; break;
            case LoadKind::Temperature:
                for (const int f : faces) {
                    for (const int node : mesh_.faces[static_cast<std::size_t>(f)].nodes) {
                        temperatures_[node] = load.magnitude;
                    }
                }
                break;
            case LoadKind::HeatFlow:
                ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) {
                    for (std::size_t i = 0; i < 6; ++i) {
                        nodeHeat_[static_cast<std::size_t>((*p.triangle)[i])] +=
                            p.shape[i] * p.area * load.magnitude * kMilliwatt / frame.area;
                    }
                });
                deck_.totalHeat += load.magnitude;
                break;
            case LoadKind::HeatSpot: {
                double area = 0.0;
                const double radius = 0.5 * load.diameter;
                ForEachPointNear(mesh_, faces, load.at, radius, [&](const SurfacePoint& p) { area += p.area; });
                if (!(area > 0.0)) {
                    return "\"" + load.name + "\" is not on its face. Edit it and change its place";
                }
                ForEachPointNear(mesh_, faces, load.at, radius, [&](const SurfacePoint& p) {
                    for (std::size_t i = 0; i < 6; ++i) {
                        nodeHeat_[static_cast<std::size_t>((*p.triangle)[i])] +=
                            p.shape[i] * p.area * load.magnitude * kMilliwatt / area;
                    }
                });
                deck_.totalHeat += load.magnitude;
                break;
            }
            case LoadKind::Convection: AddConvection(load, faces); break;
            case LoadKind::Preload:
                if (auto reason = Tighten(load, faces, frame); !reason.empty()) {
                    return reason;
                }
                break;
            case LoadKind::Wind:
            case LoadKind::FlowSpeed:
            case LoadKind::FlowVolume:
            case LoadKind::Speed:
            case LoadKind::Fan:
            case LoadKind::FlowPressure: break; // Only for flow studies, which have no deck
            case LoadKind::HeatSource: {
                const auto part = std::find_if(parts_.begin(), parts_.end(), [&](const MeshPart& p) { return p.bodyId == load.bodyId; });
                if (!load.bodyId.empty() && part == parts_.end()) {
                    return "The part of \"" + load.name + "\" is not in the study. Edit it and choose another one";
                }
                const auto inside = [&](const VolumePoint& p) {
                    const auto e = static_cast<std::size_t>(p.element - mesh_.elements.data());
                    return load.bodyId.empty() || (e >= part->elements.begin && e < part->elements.end);
                };
                double volume = 0.0;
                ForEachPoint(mesh_, [&](const VolumePoint& p) { volume += inside(p) ? p.volume : 0.0; });
                ForEachPoint(mesh_, [&](const VolumePoint& p) {
                    if (!inside(p)) {
                        return;
                    }
                    for (std::size_t i = 0; i < 10; ++i) {
                        nodeHeat_[static_cast<std::size_t>((*p.element)[i])] +=
                            p.shape[i] * p.volume * load.magnitude * kMilliwatt / volume;
                    }
                });
                deck_.totalHeat += load.magnitude;
                break;
            }
            }
        }
        return {};
    }

    /// Cuts the bolt where nothing else holds its nodes, and gives the upper side nodes of its own.
    std::string Tighten(const Load& load, const std::vector<int>& faces, const FaceFrame& frame) {
        BoltCut cut;
        const auto taken = [this](int node) { return holds_.contains(node) || upperNodes_.contains(node); };
        if (auto reason = CutBolt(mesh_, parts_, faces, frame, taken, cut); !reason.empty()) {
            return "\"" + load.name + "\": " + reason;
        }
        for (const int node : cut.nodes) {
            upperNodes_[node] = nextNode_++;
        }
        upperElements_.insert(cut.upper.begin(), cut.upper.end());
        deck_.bolts.push_back({load.id, std::move(cut.nodes), frame.axis, load.magnitude});
        boltNodes_.push_back(nextNode_++);
        return {};
    }

    /// The nodes of the upper sides follow those of the lower ones, moved along the axis by what the
    /// first coordinate of the node of the bolt says. A force on that node pulls the bolt together.
    void WriteBolts() {
        if (deck_.bolts.empty()) {
            return;
        }
        out_ << "*NODE, NSET=NALL\n"; // They start as warm as the others.
        for (const auto& [node, upper] : upperNodes_) {
            const auto& p = mesh_.nodes[static_cast<std::size_t>(node)];
            out_ << upper << ", " << p.x << ", " << p.y << ", " << p.z << '\n';
        }
        for (const auto node : boltNodes_) {
            out_ << node << ", 0.0, 0.0, 0.0\n";
        }
        for (std::size_t b = 0; b < deck_.bolts.size(); ++b) {
            const auto axis = Values(deck_.bolts[b].axis);
            for (const int node : deck_.bolts[b].nodes) {
                for (std::size_t i = 0; i < 3; ++i) {
                    const bool moved = std::abs(axis[i]) > 1.0e-12;
                    out_ << "*EQUATION\n" << (moved ? 3 : 2) << '\n' << upperNodes_.at(node) << ", " << i + 1 << ", 1.0\n" << node + 1 << ", " << i + 1 << ", -1.0\n";
                    if (moved) {
                        out_ << boltNodes_[b] << ", 1, " << -axis[i] << '\n';
                    }
                }
            }
        }
    }

    /// Adds a force per area to the nodes of the faces.
    void Pull(const std::vector<int>& faces, const std::function<Vec3(const Vec3& at, const Vec3& normal)>& force) {
        ForEachPoint(mesh_, faces, [&](const SurfacePoint& p) {
            const Vec3 f = Times(force(p.at, p.normal), p.area);
            for (std::size_t i = 0; i < 6; ++i) {
                auto& sum = deck_.nodeLoads[static_cast<std::size_t>((*p.triangle)[i])];
                sum = Plus(sum, Times(f, p.shape[i]));
            }
        });
    }

    /// Adds a force per volume to all nodes.
    void PullBody(const std::function<Vec3(const Vec3& at, double density)>& force) {
        ForEachPlastic([&](const Vec3& at, double volume, const auto& nodes, const auto& shape, double density) {
            const Vec3 f = Times(force(at, density), volume);
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                auto& sum = deck_.nodeLoads[static_cast<std::size_t>(nodes[i])];
                sum = Plus(sum, Times(f, shape[i]));
            }
        });
    }

    /// Calls `use` with the number of the element behind each triangle of the faces and that of its side.
    void ForEachSide(const std::vector<int>& faces, const std::function<void(std::size_t element, std::size_t side)>& use) {
        if (sides_.empty()) {
            // The sides of an element in the numbering of CalculiX.
            constexpr std::size_t corners[4][3] = {{0, 1, 2}, {0, 3, 1}, {1, 3, 2}, {2, 3, 0}};
            for (std::size_t e = 0; e < mesh_.elements.size(); ++e) {
                for (std::size_t s = 0; s < 4; ++s) {
                    std::array<int, 3> key{mesh_.elements[e][corners[s][0]], mesh_.elements[e][corners[s][1]],
                                           mesh_.elements[e][corners[s][2]]};
                    std::sort(key.begin(), key.end());
                    sides_[key] = {e + 1, s + 1};
                }
            }
        }
        for (const int f : faces) {
            for (const auto& t : mesh_.faces[static_cast<std::size_t>(f)].triangles) {
                std::array<int, 3> key{t[0], t[1], t[2]};
                std::sort(key.begin(), key.end());
                if (const auto it = sides_.find(key); it != sides_.end()) {
                    use(it->second.first, it->second.second);
                }
            }
        }
    }

    void AddConvection(const Load& load, const std::vector<int>& faces) {
        ForEachSide(faces, [&](std::size_t element, std::size_t side) {
            // 1 W/(m2 K) is 0.001 mW/(mm2 K).
            films_ << element << ", F" << side << ", " << load.ambient << ", " << load.magnitude * 1.0e-3 << '\n';
        });
    }

    void WriteModel() {
        out_ << "*HEADING\nSPARK3D\n*NODE, NSET=NALL\n";
        for (std::size_t i = 0; i < mesh_.nodes.size(); ++i) {
            const auto& p = mesh_.nodes[i];
            out_ << i + 1 << ", " << p.x << ", " << p.y << ", " << p.z << '\n';
        }
        WriteBolts();
        if (print_) {
            WritePrinted();
        } else {
            for (std::size_t p = 0; p < parts_.size(); ++p) {
                const std::string name = "PART" + std::to_string(p + 1);
                out_ << "*ELEMENT, TYPE=C3D10, ELSET=" << name << '\n';
                for (std::size_t e = parts_[p].elements.begin; e < parts_[p].elements.end; ++e) {
                    auto nodes = mesh_.elements[e];
                    if (upperElements_.contains(e)) {
                        for (auto& node : nodes) {
                            const auto upper = upperNodes_.find(node);
                            node = upper == upperNodes_.end() ? node : static_cast<int>(upper->second) - 1;
                        }
                    }
                    WriteElement(e, nodes);
                }
                WriteMaterial(name.c_str(), MaterialOf(study_, p), 1.0, nullptr);
                out_ << "*SOLID SECTION, ELSET=" << name << ", MATERIAL=" << name << '\n';
            }
        }
        WriteSprings();
        if (moves_) {
            WriteHolds();
        }
        WriteWarmTies();
        WriteContacts();
        if (warm_ || Expands()) {
            out_ << "*INITIAL CONDITIONS, TYPE=TEMPERATURE\nNALL, " << study_.freeTemperature << '\n';
        }
    }

    template <typename Nodes>
    void WriteElement(std::size_t index, const Nodes& nodes) {
        out_ << index + 1;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            out_ << (i == 10 ? ",\n" : ", ") << nodes[i] + 1; // At most 16 numbers fit in a line.
        }
        out_ << '\n';
    }

    /// The infill, the walls, and steps between them for tetrahedra that a wall ends in.
    void WritePrinted() {
        const auto write = [&](const std::string& name, double density, double solid) {
            Printing printing = study_.printing;
            printing.infill = density;
            const PrintedPlastic plastic(study_.material, printing);
            Stiffness mixed = plastic.Infill();
            for (std::size_t i = 0; i < 6; ++i) {
                for (std::size_t j = 0; j < 6; ++j) {
                    mixed[i][j] += solid * (plastic.Solid()[i][j] - mixed[i][j]);
                }
            }
            WriteMaterial(name.c_str(), study_.material, density + (1.0 - density) * solid, &mixed);
            out_ << "*SOLID SECTION, ELSET=" << name << ", MATERIAL=" << name << '\n';
        };
        std::map<std::pair<double, int>, std::vector<std::size_t>> groups; // By density and level
        for (std::size_t e = 0; e < mesh_.elements.size(); ++e) {
            groups[{fill_[e], static_cast<int>(std::lround(print_->solid[e] * kLevels))}].push_back(e);
        }
        std::size_t number = 0;
        for (const auto& [kind, elements] : groups) {
            const std::string name = "FILL" + std::to_string(++number);
            out_ << "*ELEMENT, TYPE=C3D10, ELSET=" << name << '\n';
            for (const std::size_t e : elements) {
                WriteElement(e, mesh_.elements[e]);
            }
            write(name, kind.first, static_cast<double>(kind.second) / kLevels);
        }
        if (!wedges_.empty()) {
            out_ << "*ELEMENT, TYPE=C3D15, ELSET=WALLS\n";
            for (std::size_t e = 0; e < wedges_.size(); ++e) {
                WriteElement(mesh_.elements.size() + e, wedges_[e]);
            }
            write("WALLS", 1.0, 1.0);
        }
    }

    /// `share` is how much of the space is plastic. Without a stiffness, it is the same in all directions.
    void WriteMaterial(const char* name, const Material& m, double share, const Stiffness* stiffness) {
        out_ << "*MATERIAL, NAME=" << name << '\n';
        if (stiffness) {
            // Pairs of directions in the order that CalculiX reads. It counts XY, XZ, YZ.
            constexpr std::size_t pairs[21][2] = {{0, 0}, {0, 1}, {1, 1}, {0, 2}, {1, 2}, {2, 2}, {0, 3},
                                                  {1, 3}, {2, 3}, {3, 3}, {0, 5}, {1, 5}, {2, 5}, {3, 5},
                                                  {5, 5}, {0, 4}, {1, 4}, {2, 4}, {3, 4}, {5, 4}, {4, 4}};
            out_ << "*ELASTIC, TYPE=ANISO\n";
            for (std::size_t i = 0; i < 21; ++i) {
                out_ << (i == 0 ? "" : i % 8 == 0 ? ",\n" : ", ") << (*stiffness)[pairs[i][0]][pairs[i][1]];
            }
            out_ << '\n';
        } else if (moves_) {
            out_ << "*ELASTIC\n" << m.youngMPa << ", " << m.poisson << '\n';
            if (study_.kind == StudyKind::Stress && study_.yields && m.yieldMPa > 0.0) {
                WriteYielding(m);
            }
        }
        if (m.densityKgM3 > 0.0) {
            out_ << "*DENSITY\n" << share * m.densityKgM3 * kTonPerMm3 << '\n';
        }
        if (warm_) {
            out_ << "*CONDUCTIVITY\n" << m.conductivityWmK << '\n'; // The same number in mW/(mm K)
        }
        if (Expands()) {
            out_ << "*EXPANSION, ZERO=" << study_.freeTemperature << '\n' << m.expansionPerK << '\n';
        }
    }

    /// The stress that it takes to stretch the material further, by how much it has stretched for good.
    void WriteYielding(const Material& m) {
        // About half of the stretch at break is even. The rest is in the neck that forms before it breaks.
        const double even = std::min(0.5 * m.breakStretch, 0.25);
        double stretch = std::log1p(even);
        double stress = m.breakMPa * (1.0 + even); // For the area as it is then
        if (!(even > 0.0) || !(stress > m.yieldMPa)) {
            stretch = 0.1; // Not known: hardly any more than the strength
            stress = m.yieldMPa + stretch * kUnknownHardening * m.youngMPa;
        }
        out_ << "*PLASTIC\n" << m.yieldMPa << ", 0.0\n" << stress << ", " << stretch << '\n';
    }

    [[nodiscard]] bool Expands() const { return study_.kind == StudyKind::HeatStress || warming_ != 0.0; }

    /// Turns the held directions into fixed coordinates where they follow the axes, and into
    /// equations between coordinates where they are slanted.
    void WriteHolds() {
        std::ostringstream equations;
        std::ostringstream extra; // Nodes that carry the distances of slanted supports
        for (auto* stream : {&equations, &extra}) {
            stream->imbue(std::locale::classic());
            stream->precision(12);
        }
        const std::size_t first = nextNode_;
        auto& next = nextNode_;
        for (const auto& [node, hold] : holds_) {
            const std::size_t rows = hold.directions.size();
            std::array<std::array<double, 4>, 3> a{}; // One row for each direction: d . u = distance
            for (std::size_t r = 0; r < rows; ++r) {
                const auto v = Values(hold.directions[r]);
                a[r] = {v[0], v[1], v[2], hold.distances[r]};
            }
            auto follows = hold.follows;
            std::array<bool, 3> used{};
            std::array<std::size_t, 3> pivots{}; // The coordinate that each row determines
            for (std::size_t r = 0; r < rows; ++r) {
                std::size_t row = r;
                std::size_t column = 0;
                double largest = -1.0;
                for (std::size_t i = r; i < rows; ++i) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        if (!used[c] && std::abs(a[i][c]) > largest) {
                            largest = std::abs(a[i][c]);
                            row = i;
                            column = c;
                        }
                    }
                }
                std::swap(a[r], a[row]);
                std::swap(follows[r], follows[row]);
                used[column] = true;
                pivots[r] = column;
                const double pivot = a[r][column];
                for (auto& value : a[r]) {
                    value /= pivot;
                }
                for (auto& term : follows[r]) {
                    term.factor /= pivot;
                }
                for (std::size_t i = 0; i < rows; ++i) {
                    if (i != r) {
                        const double factor = a[i][column];
                        for (std::size_t c = 0; c < 4; ++c) {
                            a[i][c] -= factor * a[r][c];
                        }
                        Hold::AddTerms(follows[i], follows[r], -factor);
                    }
                }
            }
            for (std::size_t r = 0; r < rows; ++r) {
                // The first coordinate of an equation must not appear in another one.
                std::vector<std::pair<std::size_t, double>> terms{{pivots[r] + 1, 1.0}};
                for (std::size_t c = 0; c < 3; ++c) {
                    if (c != pivots[r] && std::abs(a[r][c]) > 1.0e-9) {
                        terms.emplace_back(c + 1, a[r][c]);
                    }
                }
                const auto& others = follows[r]; // On the other side of the equation
                if (terms.size() == 1 && others.empty()) {
                    boundaries_ << node + 1 << ", " << terms[0].first << ", " << terms[0].first << ", " << a[r][3] << '\n';
                    continue;
                }
                const bool moved = a[r][3] != 0.0;
                equations << "*EQUATION\n" << terms.size() + others.size() + (moved ? 1U : 0U) << '\n';
                for (const auto& [dof, factor] : terms) {
                    equations << node + 1 << ", " << dof << ", " << factor << '\n';
                }
                for (const auto& term : others) {
                    equations << term.node + 1 << ", " << term.axis + 1 << ", " << -term.factor << '\n';
                }
                if (moved) {
                    equations << next << ", 1, -1.0\n";
                    extra << next << ", 0.0, 0.0, 0.0\n";
                    boundaries_ << next << ", 1, 1, " << a[r][3] << '\n';
                    ++next;
                }
            }
        }
        if (next > first) {
            out_ << "*NODE\n" << extra.str();
        }
        out_ << equations.str();
        // A frequency run only takes supports from here.
        if (study_.kind == StudyKind::Vibration || study_.kind == StudyKind::Buckling) {
            WriteBoundaries();
        }
    }

    void WriteBoundaries() {
        if (const auto text = boundaries_.str(); !text.empty()) {
            out_ << "*BOUNDARY\n" << text;
        }
    }

    void WriteStep() {
        const bool stress = study_.kind == StudyKind::Stress;
        const bool curved = stress && (study_.yields || study_.largeMovement);
        const bool steps = stress && (curved || SolvesContacts() || !deck_.bolts.empty());
        const std::string begin = steps ? std::string("*STEP, INC=1000") + (study_.largeMovement ? ", NLGEOM\n" : "\n") : "*STEP\n";
        const char* sizes = !steps ? "*STATIC\n" : curved ? "*STATIC\n0.1, 1.0, 1.0e-6, 0.25\n" : "*STATIC\n1.0, 1.0, 1.0e-5, 1.0\n";
        out_ << begin;
        if (!deck_.bolts.empty()) { // First, the bolts are tightened. Then their length stays, and the other loads come.
            out_ << sizes;
            WriteBoundaries();
            out_ << "*CLOAD\n";
            for (std::size_t b = 0; b < boltNodes_.size(); ++b) {
                out_ << boltNodes_[b] << ", 1, " << -deck_.bolts[b].force << '\n';
            }
            out_ << "*END STEP\n" << begin;
        }
        switch (study_.kind) {
        case StudyKind::Fatigue: // Its stress is that of a stress study.
        case StudyKind::Stress: out_ << sizes; break;
        case StudyKind::Vibration: out_ << "*FREQUENCY\n" << study_.modes << '\n'; break;
        case StudyKind::Buckling: out_ << "*BUCKLE\n" << study_.modes << ", 1.0e-3\n"; break;
        case StudyKind::Heat: out_ << "*HEAT TRANSFER, STEADY STATE\n"; break;
        case StudyKind::HeatStress: out_ << "*UNCOUPLED TEMPERATURE-DISPLACEMENT, STEADY STATE\n"; break;
        case StudyKind::Warping:
        case StudyKind::Impact:
        case StudyKind::Cooling:
        case StudyKind::Flow: break; // Not solved by CalculiX
        }
        if (study_.kind == StudyKind::Stress || study_.kind == StudyKind::HeatStress) {
            WriteBoundaries();
        }
        if (!temperatures_.empty()) {
            out_ << "*BOUNDARY\n";
            for (const auto& [node, value] : temperatures_) {
                out_ << node + 1 << ", " << kTemperatureDof << ", " << kTemperatureDof << ", " << value << '\n';
            }
        }
        if (moves_ && study_.kind != StudyKind::Vibration) {
            std::ostringstream loads;
            loads.imbue(std::locale::classic());
            loads.precision(12);
            for (std::size_t n = 0; n < deck_.nodeLoads.size(); ++n) {
                const auto f = Values(deck_.nodeLoads[n]);
                for (std::size_t i = 0; i < 3; ++i) {
                    if (f[i] != 0.0) {
                        loads << n + 1 << ", " << i + 1 << ", " << f[i] << '\n';
                    }
                }
            }
            const auto text = loads.str();
            if (!deck_.bolts.empty()) {
                out_ << "*BOUNDARY, FIXED\n";
                for (const auto node : boltNodes_) {
                    out_ << node << ", 1, 1\n";
                }
                out_ << "*CLOAD, OP=NEW\n" << (text.empty() ? "1, 1, 0.0\n" : text);
            } else if (!text.empty()) {
                out_ << "*CLOAD\n" << text;
            }
        }
        if (study_.kind == StudyKind::Stress && warming_ != 0.0) {
            out_ << "*TEMPERATURE\nNALL, " << study_.freeTemperature + warming_ << '\n';
        }
        if (std::any_of(nodeHeat_.begin(), nodeHeat_.end(), [](double q) { return q != 0.0; })) {
            out_ << "*CFLUX\n";
            for (std::size_t n = 0; n < nodeHeat_.size(); ++n) {
                if (nodeHeat_[n] != 0.0) {
                    out_ << n + 1 << ", " << kTemperatureDof << ", " << nodeHeat_[n] << '\n';
                }
            }
        }
        if (const auto text = films_.str(); !text.empty()) {
            out_ << "*FILM\n" << text;
        }
        switch (study_.kind) {
        case StudyKind::Fatigue:
        case StudyKind::Stress: // The stress in printed plastic is calculated from the displacements.
            out_ << "*NODE FILE" << (steps ? ", FREQUENCY=1000" : "") << "\nU, RF\n";
            if (!print_) {
                out_ << "*EL FILE" << (steps ? ", FREQUENCY=1000" : "") << (study_.yields ? "\nS, PEEQ\n" : "\nS\n");
            }
            if (ShowsUnloaded(study_)) {
                out_ << "*END STEP\n" << begin << sizes << "*CLOAD, OP=NEW\n1, 1, 0.0\n";
                if (warming_ != 0.0) {
                    out_ << "*TEMPERATURE\nNALL, " << study_.freeTemperature << '\n';
                }
            }
            break;
        case StudyKind::Vibration: out_ << "*NODE FILE\nU\n"; break;
        case StudyKind::Buckling: out_ << "*NODE FILE\nU\n"; break;
        case StudyKind::Heat: out_ << "*NODE FILE\nNT\n*EL FILE\nHFL\n"; break;
        case StudyKind::HeatStress: out_ << "*NODE FILE\nU, NT, RF\n*EL FILE\nS, HFL\n"; break;
        case StudyKind::Warping:
        case StudyKind::Impact:
        case StudyKind::Cooling:
        case StudyKind::Flow: break;
        }
        out_ << "*END STEP\n";
    }

    const Study& study_;
    const VolumeMesh& mesh_;
    const PrintMesh* print_; // With `mesh_`, or nothing
    const FaceLookup& faceIndex_;
    std::vector<MeshPart> parts_;
    std::vector<TouchingParts> touching_; // In the order of the pairs of the deck
    std::vector<double> friction_;
    std::vector<const TouchingNode*> warmTies_;
    Deck deck_;
    std::ostringstream out_;
    std::ostringstream boundaries_;
    std::ostringstream films_;
    std::map<int, Hold> holds_;
    std::map<int, double> temperatures_;
    std::vector<double> nodeHeat_; // mW
    std::map<std::array<int, 3>, std::pair<std::size_t, std::size_t>> sides_;
    double warming_ = 0.0;
    bool warm_ = false;
    bool moves_ = true;
    std::vector<double> fill_; // For each tetrahedron, the share of its infill that is plastic
    std::vector<PrintMesh::Wedge> wedges_;
    std::size_t nextNode_ = 0;                // The number of the next node that the mesh does not have
    std::map<int, std::size_t> upperNodes_;   // Of tightened bolts: the lower node, and the number of the one on it
    std::set<std::size_t> upperElements_;     // That have the upper nodes
    std::vector<std::size_t> boltNodes_;      // In the order of the bolts of the deck
};

} // namespace

FaceFrame FrameOf(const VolumeMesh& mesh, const std::vector<int>& faces) {
    FaceFrame frame;
    Matrix<3> spread{}; // Of the normals
    ForEachPoint(mesh, faces, [&](const SurfacePoint& p) {
        frame.area += p.area;
        frame.center = Plus(frame.center, Times(p.at, p.area));
        frame.normal = Plus(frame.normal, Times(p.normal, p.area));
        const auto n = Values(p.normal);
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                spread[i][k] += n[i] * n[k] * p.area;
            }
        }
    });
    if (!(frame.area > 0.0)) {
        return frame;
    }
    frame.center = Times(frame.center, 1.0 / frame.area);
    frame.normal = Times(frame.normal, 1.0 / frame.area);
    frame.axis = Unit(frame.normal);

    // The normals of a cylinder all lie across its axis, but not along one line.
    const auto modes = EigenOf(spread);
    if (modes.values[0] > 1.0e-3 * frame.area || modes.values[1] < 1.0e-3 * frame.area) {
        return frame;
    }
    const auto& v = modes.vectors[0];
    Vec3 axis{v[0], v[1], v[2]};
    const double sign = std::abs(axis.z) > 0.5 ? axis.z : std::abs(axis.y) > 0.5 ? axis.y : axis.x;
    axis = Times(axis, sign < 0.0 ? -1.0 : 1.0);

    // The point that all lines along the normals pass closest to.
    Matrix<3> a{};
    std::array<double, 3> b{};
    const auto add = [&](const Vec3& along, const Vec3& through, double weight) {
        const auto n = Values(along);
        const auto p = Values(through);
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                const double m = weight * ((i == k ? 1.0 : 0.0) - n[i] * n[k]);
                a[i][k] += m;
                b[i] += m * p[k];
            }
        }
    };
    std::vector<std::pair<Vec3, Vec3>> lines; // Normal and place, without the part along the axis
    double off = 0.0;
    ForEachPoint(mesh, faces, [&](const SurfacePoint& p) {
        const Vec3 r = Minus(p.at, frame.center);
        lines.emplace_back(Unit(Minus(p.normal, Times(axis, Dot(p.normal, axis)))), Minus(r, Times(axis, Dot(r, axis))));
        add(lines.back().first, lines.back().second, p.area);
    });
    for (std::size_t i = 0; i < 3; ++i) { // Keeps the point at the middle along the axis.
        for (std::size_t k = 0; k < 3; ++k) {
            a[i][k] += frame.area * Values(axis)[i] * Values(axis)[k];
        }
    }
    const auto solved = EigenOf(a);
    std::array<double, 3> x{};
    for (std::size_t m = 0; m < 3; ++m) {
        if (solved.values[m] < 1.0e-6 * frame.area) {
            return frame;
        }
        double along = 0.0;
        for (std::size_t i = 0; i < 3; ++i) {
            along += solved.vectors[m][i] * b[i];
        }
        for (std::size_t i = 0; i < 3; ++i) {
            x[i] += solved.vectors[m][i] * along / solved.values[m];
        }
    }
    const Vec3 middle{x[0], x[1], x[2]};
    double reach = 0.0;
    for (const auto& [n, p] : lines) {
        const Vec3 r = Minus(p, middle);
        off = std::max(off, Length(Minus(r, Times(n, Dot(r, n)))));
        reach = std::max(reach, Length(r));
    }
    if (off > 0.05 * reach) {
        return frame; // The faces are round, but not around one axis.
    }
    frame.center = Plus(frame.center, middle);
    frame.axis = axis;
    frame.round = true;
    return frame;
}

kernel::Result<Deck> BuildDeck(const Study& study, const VolumeMesh& mesh, const FaceLookup& faceIndex, const std::vector<MeshPart>& parts) {
    const Printing& print = study.printing;
    if (!print.on || !UsesPrinting(study.kind) || !MissingInput(study).empty()) {
        return Writer(study, mesh, nullptr, faceIndex, parts).Build();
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
    auto deck = Writer(study, printed.mesh, &printed, faceIndex, {}).Build();
    if (deck) {
        deck.value.printed = std::move(printed);
    }
    return deck;
}

} // namespace spark3d::simulation
