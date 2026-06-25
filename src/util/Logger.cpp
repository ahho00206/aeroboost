// AeroBoost - Logger.cpp
#include "Logger.h"

#include <Windows.h>

#include <chrono>
#include <deque>
#include <fstream>
#include <iostream>
#include <mutex>

namespace aeroboost {
namespace {

std::mutex g_mutex;
std::ofstream g_file;  // UTF-8 narrow; log lines are already UTF-8.
LogLevel g_minLevel = LogLevel::Info;

constexpr std::size_t kRingCapacity = 256;
std::deque<std::string> g_ring;  // most recent lines, for the UI log panel

constexpr std::string_view LevelTag(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
    }
    return "?????";
}

std::string Timestamp() {
    // UTC time-of-day; avoids a runtime time-zone database dependency.
    const auto now = std::chrono::floor<std::chrono::seconds>(
        std::chrono::system_clock::now());
    return std::format("{:%H:%M:%S}", now);
}

}  // namespace

void Logger::SetMinLevel(LogLevel level) noexcept { g_minLevel = level; }

void Logger::Log(LogLevel level, std::string_view message) {
    if (static_cast<int>(level) < static_cast<int>(g_minLevel)) {
        return;
    }
    std::scoped_lock lock(g_mutex);
    const std::string line =
        std::format("[{}] [{}] {}", Timestamp(), LevelTag(level), message);

    // Warnings and errors go to std::cerr; informational output to std::clog.
    auto& sink = (level >= LogLevel::Warn) ? std::cerr : std::clog;
    sink << line << '\n';

    if (g_file.is_open()) {
        g_file << line << '\n';
        g_file.flush();
    }

    g_ring.push_back(line);
    if (g_ring.size() > kRingCapacity) {
        g_ring.pop_front();
    }
}

std::vector<std::string> Logger::Snapshot() {
    std::scoped_lock lock(g_mutex);
    return {g_ring.begin(), g_ring.end()};
}

bool Logger::SetLogFile(std::wstring_view path) {
    std::scoped_lock lock(g_mutex);
    if (g_file.is_open()) {
        g_file.close();
    }
    if (path.empty()) {
        return true;
    }
    g_file.open(std::wstring(path).c_str(), std::ios::out | std::ios::trunc);
    return g_file.is_open();
}

std::string Logger::FormatWin32Error(unsigned long code) {
    LPWSTR buffer = nullptr;
    const DWORD len = ::FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);

    std::string text;
    if (len != 0 && buffer != nullptr) {
        std::wstring_view view(buffer, len);
        while (!view.empty() && (view.back() == L'\r' || view.back() == L'\n')) {
            view.remove_suffix(1);
        }
        text = ToUtf8(view);
    } else {
        text = "unknown error";
    }
    if (buffer != nullptr) {
        ::LocalFree(buffer);
    }
    return std::format("{} ({})", code, text);
}

std::string Logger::LastError() { return FormatWin32Error(::GetLastError()); }

std::string ToUtf8(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = ::WideCharToMultiByte(
        CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
        nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                          out.data(), size, nullptr, nullptr);
    return out;
}

}  // namespace aeroboost
