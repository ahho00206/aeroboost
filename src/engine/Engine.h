// AeroBoost - Engine.h
// Optimization Engine Core.
//
// This is the clean, thread-safe API surface that the ImGui UI layer talks to.
// The UI never calls a Win32 function directly; it only drives the classes
// declared here (deliverable requirement #2: separation of UI and engine).
//
// Target: C++20, Windows 10/11 x64, requires Administrator privileges.
#pragma once

#include <Windows.h>

#include <atomic>
#include <cstddef>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace aeroboost {

// Signatures of the undocumented ntdll exports we resolve dynamically
// (GetProcAddress) rather than link against. The real return type is NTSTATUS.
using NtProcessControlFn = LONG(NTAPI*)(HANDLE);
// NtSetTimerResolution(DesiredResolution, SetResolution, CurrentResolution),
// where resolutions are expressed in 100-nanosecond units. Lets us request a
// sub-millisecond timer period (e.g. 0.5 ms) that timeBeginPeriod cannot reach.
using NtSetTimerResolutionFn = LONG(NTAPI*)(ULONG, BOOLEAN, PULONG);
using NtQueryTimerResolutionFn = LONG(NTAPI*)(PULONG, PULONG, PULONG);

// A single enumerated process. Names are kept lowercased for whitelist matching.
struct ProcessEntry {
    DWORD pid = 0;
    DWORD ppid = 0;     // parent PID, used to protect a whole process tree
    std::wstring name;  // image name, lowercased, e.g. L"chrome.exe"
};

// User-facing knobs for a Boost session.
struct BoostConfig {
    bool suspendProcesses = true;   // ProcessManager
    bool optimizeMemory = true;     // MemoryOptimizer
    bool kernelLatency = true;      // KernelLatencyOptimizer (timer + power)
    bool tweakNetwork = true;       // disable Nagle on all interfaces
    double timerResolutionMs = 0.5;                // requested timer period; clamped
                                                   // to the finest the system supports
    std::vector<std::wstring> userWhitelist;       // extra names to never touch
    std::vector<DWORD> protectedPids;              // PIDs to protect (e.g. the
                                                   // foreground game); their whole
                                                   // process tree is spared too
};

// ---------------------------------------------------------------------------
// A. ProcessManager
// Temporarily freezes non-essential background processes to reclaim CPU cycles,
// then resumes them on demand. Never touches system-critical processes or
// AeroBoost itself.
// ---------------------------------------------------------------------------
class ProcessManager {
public:
    ProcessManager();
    ~ProcessManager();

    ProcessManager(const ProcessManager&) = delete;
    ProcessManager& operator=(const ProcessManager&) = delete;

    // Suspends every running process not on the system or user whitelist and not
    // in the protected set (those PIDs and all of their descendants are spared —
    // this is how the foreground game and its children stay alive). Returns the
    // number of processes successfully suspended. Thread-safe.
    std::size_t SuspendTargetProcesses(
        const std::vector<std::wstring>& customWhitelist = {},
        const std::vector<DWORD>& protectedRoots = {});

    // Resumes every process this manager previously suspended. Idempotent and
    // safe to call from a crash/cleanup path. Returns the number resumed.
    std::size_t ResumeAllSuspendedProcesses();

    [[nodiscard]] std::size_t SuspendedCount() const;

    // True when the ntdll suspend/resume exports were resolved successfully.
    [[nodiscard]] bool Available() const noexcept {
        return suspendFn_ != nullptr && resumeFn_ != nullptr;
    }

private:
    NtProcessControlFn suspendFn_ = nullptr;
    NtProcessControlFn resumeFn_ = nullptr;
    const DWORD ownPid_;

    mutable std::mutex mutex_;
    std::unordered_set<DWORD> suspended_;  // PIDs frozen by this manager
};

// ---------------------------------------------------------------------------
// B. MemoryOptimizer
// Forces non-whitelisted processes to flush their working set to standby /
// page file, freeing active physical RAM.
// ---------------------------------------------------------------------------
class MemoryOptimizer {
public:
    // Trims the working set of every non-whitelisted, non-protected process.
    // Processes that deny access are skipped silently (logged at trace level).
    // Thread-safe. Returns the number of processes successfully trimmed.
    std::size_t OptimizeMemory(
        const std::vector<std::wstring>& customWhitelist = {},
        const std::vector<DWORD>& protectedRoots = {});

private:
    mutable std::mutex mutex_;
};

// ---------------------------------------------------------------------------
// C. KernelLatencyOptimizer
// Raises the global timer resolution, switches to the high-performance power
// scheme, and disables Nagle's algorithm to stabilize frame times and latency.
// Every change is recorded so it can be reverted exactly when Boost ends.
// ---------------------------------------------------------------------------
class KernelLatencyOptimizer {
public:
    KernelLatencyOptimizer();
    ~KernelLatencyOptimizer();

    KernelLatencyOptimizer(const KernelLatencyOptimizer&) = delete;
    KernelLatencyOptimizer& operator=(const KernelLatencyOptimizer&) = delete;

    // Applies timer/power/(optionally network) tweaks. Returns true if at least
    // the timer resolution was changed. Thread-safe and idempotent.
    bool EnableBoostMode(double timerResolutionMs = 0.5, bool tweakNetwork = true);

    // Reverts every change made by EnableBoostMode. Idempotent. Thread-safe.
    bool DisableBoostMode();

    [[nodiscard]] bool Active() const noexcept { return active_.load(); }

    // Current global timer period in milliseconds (via NtQueryTimerResolution),
    // for display in the UI. Returns 0.0 if it cannot be queried.
    [[nodiscard]] double CurrentTimerResolutionMs() const;

private:
    // Per-interface snapshot used to restore network registry values exactly.
    struct NetworkValueBackup {
        std::wstring interfaceSubkey;  // GUID subkey under ...\Interfaces
        std::wstring valueName;        // TcpAckFrequency / TCPNoDelay
        DWORD previousValue = 0;
        bool existed = false;          // whether the value was present before
    };

    bool ApplyTimerResolution(double ms);
    bool RevertTimerResolution();
    bool ApplyHighPerformancePowerPlan();
    bool RestorePowerPlan();
    bool ApplyNetworkTweaks();
    bool RevertNetworkTweaks();

    NtSetTimerResolutionFn setTimerFn_ = nullptr;
    NtQueryTimerResolutionFn queryTimerFn_ = nullptr;

    std::atomic<bool> active_ = false;
    std::mutex mutex_;

    // Timer revert state. We prefer NtSetTimerResolution (sub-ms); if it is
    // unavailable we fall back to timeBeginPeriod/timeEndPeriod (whole ms).
    bool usedNtTimer_ = false;
    unsigned long appliedTimer100ns_ = 0;  // ULONG period passed to NtSetTimerResolution
    unsigned int appliedTimerMs_ = 0;       // period passed to timeBeginPeriod (fallback)
    GUID savedScheme_{};
    bool savedSchemeValid_ = false;
    std::vector<NetworkValueBackup> networkBackups_;
};

// ---------------------------------------------------------------------------
// Engine facade
// Owns the three modules and orchestrates a coherent Boost session. Its
// destructor unconditionally reverts every change, satisfying the crash-safety
// guard (TC-02): even on abnormal teardown, suspended processes are resumed and
// the timer resolution is restored.
// ---------------------------------------------------------------------------
class Engine {
public:
    Engine() = default;
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // True when the current process token is elevated (member of Administrators).
    [[nodiscard]] static bool IsRunningAsAdministrator();

    // Activates the optimizations selected in config. Returns false if Boost is
    // already active or nothing could be applied. Thread-safe.
    bool EnableBoostMode(const BoostConfig& config = {});

    // Reverts everything applied by EnableBoostMode. Idempotent. Thread-safe.
    bool DisableBoostMode();

    [[nodiscard]] bool BoostActive() const noexcept { return boostActive_.load(); }

    // Direct access to the modules for finer-grained UI control.
    [[nodiscard]] ProcessManager& processes() noexcept { return processManager_; }
    [[nodiscard]] MemoryOptimizer& memory() noexcept { return memoryOptimizer_; }
    [[nodiscard]] KernelLatencyOptimizer& latency() noexcept { return latencyOptimizer_; }

private:
    ProcessManager processManager_;
    MemoryOptimizer memoryOptimizer_;
    KernelLatencyOptimizer latencyOptimizer_;

    std::atomic<bool> boostActive_ = false;
    std::mutex mutex_;
};

}  // namespace aeroboost
