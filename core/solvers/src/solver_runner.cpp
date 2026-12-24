#include "spark3d/solvers/solver_runner.hpp"

#include "spark3d/process/process_runner.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cwchar>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace spark3d::solvers {

namespace {

void FlushPendingLines(std::string& pending, const LogCallback& onLogLine) {
    std::size_t nl = 0;
    while ((nl = pending.find('\n')) != std::string::npos) {
        std::string line = pending.substr(0, nl);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (onLogLine) {
            onLogLine(line);
        }
        pending.erase(0, nl + 1);
    }
}

/// The environment of this program with some variables added or replaced, for a new process.
#ifdef _WIN32
std::wstring EnvironmentWith(const std::map<std::string, std::string>& extra) {
    std::map<std::wstring, std::wstring> all; // The keys are in capitals, because Windows ignores case.
    const auto key = [](std::wstring name) {
        CharUpperW(name.data());
        return name;
    };
    if (wchar_t* const block = GetEnvironmentStringsW()) {
        for (const wchar_t* entry = block; *entry != L'\0'; entry += std::wcslen(entry) + 1) {
            const std::wstring text(entry);
            all[key(text.substr(0, text.find(L'=', 1)))] = text; // Some names start with "=".
        }
        FreeEnvironmentStringsW(block);
    }
    for (const auto& [name, value] : extra) {
        const std::wstring wide = process::Utf8ToWide(name);
        all[key(wide)] = wide + L"=" + process::Utf8ToWide(value);
    }
    std::wstring out;
    for (const auto& [name, text] : all) {
        out += text;
        out.push_back(L'\0');
    }
    out.push_back(L'\0');
    return out;
}
#else
std::vector<std::string> EnvironmentWith(const std::map<std::string, std::string>& extra) {
    std::vector<std::string> out;
    for (char** entry = environ; entry != nullptr && *entry != nullptr; ++entry) {
        const std::string text(*entry);
        if (!extra.contains(text.substr(0, text.find('=')))) {
            out.push_back(text);
        }
    }
    for (const auto& [name, value] : extra) {
        out.push_back(name + "=" + value);
    }
    return out;
}
#endif

/// `argv[0]` must be a whole path when there are `variables`.
SolverRunResult RunProcessStreaming(
    const std::vector<std::string>& argv,
    const std::filesystem::path& workDir,
    const LogCallback& onLogLine,
    std::atomic<bool>* cancelToken,
    const std::map<std::string, std::string>& variables = {}) {
    SolverRunResult res;
    if (argv.empty()) {
        res.error = "RunProcessStreaming: empty command";
        return res;
    }

#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        res.error = "CreatePipe failed";
        return res;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    // CreateProcessW may write to the command line, so it needs its own buffer.
    std::wstring cmd = process::Utf8ToWide(process::BuildWindowsCommandLine(argv));

    const std::wstring wDir = workDir.wstring();
    std::wstring environment = EnvironmentWith(variables);
    const BOOL ok = CreateProcessW(
        nullptr,
        cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        environment.data(),
        wDir.empty() ? nullptr : wDir.c_str(),
        &si,
        &pi);

    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        res.error = "CreateProcessW failed for executable: " + argv.front();
        return res;
    }

    std::string pending;
    char buffer[4096];
    DWORD bytesRead = 0;

    while (true) {
        if (cancelToken && cancelToken->load()) {
            TerminateProcess(pi.hProcess, 130);
            WaitForSingleObject(pi.hProcess, 5000); // Until then it can keep files open.
            res.cancelled = true;
            res.error = "Solver run cancelled by user";
            break;
        }
        DWORD avail = 0;
        if (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            if (ReadFile(readPipe, buffer, sizeof(buffer) - 1, &bytesRead, nullptr) && bytesRead > 0) {
                buffer[bytesRead] = '\0';
                res.logText.append(buffer, bytesRead);
                pending.append(buffer, bytesRead);
                FlushPendingLines(pending, onLogLine);
            }
        } else {
            const DWORD waitRes = WaitForSingleObject(pi.hProcess, 25);
            if (waitRes == WAIT_OBJECT_0) {
                while (ReadFile(readPipe, buffer, sizeof(buffer) - 1, &bytesRead, nullptr) && bytesRead > 0) {
                    buffer[bytesRead] = '\0';
                    res.logText.append(buffer, bytesRead);
                    pending.append(buffer, bytesRead);
                    FlushPendingLines(pending, onLogLine);
                }
                break;
            }
        }
    }

    if (!pending.empty() && onLogLine) {
        onLogLine(pending);
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    res.exitCode = static_cast<int>(exitCode);
    res.ok = !res.cancelled && (res.exitCode == 0);

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(readPipe);
#else
    int pipeFds[2] = {-1, -1};
    if (pipe(pipeFds) != 0) {
        res.error = "pipe() failed";
        return res;
    }

    // Built before fork(), because the child may only call async-signal-safe functions.
    std::vector<char*> cArgs;
    for (const auto& a : argv) {
        cArgs.push_back(const_cast<char*>(a.c_str()));
    }
    cArgs.push_back(nullptr);
    std::vector<std::string> environment = EnvironmentWith(variables);
    std::vector<char*> cEnvironment;
    for (auto& entry : environment) {
        cEnvironment.push_back(entry.data());
    }
    cEnvironment.push_back(nullptr);

    const pid_t pid = fork();
    if (pid < 0) {
        close(pipeFds[0]);
        close(pipeFds[1]);
        res.error = "fork() failed";
        return res;
    }

    if (pid == 0) {
        setpgid(0, 0); // A start script and the solver that it runs are ended together.
        close(pipeFds[0]);
        dup2(pipeFds[1], STDOUT_FILENO);
        dup2(pipeFds[1], STDERR_FILENO);
        close(pipeFds[1]);

        if (!workDir.empty()) {
            if (chdir(workDir.c_str()) != 0) {
                _exit(126);
            }
        }

        execve(cArgs[0], cArgs.data(), cEnvironment.data());
        _exit(127);
    }

    setpgid(pid, pid); // Here too, because either of the two can come first.
    close(pipeFds[1]);
    const int flags = fcntl(pipeFds[0], F_GETFL, 0);
    if (flags >= 0) {
        fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK);
    }

    std::string pending;
    char buffer[4096];
    int waitStatus = 0;
    bool childExited = false;
    constexpr auto kTimeToEnd = std::chrono::seconds(3);
    std::chrono::steady_clock::time_point cancelledAt;

    while (true) {
        if (cancelToken && cancelToken->load() && !res.cancelled) {
            kill(-pid, SIGTERM);
            cancelledAt = std::chrono::steady_clock::now();
            res.cancelled = true;
            res.error = "Solver run cancelled by user";
        } else if (res.cancelled && std::chrono::steady_clock::now() - cancelledAt > kTimeToEnd) {
            kill(-pid, SIGKILL);
        }

        pollfd pfd{};
        pfd.fd = pipeFds[0];
        pfd.events = POLLIN;
        const int pr = poll(&pfd, 1, 25);
        if (pr > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
            while (true) {
                const ssize_t n = read(pipeFds[0], buffer, sizeof(buffer));
                if (n > 0) {
                    res.logText.append(buffer, static_cast<std::size_t>(n));
                    pending.append(buffer, static_cast<std::size_t>(n));
                    FlushPendingLines(pending, onLogLine);
                } else {
                    break;
                }
            }
        }

        if (!childExited) {
            const pid_t w = waitpid(pid, &waitStatus, WNOHANG);
            if (w == pid) {
                childExited = true;
                if (res.cancelled) {
                    kill(-pid, SIGKILL); // Programs that it started and that go on
                }
            }
        }

        if (childExited) {
            while (true) {
                const ssize_t n = read(pipeFds[0], buffer, sizeof(buffer));
                if (n > 0) {
                    res.logText.append(buffer, static_cast<std::size_t>(n));
                    pending.append(buffer, static_cast<std::size_t>(n));
                    FlushPendingLines(pending, onLogLine);
                } else {
                    break;
                }
            }
            break;
        }
    }

    close(pipeFds[0]);
    if (!pending.empty() && onLogLine) {
        onLogLine(pending);
    }

    if (WIFEXITED(waitStatus)) {
        res.exitCode = WEXITSTATUS(waitStatus);
    } else if (WIFSIGNALED(waitStatus)) {
        res.exitCode = 128 + WTERMSIG(waitStatus);
    } else {
        res.exitCode = 1;
    }
    res.ok = !res.cancelled && (res.exitCode == 0);
#endif
    return res;
}

std::filesystem::path SearchDirForExe(
    const std::filesystem::path& dir,
    const std::string& name) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::exists(dir, ec)) {
        return {};
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) {
            break;
        }
        if (entry.is_regular_file(ec) && entry.path().filename() == name) {
            return entry.path();
        }
    }
    return {};
}

std::filesystem::path SearchPathEnv(const std::string& name) {
#ifdef _WIN32
    char* pathBuf = nullptr;
    std::size_t pathLen = 0;
    if (_dupenv_s(&pathBuf, &pathLen, "PATH") != 0 || !pathBuf) {
        return {};
    }
    const std::string pathVal(pathBuf);
    std::free(pathBuf);
    constexpr char kSep = ';';
#else
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv) {
        return {};
    }
    const std::string pathVal(pathEnv);
    constexpr char kSep = ':';
#endif
    std::size_t start = 0;
    std::error_code ec;
    while (start <= pathVal.size()) {
        const std::size_t end = pathVal.find(kSep, start);
        const std::string item = (end == std::string::npos)
                                     ? pathVal.substr(start)
                                     : pathVal.substr(start, end - start);
        // A relative entry such as "." would search the current folder.
        if (std::filesystem::path(item).is_absolute()) {
            const std::filesystem::path candidate = std::filesystem::path(item) / name;
            if (std::filesystem::is_regular_file(candidate, ec)) {
                return candidate;
            }
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return {};
}

std::filesystem::path ApplicationDir() {
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
        return {};
    }
    buffer.resize(length);
    return std::filesystem::path(buffer).parent_path();
#else
    std::error_code ec;
    return std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
}

/// SPARK3D_TOOLCHAINS_DIR, or toolchains/ next to the application. The current folder is not
/// searched: it can be a downloaded project that holds a planted solver.
std::filesystem::path DiscoverToolchainsRoot() {
#ifdef _WIN32
    char* envBuf = nullptr;
    std::size_t envLen = 0;
    if (_dupenv_s(&envBuf, &envLen, "SPARK3D_TOOLCHAINS_DIR") == 0 && envBuf) {
        std::filesystem::path p(envBuf);
        std::free(envBuf);
        if (std::filesystem::exists(p)) {
            return p;
        }
    }
#else
    if (const char* env = std::getenv("SPARK3D_TOOLCHAINS_DIR")) {
        std::filesystem::path p(env);
        if (std::filesystem::exists(p)) {
            return p;
        }
    }
#endif
    std::error_code ec;
    const auto candidate = ApplicationDir() / "toolchains";
    return std::filesystem::is_directory(candidate, ec) ? candidate : std::filesystem::path{};
}

#ifdef _WIN32
/// Looks where the installer of OpenFOAM puts it unless the user chooses another folder. The
/// folder of the programs is named, because a search through 30,000 files would take long.
std::filesystem::path FindInstalledOpenFoam(const std::string& program) {
    std::error_code ec;
    const auto foldersIn = [&ec](const std::filesystem::path& parent) {
        std::vector<std::filesystem::path> found;
        for (std::filesystem::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_directory(ec)) {
                found.push_back(it->path());
            }
        }
        std::sort(found.rbegin(), found.rend()); // The newest version first
        return found;
    };
    for (const wchar_t* variable : {L"APPDATA", L"ProgramData", L"ProgramFiles"}) {
        std::wstring base(32768, L'\0');
        const DWORD length = GetEnvironmentVariableW(variable, base.data(), static_cast<DWORD>(base.size()));
        if (length == 0 || length >= base.size()) {
            continue;
        }
        base.resize(length);
        for (const auto& version : foldersIn(std::filesystem::path(base) / "ESI-OpenCFD" / "OpenFOAM")) {
            for (const auto& root : foldersIn(version / "msys64" / "home" / "ofuser" / "OpenFOAM")) {
                for (const auto& platform : foldersIn(root / "platforms")) {
                    if (auto candidate = platform / "bin" / program; std::filesystem::is_regular_file(candidate, ec)) {
                        return candidate;
                    }
                }
            }
        }
    }
    return {};
}
#endif

/// Resolves a solver program by name, or returns an empty path. The bare name is never passed
/// on, because Windows would also look for it in the current folder.
std::filesystem::path FindSolver(const std::string& name) {
#ifdef _WIN32
    return SolverRunner::FindExecutable(name + ".exe");
#else
    return SolverRunner::FindExecutable(name);
#endif
}

/// OpenFOAM finds its settings and libraries through these. Its own start scripts set them for a
/// shell, and the one for Windows names the wrong folder.
std::map<std::string, std::string> OpenFoamVariables(const std::filesystem::path& program) {
    std::map<std::string, std::string> variables;
    std::error_code ec;
    const auto isRoot = [&ec](const std::filesystem::path& p) { return std::filesystem::exists(p / "etc" / "controlDict", ec); };
    const auto platform = program.parent_path().parent_path(); // Holds bin and lib
    auto root = platform.parent_path().parent_path();
    if (isRoot(root)) {
#ifndef _WIN32
        const char* before = std::getenv("LD_LIBRARY_PATH");
        const auto lib = platform / "lib";
        variables["LD_LIBRARY_PATH"] = lib.string() + ":" + (lib / "sys-openmpi").string() + ":" + (lib / "dummy").string() +
                                       (before ? ":" + std::string(before) : std::string());
#endif
    } else if (root = platform / "share" / "openfoam"; !isRoot(root)) { // As Debian and Ubuntu install it
        return variables;
    }
    variables["WM_PROJECT_DIR"] = process::PathToUtf8(root);
    variables["WM_PROJECT"] = "OpenFOAM";
    const std::string name = root.filename().string(); // Such as OpenFOAM-v2512
    if (const auto dash = name.rfind('-'); dash != std::string::npos) {
        variables["WM_PROJECT_VERSION"] = name.substr(dash + 1);
    }
    return variables;
}

SolverRunResult SolverNotFound(const std::string& name) {
    SolverRunResult res;
    res.error = name + " was not found next to the application, in SPARK3D_TOOLCHAINS_DIR, or on PATH";
    return res;
}

} // namespace

bool SolverRunner::WriteCantileverDeck(
    const std::filesystem::path& meshInpPath,
    const std::filesystem::path& deckInpPath,
    double youngModulusMPa,
    double poissonRatio,
    double totalTipLoadN) {
    std::ifstream in(meshInpPath);
    if (!in) {
        return false;
    }
    std::ostringstream meshBuf;
    meshBuf << in.rdbuf();
    const std::string meshText = meshBuf.str();

    // Count nodes in *NSET, NSET=LOAD to split totalTipLoadN evenly across tip nodes.
    int loadNodeCount = 0;
    const auto loadPos = meshText.find("*NSET, NSET=LOAD");
    if (loadPos != std::string::npos) {
        const auto afterHeader = meshText.find('\n', loadPos);
        if (afterHeader != std::string::npos) {
            std::istringstream iss(meshText.substr(afterHeader + 1));
            std::string tok;
            while (iss >> tok) {
                if (tok[0] == '*') break;
                ++loadNodeCount;
            }
        }
    }
    if (loadNodeCount <= 0) {
        loadNodeCount = 1;
    }
    const double perNodeLoad = totalTipLoadN / loadNodeCount;

    if (!deckInpPath.parent_path().empty()) {
        std::filesystem::create_directories(deckInpPath.parent_path());
    }
    std::ofstream out(deckInpPath);
    if (!out) {
        return false;
    }
    out << meshText << '\n';
    out << "*MATERIAL, NAME=STEEL\n"
        << "*ELASTIC\n"
        << youngModulusMPa << ", " << poissonRatio << "\n"
        << "*SOLID SECTION, ELSET=SOLID, MATERIAL=STEEL\n"
        << "*BOUNDARY\n"
        << "FIXED, 1, 3, 0.0\n"
        << "*STEP\n"
        << "*STATIC\n"
        << "*CLOAD\n"
        << "LOAD, 3, " << perNodeLoad << "\n"
        << "*NODE FILE\n"
        << "U\n"
        << "*EL FILE\n"
        << "S\n"
        << "*END STEP\n";
    return static_cast<bool>(out);
}

std::filesystem::path SolverRunner::FindExecutable(
    const std::string& name,
    const std::filesystem::path& hintDir) {
    if (auto found = SearchDirForExe(hintDir, name); !found.empty()) {
        return found;
    }
    if (const auto toolchainsRoot = DiscoverToolchainsRoot(); !toolchainsRoot.empty()) {
        if (auto found = SearchDirForExe(toolchainsRoot, name); !found.empty()) {
            return found;
        }
    }
    auto found = SearchPathEnv(name);
#ifdef _WIN32
    if (found.empty()) {
        found = FindInstalledOpenFoam(name);
    }
#endif
    return found;
}

SolverRunResult SolverRunner::RunCalculix(const CalculixJob& job) {
    std::filesystem::path exe = job.ccxExecutable;
    if (exe.empty()) {
        exe = FindSolver("ccx");
#ifdef _WIN32
        if (exe.empty()) exe = FindSolver("ccx_static");
#endif
        if (exe.empty()) {
            return SolverNotFound("CalculiX (ccx)");
        }
    }
    const std::vector<std::string> argv{process::PathToUtf8(exe), "-i", job.jobName};
    const std::string threads = std::to_string(job.threads > 0 ? job.threads : std::max(1U, std::thread::hardware_concurrency()));
    // The equations are solved on one core: with several, CalculiX 2.21, which Ubuntu has, now and then
    // ends as usual with wrong results. The rest of its work still uses all threads.
    SolverRunResult res = RunProcessStreaming(argv, job.workDir, job.onLogLine, job.cancelToken,
                                              {{"OMP_NUM_THREADS", threads}, {"CCX_NPROC_EQUATION_SOLVER", "1"}});
    const std::filesystem::path frd = job.workDir / (job.jobName + ".frd");
    if (std::filesystem::exists(frd)) {
        res.outputPath = frd;
    }
    if (!res.ok && res.error.empty()) {
        res.error = "CalculiX exited with code " + std::to_string(res.exitCode);
    }
    return res;
}

SolverRunResult SolverRunner::RunOpenFoam(const OpenFoamJob& job) {
    const auto find = [&job](const std::string& name) -> std::filesystem::path {
        if (job.openFoamBinDir.empty()) {
            return FindSolver(name);
        }
#ifdef _WIN32
        return job.openFoamBinDir / (name + ".exe");
#else
        return job.openFoamBinDir / name;
#endif
    };
    const auto run = [&job](const std::filesystem::path& program, std::vector<std::string> arguments) {
        arguments.insert(arguments.begin(), process::PathToUtf8(program));
        auto res = RunProcessStreaming(arguments, job.caseDir, job.onLogLine, job.cancelToken, OpenFoamVariables(program));
        if (!res.ok && !res.cancelled && res.error.empty()) {
            // Windows ends a program with this code when a library that it needs is missing.
            constexpr unsigned kLibraryMissing = 0xC0000135U;
            res.error = static_cast<unsigned>(res.exitCode) == kLibraryMissing
                            ? "OpenFOAM cannot start, because Microsoft MPI is missing. Install it from Microsoft's download page"
                            : "OpenFOAM exited with code " + std::to_string(res.exitCode);
        }
        return res;
    };

    if (!job.mshFile.empty()) {
        const auto converter = find("gmshToFoam");
        if (converter.empty()) {
            return SolverNotFound("gmshToFoam");
        }
        if (auto converted = run(converter, {process::PathToUtf8(job.mshFile)}); !converted.ok) {
            return converted;
        }
    }
    const auto solver = find(job.solverName);
    if (solver.empty()) {
        return SolverNotFound(job.solverName);
    }
    SolverRunResult res = run(solver, {});
    res.outputPath = job.caseDir;
    return res;
}

} // namespace spark3d::solvers
