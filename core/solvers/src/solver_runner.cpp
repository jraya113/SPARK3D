#include "spark3d/solvers/solver_runner.hpp"

#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace spark3d::solvers {

namespace {

SolverRunResult RunProcessStreaming(
    const std::string& commandLine,
    const std::filesystem::path& workDir,
    const LogCallback& onLogLine,
    std::atomic<bool>* cancelToken) {
    SolverRunResult res;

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
    const std::wstring wCmd(commandLine.begin(), commandLine.end());
    std::vector<wchar_t> cmdBuf(wCmd.begin(), wCmd.end());
    cmdBuf.push_back(L'\0');

    const std::wstring wDir = workDir.wstring();
    const BOOL ok = CreateProcessW(
        nullptr,
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        wDir.empty() ? nullptr : wDir.c_str(),
        &si,
        &pi);

    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        res.error = "CreateProcessW failed for command: " + commandLine;
        return res;
    }

    std::string pending;
    char buffer[4096];
    DWORD bytesRead = 0;

    while (true) {
        if (cancelToken && cancelToken->load()) {
            TerminateProcess(pi.hProcess, 130);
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
        } else {
            const DWORD waitRes = WaitForSingleObject(pi.hProcess, 25);
            if (waitRes == WAIT_OBJECT_0) {
                // Drain remaining bytes after process exits
                while (ReadFile(readPipe, buffer, sizeof(buffer) - 1, &bytesRead, nullptr) && bytesRead > 0) {
                    buffer[bytesRead] = '\0';
                    res.logText.append(buffer, bytesRead);
                    pending.append(buffer, bytesRead);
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
    (void)commandLine;
    (void)workDir;
    (void)onLogLine;
    (void)cancelToken;
    res.error = "POSIX streaming runner stub (use sh -c fork/exec on Linux)";
#endif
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
    if (!hintDir.empty() && std::filesystem::exists(hintDir)) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(hintDir)) {
            if (entry.is_regular_file() && entry.path().filename() == name) {
                return entry.path();
            }
        }
    }
    // Check repo toolchains/
    const std::filesystem::path repoToolchains = "C:/SPARK3D/toolchains";
    if (std::filesystem::exists(repoToolchains)) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(repoToolchains)) {
            if (entry.is_regular_file() && entry.path().filename() == name) {
                return entry.path();
            }
        }
    }
    return {};
}

SolverRunResult SolverRunner::RunCalculix(const CalculixJob& job) {
    std::filesystem::path exe = job.ccxExecutable;
    if (exe.empty()) {
#ifdef _WIN32
        exe = FindExecutable("ccx.exe", "C:/SPARK3D/toolchains/calculix");
        if (exe.empty()) exe = FindExecutable("ccx_static.exe", "C:/SPARK3D/toolchains/calculix");
        if (exe.empty()) exe = "ccx.exe";
#else
        exe = "ccx";
#endif
    }
    const std::string cmd = "\"" + exe.string() + "\" -i \"" + job.jobName + "\"";
    SolverRunResult res = RunProcessStreaming(cmd, job.workDir, job.onLogLine, job.cancelToken);
    const std::filesystem::path frd = job.workDir / (job.jobName + ".frd");
    if (std::filesystem::exists(frd)) {
        res.outputPath = frd.string();
    }
    if (!res.ok && res.error.empty()) {
        res.error = "CalculiX exited with code " + std::to_string(res.exitCode);
    }
    return res;
}

SolverRunResult SolverRunner::RunOpenFoam(const OpenFoamJob& job) {
    auto binExe = [&](const std::string& name) -> std::string {
        if (!job.openFoamBinDir.empty()) {
            return "\"" + (job.openFoamBinDir / name).string() + "\"";
        }
        return name;
    };

    if (!job.mshFile.empty()) {
        const std::string convCmd = binExe("gmshToFoam") + " \"" + job.mshFile.string() + "\"";
        const auto convRes = RunProcessStreaming(convCmd, job.caseDir, job.onLogLine, job.cancelToken);
        if (!convRes.ok) {
            return convRes;
        }
    }

    const std::string solveCmd = binExe(job.solverName);
    SolverRunResult res = RunProcessStreaming(solveCmd, job.caseDir, job.onLogLine, job.cancelToken);
    res.outputPath = job.caseDir.string();
    return res;
}

} // namespace spark3d::solvers
