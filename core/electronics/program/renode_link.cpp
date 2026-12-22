#include "renode_link.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace {

// The numbers of Renode's protocol, version 0, as in its file tools/external_control_client/lib/common.h.
enum Command { kCheckVersion = 0, kRunFor = 1, kGetMachine = 3, kConverter = 4, kPort = 5, kBus = 6, kEmulation = 11 };
enum Type { kRequest = 0, kEventRequest = 1, kSuccess = 2, kInvalidCommand = 3, kError = 4 };
constexpr std::uint8_t kDoubleWord = 4;

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;
void Close(Socket s) { closesocket(s); }
#else
using Socket = int;
constexpr Socket kNoSocket = -1;
void Close(Socket s) { close(s); }
#endif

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

/// The connection that Renode is waited for on, only for this computer.
struct Listener {
    Socket socket = kNoSocket;
    int port = 0;

    Listener() {
#ifdef _WIN32
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            Fail("This computer does not allow connections between programs");
        }
#endif
        socket = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        if (socket == kNoSocket || bind(socket, reinterpret_cast<const sockaddr*>(&address), length) != 0 || listen(socket, 1) != 0 ||
            getsockname(socket, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
            Fail("This computer does not allow connections between programs");
        }
        port = ntohs(address.sin_port);
#ifndef _WIN32
        fcntl(socket, F_SETFD, FD_CLOEXEC);
#endif
    }
    ~Listener() {
        if (socket != kNoSocket) {
            Close(socket);
        }
    }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    /// True when a connection waits.
    [[nodiscard]] bool Wait(int milliseconds) const {
#ifdef _WIN32
        WSAPOLLFD entry{socket, POLLRDNORM, 0};
        return WSAPoll(&entry, 1, milliseconds) > 0;
#else
        pollfd entry{socket, POLLIN, 0};
        return poll(&entry, 1, milliseconds) > 0;
#endif
    }
};

} // namespace

/// Renode itself. It ends with this program, whatever happens to that.
struct RenodeLink::Process {
#ifdef _WIN32
    HANDLE process = nullptr;
    HANDLE job = nullptr;

    Process(const std::filesystem::path& program, const std::vector<std::wstring>& arguments, const std::filesystem::path& folder) {
        // Paths cannot contain quotes on Windows, and none of the arguments ends with a backslash.
        std::wstring line = L"\"" + program.wstring() + L"\"";
        for (const auto& argument : arguments) {
            line += L" \"" + argument + L"\"";
        }
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        SetEnvironmentVariableW(L"TEMP", folder.c_str()); // What Renode leaves there goes with the folder.
        SetEnvironmentVariableW(L"TMP", folder.c_str());
        STARTUPINFOW start{};
        start.cb = sizeof(start);
        PROCESS_INFORMATION info{};
        if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, folder.c_str(), &start, &info)) {
            CloseHandle(job);
            Fail("Renode could not be started");
        }
        AssignProcessToJobObject(job, info.hProcess);
        ResumeThread(info.hThread);
        CloseHandle(info.hThread);
        process = info.hProcess;
    }
    ~Process() {
        TerminateJobObject(job, 1);
        WaitForSingleObject(process, 10000); // Its files can be read only after it has ended.
        CloseHandle(process);
        CloseHandle(job);
    }
    [[nodiscard]] bool HasEnded() { return WaitForSingleObject(process, 0) == WAIT_OBJECT_0; }
#else
    pid_t id = -1;
    bool hasEnded = false;

    Process(const std::filesystem::path& program, const std::vector<std::string>& arguments, const std::filesystem::path& folder) {
        std::string name = program.string();
        std::vector<std::string> copies = arguments;
        std::vector<char*> line{name.data()};
        for (auto& argument : copies) {
            line.push_back(argument.data());
        }
        line.push_back(nullptr);
        const std::string where = folder.string();
        id = fork();
        if (id == 0) {
#ifdef __linux__
            prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
            setenv("DOTNET_EnableDiagnostics", "0", 1); // Otherwise files for debugging stay behind.
            setenv("TMPDIR", where.c_str(), 1);
            const int nowhere = open("/dev/null", O_RDWR);
            if (nowhere < 0 || dup2(nowhere, 0) < 0 || dup2(nowhere, 1) < 0 || dup2(nowhere, 2) < 0 || chdir(where.c_str()) != 0) {
                _exit(127);
            }
            execv(line[0], line.data());
            _exit(127);
        }
        if (id < 0) {
            Fail("Renode could not be started");
        }
    }
    ~Process() {
        if (!hasEnded) {
            kill(id, SIGKILL);
            waitpid(id, nullptr, 0);
        }
    }
    [[nodiscard]] bool HasEnded() {
        hasEnded = hasEnded || waitpid(id, nullptr, WNOHANG) == id;
        return hasEnded;
    }
#endif
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
};

RenodeLink::RenodeLink(const std::filesystem::path& program, const std::filesystem::path& script) {
    const Listener listener;
    const auto folder = script.parent_path();
    const auto first = folder / "start.resc";
    {
        std::ofstream out(first, std::ios::binary);
        out << "include " << Word(script) << "\nemulation CreateExternalControlClient \"spark3d\" " << listener.port << "\n";
        if (!out) {
            Fail("The files for Renode could not be written");
        }
    }
    // The settings and the history that Renode keeps go into the folder too, not to those of the person.
    const std::string command = "include " + Word(first);
#ifdef _WIN32
    const std::vector<std::wstring> arguments{L"--plain", L"--disable-gui", L"--hide-log", L"--port", L"-1", L"--config",
                                              (folder / "renode.cfg").wstring(), L"--execute",
                                              std::filesystem::path(std::u8string(command.begin(), command.end())).wstring()};
#else
    const std::vector<std::string> arguments{"--plain", "--disable-gui", "--hide-log", "--port", "-1", "--config",
                                             (folder / "renode.cfg").string(), "--execute", command};
#endif
    process_ = std::make_unique<Process>(program, arguments, folder);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!listener.Wait(100)) {
        if (process_->HasEnded()) {
            Fail("Renode ended before the program started. SPARK3D needs Renode 1.17");
        }
        if (std::chrono::steady_clock::now() > deadline) {
            Fail("Renode did not accept the chip or its program. SPARK3D needs Renode 1.17");
        }
    }
    const Socket socket = accept(listener.socket, nullptr, nullptr);
    if (socket == kNoSocket) {
        Fail("Renode did not connect");
    }
    socket_ = static_cast<std::uintptr_t>(socket);
    isConnected_ = true;
    const int yes = 1;
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&yes), sizeof(yes));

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

RenodeLink::~RenodeLink() {
    if (isConnected_) {
        Close(static_cast<Socket>(socket_));
    }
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
        Fail("Renode sent something unexpected. SPARK3D needs Renode 1.17");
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
    for (std::size_t at = 0; at < message.size();) {
#ifdef _WIN32
        const int sent = send(static_cast<Socket>(socket_), reinterpret_cast<const char*>(message.data() + at), static_cast<int>(message.size() - at), 0);
#elif defined(__APPLE__)
        const auto sent = send(static_cast<Socket>(socket_), message.data() + at, message.size() - at, 0);
#else
        const auto sent = send(static_cast<Socket>(socket_), message.data() + at, message.size() - at, MSG_NOSIGNAL);
#endif
        if (sent <= 0) {
            Fail("Renode ended during the simulation");
        }
        at += static_cast<std::size_t>(sent);
    }
}

void RenodeLink::ReadAll(std::uint8_t* to, std::size_t count) {
    while (count > 0) {
#ifdef _WIN32
        const int got = recv(static_cast<Socket>(socket_), reinterpret_cast<char*>(to), static_cast<int>(count), 0);
#else
        const auto got = recv(static_cast<Socket>(socket_), to, count, 0);
#endif
        if (got <= 0) {
            Fail("Renode ended during the simulation");
        }
        to += got;
        count -= static_cast<std::size_t>(got);
    }
}
