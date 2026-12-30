#include "spark3d/package/safe_file.hpp"

#include "spark3d/package/package.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <random>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace spark3d::package {

namespace {

namespace fs = std::filesystem;

constexpr std::size_t kStep = std::size_t{1} << 26;

#ifdef _WIN32

std::string LastProblem() {
    return std::system_category().message(static_cast<int>(GetLastError()));
}

/// Windows takes a path of 260 characters or more only in this form. The unfinished file has a longer name than the file
/// itself, so it can need it when the file does not.
fs::path Reachable(const fs::path& path) {
    std::error_code failed;
    const std::wstring whole = fs::absolute(path, failed).make_preferred().native();
    if (failed || whole.size() < MAX_PATH || whole.starts_with(LR"(\\?\)") || whole.starts_with(LR"(\\.\)")) {
        return path;
    }
    return whole.starts_with(LR"(\\)") ? LR"(\\?\UNC)" + whole.substr(1) : LR"(\\?\)" + whole;
}

/// Other parts of the program could not open such a file, so it gets no other form here.
bool IsTooLong(const fs::path& path) {
    std::error_code failed;
    return fs::absolute(path, failed).native().size() >= MAX_PATH && !failed;
}

/// A new file that is open for writing
class NewFile {
public:
    explicit NewFile(const fs::path& path)
        : handle_(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)) {}
    NewFile(const NewFile&) = delete;
    NewFile& operator=(const NewFile&) = delete;
    ~NewFile() { static_cast<void>(Close()); }

    [[nodiscard]] bool IsOpen() const { return handle_ != INVALID_HANDLE_VALUE; }
    [[nodiscard]] bool Write(std::string_view bytes) {
        while (!bytes.empty()) {
            DWORD written = 0;
            const auto count = static_cast<DWORD>(std::min(bytes.size(), kStep));
            if (!WriteFile(handle_, bytes.data(), count, &written, nullptr) || written == 0) {
                return false;
            }
            bytes.remove_prefix(written);
        }
        return true;
    }
    [[nodiscard]] bool PutOnDisk() { return FlushFileBuffers(handle_) != 0; }
    [[nodiscard]] bool Close() {
        const HANDLE handle = std::exchange(handle_, INVALID_HANDLE_VALUE);
        return handle == INVALID_HANDLE_VALUE || CloseHandle(handle) != 0;
    }

private:
    HANDLE handle_;
};

/// Whether another program probably has the file open, as virus scanners and the search do with new files for a moment.
/// Waiting does not help with a folder or a file that is write-protected.
bool IsInUse(DWORD problem, const fs::path& to) {
    if (problem != ERROR_ACCESS_DENIED && problem != ERROR_SHARING_VIOLATION) {
        return false;
    }
    const DWORD there = GetFileAttributesW(to.c_str());
    return there == INVALID_FILE_ATTRIBUTES || (there & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)) == 0;
}

/// Tries for about a second.
bool Replace(const fs::path& from, const fs::path& to) {
    constexpr int kTries = 20;
    constexpr DWORD kPause = 50; // Milliseconds
    for (int i = 1;; ++i) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
            return true;
        }
        const DWORD problem = GetLastError();
        if (i == kTries || !IsInUse(problem, to)) {
            SetLastError(problem); // For the message
            return false;
        }
        Sleep(kPause);
    }
}

/// Right after Replace. The problem stays the last one, for the message.
bool IsInUse(const fs::path& file) {
    const DWORD problem = GetLastError();
    const bool isInUse = IsInUse(problem, file);
    SetLastError(problem);
    return isInUse;
}

unsigned long ProcessNumber() {
    return GetCurrentProcessId();
}

#else

fs::path Reachable(const fs::path& path) { return path; }

bool IsTooLong(const fs::path& /*path*/) { return false; } // The system says so itself.

std::string LastProblem() {
    return std::generic_category().message(errno);
}

/// Some file systems, such as those of network drives and of Android's shared folders, cannot do it and say so.
bool PutOnDisk(int file) {
    return ::fsync(file) == 0 || errno == EINVAL || errno == ENOTSUP || errno == ENOSYS;
}

/// A new file that is open for writing
class NewFile {
public:
    explicit NewFile(const fs::path& path) : file_(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666)) {}
    NewFile(const NewFile&) = delete;
    NewFile& operator=(const NewFile&) = delete;
    ~NewFile() { static_cast<void>(Close()); }

    [[nodiscard]] bool IsOpen() const { return file_ >= 0; }
    [[nodiscard]] bool Write(std::string_view bytes) {
        while (!bytes.empty()) {
            const auto written = ::write(file_, bytes.data(), std::min(bytes.size(), kStep));
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written <= 0) {
                return false;
            }
            bytes.remove_prefix(static_cast<std::size_t>(written));
        }
        return true;
    }
    [[nodiscard]] bool PutOnDisk() { return package::PutOnDisk(file_); }
    [[nodiscard]] bool Close() {
        const int file = std::exchange(file_, -1);
        return file < 0 || ::close(file) == 0;
    }

private:
    int file_;
};

bool Replace(const fs::path& from, const fs::path& to) {
    if (::rename(from.c_str(), to.c_str()) != 0) {
        return false;
    }
    // The new name is on the disk only once the folder is. When that fails, the file is in place all the same.
    const fs::path folder = to.has_parent_path() ? to.parent_path() : fs::path(".");
    const int opened = ::open(folder.c_str(), O_RDONLY | O_CLOEXEC);
    if (opened >= 0) {
        static_cast<void>(PutOnDisk(opened));
        ::close(opened);
    }
    return true;
}

bool IsInUse(const fs::path& /*file*/) { return false; } // Other systems replace a file that is open.

long ProcessNumber() {
    return static_cast<long>(::getpid());
}

#endif

/// A name in the same folder that no other file has
fs::path UnfinishedName(const fs::path& file) {
    constexpr std::size_t kLongestName = 200; // Leaves room below the 255 that most disks allow.
    std::random_device random;
    std::uint32_t number = random();
    std::string digits;
    for (int i = 0; i < 8; ++i) {
        digits += "0123456789abcdef"[number & 0xfU];
        number >>= 4U;
    }
    fs::path name = file.filename().native().size() > kLongestName ? fs::path("spark3d") : file.filename();
    name += std::string(kUnfinishedMark) + std::to_string(ProcessNumber()) + "." + digits;
    return Reachable(file.parent_path() / name);
}

/// Deletes the unfinished file unless it got its name.
struct Unfinished {
    fs::path path;
    ~Unfinished() {
        std::error_code ignored;
        fs::remove(path, ignored);
    }
};

/// The file gets a second name when the disk can do that, and is copied otherwise. So it never leaves its place.
void KeepBackup(const fs::path& file) {
    if (!Reader::OpenFile(file)) {
        return;
    }
    fs::path backup = file;
    backup += ".bak";
    const Unfinished next{UnfinishedName(backup)};
    std::error_code failed;
    fs::create_hard_link(file, next.path, failed);
    if (failed) {
        fs::copy_file(file, next.path, failed);
    }
    if (!failed) {
        static_cast<void>(Replace(next.path, backup)); // Saving matters more than the backup.
    }
}

} // namespace

std::string WriteSafely(const fs::path& file, std::string_view bytes, Backup backup) {
    const Unfinished unfinished{UnfinishedName(file)};
    {
        NewFile out(unfinished.path);
        if (!out.IsOpen()) {
            return "Cannot write to this folder: " + LastProblem();
        }
        if (!out.Write(bytes) || !out.PutOnDisk()) {
            return "Cannot write the file: " + LastProblem();
        }
        if (!out.Close()) {
            return "Cannot finish the file: " + LastProblem();
        }
    }
    if (backup == Backup::Keep) {
        KeepBackup(file);
    }
    if (Replace(unfinished.path, file)) {
        return {};
    }
    const bool isInUse = IsInUse(file);
    const std::string problem = LastProblem();
    if (isInUse) {
        return "Another program is probably using the file. Close it there and save again. The system says: " + problem;
    }
    return IsTooLong(file) ? "The name of the file is too long together with its folders. Choose a shorter name, or a folder with a shorter path"
                           : "Cannot replace the file: " + problem;
}

} // namespace spark3d::package
