#include "spark3d/process/process_runner.hpp"

#include "spark3d/process/program_search.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

extern char** environ; // POSIX asks programs to declare it.
#endif

namespace spark3d::process {

namespace {

using Variables = std::vector<std::pair<std::string, std::string>>;

#ifdef _WIN32
/// The variables of this program with others on top, as CreateProcessW takes them
std::wstring EnvironmentBlock(const Variables& variables) {
    std::vector<std::wstring> entries;
    if (wchar_t* const own = GetEnvironmentStringsW()) {
        for (const wchar_t* at = own; *at != L'\0'; at += entries.back().size() + 1) {
            entries.emplace_back(at);
        }
        FreeEnvironmentStringsW(own);
    }
    for (const auto& [name, value] : variables) {
        const std::wstring start = Utf8ToWide(name) + L"=";
        std::erase_if(entries, [&start](const std::wstring& entry) { return _wcsnicmp(entry.c_str(), start.c_str(), start.size()) == 0; });
        entries.push_back(start + Utf8ToWide(value));
    }
    std::wstring block;
    for (const auto& entry : entries) {
        block += entry;
        block += L'\0';
    }
    block += L'\0';
    return block;
}
#elif !defined(__APPLE__) || !TARGET_OS_IPHONE
/// The variables of this program with others on top, each as "name=value"
std::vector<std::string> EnvironmentEntries(const Variables& variables) {
    std::vector<std::string> entries;
    for (char** at = environ; at != nullptr && *at != nullptr; ++at) {
        entries.emplace_back(*at);
    }
    for (const auto& [name, value] : variables) {
        const std::string start = name + "=";
        std::erase_if(entries, [&start](const std::string& entry) { return entry.starts_with(start); });
        entries.push_back(start + value);
    }
    return entries;
}
#endif

} // namespace

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string QuoteWindowsArgument(std::string_view arg) {
    // Every special character is ASCII, so working on UTF-8 bytes is safe.
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string_view::npos) {
        return std::string(arg);
    }
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (const char c : arg) {
        if (c == '\\') {
            ++backslashes;
            continue;
        }
        // Backslashes are only special in front of a quote, where each one must be doubled.
        out.append(c == '"' ? backslashes * 2 + 1 : backslashes, '\\');
        out.push_back(c);
        backslashes = 0;
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
}

std::string BuildWindowsCommandLine(const std::vector<std::string>& argv) {
    std::string cmd;
    for (const auto& arg : argv) {
        if (!cmd.empty()) {
            cmd.push_back(' ');
        }
        cmd += QuoteWindowsArgument(arg);
    }
    return cmd;
}

#ifdef _WIN32
std::wstring Utf8ToWide(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, out.data(), length);
    return out;
}
#endif

int RunProcess(const std::vector<std::string>& argv, [[maybe_unused]] const RunOptions& options) {
    if (argv.empty()) {
        return -1;
    }
#ifdef _WIN32
    // CreateProcessW may write to the command line, so it needs its own buffer.
    std::wstring cmd = Utf8ToWide(BuildWindowsCommandLine(argv));
    // Windows looks for a bare name in the current folder too, which can hold a planted program.
    std::filesystem::path program(Utf8ToWide(argv.front()));
    if (program.has_parent_path()) {
        program.clear();
    } else {
        program = FindOnPath(program.has_extension() ? program.wstring() : program.wstring() + L".exe");
        if (program.empty()) {
            return -1;
        }
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring environment = options.variables.empty() ? std::wstring() : EnvironmentBlock(options.variables);
    if (!CreateProcessW(program.empty() ? nullptr : program.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, environment.empty() ? nullptr : environment.data(),
                        options.workingDirectory.empty() ? nullptr : options.workingDirectory.c_str(),
                        &si, &pi)) {
        return -1;
    }
    const DWORD limit = options.timeLimit.count() > 0 ? static_cast<DWORD>(options.timeLimit.count()) : INFINITE;
    const bool timedOut = WaitForSingleObject(pi.hProcess, limit) == WAIT_TIMEOUT;
    if (timedOut) {
        // Its files can be deleted only after it has really ended.
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, INFINITE);
    }
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return timedOut ? kTimedOut : static_cast<int>(exitCode);
#elif defined(__APPLE__) && TARGET_OS_IPHONE
    return -1; // iPad apps may not start other programs.
#else
    // Built before fork(), because the child may only call async-signal-safe functions.
    std::vector<char*> cArgs;
    cArgs.reserve(argv.size() + 1);
    for (const auto& a : argv) {
        cArgs.push_back(const_cast<char*>(a.c_str()));
    }
    cArgs.push_back(nullptr);
    const char* workingDirectory = options.workingDirectory.empty() ? nullptr : options.workingDirectory.c_str();
    std::vector<std::string> entries = EnvironmentEntries(options.variables);
    std::vector<char*> cEntries;
    cEntries.reserve(entries.size() + 1);
    for (auto& entry : entries) {
        cEntries.push_back(entry.data());
    }
    cEntries.push_back(nullptr);

    const pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        if (workingDirectory != nullptr && chdir(workingDirectory) != 0) {
            _exit(127);
        }
        environ = cEntries.data();
        execvp(cArgs[0], cArgs.data());
        _exit(127);
    }
    int status = 0;
    const bool limited = options.timeLimit.count() > 0;
    const auto deadline = std::chrono::steady_clock::now() + options.timeLimit;
    bool timedOut = false;
    for (;;) {
        const pid_t ended = waitpid(pid, &status, limited && !timedOut ? WNOHANG : 0);
        if (ended == pid) {
            break;
        }
        if (ended < 0) {
            if (errno != EINTR) {
                return -1;
            }
        } else if (std::chrono::steady_clock::now() >= deadline) {
            kill(pid, SIGKILL);
            timedOut = true;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    if (timedOut) {
        return kTimedOut;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}

} // namespace spark3d::process
