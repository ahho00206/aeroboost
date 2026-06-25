# AeroBoost

> Ultra-lightweight hardware optimization utility for Windows 10/11 (x64) that maximizes gaming FPS, reduces input latency, and reclaims system resources.

![Language](https://img.shields.io/badge/C%2B%2B-20-00599C)
![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-0078D6)
![UI](https://img.shields.io/badge/UI-Dear%20ImGui%20(DX11%20%2F%20DX12)-FF6F61)
![License](https://img.shields.io/badge/license-MIT-green)

AeroBoost temporarily frees CPU, RAM, and scheduler headroom for the game you are
playing — then puts everything back exactly as it was. It is a single, dependency-light
executable with a Dear ImGui front-end that renders on **either Direct3D 11 or Direct3D 12**.

---

## Overview

AeroBoost is split into a thin **UI view layer** (Dear ImGui) and an
**Optimization Engine Core** (C++ talking to Win32 APIs). The UI never calls a
Win32 function directly — it only drives the engine's clean, thread-safe API.

The engine has three modules:

| Module | What it does | Key APIs |
|--------|--------------|----------|
| **ProcessManager** | Temporarily *suspends* (not kills) non-essential background processes to reclaim CPU cycles, then resumes them on demand. **Never suspends the foreground game, its child processes, or known game launchers.** | `CreateToolhelp32Snapshot`, `OpenProcess`, `ntdll!NtSuspendProcess` / `NtResumeProcess` |
| **MemoryOptimizer** | Forces background apps to flush their working set to standby / pagefile, freeing active physical RAM. | `EmptyWorkingSet` |
| **KernelLatencyOptimizer** | Raises the global timer resolution (down to **0.5 ms**), switches to the High-Performance power scheme, and disables Nagle's algorithm for lower network latency. | `NtSetTimerResolution`, `PowerSetActiveScheme`, registry `TcpAckFrequency` / `TCPNoDelay` |

### Safety by design

- **Never freezes your game** — AeroBoost detects the app you're playing and
  protects it *and its entire process tree* from suspension, so Boost never
  freezes the game it's meant to speed up. Activate it while your game is the
  most recently focused window and you'll see it listed under **Protected game**.
- **Immutable system whitelist** — OS-critical processes (`explorer.exe`,
  `dwm.exe`, `lsass.exe`, `services.exe`, `csrss.exe`, `winlogon.exe`, the
  System/Idle processes), the audio engine (`audiodg.exe`), Steam and common
  game launchers (Epic, EA, Battle.net, Riot), and AeroBoost itself can never be
  suspended or trimmed.
- **RAII everywhere** — every Win32 `HANDLE` is owned by a smart wrapper and
  closed deterministically; no leaks.
- **Two-layer crash safety** — the engine's destructors *and* a structured-exception
  (SEH) guard both revert every change (resume processes, restore the timer) even
  if the app crashes or is killed mid-boost.
- **Exact revert** — power scheme and each network registry value are snapshotted
  before modification and restored precisely on deactivate.
- **Graceful without admin** — if not elevated, the app shows a clear message and
  exits cleanly instead of failing on a null handle.

---

## Performance & validation

### Automated validation (verified in this build)

These results come from the actual build + run of the project (MSVC 19.50 / VS 2026,
C++20, `/W4 /permissive-`):

| Check | Result |
|-------|--------|
| Compile + link (engine + UI + ImGui) | ✅ Pass — 0 warnings at `/W4` |
| DX11 backend self-test (`--selftest --dx11`) | ✅ Init + 10 frames rendered + clean shutdown |
| DX12 backend self-test (`--selftest --dx12`) | ✅ Init + 10 frames rendered + clean shutdown |
| Manifest embedding | ✅ `requireAdministrator` + `PerMonitorV2` present in binary |
| Non-admin guard (graceful refusal) | ✅ Clean message, exit code 1, no crash |

### What the optimizations actually change

These are deterministic, measurable system effects (not game-specific estimates):

- **Timer resolution:** Windows defaults to ~**15.6 ms**. Boost Mode requests
  **0.5 ms** (or the finest the platform supports), tightening scheduler and
  frame-pacing granularity. Reverted to default on deactivate.
- **CPU:** suspended background processes report **0 %** CPU and release their
  time slices to the foreground game.
- **RAM:** trimmed processes' working sets drop immediately in Task Manager,
  returning physical memory to the active app.
- **Network:** Nagle's algorithm disabled per interface, reducing small-packet
  send latency in multiplayer titles.

### Benchmark it yourself (reproducible procedure)

In-game FPS/latency gains depend heavily on your hardware, title, and what was
running in the background, so measure on your own system:

1. **Timer resolution** — run [ClockRes](https://learn.microsoft.com/sysinternals/downloads/clockres)
   (or read the app's *Status* panel) before and during Boost.
2. **CPU reclaim** — Task Manager → *Details*; sort by CPU before/after.
3. **RAM reclaim** — Task Manager → *Performance* → *Memory* (In use), before/after.
4. **FPS** — your game's built-in counter, or an overlay (e.g. PresentMon-based).

| Metric | Baseline | Boost ON | Notes |
|--------|----------|----------|-------|
| Timer resolution (ms) | ~15.6 | _measure_ | target 0.5 |
| Free physical RAM (GB) | _measure_ | _measure_ | |
| Background CPU (%) | _measure_ | _measure_ | should fall |
| Avg FPS (your game) | _measure_ | _measure_ | |
| 1% low FPS | _measure_ | _measure_ | frame-pacing |

> The repository's automated validation covers build correctness and renderer
> bring-up. It does **not** benchmark in-game FPS — fill the table above on your
> target machine.

---

## Requirements

- Windows 10 or 11, **64-bit**
- A GPU (or WARP) supporting **D3D11** or **D3D12**
- To **build:** [CMake ≥ 3.20](https://cmake.org/) and Visual Studio 2022/2026
  with the *Desktop development with C++* workload (MSVC, C++20, Windows SDK)
- To **run Boost Mode:** Administrator privileges (the engine modifies other
  processes, the power scheme, and HKLM registry keys)

---

## Setup, build & run (tutorial)

### 1. Install the toolchain

```powershell
winget install -e --id Kitware.CMake          # CMake (open a NEW terminal afterwards)
winget install -e --id Microsoft.VisualStudio.2022.Community   # if you don't have VS + C++
```

Make sure the Visual Studio **Desktop development with C++** workload is installed.

### 2. Get the code

```powershell
git clone https://github.com/<your-username>/aeroboost.git
cd aeroboost
```

### 3. Configure & build

CMake fetches Dear ImGui automatically on the first configure (internet required once).
On Windows it defaults to the **Visual Studio generator**, which locates MSVC on its
own — so these commands work from a normal PowerShell or Command Prompt. You do **not**
need the *Developer Command Prompt*.

```powershell
# Production build (embeds requireAdministrator; must be run elevated)
cmake -S . -B build
cmake --build build --config Release
```

For a **non-elevated test build** (lets you explore the UI without admin and run
the self-tests), turn the manifest off:

```powershell
cmake -S . -B build -DAEROBOOST_REQUIRE_ADMIN=OFF
cmake --build build --config Release
```

The executable is at `build/Release/aeroboost.exe`.

### 4. Run

```powershell
# GUI (Direct3D 11 by default)
build\Release\aeroboost.exe

# GUI on Direct3D 12
build\Release\aeroboost.exe --dx12

# Renderer self-test: render 10 frames and exit (no system changes)
build\Release\aeroboost.exe --selftest --dx12

# Headless engine driver: status only (no changes)
build\Release\aeroboost.exe --console

# Headless timed boost: boost for 10s then auto-revert (requires admin)
build\Release\aeroboost.exe --console --boost 10
```

In the GUI:

1. Launch your game first, then start AeroBoost (as administrator).
2. **Alt-tab to your game once, then back to AeroBoost** — this lets AeroBoost
   detect it. The **Protected game** line should now show your game's name
   (e.g. `cs2.exe`). If it says *"No foreground app detected"*, focus the game
   again and return.
3. Tick the modules you want and choose the timer resolution.
4. Press **ACTIVATE BOOST MODE**, alt-tab into your game, and play.
5. When done, **DEACTIVATE / RESTORE** (or just close AeroBoost) to put
   everything back.

> **Activating Boost Mode requires Administrator rights** (it modifies other
> processes, the power scheme, and HKLM). The non-elevated test build
> (`-DAEROBOOST_REQUIRE_ADMIN=OFF`) still opens the GUI so you can explore it,
> but the **Activate** button stays disabled behind an *"Administrator required"*
> banner. Right-click the exe → *Run as administrator* (or use the default
> manifest build, which always prompts for elevation) to enable it.

### Command-line flags

| Flag | Effect |
|------|--------|
| *(none)* | Launch GUI with the Direct3D 11 backend |
| `--dx11` / `--dx12` | Select the renderer backend |
| `--selftest` | Render 10 frames then exit (validation; no system changes) |
| `--console` | Headless engine driver (status only) |
| `--console --boost N` | Boost for `N` seconds, then revert (needs admin) |

---

## Troubleshooting

**`Running 'nmake' '-?' failed ... no such file or directory`** (or `nmake` /
`Ninja` not found at build time): your `build/` folder was previously configured
with a different generator. CMake remembers the generator cached in `build/`, and
`nmake` only exists inside a *Developer Command Prompt*. Delete the build folder
and reconfigure so CMake picks the default Visual Studio generator:

```powershell
Remove-Item build -Recurse -Force
cmake -S . -B build -DAEROBOOST_REQUIRE_ADMIN=OFF
cmake --build build --config Release
```

**Prefer Ninja or NMake?** Launch the *x64 Native Tools Command Prompt for VS*
(so the compiler is on PATH), then use a single-config generator (no `--config`):

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

> The Visual Studio generator is multi-config: you choose the configuration at
> **build** time with `--config Release`, and the binary lands in
> `build/Release/`. Single-config generators (Ninja/NMake) choose it at
> **configure** time with `-DCMAKE_BUILD_TYPE=Release`, and the binary lands in
> `build/`.

---

## Project structure

```
AeroBoost/
├─ CMakeLists.txt          # build; fetches Dear ImGui (pinned)
├─ app/app.manifest        # requireAdministrator + DPI awareness
└─ src/
   ├─ main.cpp             # entry point: GUI / console / selftest
   ├─ engine/              # Optimization Engine Core (Engine.h / .cpp)
   ├─ ui/                  # ImGui app: Application, BoostUi, DX11/DX12 backends
   └─ util/                # RAII handle, Logger, SEH guard
```

---

## Disclaimer

AeroBoost modifies running processes, the system power scheme, and registry
settings. It is designed to revert every change, but you use it **at your own
risk**. Suspending the wrong process can make a session unresponsive — test on a
non-critical machine first, and prefer `--boost N` (which auto-reverts) when
trying it out. The authors are not liable for any damage or data loss.

## License

Released under the [MIT License](LICENSE).

Dear ImGui is © Omar Cornut, used under the MIT License.
