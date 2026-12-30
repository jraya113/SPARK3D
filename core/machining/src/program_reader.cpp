#include "spark3d/machining/program_reader.hpp"

#include "program_words.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::machining {

namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;
constexpr std::size_t kMostIssues = 50; // Of those that block, and of the others
constexpr double kInch = 25.4;

bool Contains(std::initializer_list<int> codes, int code) {
    return std::find(codes.begin(), codes.end(), code) != codes.end();
}

/// The machine stops with an error at other commands. Codes come as ten times their number, for G91.1.
bool Knows(const Machine& machine, char letter, int code) {
    if (letter == 'G') {
        if (Contains({0, 10, 20, 30, 40, 170, 200, 210, 280, 300, 400, 490, 530, 540, 550, 560, 570, 580, 590, 610,
                      800, 900, 910, 911, 940}, code)) {
            return true;
        }
        return Contains({430, 640}, code) && machine.controller != Controller::Grbl;
    }
    return Contains({0, 10, 20, 30, 40, 50, 80, 90, 300}, code) ||
           (code == 70 && machine.controller != Controller::Grbl) || (code == 60 && machine.changesTools);
}

std::string NameOf(char letter, int code) {
    std::string out = letter + std::to_string(code / 10);
    return code % 10 == 0 ? out : out + "." + std::to_string(code % 10);
}

class Reader {
public:
    Reader(const Machine& machine, Program& program) : machine_(machine), program_(program) {
        known_[2] = machine.kind == MachineKind::Laser;
    }

    void Follow(const Line& line);
    void Finish();
    [[nodiscard]] bool HasEnded() const noexcept { return ended_; }

private:
    void Tell(IssueKind kind, std::string message, bool blocks = true);
    bool TakeCodes(const Line& line);
    bool TakeWord(const Word& word);
    void TakeMode(int code);
    void TakeSwitch(int code);
    void Pause(const Line& line);
    void Move(const Line& line);
    void MoveToOwnZero(const Line& line);
    bool SetArc(const Line& line, Motion& motion);
    bool SetArcByRadius(double radius, Motion& motion);
    void Add(Motion motion);
    [[nodiscard]] bool IsOn(bool rapid) const noexcept;
    [[nodiscard]] double ToMm(double value) const noexcept { return inInches_ ? value * kInch : value; }

    const Machine& machine_;
    Program& program_;
    int line_ = 0;
    int way_ = 0;     // G0 to G3
    int once_ = 0;    // G4, G28, G30 or G53 of this line. 0 is none
    bool hasWay_ = false; // This line names one
    bool relative_ = false;
    bool inInches_ = false;
    bool ended_ = false;
    bool turning_ = false; // M3 or M4
    double feed_ = 0.0;
    double speed_ = 0.0;
    int tool_ = 0;
    int nextTool_ = 0;
    std::array<double, 3> at_{};
    std::array<bool, 3> known_{};
};

void Reader::Tell(IssueKind kind, std::string message, bool blocks) {
    // Counted apart, so that remarks cannot hide a fault
    const auto told = std::count_if(program_.issues.begin(), program_.issues.end(),
                                    [&](const Issue& issue) { return issue.blocks == blocks; });
    if (static_cast<std::size_t>(told) >= kMostIssues) {
        return;
    }
    Issue issue;
    issue.kind = kind;
    issue.line = line_;
    issue.message = std::move(message);
    issue.blocks = blocks;
    program_.issues.push_back(std::move(issue));
}

void Reader::TakeMode(int code) {
    switch (code) {
    case 200:
    case 210:
        inInches_ = code == 200;
        break;
    case 900:
    case 910:
        relative_ = code == 910;
        break;
    case 40:
    case 280:
    case 300:
    case 530:
        once_ = code;
        break;
    default:
        break; // Changes nothing that the simulator looks at
    }
}

void Reader::TakeSwitch(int code) {
    switch (code) {
    case 30:
    case 40:
        program_.starts += turning_ ? 0 : 1;
        turning_ = true;
        break;
    case 50:
        turning_ = false;
        break;
    case 60:
        turning_ = false; // Some machines do that, and none cuts before the spindle is started again
        tool_ = nextTool_;
        known_[2] = false; // Another tool has another length
        if (tool_ == 0) {
            Tell(IssueKind::UnknownTool, "M6 changes the tool, but no T says to which one.");
        }
        break;
    case 20:
    case 300:
        ended_ = true;
        turning_ = false;
        break;
    default:
        break;
    }
}

/// False when the simulator cannot go on with the line
bool Reader::TakeWord(const Word& word) {
    switch (word.letter) {
    case 'G':
    case 'M': {
        const double tenfold = word.value * 10.0;
        const int code = std::abs(tenfold) < 1.0e5 ? static_cast<int>(std::lround(tenfold)) : -1;
        if (code < 0 || std::abs(tenfold - code) > 1.0e-6 || !Knows(machine_, word.letter, code)) {
            Tell(IssueKind::UnknownCommand, code < 0 ? "This command is not known."
                                                     : NameOf(word.letter, code) + " is not known here.");
            return false;
        }
        if (word.letter == 'G' && code <= 30) {
            if (hasWay_) {
                Tell(IssueKind::Unreadable, "The line names two kinds of moves.");
                return false;
            }
            way_ = code / 10;
            hasWay_ = true;
        } else if (word.letter == 'G') {
            TakeMode(code);
        }
        return true;
    }
    case 'T':
        nextTool_ = word.value >= 1.0 && word.value < 1000.0 ? static_cast<int>(word.value) : 0;
        return true;
    case 'S':
        speed_ = word.value;
        return true;
    default:
        break;
    }
    if (std::string_view("FXYZIJRPNOH").find(word.letter) == std::string_view::npos) {
        Tell(IssueKind::UnknownCommand, "The simulator cannot follow the letter " + std::string(1, word.letter) + ".");
        return false;
    }
    return true;
}

bool Reader::TakeCodes(const Line& line) {
    once_ = 0;
    hasWay_ = false;
    for (std::size_t i = 0; i < line.words.size(); ++i) {
        const char letter = line.words[i].letter;
        const auto isSame = [&](const Word& other) { return other.letter == letter; };
        const auto rest = line.words.begin() + static_cast<std::ptrdiff_t>(i) + 1;
        if (letter != 'G' && letter != 'M' && std::any_of(rest, line.words.end(), isSame)) {
            Tell(IssueKind::Unreadable, "The line has two numbers for " + std::string(1, letter) + ".");
            return false;
        }
        if (!TakeWord(line.words[i])) {
            return false;
        }
    }
    if (const auto* feed = line.Find('F')) { // After G20 and G21 of the same line
        feed_ = ToMm(feed->value);
    }
    for (const auto& word : line.words) {
        if (word.letter == 'M' && word.value > 1.0 && word.value != 2.0 && word.value != 30.0) {
            TakeSwitch(static_cast<int>(std::lround(word.value * 10.0)));
        }
    }
    return true;
}

void Reader::Pause(const Line& line) {
    const auto* time = line.Find('P');
    if (time == nullptr || time->value < 0.0) {
        Tell(IssueKind::Unreadable, "G4 has no P that says how long to wait.");
        return;
    }
    const double seconds = machine_.pauseInMilliseconds ? time->value / 1000.0 : time->value;
    program_.pauses += seconds;
    program_.seconds += seconds;
}

void Reader::MoveToOwnZero(const Line& line) {
    Tell(IssueKind::UnknownCommand,
         "The machine goes to a place of its own here. The simulator cannot see what is on that way.", false);
    bool isNamed = false;
    for (int i = 0; i < 3; ++i) {
        isNamed = isNamed || line.Find(static_cast<char>('X' + i)) != nullptr;
    }
    const bool takesAll = !isNamed || (once_ != 530 && machine_.controller == Controller::Grbl);
    for (int i = 0; i < 3; ++i) {
        if (takesAll || line.Find(static_cast<char>('X' + i)) != nullptr) {
            known_[static_cast<std::size_t>(i)] = false;
        }
    }
}

bool Reader::IsOn(bool rapid) const noexcept {
    if (machine_.kind == MachineKind::Laser) {
        return turning_ && speed_ > 0.0 && !(rapid && machine_.controller == Controller::Grbl);
    }
    return turning_;
}

void Reader::Move(const Line& line) {
    const auto start = at_;
    const auto wasKnown = known_;
    bool isNamed = false;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto* word = line.Find(static_cast<char>('X' + static_cast<int>(i)));
        if (word == nullptr) {
            continue;
        }
        isNamed = true;
        if (relative_ && !known_[i]) {
            Tell(IssueKind::Unreadable, "The program moves by a distance before it says where the tool is.");
            return;
        }
        at_[i] = relative_ ? at_[i] + ToMm(word->value) : ToMm(word->value);
        known_[i] = true;
        if (std::abs(at_[i]) > 1.0e5) {
            Tell(IssueKind::Travel, "This place is more than 100 m away.");
            ended_ = true;
            return;
        }
    }
    const bool isArc = way_ >= 2;
    if (!isNamed && !(isArc && (line.Find('I') != nullptr || line.Find('J') != nullptr))) {
        return;
    }
    if (!wasKnown[0] || !wasKnown[1] || !wasKnown[2]) {
        if (way_ != 0) {
            Tell(IssueKind::Unreadable, "The program cuts before it says where the tool is.");
        }
        return; // The way there starts at a place that only the machine knows
    }
    Motion motion;
    motion.line = line_;
    motion.rapid = way_ == 0;
    motion.from = {start[0], start[1], start[2]};
    motion.to = {at_[0], at_[1], at_[2]};
    if (isArc && !SetArc(line, motion)) {
        return;
    }
    Add(motion);
}

bool Reader::SetArcByRadius(double radius, Motion& motion) {
    const double du = motion.to.x - motion.from.x;
    const double dv = motion.to.y - motion.from.y;
    const double chord = std::hypot(du, dv);
    if (chord < 1.0e-9 || chord > 2.0 * std::abs(radius) * 1.001) {
        Tell(IssueKind::BadArc, "No arc with this radius goes to the end point.");
        return false;
    }
    const double height = std::sqrt(std::max(radius * radius - chord * chord / 4.0, 0.0));
    // The center is on the left of the way for a short arc counter-clockwise
    const double side = (way_ == 3) == (radius > 0.0) ? 1.0 : -1.0;
    motion.center = {(motion.from.x + motion.to.x) / 2.0 - side * height * dv / chord,
                     (motion.from.y + motion.to.y) / 2.0 + side * height * du / chord};
    return true;
}

bool Reader::SetArc(const Line& line, Motion& motion) {
    const auto* i = line.Find('I');
    const auto* j = line.Find('J');
    if (i != nullptr || j != nullptr) {
        motion.center = {motion.from.x + (i != nullptr ? ToMm(i->value) : 0.0),
                         motion.from.y + (j != nullptr ? ToMm(j->value) : 0.0)};
    } else if (const auto* r = line.Find('R')) {
        if (!SetArcByRadius(ToMm(r->value), motion)) {
            return false;
        }
    } else {
        Tell(IssueKind::BadArc, "The arc has no center and no radius.");
        return false;
    }
    const double startRadius = std::hypot(motion.from.x - motion.center.u, motion.from.y - motion.center.v);
    const double endRadius = std::hypot(motion.to.x - motion.center.u, motion.to.y - motion.center.v);
    const double off = std::abs(startRadius - endRadius);
    // What GRBL allows, which is the strictest of the three
    if (startRadius < 1.0e-6 || off > 0.5 || (off > 0.005 && off > 0.001 * startRadius)) {
        Tell(IssueKind::BadArc, "The end of the arc is not as far from its center as the start.");
        return false;
    }
    double turn = std::atan2(motion.to.y - motion.center.v, motion.to.x - motion.center.u) -
                  std::atan2(motion.from.y - motion.center.v, motion.from.x - motion.center.u);
    // The same end as the start is a whole turn
    constexpr double kSame = 5.0e-7;
    while (way_ == 3 && turn <= kSame) {
        turn += kTurn;
    }
    while (way_ == 2 && turn >= -kSame) {
        turn -= kTurn;
    }
    motion.turn = turn;
    return true;
}

void Reader::Add(Motion motion) {
    motion.feed = motion.rapid ? machine_.rapid : feed_;
    motion.speed = speed_;
    motion.on = IsOn(motion.rapid);
    motion.tool = tool_;
    if (!motion.rapid && !(feed_ > 0.0)) {
        Tell(IssueKind::NoFeed, "The program cuts before F says how fast.");
        return;
    }
    if (!motion.rapid && machine_.fastest > 0.0 && feed_ > machine_.fastest * 1.0001) {
        Tell(IssueKind::TooFast, "The feed is higher than the machine allows.");
    }
    if (motion.on && machine_.kind == MachineKind::Mill &&
        (speed_ < machine_.slowestSpindle || !(speed_ > 0.0) ||
         (machine_.fastestSpindle > 0.0 && speed_ > machine_.fastestSpindle))) {
        Tell(IssueKind::SpindleSpeed, "The spindle of the machine cannot turn this fast or this slowly.");
    }
    if (motion.on && machine_.kind == MachineKind::Laser && machine_.fullPower > 0.0 && speed_ > machine_.fullPower * 1.0001) {
        Tell(IssueKind::SpindleSpeed, "The power is higher than the full power of the laser.");
    }
    if (motion.feed > 0.0) {
        program_.seconds += motion.Length() / motion.feed * 60.0;
    }
    program_.motions.push_back(motion);
}

void Reader::Follow(const Line& line) {
    line_ = line.number;
    if (!line.problem.empty()) {
        Tell(IssueKind::Unreadable, line.problem);
        return;
    }
    if (!TakeCodes(line)) {
        return;
    }
    if (once_ == 40) {
        Pause(line);
    } else if (once_ != 0) {
        MoveToOwnZero(line);
    } else {
        Move(line);
    }
    for (const auto& word : line.words) { // The end comes after the move of the line
        if (word.letter == 'M' && (word.value == 2.0 || word.value == 30.0)) {
            TakeSwitch(static_cast<int>(word.value) * 10);
        }
    }
}

void Reader::Finish() {
    line_ = 0;
    if (!ended_) {
        Tell(IssueKind::NoEnd, "The program has no M2 or M30 at its end.", false);
        if (turning_) {
            Tell(IssueKind::LeftRunning, machine_.kind == MachineKind::Mill
                                             ? "The spindle still turns at the end of the program."
                                             : "The machine is still cutting at the end of the program.");
        }
    }
}

/// The box around the way, with the outermost points of arcs
void Widen(const Motion& motion, kernel::BoundingBox& box) {
    const auto take = [&](const kernel::Vec3& p) {
        box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
        box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
    };
    take(motion.from);
    take(motion.to);
    if (motion.turn == 0.0) {
        return;
    }
    const double start = std::atan2(motion.from.y - motion.center.v, motion.from.x - motion.center.u);
    for (int quarter = -8; quarter <= 8; ++quarter) {
        const double part = (quarter * kTurn / 4.0 - start) / motion.turn;
        if (part > 0.0 && part < 1.0) {
            take(motion.At(part));
        }
    }
}

void CheckTravel(const Machine& machine, Program& program) {
    if (program.motions.empty()) {
        return;
    }
    program.reach = {program.motions.front().from, program.motions.front().from};
    for (const auto& motion : program.motions) {
        Widen(motion, program.reach);
    }
    const std::array<double, 3> needed{program.reach.SizeX(), program.reach.SizeY(), program.reach.SizeZ()};
    const std::array<double, 3> there{machine.travel.x, machine.travel.y, machine.travel.z};
    for (std::size_t i = 0; i < 3; ++i) {
        if (there[i] > 0.0 && needed[i] > there[i] + 1.0e-6) {
            Issue issue;
            issue.kind = IssueKind::Travel;
            issue.message = std::string("The program needs more travel along ") + static_cast<char>('X' + static_cast<int>(i)) +
                            " than the machine has.";
            program.issues.push_back(std::move(issue));
        }
    }
}

} // namespace

double Motion::Length() const noexcept {
    const double rise = to.z - from.z;
    if (turn == 0.0) {
        return std::hypot(to.x - from.x, to.y - from.y, rise);
    }
    return std::hypot(std::hypot(from.x - center.u, from.y - center.v) * turn, rise);
}

kernel::Vec3 Motion::At(double part) const noexcept {
    const double z = from.z + (to.z - from.z) * part;
    if (turn == 0.0) {
        return {from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part, z};
    }
    // The two radii can differ by what machines allow
    const double startRadius = std::hypot(from.x - center.u, from.y - center.v);
    const double endRadius = std::hypot(to.x - center.u, to.y - center.v);
    const double radius = startRadius + (endRadius - startRadius) * part;
    const double angle = std::atan2(from.y - center.v, from.x - center.u) + turn * part;
    return {center.u + radius * std::cos(angle), center.v + radius * std::sin(angle), z};
}

bool Program::IsBlocked() const noexcept {
    return std::any_of(issues.begin(), issues.end(), [](const Issue& issue) { return issue.blocks; });
}

Program Read(std::string_view text, const Machine& machine) {
    Program program;
    const auto lines = SplitProgram(text, program.lines);
    Reader reader(machine, program);
    for (const auto& line : lines) {
        if (reader.HasEnded()) {
            break;
        }
        reader.Follow(line);
    }
    reader.Finish();
    CheckTravel(machine, program);
    return program;
}

} // namespace spark3d::machining
