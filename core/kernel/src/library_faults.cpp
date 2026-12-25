#include "spark3d/kernel/library_faults.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <eh.h>
#else
// Open CASCADE is built with this everywhere but on Windows. It makes the library's own error handlers jump back
// from a signal and go on with an exception.
#ifndef OCC_CONVERT_SIGNALS
#define OCC_CONVERT_SIGNALS
#endif
#include <Standard_ErrorHandler.hxx>

#include <csignal>
#include <mutex>
#endif

#include <Standard_Failure.hxx>

#include <cstdint>

namespace spark3d::kernel {
namespace {

constexpr const char* kFault = "Open CASCADE used memory that does not exist";
constexpr std::uintptr_t kNearZero = 65536; // No system gives out memory below this address.

/// Whether the access met no memory at all, so that it cannot have changed anything. Linux says 0 for an address that
/// the processor cannot even form, Windows says -1.
bool MetNothing(std::uintptr_t address) {
    return address < kNearZero || address == UINTPTR_MAX;
}

#ifdef _WIN32

class MemoryFault : public Standard_Failure {
public:
    MemoryFault() : Standard_Failure(kFault) {}
};

/// Windows can turn a fault into an exception, on this thread only.
void Translate(unsigned int code, EXCEPTION_POINTERS* fault) {
    const EXCEPTION_RECORD& record = *fault->ExceptionRecord;
    if (code == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters > 1 && MetNothing(record.ExceptionInformation[1])) {
        throw MemoryFault();
    }
    // Returning leaves the fault as it is.
}

class FaultScope {
public:
    FaultScope() : before_(_set_se_translator(&Translate)) {}
    ~FaultScope() { _set_se_translator(before_); }
    FaultScope(const FaultScope&) = delete;
    FaultScope& operator=(const FaultScope&) = delete;

private:
    _se_translator_function before_;
};

#else

std::mutex gMutex;
int gScopes = 0;
struct sigaction gBefore {};
thread_local int tScopes = 0;

/// Signals belong to the whole program, so this passes on all that is not meant.
void OnFault(int number, siginfo_t* info, void* /*context*/) {
    const bool isFault = info != nullptr && info->si_code > 0;
    if (isFault && tScopes > 0 && MetNothing(reinterpret_cast<std::uintptr_t>(info->si_addr)) && Standard_ErrorHandler::IsInTryBlock()) {
        Standard_ErrorHandler::Abort(OSD_SIGSEGV(kFault)); // Does not come back
    }
    sigaction(number, &gBefore, nullptr);
    if (!isFault) {
        raise(number); // Sent by another program. A real fault comes again by itself.
    }
}

class FaultScope {
public:
    FaultScope() {
        const std::lock_guard lock(gMutex);
        if (gScopes++ == 0) {
            struct sigaction action {};
            action.sa_sigaction = &OnFault;
            action.sa_flags = SA_SIGINFO | SA_NODEFER; // The jump out of the handler would leave the signal blocked.
            sigemptyset(&action.sa_mask);
            sigaction(SIGSEGV, &action, &gBefore);
        }
        ++tScopes;
    }
    ~FaultScope() {
        const std::lock_guard lock(gMutex);
        --tScopes;
        if (--gScopes == 0) {
            sigaction(SIGSEGV, &gBefore, nullptr);
        }
    }
    FaultScope(const FaultScope&) = delete;
    FaultScope& operator=(const FaultScope&) = delete;
};

#endif

} // namespace

void GuardLibrary(const std::function<void()>& work) {
    const FaultScope scope;
#ifdef _WIN32
    try {
        work();
    } catch (const MemoryFault&) {
        // Only code built with /EHa sees the exception of a fault, and "throw;" would send on the fault itself.
        throw Standard_Failure(kFault);
    }
#else
    OCC_CATCH_SIGNALS
    work();
#endif
}

} // namespace spark3d::kernel
