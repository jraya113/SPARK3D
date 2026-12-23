#include "outside_program.hpp"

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

#include <array>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace {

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

/// The connection that the program is waited for on, only for this computer.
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

/// The running program. It ends with this one, whatever happens to that.
struct OutsideProgram::Process {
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
        SetEnvironmentVariableW(L"TEMP", folder.c_str()); // What the program leaves there goes with the folder.
        SetEnvironmentVariableW(L"TMP", folder.c_str());
        STARTUPINFOW start{};
        start.cb = sizeof(start);
        PROCESS_INFORMATION info{};
        if (!CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, folder.c_str(), &start, &info)) {
            CloseHandle(job);
            throw std::runtime_error(program.stem().string() + " could not be started");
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
            throw std::runtime_error(program.stem().string() + " could not be started");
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

struct OutsideProgram::Listening {
    Listener listener;
};

OutsideProgram::OutsideProgram(std::string name) : name_(std::move(name)), listening_(std::make_unique<Listening>()) {}

OutsideProgram::~OutsideProgram() {
    if (isConnected_) {
        Close(static_cast<Socket>(socket_));
    }
}

int OutsideProgram::Port() const { return listening_->listener.port; }

void OutsideProgram::Start(const std::filesystem::path& program, const Arguments& arguments, const std::filesystem::path& folder, const std::string& failure) {
    process_ = std::make_unique<Process>(program, arguments, folder);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!listening_->listener.Wait(100)) {
        if (process_->HasEnded() || std::chrono::steady_clock::now() > deadline) {
            Fail(failure);
        }
    }
    const Socket socket = accept(listening_->listener.socket, nullptr, nullptr);
    if (socket == kNoSocket) {
        Fail(name_ + " did not connect");
    }
    socket_ = static_cast<std::uintptr_t>(socket);
    isConnected_ = true;
    listening_.reset();
    const int yes = 1;
    setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&yes), sizeof(yes));
}

void OutsideProgram::Send(std::span<const std::uint8_t> message) {
    for (std::size_t at = 0; at < message.size();) {
#ifdef _WIN32
        const int sent = send(static_cast<Socket>(socket_), reinterpret_cast<const char*>(message.data() + at), static_cast<int>(message.size() - at), 0);
#elif defined(__APPLE__)
        const auto sent = send(static_cast<Socket>(socket_), message.data() + at, message.size() - at, 0);
#else
        const auto sent = send(static_cast<Socket>(socket_), message.data() + at, message.size() - at, MSG_NOSIGNAL);
#endif
        if (sent <= 0) {
            Fail(name_ + " ended during the simulation");
        }
        at += static_cast<std::size_t>(sent);
    }
}

std::size_t OutsideProgram::Read(std::uint8_t* to, std::size_t most) {
#ifdef _WIN32
    const int got = recv(static_cast<Socket>(socket_), reinterpret_cast<char*>(to), static_cast<int>(most), 0);
#else
    const auto got = recv(static_cast<Socket>(socket_), to, most, 0);
#endif
    if (got <= 0) {
        Fail(name_ + " ended during the simulation");
    }
    return static_cast<std::size_t>(got);
}

nlohmann::json OutsideProgram::Ask(const nlohmann::json& request) {
    const std::string line = request.dump() + '\n';
    Send({reinterpret_cast<const std::uint8_t*>(line.data()), line.size()});
    std::string answer;
    std::array<std::uint8_t, 4096> part{};
    while (!answer.ends_with('\n')) {
        const auto got = Read(part.data(), part.size());
        answer.append(reinterpret_cast<const char*>(part.data()), got);
    }
    return nlohmann::json::parse(answer);
}
