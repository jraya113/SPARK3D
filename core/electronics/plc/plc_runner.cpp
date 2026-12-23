#include "plc_model.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::plc {

void Fail(int line, const std::string& message) {
    throw ProgramError(line > 0 ? "Line " + std::to_string(line) + ": " + message : message);
}

int BitsOf(Kind k) {
    switch (k) {
        case Kind::Bool: return 1;
        case Kind::Byte: case Kind::SInt: case Kind::USInt: return 8;
        case Kind::Word: case Kind::Int: case Kind::UInt: return 16;
        case Kind::DWord: case Kind::DInt: case Kind::UDInt: case Kind::Real: return 32;
        default: return 64;
    }
}

std::int64_t Wrap(Kind kind, std::int64_t value) {
    switch (kind) {
        case Kind::Bool: return value != 0 ? 1 : 0;
        case Kind::Byte: case Kind::USInt: return static_cast<std::uint8_t>(value);
        case Kind::Word: case Kind::UInt: return static_cast<std::uint16_t>(value);
        case Kind::DWord: case Kind::UDInt: return static_cast<std::uint32_t>(value);
        case Kind::SInt: return static_cast<std::int8_t>(value);
        case Kind::Int: return static_cast<std::int16_t>(value);
        case Kind::DInt: return static_cast<std::int32_t>(value);
        default: return value;
    }
}

std::int64_t Whole(double value) {
    const double rounded = std::round(value); // As OpenPLC does it
    return std::isnan(rounded) ? 0 : rounded >= 9.2233720368547748e18 ? INT64_MAX : rounded <= -9.2233720368547758e18 ? INT64_MIN : static_cast<std::int64_t>(rounded);
}

namespace {

constexpr int kMostSteps = 5'000'000; // In one run of a task
constexpr int kMostDepth = 100;

// Overflows are defined for numbers without a sign.
std::int64_t Plus(std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b)); }
std::int64_t Minus(std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b)); }
std::int64_t Times(std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b)); }

bool IsWide(Kind k) { return k == Kind::ULInt || k == Kind::LWord; }

/// Compares two values of the same type: below zero, zero or above it. Nothing with a number that is none.
std::optional<int> Order(const Value& a, const Value& b, const Type& type) {
    if (type.kind == Kind::String) {
        const int order = a.s.compare(b.s);
        return order < 0 ? -1 : order > 0 ? 1 : 0;
    }
    if (IsReal(type.kind)) {
        return std::isnan(a.r) || std::isnan(b.r) ? std::nullopt : std::optional(a.r < b.r ? -1 : a.r > b.r ? 1 : 0);
    }
    if (IsWide(type.kind)) {
        const auto x = static_cast<std::uint64_t>(a.i);
        const auto y = static_cast<std::uint64_t>(b.i);
        return x < y ? -1 : x > y ? 1 : 0;
    }
    return a.i < b.i ? -1 : a.i > b.i ? 1 : 0;
}

} // namespace

void Runner::Count(int line) {
    if (++steps_ > kMostSteps) {
        Fail(line, "The program does not come to an end, probably because of a loop");
    }
}

void Runner::Execute(const Unit& unit, Value& self) {
    if (++depth_ > kMostDepth) {
        Fail(unit.line, unit.name + " calls itself too often");
    }
    Value* const before = std::exchange(self_, &self);
    for (std::size_t i = 0; i < unit.type.members.size(); ++i) {
        const auto& m = unit.type.members[i];
        if (m.role == Member::Role::Temporary) {
            self.parts[i] = unit.type.first.parts[i];
        }
    }
    Do(unit.code);
    self_ = before;
    --depth_;
}

Value& Runner::Place(const Node& node) {
    switch (node.op) {
        case Op::Local: {
            Value& v = self_->parts[static_cast<std::size_t>(node.number)];
            return v.target ? *v.target : v;
        }
        case Op::Global: return globals_.parts[static_cast<std::size_t>(node.number)];
        case Op::Part: return Place(node.kids[0]).parts[static_cast<std::size_t>(node.number)];
        case Op::Index: {
            const auto& bounds = node.kids[0].type->bounds;
            std::int64_t place = 0;
            for (std::size_t i = 0; i < bounds.size(); ++i) {
                const std::int64_t at = Evaluate(node.kids[i + 1]).i;
                if (at < bounds[i].first || at > bounds[i].second) {
                    Fail(node.line, "The program reads or writes the place " + std::to_string(at) + " of a list from " + std::to_string(bounds[i].first) +
                                        " to " + std::to_string(bounds[i].second));
                }
                place = place * (bounds[i].second - bounds[i].first + 1) + at - bounds[i].first;
            }
            return Place(node.kids[0]).parts[static_cast<std::size_t>(place)];
        }
        default: Fail(node.line, "This is not a variable");
    }
}

void Runner::Store(const Node& place, Value value) {
    if (place.op == Op::Bit) {
        Value whole = Evaluate(place.kids[0]);
        const auto mask = std::int64_t{1} << place.number;
        whole.i = Wrap(place.kids[0].type->kind, value.i != 0 ? whole.i | mask : whole.i & ~mask);
        Store(place.kids[0], std::move(whole));
        return;
    }
    if (place.op == Op::Image) {
        image[place.address] = value.i;
        return;
    }
    if (const auto& range = place.type->range; range && (value.i < range->first || value.i > range->second)) {
        Fail(place.line, "The value " + std::to_string(value.i) + " is outside the range of the variable");
    }
    if (place.type->kind == Kind::String && value.s.size() > place.type->length) {
        value.s.resize(place.type->length);
    }
    Place(place) = std::move(value);
}

Value Runner::Evaluate(const Node& node) {
    switch (node.op) {
        case Op::Constant: return node.value;
        case Op::Bit: {
            Value out;
            out.i = Evaluate(node.kids[0]).i >> node.number & 1;
            return out;
        }
        case Op::Image: {
            Value out;
            const auto it = image.find(node.address);
            out.i = it == image.end() ? 0 : it->second;
            return out;
        }
        case Op::Convert: return ConvertValue(Evaluate(node.kids[0]), *node.kids[0].type, *node.type, node.line);
        case Op::Standard: {
            std::vector<Value> values;
            for (const auto& kid : node.kids) {
                values.push_back(Evaluate(kid));
            }
            return node.standard(*this, node, values);
        }
        case Op::Call: return Call(node);
        case Op::Guard: { // A function that only runs when EN says so
            const bool isEnabled = Evaluate(node.kids[0]).i != 0;
            Value out = isEnabled ? Evaluate(node.kids[1]) : node.type->first;
            if (node.kids.size() > 2) {
                Value flag;
                flag.i = isEnabled ? 1 : 0;
                Store(node.kids[2], std::move(flag));
            }
            return out;
        }
        case Op::Local: case Op::Global: case Op::Part: case Op::Index: return Place(node);
        default: return Calculate(node);
    }
}

Value Runner::Calculate(const Node& node) {
    Value a = Evaluate(node.kids[0]);
    const Type& type = *node.kids[0].type;
    const Kind kind = node.type->kind;
    if (node.op == Op::Not) {
        a.i = Wrap(kind, kind == Kind::Bool ? (a.i == 0 ? 1 : 0) : ~a.i);
        return a;
    }
    if (node.op == Op::Negate) {
        a.i = Wrap(kind, Minus(0, a.i));
        a.r = -a.r;
        return a;
    }
    const Value b = Evaluate(node.kids[1]);
    if (node.op >= Op::Equal && node.op <= Op::GreaterEqual) {
        const auto order = Order(a, b, type);
        Value out;
        switch (node.op) {
            case Op::Equal: out.i = order == 0; break;
            case Op::NotEqual: out.i = order != 0; break;
            case Op::Less: out.i = order && *order < 0; break;
            case Op::LessEqual: out.i = order && *order <= 0; break;
            case Op::Greater: out.i = order && *order > 0; break;
            default: out.i = order && *order >= 0; break;
        }
        return out;
    }
    if (IsReal(kind)) {
        double r = 0.0;
        switch (node.op) {
            case Op::Add: r = a.r + b.r; break;
            case Op::Subtract: r = a.r - b.r; break;
            case Op::Multiply: r = a.r * b.r; break;
            case Op::Divide: r = a.r / b.r; break;
            case Op::Modulo: r = std::fmod(a.r, b.r); break;
            default: r = std::pow(a.r, b.r); break;
        }
        a.r = kind == Kind::Real ? static_cast<double>(static_cast<float>(r)) : r;
        return a;
    }
    // A duration can be multiplied with and divided by any number.
    if (kind == Kind::Time && IsReal(node.kids[1].type->kind)) {
        const double factor = node.op == Op::Multiply ? b.r : 1.0 / b.r;
        a.i = Whole(static_cast<double>(a.i) * factor);
        return a;
    }
    const bool isDivision = node.op == Op::Divide || node.op == Op::Modulo;
    if (isDivision && b.i == 0) {
        Fail(node.line, "The program divides by zero");
    }
    switch (node.op) {
        case Op::Add: a.i = Plus(a.i, b.i); break;
        case Op::Subtract: a.i = Minus(a.i, b.i); break;
        case Op::Multiply: a.i = Times(a.i, b.i); break;
        case Op::Divide:
            a.i = IsWide(kind) ? static_cast<std::int64_t>(static_cast<std::uint64_t>(a.i) / static_cast<std::uint64_t>(b.i)) : b.i == -1 ? Minus(0, a.i) : a.i / b.i;
            break;
        case Op::Modulo:
            a.i = IsWide(kind) ? static_cast<std::int64_t>(static_cast<std::uint64_t>(a.i) % static_cast<std::uint64_t>(b.i)) : b.i == -1 ? 0 : a.i % b.i;
            break;
        case Op::And: a.i &= b.i; break;
        case Op::Or: a.i |= b.i; break;
        case Op::Xor: a.i ^= b.i; break;
        default: Fail(node.line, "This cannot be calculated");
    }
    a.i = Wrap(kind, a.i);
    return a;
}

/// Writes the outputs of a call into the variables that take them.
void Runner::GiveBack(const Node& node, std::size_t first, Value& frame) {
    for (std::size_t i = 0; i < node.passes.size(); ++i) {
        const auto [slot, pass] = node.passes[i];
        if (pass == Node::Pass::Out) {
            const Node& to = node.kids[first + i];
            Store(to, ConvertValue(frame.parts[static_cast<std::size_t>(slot)], *node.unit->type.members[static_cast<std::size_t>(slot)].type, *to.type, to.line));
        }
    }
}

Value Runner::Call(const Node& node) {
    Count(node.line);
    Value frame = node.unit->type.first;
    for (std::size_t i = 0; i < node.passes.size(); ++i) {
        const auto [slot, pass] = node.passes[i];
        auto& to = frame.parts[static_cast<std::size_t>(slot)];
        if (pass == Node::Pass::In) {
            to = Evaluate(node.kids[i]);
        } else if (pass == Node::Pass::InOut) {
            to.target = &Place(node.kids[i]);
        }
    }
    Execute(*node.unit, frame);
    GiveBack(node, 0, frame);
    return std::move(frame.parts[0]);
}

void Runner::CallBlock(const Node& node) {
    Value& block = Place(node.kids[0]);
    const auto& members = node.unit->type.members;
    for (std::size_t i = 0; i < node.passes.size(); ++i) {
        const auto [slot, pass] = node.passes[i];
        if (pass == Node::Pass::In) {
            Value value = Evaluate(node.kids[i + 1]);
            if (const auto& type = *members[static_cast<std::size_t>(slot)].type; type.kind == Kind::String && value.s.size() > type.length) {
                value.s.resize(type.length);
            }
            auto& input = block.parts[static_cast<std::size_t>(slot)];
            if (const auto edge = members[static_cast<std::size_t>(slot)].edge; edge != Member::Edge::None) {
                value.r = value.i != 0 ? 1.0 : 0.0;
                value.i = edge == Member::Edge::Rising ? value.r > input.r : value.r < input.r;
            }
            input = std::move(value);
        } else if (pass == Node::Pass::InOut) {
            block.parts[static_cast<std::size_t>(slot)].target = &Place(node.kids[i + 1]);
        }
    }
    // The last two variables of every block are EN and ENO.
    const bool isEnabled = block.parts[members.size() - 2].i != 0;
    block.parts[members.size() - 1].i = isEnabled ? 1 : 0;
    if (isEnabled) {
        Execute(*node.unit, block);
    }
    for (std::size_t i = 0; i < members.size(); ++i) {
        if (members[i].edge != Member::Edge::None) {
            block.parts[i].i = 0; // Until the next change
        }
    }
    GiveBack(node, 1, block);
}

Runner::Flow Runner::Do(const Node& node) {
    Count(node.line);
    switch (node.op) {
        case Op::List:
            for (const auto& kid : node.kids) {
                if (const Flow flow = Do(kid); flow != Flow::Next) {
                    return flow;
                }
            }
            break;
        case Op::Assign: Store(node.kids[0], Evaluate(node.kids[1])); break;
        case Op::CallBlock: CallBlock(node); break;
        case Op::Discard: static_cast<void>(Evaluate(node.kids[0])); break;
        case Op::If: // Pairs of a condition and what follows, then perhaps the rest
            for (std::size_t i = 0; i + 1 < node.kids.size(); i += 2) {
                if (Evaluate(node.kids[i]).i != 0) {
                    return Do(node.kids[i + 1]);
                }
            }
            return node.kids.size() % 2 != 0 ? Do(node.kids.back()) : Flow::Next;
        case Op::Case: {
            const std::int64_t value = Evaluate(node.kids[0]).i;
            for (std::size_t i = 0; i < node.labels.size(); ++i) {
                if (std::ranges::any_of(node.labels[i], [value](const auto& range) { return value >= range.first && value <= range.second; })) {
                    return Do(node.kids[i + 1]);
                }
            }
            return node.kids.size() > node.labels.size() + 1 ? Do(node.kids.back()) : Flow::Next;
        }
        case Op::For: { // The variable, first, last, step, what to do
            const std::int64_t last = Evaluate(node.kids[2]).i;
            const std::int64_t step = Evaluate(node.kids[3]).i;
            if (step == 0) {
                Fail(node.line, "The step of a FOR loop is zero");
            }
            Value first = Evaluate(node.kids[1]);
            std::int64_t at = first.i;
            Store(node.kids[0], std::move(first));
            while (step > 0 ? at <= last : at >= last) {
                Count(node.line);
                const Flow flow = Do(node.kids[4]);
                if (flow == Flow::Exit) {
                    break;
                }
                if (flow == Flow::Return) {
                    return flow;
                }
                // The program may have changed it.
                at = Evaluate(node.kids[0]).i + step;
                Value next;
                next.i = Wrap(node.kids[0].type->kind, at);
                Store(node.kids[0], std::move(next));
            }
            break;
        }
        case Op::While:
        case Op::Repeat: {
            const bool isRepeat = node.op == Op::Repeat;
            while (isRepeat || Evaluate(node.kids[0]).i != 0) {
                Count(node.line);
                const Flow flow = Do(node.kids[1]);
                if (flow == Flow::Return) {
                    return flow;
                }
                if (flow == Flow::Exit || (isRepeat && Evaluate(node.kids[0]).i != 0)) {
                    break;
                }
            }
            break;
        }
        case Op::Exit: return Flow::Exit;
        case Op::Continue: return Flow::Continue;
        case Op::Return: return Flow::Return;
        default: Fail(node.line, "This is not a statement");
    }
    return Flow::Next;
}

struct Machine::State {
    std::shared_ptr<const Code> code;
    Value globals;
    std::vector<std::vector<Value>> instances; // By task
    std::vector<std::int64_t> next;            // When each task starts
    Runner runner{globals};

    explicit State(std::shared_ptr<const Code> c) : code(std::move(c)) {
        globals = code->globals.first;
        for (const auto& task : code->tasks) {
            auto& own = instances.emplace_back();
            for (const auto& [name, unit] : task.instances) {
                own.push_back(unit->type.first);
            }
        }
        Start();
    }

    void Start() {
        next.assign(code->tasks.size(), 0);
        runner.image.clear();
        // An output with a first value has it from the start.
        EachPlace([this](const Address& address, Value& value, const Type&) {
            if (address.area != 'I') {
                runner.image[address] = value.i;
            }
        });
    }

    void EachPlace(const auto& use) {
        const auto of = [&use](const std::vector<Member>& members, Value& values) {
            for (std::size_t i = 0; i < members.size(); ++i) {
                if (members[i].address) {
                    use(*members[i].address, values.parts[i], *members[i].type);
                }
            }
        };
        of(code->globals.members, globals);
        for (std::size_t t = 0; t < instances.size(); ++t) {
            for (std::size_t i = 0; i < instances[t].size(); ++i) {
                of(code->tasks[t].instances[i].second->type.members, instances[t][i]);
            }
        }
    }

    /// Between a program and the memory for inputs and outputs, in one of the two directions.
    void Exchange(const Unit& unit, Value& instance, bool isBefore) {
        const auto of = [&](const std::vector<Member>& members, Value& values) {
            for (std::size_t i = 0; i < members.size(); ++i) {
                if (!members[i].address) {
                    continue;
                }
                if (isBefore) {
                    values.parts[i].i = Wrap(members[i].type->kind, runner.image[*members[i].address]);
                } else if (members[i].address->area != 'I') {
                    runner.image[*members[i].address] = values.parts[i].i;
                }
            }
        };
        of(code->globals.members, globals);
        of(unit.type.members, instance);
    }
};

Machine::Machine(std::shared_ptr<const Code> code) : state_(std::make_unique<State>(std::move(code))) {}
Machine::~Machine() = default;

namespace {

/// Sets everything but the variables that keep their values.
void Reset(Value& value, const Value& first, const Type& type, bool isKept) {
    if (type.kind != Kind::Block) {
        if (!isKept) {
            value = first;
        }
        return;
    }
    const auto& members = type.unit->type.members;
    for (std::size_t i = 0; i < members.size(); ++i) {
        Reset(value.parts[i], first.parts[i], *members[i].type, isKept || members[i].isRetained);
    }
}

} // namespace

void Machine::Restart() {
    auto& s = *state_;
    for (std::size_t i = 0; i < s.code->globals.members.size(); ++i) {
        const auto& m = s.code->globals.members[i];
        Reset(s.globals.parts[i], s.code->globals.first.parts[i], *m.type, m.isRetained);
    }
    for (std::size_t t = 0; t < s.instances.size(); ++t) {
        for (std::size_t i = 0; i < s.instances[t].size(); ++i) {
            const auto& type = s.code->tasks[t].instances[i].second->type;
            Reset(s.instances[t][i], type.first, type, false);
        }
    }
    s.Start();
}

void Machine::Set(const Address& address, std::int64_t value) {
    state_->runner.image[address] = value;
}

std::int64_t Machine::Get(const Address& address) const {
    const auto it = state_->runner.image.find(address);
    return it == state_->runner.image.end() ? 0 : it->second;
}

std::int64_t Machine::Next() const {
    return *std::ranges::min_element(state_->next);
}

void Machine::Run() {
    auto& s = *state_;
    const std::int64_t now = Next();
    for (std::size_t t = 0; t < s.next.size(); ++t) { // They are in the order of their priority.
        if (s.next[t] > now) {
            continue;
        }
        const auto& task = s.code->tasks[t];
        s.next[t] += task.interval;
        for (std::size_t i = 0; i < task.instances.size(); ++i) {
            const Unit& unit = *task.instances[i].second;
            s.runner.SetTime(now);
            s.Exchange(unit, s.instances[t][i], true);
            s.runner.Execute(unit, s.instances[t][i]);
            s.Exchange(unit, s.instances[t][i], false);
        }
    }
}

double Machine::Look(std::string_view path) const {
    const auto& s = *state_;
    const auto cut = [&path] {
        const auto end = path.find('.');
        std::string out(path.substr(0, end));
        path.remove_prefix(end == std::string_view::npos ? path.size() : end + 1);
        // The compiler keeps names in capitals, because the language does not tell them apart.
        std::ranges::transform(out, out.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
        return out;
    };
    const Value* value = nullptr;
    const Type* type = nullptr;
    const std::string first = cut();
    for (std::size_t t = 0; t < s.instances.size(); ++t) {
        for (std::size_t i = 0; i < s.instances[t].size(); ++i) {
            const auto& [name, unit] = s.code->tasks[t].instances[i];
            if (name == first || unit->name == first) {
                value = &s.instances[t][i];
                type = &unit->type;
            }
        }
    }
    while (value && !path.empty()) {
        const std::string part = cut();
        const auto& members = type->kind == Kind::Block ? type->unit->type.members : type->members;
        const auto it = std::ranges::find(members, part, &Member::name);
        if (it == members.end()) {
            return NAN;
        }
        value = &value->parts[static_cast<std::size_t>(it - members.begin())];
        type = it->type;
    }
    return !value ? NAN : IsReal(type->kind) ? value->r : static_cast<double>(value->i);
}

} // namespace spark3d::plc
