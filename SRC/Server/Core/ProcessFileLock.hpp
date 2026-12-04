#pragma once
#include <filesystem>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace auriga {
// Every process must lock the same stable file, never the atomically replaced data file.
class ProcessFileLock {
public:
    explicit ProcessFileLock(const std::filesystem::path& path) {
#ifdef _WIN32
        handle_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        OVERLAPPED operation{};
        if (handle_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open shared guild storage lock");
        if (!LockFileEx(handle_, LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &operation)) {
            CloseHandle(handle_); handle_ = INVALID_HANDLE_VALUE;
            throw std::runtime_error("Cannot lock shared guild storage");
        }
#else
        descriptor_ = open(path.c_str(), O_CREAT | O_RDWR, 0600);
        if (descriptor_ < 0) throw std::runtime_error("Cannot open shared guild storage lock");
        int result;
        do { result = flock(descriptor_, LOCK_EX); } while (result < 0 && errno == EINTR);
        if (result < 0) { close(descriptor_); descriptor_ = -1; throw std::runtime_error("Cannot lock shared guild storage"); }
#endif
    }
    ~ProcessFileLock() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) { OVERLAPPED operation{}; UnlockFileEx(handle_, 0, 1, 0, &operation); CloseHandle(handle_); }
#else
        if (descriptor_ >= 0) { flock(descriptor_, LOCK_UN); close(descriptor_); }
#endif
    }
    ProcessFileLock(const ProcessFileLock&) = delete;
    ProcessFileLock& operator=(const ProcessFileLock&) = delete;
private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int descriptor_ = -1;
#endif
};
}
