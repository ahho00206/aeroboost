// AeroBoost - Logger.h
// Lightweight, thread-safe diagnostic logger.
//
// Deliverable requirement #3 (Defensive Coding): a clear warning is emitted
// whenever a Win32 API returns FALSE or a handle cannot be acquired. Helpers
// are provided to format the last GetLastError() into a human-readable string.
#pragma once

#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace aeroboost {

enum class LogLevel { Trace, Info, Warn, Error };

class Logger {
public:
    // Routes every record to std::cerr and, if a path was set, to a log file.
    static void Log(LogLevel level, std::string_view message);

    // Opens (and truncates) a dedicated log file in addition to std::cerr.
    // Passing an empty path disables file logging. Returns false on failure.
    static bool SetLogFile(std::wstring_view path);

    static void SetMinLevel(LogLevel level) noexcept;

    // Formats a Win32 error code (default: GetLastError()) as "code (text)".
    [[nodiscard]] static std::string FormatWin32Error(unsigned long code);
    [[nodiscard]] static std::string LastError();

    // Returns a copy of the most recent log lines (newest last). Used by the UI
    // to render a live log panel. Thread-safe.
    [[nodiscard]] static std::vector<std::string> Snapshot();

    // Variadic convenience wrappers built on std::format (C++20).
    template <class... Args>
    static void Info(std::format_string<Args...> fmt, Args&&... args) {
        Log(LogLevel::Info, std::format(fmt, std::forward<Args>(args)...));
    }
    template <class... Args>
    static void Warn(std::format_string<Args...> fmt, Args&&... args) {
        Log(LogLevel::Warn, std::format(fmt, std::forward<Args>(args)...));
    }
    template <class... Args>
    static void Error(std::format_string<Args...> fmt, Args&&... args) {
        Log(LogLevel::Error, std::format(fmt, std::forward<Args>(args)...));
    }
    template <class... Args>
    static void Trace(std::format_string<Args...> fmt, Args&&... args) {
        Log(LogLevel::Trace, std::format(fmt, std::forward<Args>(args)...));
    }
};

// Narrows a wide string (e.g. a process name) to UTF-8 for logging.
[[nodiscard]] std::string ToUtf8(std::wstring_view text);

}  // namespace aeroboost
