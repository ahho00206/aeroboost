// AeroBoost - WinHandle.h
// RAII wrapper for Win32 HANDLE objects.
//
// Deliverable requirement #1 (Enforce RAII): every HANDLE acquired from the
// Win32 API is owned by one of these wrappers so it is released via CloseHandle
// in a destructor, even on early return or exception.
#pragma once

#include <Windows.h>

#include <utility>

namespace aeroboost {

// A move-only owner of a Win32 HANDLE.
//
// Treats both nullptr and INVALID_HANDLE_VALUE as "empty", because the Win32
// API is inconsistent about its failure sentinel: OpenProcess returns nullptr
// on failure while CreateToolhelp32Snapshot returns INVALID_HANDLE_VALUE.
class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE handle) noexcept : handle_(handle) {}

    ~UniqueHandle() { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)) {}

    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset(std::exchange(other.handle_, nullptr));
        }
        return *this;
    }

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }

    [[nodiscard]] bool valid() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

    explicit operator bool() const noexcept { return valid(); }

    // Closes the currently owned handle (if any) and takes ownership of next.
    void reset(HANDLE next = nullptr) noexcept {
        if (valid()) {
            ::CloseHandle(handle_);
        }
        handle_ = next;
    }

    // Relinquishes ownership without closing.
    [[nodiscard]] HANDLE release() noexcept {
        return std::exchange(handle_, nullptr);
    }

private:
    HANDLE handle_ = nullptr;
};

}  // namespace aeroboost
