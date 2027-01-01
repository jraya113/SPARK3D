#include "plc_compiler_parts.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

// Tasks, and the addresses of inputs and outputs.
namespace spark3d::plc::compiling {

void Compiler::Configuration() {
    Name();
    while (!Accept("END_CONFIGURATION")) {
        if (Is("VAR_GLOBAL")) {
            Variables(code_->globals.members, nullptr);
        } else if (Accept("RESOURCE")) {
            Name();
            if (Accept("ON")) {
                Name();
            }
        } else if (Accept("TASK")) {
            ReadTask();
        } else if (Accept("PROGRAM")) {
            instances_.push_back(ReadInstance());
        } else if (!Accept("END_RESOURCE") && !Accept(";")) {
            Unexpected("TASK or PROGRAM");
        }
    }
}

void Compiler::ReadTask() {
    Task task;
    const int line = Peek().line;
    task.name = Name();
    task.interval = 0;
    Expect("(");
    do {
        const std::string what = Name();
        Expect(":=");
        if (what == "INTERVAL") {
            const Node value = Expression();
            task.interval = value.op == Op::Constant && value.type->kind == Kind::Time ? value.value.i : 0;
        } else if (what == "PRIORITY") {
            task.priority = static_cast<int>(WholeConstant());
        } else {
            Fail(line, "The task " + task.name + " starts with a signal. Spark Designer only supports tasks with an interval");
        }
    } while (Accept(","));
    Expect(")");
    Expect(";");
    if (task.interval < 10'000) {
        Fail(line, "The task " + task.name + " needs an interval such as T#20ms");
    }
    code_->tasks.push_back(std::move(task));
}

Compiler::Instance Compiler::ReadInstance() {
    Instance out;
    out.line = Peek().line;
    out.name = Name();
    if (Accept("WITH")) {
        out.task = Name();
    }
    Expect(":");
    out.program = Name();
    if (Is("(")) {
        Fail(out.line, "Inputs of a program in the configuration are not supported by Spark Designer");
    }
    Expect(";");
    return out;
}

void Compiler::FinishTasks() {
    auto& tasks = code_->tasks;
    if (instances_.empty()) { // Without a configuration, all programs run every 20 ms.
        for (const auto& [name, unit] : code_->units) {
            if (unit->sort == Unit::Sort::Program) {
                instances_.push_back({name, {}, name, unit->line});
            }
        }
    }
    if (instances_.empty()) {
        Fail(0, "The file has no PROGRAM");
    }
    for (const auto& instance : instances_) {
        const auto unit = code_->units.find(instance.program);
        if (unit == code_->units.end() || unit->second->sort != Unit::Sort::Program) {
            Fail(instance.line, "There is no program " + instance.program);
        }
        auto task = std::ranges::find(tasks, instance.task, &Task::name);
        if (task == tasks.end()) {
            if (!instance.task.empty()) {
                Fail(instance.line, "There is no task " + instance.task);
            }
            tasks.emplace_back();
            tasks.back().priority = 1 << 20;
            task = tasks.end() - 1;
        }
        task->instances.emplace_back(instance.name, unit->second.get());
    }
    std::erase_if(tasks, [](const Task& t) { return t.instances.empty(); });
    std::ranges::stable_sort(tasks, {}, &Task::priority);
    code_->used.assign(used_.begin(), used_.end());
}

} // namespace spark3d::plc::compiling

namespace spark3d::plc {

using namespace compiling;

std::optional<Address> ParseAddress(std::string_view text) {
    Address out;
    if (text.empty() || std::string_view("IQM").find(text[0]) == std::string_view::npos) {
        return std::nullopt;
    }
    out.area = text[0];
    text.remove_prefix(1);
    if (!text.empty() && std::string_view("XBWDL").find(text[0]) != std::string_view::npos) {
        out.size = text[0];
        text.remove_prefix(1);
    }
    const auto number = [&text](int& value) {
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        text.remove_prefix(static_cast<std::size_t>(end - text.data()));
        return error == std::errc() && value >= 0;
    };
    if (!number(out.index)) {
        return std::nullopt;
    }
    if (out.size == 'X' && text.starts_with('.')) {
        text.remove_prefix(1);
        if (!number(out.bit) || out.bit > 7) {
            return std::nullopt;
        }
    }
    return text.empty() ? std::optional(out) : std::nullopt;
}

std::string ToText(const Address& address) {
    std::string out = std::string("%") + address.area + address.size + std::to_string(address.index);
    return address.size == 'X' ? out + "." + std::to_string(address.bit) : out;
}

std::vector<Address> UsedAddresses(const Code& code) {
    return code.used;
}

std::int64_t ShortestInterval(const Code& code) {
    return std::ranges::min_element(code.tasks, {}, &Task::interval)->interval;
}

} // namespace spark3d::plc
