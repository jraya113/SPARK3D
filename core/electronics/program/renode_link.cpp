#include "renode_link.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace {

// The numbers of Renode's protocol, version 0, as in its file tools/external_control_client/lib/common.h.
enum Command { kCheckVersion = 0, kRunFor = 1, kGetMachine = 3, kConverter = 4, kPort = 5, kBus = 6, kEmulation = 11 };
enum Type { kRequest = 0, kEventRequest = 1, kSuccess = 2, kInvalidCommand = 3, kError = 4 };
constexpr std::uint8_t kDoubleWord = 4;

[[noreturn]] void Fail(const std::string& message) { throw std::runtime_error(message); }

template <typename T>
void Append(RenodeLink::Bytes& out, T value) {
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        out.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> (8 * i)));
    }
}

template <typename T>
T Take(std::span<const std::uint8_t> data, std::size_t at) {
    if (at + sizeof(T) > data.size()) {
        Fail("Renode sent an answer that is too short");
    }
    std::uint64_t out = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        out |= static_cast<std::uint64_t>(data[at + i]) << (8 * i);
    }
    return static_cast<T>(out);
}

std::string Utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

/// A path as a word of Renode's language, in which a space ends a word.
std::string Word(const std::filesystem::path& path) {
    std::string out = "@";
    for (const char c : Utf8(path)) {
        out += c == ' ' ? "\\ " : std::string(1, c);
    }
    return out;
}

} // namespace

RenodeLink::RenodeLink(const std::filesystem::path& program, const std::filesystem::path& script) {
    const auto folder = script.parent_path();
    const auto first = folder / "start.resc";
    const auto settings = folder / "renode.cfg";
    {
        std::ofstream out(first, std::ios::binary);
        out << "include " << Word(script) << "\nemulation CreateExternalControlClient \"spark3d\" " << program_.Port() << "\n";
        if (!out) {
            Fail("The files for Renode could not be written");
        }
    }
    {
        // The settings and the history that Renode keeps go into the folder too, not to those of the
        // person. All Renodes would share that history, and one that finds it in use ends at once.
        std::ofstream out(settings, std::ios::binary);
        out << "[general]\nhistory-path = " << Utf8(folder / "history") << "\n";
        if (!out) {
            Fail("The files for Renode could not be written");
        }
    }
    const std::string command = "include " + Word(first);
#ifdef _WIN32
    const std::vector<std::wstring> arguments{L"--plain", L"--disable-gui", L"--hide-log", L"--port", L"-1", L"--config",
                                              settings.wstring(), L"--execute",
                                              std::filesystem::path(std::u8string(command.begin(), command.end())).wstring()};
#else
    const std::vector<std::string> arguments{"--plain", "--disable-gui", "--hide-log", "--port", "-1", "--config",
                                             settings.string(), "--execute", command};
#endif
    program_.Start(program, arguments, folder, "Renode did not accept the chip or its program. Spark Designer needs Renode 1.17");

    // Renode asks for the version first and does nothing before it has the answer.
    Bytes ignored;
    Receive(ignored);
    Bytes name;
    Append<std::uint32_t>(name, 4);
    name.insert(name.end(), {'c', 'h', 'i', 'p'});
    const auto answer = Ask(kGetMachine, name);
    machine_ = Take<std::int32_t>(answer, 0);
    bus_ = Find(kBus, "sysbus");
}

void RenodeLink::RunFor(double seconds) {
    Bytes data;
    Append<std::uint64_t>(data, static_cast<std::uint64_t>(std::llround(seconds * 1e9)));
    Ask(kRunFor, data);
}

void RenodeLink::RunScript(const std::filesystem::path& script) {
    Bytes data{3};
    const auto text = Utf8(script);
    data.insert(data.end(), text.begin(), text.end());
    Ask(kEmulation, data);
}

std::vector<std::uint32_t> RenodeLink::Read(std::uint32_t address, std::uint32_t count) {
    Bytes data;
    Append<std::int32_t>(data, bus_);
    data.push_back(0); // Read
    data.push_back(kDoubleWord);
    Append<std::uint64_t>(data, address);
    Append<std::uint32_t>(data, count);
    const auto answer = Ask(kBus, data);
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0; i < count; ++i) {
        out.push_back(Take<std::uint32_t>(answer, 4U * i));
    }
    return out;
}

void RenodeLink::Write(std::uint32_t address, std::uint32_t value) {
    Bytes data;
    Append<std::int32_t>(data, bus_);
    data.push_back(1); // Write
    data.push_back(kDoubleWord);
    Append<std::uint64_t>(data, address);
    Append<std::uint32_t>(data, 1);
    Append<std::uint32_t>(data, value);
    Ask(kBus, data);
}

int RenodeLink::Port(std::string_view name) { return Find(kPort, name); }
int RenodeLink::Converter(std::string_view name) { return Find(kConverter, name); }

void RenodeLink::SetPin(int port, int bit, bool isHigh) {
    Bytes data;
    Append<std::int32_t>(data, port);
    data.push_back(1); // Set
    Append<std::int32_t>(data, bit);
    data.push_back(isHigh ? 1 : 0);
    Ask(kPort, data);
}

void RenodeLink::SetVolts(int converter, int channel, double volts) {
    Bytes data;
    Append<std::int32_t>(data, converter);
    data.push_back(2); // Set
    Append<std::int32_t>(data, channel);
    Append<std::uint32_t>(data, static_cast<std::uint32_t>(std::llround(std::max(volts, 0.0) * 1e6)));
    Ask(kConverter, data);
}

void RenodeLink::AnswerFor(std::string_view name, Registers registers) {
    answers_.push_back(std::move(registers));
    Bytes data;
    Append<std::int32_t>(data, Find(kBus, name));
    data.push_back(3);           // Ask for answers
    data.push_back(kDoubleWord); // To accesses of this width
    data.push_back(3);           // Reading and writing
    Append<std::int32_t>(data, static_cast<std::int32_t>(answers_.size()) - 1);
    Ask(kBus, data);
}

RenodeLink::Bytes RenodeLink::Ask(int command, const Bytes& data) {
    lastId_ = static_cast<std::uint16_t>((lastId_ + 1) & 0x7FFF); // The highest bit marks questions of Renode.
    Send(lastId_, command, kRequest, data);
    Bytes answer;
    while (!Receive(answer)) {
    }
    return answer;
}

int RenodeLink::Find(int command, std::string_view name) {
    Bytes data;
    Append<std::int32_t>(data, -1); // A new number
    Append<std::int32_t>(data, machine_);
    Append<std::uint32_t>(data, static_cast<std::uint32_t>(name.size()));
    data.insert(data.end(), name.begin(), name.end());
    const auto answer = Ask(command, data);
    return Take<std::int32_t>(answer, 0);
}

bool RenodeLink::Receive(Bytes& data) {
    std::uint8_t header[6];
    ReadAll(header, sizeof(header));
    const auto id = Take<std::uint16_t>(header, 0);
    const auto size = Take<std::uint32_t>(header, 2);
    if (size < 3 || size > (1U << 24)) {
        Fail("Renode sent something unexpected. Spark Designer needs Renode 1.17");
    }
    data.resize(size);
    ReadAll(data.data(), size);
    const int command = Take<std::uint16_t>(data, 0);
    const int type = data[2];
    data.erase(data.begin(), data.begin() + 3);
    if (type == kRequest || type == kEventRequest) {
        const auto answer = AnswerTo(command, data);
        Send(id, command, kSuccess, answer);
        return false;
    }
    if (type != kSuccess) {
        Fail("Renode reports: " + std::string(data.begin(), data.end()));
    }
    return id == lastId_;
}

RenodeLink::Bytes RenodeLink::AnswerTo(int command, std::span<const std::uint8_t> data) {
    Bytes out;
    if (command != kBus) {
        return out; // Only the question for the version
    }
    // The number of the part, the time, reading (1) or writing (2), the width, the address, the count and the value.
    const auto part = static_cast<std::size_t>(Take<std::uint32_t>(data, 0));
    const auto address = static_cast<std::uint32_t>(Take<std::uint64_t>(data, 14));
    if (part >= answers_.size()) {
        return out;
    }
    if (data[12] == 1) {
        Append<std::uint32_t>(out, answers_[part].read(address));
    } else {
        answers_[part].write(address, Take<std::uint32_t>(data, 26));
    }
    return out;
}

void RenodeLink::Send(std::uint16_t id, int command, int type, const Bytes& data) {
    Bytes message;
    Append<std::uint16_t>(message, id);
    Append<std::uint32_t>(message, static_cast<std::uint32_t>(data.size() + 3));
    Append<std::uint16_t>(message, static_cast<std::uint16_t>(command));
    message.push_back(static_cast<std::uint8_t>(type));
    message.insert(message.end(), data.begin(), data.end());
    program_.Send(message);
}

void RenodeLink::ReadAll(std::uint8_t* to, std::size_t count) {
    while (count > 0) {
        const auto got = program_.Read(to, count);
        to += got;
        count -= got;
    }
}
