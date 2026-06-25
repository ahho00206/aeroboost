// AeroBoost - Engine.cpp
// Implementation of the Optimization Engine Core.
#include "Engine.h"

#include <Windows.h>
// <Windows.h> must precede the headers below.
#include <TlHelp32.h>
#include <powrprof.h>
#include <psapi.h>
#include <timeapi.h>

#include <algorithm>
#include <array>
#include <cwctype>

#include "../util/Logger.h"
#include "../util/WinHandle.h"

// Link the system import libraries this engine depends on. Mirrored in
// CMakeLists.txt for non-MSVC generators, harmless to duplicate here.
#pragma comment(lib, "Advapi32.lib")  // registry + token APIs
#pragma comment(lib, "Winmm.lib")     // timeBeginPeriod / timeEndPeriod
#pragma comment(lib, "PowrProf.lib")  // PowerGet/SetActiveScheme
#pragma comment(lib, "Psapi.lib")     // EmptyWorkingSet

namespace aeroboost {
namespace {

// "High performance" power scheme. Numerically equal to GUID_MIN_POWER_SAVINGS;
// defined locally so we don't depend on INITGUID linkage.
constexpr GUID kHighPerformanceScheme = {
    0x8c5e7fda,
    0xe8bf,
    0x4a96,
    {0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c}};

constexpr const wchar_t* kInterfacesPath =
    LR"(SYSTEM\CurrentControlSet\Services\Tcpip\Parameters\Interfaces)";

// Closes an HKEY when it goes out of scope.
struct RegKeyGuard {
    HKEY key = nullptr;
    ~RegKeyGuard() {
        if (key != nullptr) {
            ::RegCloseKey(key);
        }
    }
};

std::wstring ToLower(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return value;
}

// The immutable System Whitelist (lowercased). These processes are never
// suspended or trimmed; touching them risks an unstable system or a BSOD.
const std::unordered_set<std::wstring>& SystemWhitelist() {
    static const std::unordered_set<std::wstring> set = {
        // OS-critical: suspending these risks an unstable system or a BSOD.
        L"system idle process", L"system",       L"registry",
        L"memory compression",  L"smss.exe",     L"csrss.exe",
        L"wininit.exe",         L"winlogon.exe", L"services.exe",
        L"lsass.exe",           L"lsaiso.exe",   L"svchost.exe",
        L"fontdrvhost.exe",     L"dwm.exe",      L"explorer.exe",
        L"conhost.exe",         L"taskhostw.exe", L"sihost.exe",
        L"ctfmon.exe",          L"spoolsv.exe",  L"aeroboost.exe",
        L"audiodg.exe",  // audio engine — suspending it kills in-game sound
        // Game launchers / dependencies: the game often needs these alive.
        L"steam.exe",           L"steamwebhelper.exe", L"steamservice.exe",
        L"gameoverlayui.exe",   L"epicgameslauncher.exe",
        L"eadesktop.exe",       L"ealauncher.exe",     L"battle.net.exe",
        L"riotclientservices.exe", L"vgtray.exe",      L"vgc.exe",
    };
    return set;
}

std::unordered_set<std::wstring> BuildUserSet(
    const std::vector<std::wstring>& names) {
    std::unordered_set<std::wstring> set;
    set.reserve(names.size());
    for (const auto& name : names) {
        set.insert(ToLower(name));
    }
    return set;
}

bool IsProtectedProcess(const ProcessEntry& process, DWORD ownPid,
                        const std::unordered_set<std::wstring>& userSet,
                        const std::unordered_set<DWORD>& protectedPids) {
    if (process.pid == 0 || process.pid == 4) {
        return true;  // System Idle Process / System
    }
    if (process.pid == ownPid) {
        return true;  // never touch ourselves
    }
    if (protectedPids.contains(process.pid)) {
        return true;  // foreground game (or its tree), explicit PID protection
    }
    if (SystemWhitelist().contains(process.name)) {
        return true;
    }
    return userSet.contains(process.name);
}

// Expands a set of root PIDs to include every descendant process, so protecting
// the game also protects the helper processes it spawned. Always includes the
// caller-supplied roots (e.g. AeroBoost's own PID).
std::unordered_set<DWORD> CollectProtectedTree(
    const std::vector<DWORD>& roots, const std::vector<ProcessEntry>& processes) {
    std::unordered_set<DWORD> protectedSet(roots.begin(), roots.end());
    protectedSet.erase(0);
    // Repeatedly add any process whose parent is already protected until the set
    // stops growing (handles multi-level process trees).
    bool grew = true;
    while (grew) {
        grew = false;
        for (const auto& process : processes) {
            if (process.pid != 0 && !protectedSet.contains(process.pid) &&
                protectedSet.contains(process.ppid)) {
                protectedSet.insert(process.pid);
                grew = true;
            }
        }
    }
    return protectedSet;
}

std::vector<ProcessEntry> EnumerateProcesses() {
    std::vector<ProcessEntry> result;
    UniqueHandle snapshot(::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    if (!snapshot) {
        Logger::Error("CreateToolhelp32Snapshot failed: {}", Logger::LastError());
        return result;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!::Process32FirstW(snapshot.get(), &entry)) {
        Logger::Error("Process32First failed: {}", Logger::LastError());
        return result;
    }
    do {
        result.push_back(ProcessEntry{entry.th32ProcessID, entry.th32ParentProcessID,
                                      ToLower(entry.szExeFile)});
    } while (::Process32NextW(snapshot.get(), &entry));

    return result;
}

}  // namespace

// ===========================================================================
// ProcessManager
// ===========================================================================
ProcessManager::ProcessManager() : ownPid_(::GetCurrentProcessId()) {
    // NtSuspendProcess / NtResumeProcess are undocumented ntdll exports; resolve
    // them at runtime. ntdll is already mapped into every process.
    if (HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll")) {
        suspendFn_ = reinterpret_cast<NtProcessControlFn>(
            ::GetProcAddress(ntdll, "NtSuspendProcess"));
        resumeFn_ = reinterpret_cast<NtProcessControlFn>(
            ::GetProcAddress(ntdll, "NtResumeProcess"));
    }
    if (!Available()) {
        Logger::Error(
            "ProcessManager: could not resolve NtSuspendProcess/NtResumeProcess "
            "from ntdll.dll ({}). Suspend feature disabled.",
            Logger::LastError());
    }
}

ProcessManager::~ProcessManager() {
    // Crash/teardown safety net (TC-02): never leave processes frozen.
    ResumeAllSuspendedProcesses();
}

std::size_t ProcessManager::SuspendTargetProcesses(
    const std::vector<std::wstring>& customWhitelist,
    const std::vector<DWORD>& protectedRoots) {
    if (!Available()) {
        Logger::Error("SuspendTargetProcesses called but ntdll exports are unavailable.");
        return 0;
    }

    const auto userSet = BuildUserSet(customWhitelist);
    const auto processes = EnumerateProcesses();

    // Protect the requested PIDs (e.g. the foreground game), our own process, and
    // every descendant of those — so the game and its children stay running.
    std::vector<DWORD> roots = protectedRoots;
    roots.push_back(ownPid_);
    const auto protectedPids = CollectProtectedTree(roots, processes);

    std::scoped_lock lock(mutex_);
    std::size_t count = 0;
    for (const auto& process : processes) {
        if (IsProtectedProcess(process, ownPid_, userSet, protectedPids)) {
            continue;
        }
        if (suspended_.contains(process.pid)) {
            continue;  // already frozen by us
        }

        UniqueHandle handle(::OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, process.pid));
        if (!handle) {
            Logger::Trace("Skipping {} (pid {}): OpenProcess failed: {}",
                          ToUtf8(process.name), process.pid, Logger::LastError());
            continue;
        }

        const LONG status = suspendFn_(handle.get());
        if (status < 0) {  // NTSTATUS: negative == failure
            Logger::Warn("NtSuspendProcess failed for {} (pid {}, status {:#010x}).",
                         ToUtf8(process.name), process.pid,
                         static_cast<unsigned long>(status));
            continue;
        }
        suspended_.insert(process.pid);
        ++count;
    }

    Logger::Info("ProcessManager: suspended {} process(es); {} now frozen.", count,
                 suspended_.size());
    return count;
}

std::size_t ProcessManager::ResumeAllSuspendedProcesses() {
    if (resumeFn_ == nullptr) {
        return 0;
    }
    std::scoped_lock lock(mutex_);
    std::size_t count = 0;
    for (const DWORD pid : suspended_) {
        UniqueHandle handle(::OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid));
        if (!handle) {
            Logger::Warn("Resume: OpenProcess failed for pid {}: {}", pid,
                         Logger::LastError());
            continue;  // process may have exited while frozen
        }
        const LONG status = resumeFn_(handle.get());
        if (status < 0) {
            Logger::Warn("NtResumeProcess failed for pid {} (status {:#010x}).", pid,
                         static_cast<unsigned long>(status));
            continue;
        }
        ++count;
    }
    if (!suspended_.empty()) {
        Logger::Info("ProcessManager: resumed {} of {} process(es).", count,
                     suspended_.size());
    }
    suspended_.clear();
    return count;
}

std::size_t ProcessManager::SuspendedCount() const {
    std::scoped_lock lock(mutex_);
    return suspended_.size();
}

// ===========================================================================
// MemoryOptimizer
// ===========================================================================
std::size_t MemoryOptimizer::OptimizeMemory(
    const std::vector<std::wstring>& customWhitelist,
    const std::vector<DWORD>& protectedRoots) {
    const auto userSet = BuildUserSet(customWhitelist);
    const DWORD ownPid = ::GetCurrentProcessId();
    const auto processes = EnumerateProcesses();

    std::vector<DWORD> roots = protectedRoots;
    roots.push_back(ownPid);
    const auto protectedPids = CollectProtectedTree(roots, processes);

    std::scoped_lock lock(mutex_);
    std::size_t count = 0;
    for (const auto& process : processes) {
        if (IsProtectedProcess(process, ownPid, userSet, protectedPids)) {
            continue;
        }

        UniqueHandle handle(::OpenProcess(
            PROCESS_QUERY_INFORMATION | PROCESS_SET_QUOTA, FALSE, process.pid));
        if (!handle) {
            // Access denied / protected process: skip silently (TC-03).
            Logger::Trace("MemoryOptimizer: cannot open {} (pid {}): {}",
                          ToUtf8(process.name), process.pid, Logger::LastError());
            continue;
        }
        if (!::EmptyWorkingSet(handle.get())) {
            Logger::Trace("MemoryOptimizer: EmptyWorkingSet failed for {}: {}",
                          ToUtf8(process.name), Logger::LastError());
            continue;
        }
        ++count;
    }

    Logger::Info("MemoryOptimizer: trimmed working set of {} process(es).", count);
    return count;
}

// ===========================================================================
// KernelLatencyOptimizer
// ===========================================================================
KernelLatencyOptimizer::KernelLatencyOptimizer() {
    if (HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll")) {
        setTimerFn_ = reinterpret_cast<NtSetTimerResolutionFn>(
            ::GetProcAddress(ntdll, "NtSetTimerResolution"));
        queryTimerFn_ = reinterpret_cast<NtQueryTimerResolutionFn>(
            ::GetProcAddress(ntdll, "NtQueryTimerResolution"));
    }
}

KernelLatencyOptimizer::~KernelLatencyOptimizer() { DisableBoostMode(); }

double KernelLatencyOptimizer::CurrentTimerResolutionMs() const {
    if (queryTimerFn_ == nullptr) {
        return 0.0;
    }
    ULONG minRes = 0, maxRes = 0, curRes = 0;  // 100-ns units
    if (queryTimerFn_(&minRes, &maxRes, &curRes) < 0) {
        return 0.0;
    }
    return curRes / 10000.0;  // 100-ns units -> milliseconds
}

bool KernelLatencyOptimizer::ApplyTimerResolution(double ms) {
    if (ms <= 0.0) {
        ms = 0.5;
    }

    // Preferred path: NtSetTimerResolution reaches sub-millisecond periods.
    if (setTimerFn_ != nullptr && queryTimerFn_ != nullptr) {
        ULONG minRes = 0, maxRes = 0, curRes = 0;  // 100-ns units; maxRes == finest
        queryTimerFn_(&minRes, &maxRes, &curRes);

        ULONG desired = static_cast<ULONG>(ms * 10000.0 + 0.5);  // ms -> 100-ns
        if (maxRes != 0 && desired < maxRes) {
            desired = maxRes;  // clamp to the finest resolution the system supports
        }
        ULONG achieved = 0;
        const LONG status = setTimerFn_(desired, TRUE, &achieved);
        if (status >= 0) {
            usedNtTimer_ = true;
            appliedTimer100ns_ = desired;
            Logger::Info(
                "Timer: requested {:.2f} ms; system granted {:.3f} ms (NtSetTimerResolution).",
                ms, achieved / 10000.0);
            return true;
        }
        Logger::Warn(
            "Timer: NtSetTimerResolution failed (status {:#010x}); falling back to "
            "timeBeginPeriod.",
            static_cast<unsigned long>(status));
    }

    // Fallback: timeBeginPeriod works only in whole milliseconds (min 1 ms).
    unsigned int periodMs = static_cast<unsigned int>(ms + 0.5);
    if (periodMs < 1) {
        periodMs = 1;
    }
    const MMRESULT result = ::timeBeginPeriod(periodMs);
    if (result != TIMERR_NOERROR) {
        Logger::Error("Timer: timeBeginPeriod({}) failed (code {}).", periodMs,
                      static_cast<unsigned>(result));
        return false;
    }
    appliedTimerMs_ = periodMs;
    Logger::Info("Timer: global resolution raised to {} ms (timeBeginPeriod).", periodMs);
    return true;
}

bool KernelLatencyOptimizer::RevertTimerResolution() {
    if (usedNtTimer_) {
        // SetResolution = FALSE releases our request; Windows restores default.
        if (setTimerFn_ != nullptr) {
            ULONG current = 0;
            setTimerFn_(appliedTimer100ns_, FALSE, &current);
        }
        usedNtTimer_ = false;
        appliedTimer100ns_ = 0;
        Logger::Info("Timer: released NtSetTimerResolution request (resolution restored).");
        return true;
    }
    if (appliedTimerMs_ != 0) {
        ::timeEndPeriod(appliedTimerMs_);
        Logger::Info("Timer: released {} ms period (resolution restored).", appliedTimerMs_);
        appliedTimerMs_ = 0;
    }
    return true;
}

bool KernelLatencyOptimizer::ApplyHighPerformancePowerPlan() {
    GUID* active = nullptr;
    if (::PowerGetActiveScheme(nullptr, &active) == ERROR_SUCCESS && active != nullptr) {
        savedScheme_ = *active;
        savedSchemeValid_ = true;
    }
    if (active != nullptr) {
        ::LocalFree(active);
    }

    const DWORD status = ::PowerSetActiveScheme(nullptr, &kHighPerformanceScheme);
    if (status != ERROR_SUCCESS) {
        Logger::Warn("Power plan: PowerSetActiveScheme failed ({}).",
                     Logger::FormatWin32Error(status));
        return false;
    }
    Logger::Info("Power plan: switched to High Performance.");
    return true;
}

bool KernelLatencyOptimizer::RestorePowerPlan() {
    if (!savedSchemeValid_) {
        return true;
    }
    const DWORD status = ::PowerSetActiveScheme(nullptr, &savedScheme_);
    savedSchemeValid_ = false;
    if (status != ERROR_SUCCESS) {
        Logger::Warn("Power plan: failed to restore previous scheme ({}).",
                     Logger::FormatWin32Error(status));
        return false;
    }
    Logger::Info("Power plan: restored previous scheme.");
    return true;
}

bool KernelLatencyOptimizer::ApplyNetworkTweaks() {
    HKEY interfacesKey = nullptr;
    LSTATUS status = ::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kInterfacesPath, 0,
                                     KEY_READ, &interfacesKey);
    if (status != ERROR_SUCCESS) {
        Logger::Warn("Network: cannot open Interfaces key ({}).",
                     Logger::FormatWin32Error(status));
        return false;
    }
    RegKeyGuard interfacesGuard{interfacesKey};

    static constexpr std::array<const wchar_t*, 2> kValues = {L"TcpAckFrequency",
                                                              L"TCPNoDelay"};
    std::size_t applied = 0;
    wchar_t subName[256];
    for (DWORD index = 0;; ++index) {
        DWORD nameLen = static_cast<DWORD>(std::size(subName));
        const LSTATUS e = ::RegEnumKeyExW(interfacesKey, index, subName, &nameLen,
                                          nullptr, nullptr, nullptr, nullptr);
        if (e == ERROR_NO_MORE_ITEMS) {
            break;
        }
        if (e != ERROR_SUCCESS) {
            Logger::Warn("Network: RegEnumKeyEx failed ({}).", Logger::FormatWin32Error(e));
            break;
        }

        HKEY ifaceKey = nullptr;
        if (::RegOpenKeyExW(interfacesKey, subName, 0, KEY_READ | KEY_SET_VALUE,
                            &ifaceKey) != ERROR_SUCCESS) {
            continue;
        }
        RegKeyGuard ifaceGuard{ifaceKey};

        for (const wchar_t* valueName : kValues) {
            NetworkValueBackup backup;
            backup.interfaceSubkey = subName;
            backup.valueName = valueName;

            DWORD data = 0;
            DWORD size = sizeof(data);
            DWORD type = 0;
            const LSTATUS q = ::RegQueryValueExW(ifaceKey, valueName, nullptr, &type,
                                                 reinterpret_cast<LPBYTE>(&data), &size);
            backup.existed = (q == ERROR_SUCCESS && type == REG_DWORD);
            backup.previousValue = backup.existed ? data : 0;

            const DWORD one = 1;
            const LSTATUS w = ::RegSetValueExW(ifaceKey, valueName, 0, REG_DWORD,
                                               reinterpret_cast<const BYTE*>(&one),
                                               sizeof(one));
            if (w == ERROR_SUCCESS) {
                networkBackups_.push_back(std::move(backup));
                ++applied;
            } else {
                Logger::Warn("Network: failed to set {} on {} ({}).", ToUtf8(valueName),
                             ToUtf8(subName), Logger::FormatWin32Error(w));
            }
        }
    }

    Logger::Info("Network: disabled Nagle on {} interface value(s).", applied);
    return applied > 0;
}

bool KernelLatencyOptimizer::RevertNetworkTweaks() {
    if (networkBackups_.empty()) {
        return true;
    }
    HKEY interfacesKey = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kInterfacesPath, 0, KEY_READ,
                        &interfacesKey) != ERROR_SUCCESS) {
        Logger::Warn("Network: cannot reopen Interfaces key to revert.");
        return false;
    }
    RegKeyGuard interfacesGuard{interfacesKey};

    for (const auto& backup : networkBackups_) {
        HKEY ifaceKey = nullptr;
        if (::RegOpenKeyExW(interfacesKey, backup.interfaceSubkey.c_str(), 0,
                            KEY_SET_VALUE, &ifaceKey) != ERROR_SUCCESS) {
            continue;
        }
        RegKeyGuard ifaceGuard{ifaceKey};

        if (backup.existed) {
            ::RegSetValueExW(ifaceKey, backup.valueName.c_str(), 0, REG_DWORD,
                             reinterpret_cast<const BYTE*>(&backup.previousValue),
                             sizeof(DWORD));
        } else {
            ::RegDeleteValueW(ifaceKey, backup.valueName.c_str());
        }
    }

    Logger::Info("Network: reverted {} value(s) to prior state.", networkBackups_.size());
    networkBackups_.clear();
    return true;
}

bool KernelLatencyOptimizer::EnableBoostMode(double timerResolutionMs,
                                             bool tweakNetwork) {
    std::scoped_lock lock(mutex_);
    if (active_.load()) {
        return true;  // idempotent
    }
    const bool timerOk = ApplyTimerResolution(timerResolutionMs);
    ApplyHighPerformancePowerPlan();  // best-effort
    if (tweakNetwork) {
        ApplyNetworkTweaks();  // best-effort
    }
    active_.store(true);
    return timerOk;
}

bool KernelLatencyOptimizer::DisableBoostMode() {
    std::scoped_lock lock(mutex_);
    if (!active_.load()) {
        return true;  // idempotent
    }
    // Revert in reverse order of application.
    RevertNetworkTweaks();
    RestorePowerPlan();
    RevertTimerResolution();
    active_.store(false);
    return true;
}

// ===========================================================================
// Engine facade
// ===========================================================================
Engine::~Engine() {
    // Unconditional cleanup on teardown (TC-02 / TC-04): resume processes and
    // restore the timer even if the caller forgot to call DisableBoostMode.
    DisableBoostMode();
}

bool Engine::IsRunningAsAdministrator() {
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (!::AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                    DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                                    &adminGroup)) {
        return false;
    }
    BOOL isMember = FALSE;
    if (!::CheckTokenMembership(nullptr, adminGroup, &isMember)) {
        isMember = FALSE;
    }
    ::FreeSid(adminGroup);
    return isMember == TRUE;
}

bool Engine::EnableBoostMode(const BoostConfig& config) {
    std::scoped_lock lock(mutex_);
    if (boostActive_.load()) {
        Logger::Warn("EnableBoostMode: Boost already active; ignoring.");
        return false;
    }
    if (!IsRunningAsAdministrator()) {
        // TC-05: the engine refuses cleanly; the UI surfaces the dialog.
        Logger::Error(
            "EnableBoostMode: Administrator privileges are required. Aborting.");
        return false;
    }

    if (config.suspendProcesses) {
        processManager_.SuspendTargetProcesses(config.userWhitelist, config.protectedPids);
    }
    if (config.optimizeMemory) {
        memoryOptimizer_.OptimizeMemory(config.userWhitelist, config.protectedPids);
    }
    if (config.kernelLatency) {
        latencyOptimizer_.EnableBoostMode(config.timerResolutionMs, config.tweakNetwork);
    }

    boostActive_.store(true);
    Logger::Info("Boost Mode: ON.");
    return true;
}

bool Engine::DisableBoostMode() {
    std::scoped_lock lock(mutex_);
    if (!boostActive_.load()) {
        return true;
    }
    // Reverse order: undo kernel tweaks, then thaw processes. Working-set
    // trimming is a one-shot with nothing to revert.
    latencyOptimizer_.DisableBoostMode();
    processManager_.ResumeAllSuspendedProcesses();

    boostActive_.store(false);
    Logger::Info("Boost Mode: OFF.");
    return true;
}

}  // namespace aeroboost
