#pragma once

#include <cstdio>
#include <iostream>
#include <streambuf>
#include <string>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace spark3d::services::mcp {

/// RAII guard that silences OCCT stdout printers, redirects std::cout onto std::cerr,
/// and optionally duplicates/redirects OS fd 1 -> fd 2 so library C/C++ stdout warnings
/// cannot pollute a stdio JSON-RPC transport.
class StdoutIsolationGuard {
public:
    explicit StdoutIsolationGuard(bool redirectOsFd)
        : redirectOsFd_(redirectOsFd),
          savedCoutBuf_(std::cout.rdbuf(std::cerr.rdbuf())) {
        kernel::KernelAdapter::SilenceStdoutDiagnostics();
        std::fflush(stdout);
        if (redirectOsFd_) {
#ifdef _WIN32
            savedStdoutFd_ = _dup(_fileno(stdout));
            if (savedStdoutFd_ >= 0) {
                _dup2(_fileno(stderr), _fileno(stdout));
            }
#else
            savedStdoutFd_ = dup(STDOUT_FILENO);
            if (savedStdoutFd_ >= 0) {
                dup2(STDERR_FILENO, STDOUT_FILENO);
            }
#endif
        }
    }

    ~StdoutIsolationGuard() {
        std::cout.flush();
        std::fflush(stdout);
        if (redirectOsFd_ && savedStdoutFd_ >= 0) {
#ifdef _WIN32
            _dup2(savedStdoutFd_, _fileno(stdout));
            _close(savedStdoutFd_);
#else
            dup2(savedStdoutFd_, STDOUT_FILENO);
            close(savedStdoutFd_);
#endif
        }
        std::cout.rdbuf(savedCoutBuf_);
    }

    void WriteProtocolLine(const std::string& line) const {
        const std::string framed = line + "\n";
        if (redirectOsFd_) {
            // Without a copy, the output was not redirected and still goes where it should.
#ifdef _WIN32
            const int out = savedStdoutFd_ >= 0 ? savedStdoutFd_ : _fileno(stdout);
#else
            const int out = savedStdoutFd_ >= 0 ? savedStdoutFd_ : STDOUT_FILENO;
#endif
            const char* ptr = framed.data();
            std::size_t remaining = framed.size();
            while (remaining > 0) {
#ifdef _WIN32
                const int written = _write(out, ptr, static_cast<unsigned int>(remaining));
#else
                const ssize_t written = write(out, ptr, remaining);
#endif
                if (written <= 0) {
                    break;
                }
                ptr += written;
                remaining -= static_cast<std::size_t>(written);
            }
        }
    }

    StdoutIsolationGuard(const StdoutIsolationGuard&) = delete;
    StdoutIsolationGuard& operator=(const StdoutIsolationGuard&) = delete;

private:
    bool redirectOsFd_ = false;
    std::streambuf* savedCoutBuf_ = nullptr;
    int savedStdoutFd_ = -1;
};

} // namespace spark3d::services::mcp
