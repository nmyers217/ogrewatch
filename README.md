# 👁️ Ogrewatch

**Getting games buttery smooth on Linux used to be a full-time job. Not anymore — now your agent can fix everything.**

Built straight into your [Omarchy](https://omarchy.org) bar, **Ogrewatch** is a static C11 gaming & GPU health sentinel designed for both humans and AI coding agents. Instead of spending your weekend decoding ProtonDB threads, hunting down silent regressions after kernel/driver/game updates, or running 20 terminal commands when your framerate falls off a cliff mid-map, Ogrewatch watches your live game, GPU(s), and every optimization you and your agent have ever built — then hands your default Omarchy agent a fresh, structured diagnostic snapshot in **one click** the moment anything drifts.

> ⚡ **Zero-Dependency Static C11 (`musl`):** **`312 KiB` `VmRSS`** (`164 KiB` `Private_Dirty`), **`0 B` VRAM**, **`0` shared libraries** (`ldd`: *not a dynamic executable*), **`0%` idle CPU**, and a single **`158 KiB`** static Linux binary.

<table>
  <tr>
    <td align="center" valign="top" width="50%">
      <img src="docs/ogrewatch-compact.png" alt="Ogrewatch live compact view tracking a running game with native Omarchy agent troubleshoot button and auto-discovered GPU VRAM bars" width="100%" />
      <br /><sub><b>Live compact view:</b> auto-detected game, VRAM/GPU/RAM/PCIe vitals, native Omarchy agent Troubleshoot button, auto-discovered GPU bar(s), and one-click <code>/dev/shm</code> leak cleanup.</sub>
    </td>
    <td align="center" valign="top" width="50%">
      <img src="docs/ogrewatch-expanded.jpg" alt="Ogrewatch expanded view showing 2-column game details, dynamic per-game checks, and adaptive system health checks" width="100%" />
      <br /><sub><b>Expanded view:</b> 2-column game telemetry grid, dynamic agent-managed per-game checks (patches, configs, env, caches, logs), and hardware-adaptive system health checks.</sub>
    </td>
  </tr>
</table>

---

## 🧠 Why an Agentic Gaming Sentinel?

Getting a demanding game running like butter on Linux used to mean becoming a part-time systems engineer — and staying one forever, because Linux gaming compatibility rarely breaks just once. A kernel or driver bump breaks a power/thermal module or resets a filesystem tunable; a Proton update overwrites a custom compatibility patch; a game patch resets an `.ini` setting or fragments a shader cache; or a background desktop app quietly squats on dGPU VRAM until your card falls off a PCIe spillover cliff.

**With Omarchy + Ogrewatch, your coding agent does the heavy lifting — and dynamically maintains your checklists so every fix stays fixed:**

1. **Click once, let your agent fix it:** Right next to any running game sits a native Omarchy `PanelActionButton` displaying your active default agent's SVG mark (`omarchy-agent-logo` — Antigravity, Claude, Codex, Grok, local models, etc., zero hardcoding). One click writes a complete live telemetry + doctor snapshot to `$XDG_RUNTIME_DIR/ogrewatch-troubleshoot.json` and launches `omarchy-agent-prompt` with exact context — so your agent skips 15 minutes of guesswork and jumps straight to diagnosing and fixing the root cause.
2. **Agent-managed dynamic game checklists (`~/.config/ogrewatch/games/*.json`):** You never have to maintain checklists by hand. Whenever you and your agent fix a compatibility or performance issue for any game, your agent registers or updates a plain JSON profile for that game using Ogrewatch's generic check primitives (custom binary/DLL patches, launch env & CLI flags, `.ini`/`.conf` drift, NoCoW caches, VRAM/swap thresholds, and log watchers). Ogrewatch then guards every single item **pre-flight and live** automatically.
3. **Structured `--json` CLI built for agents:** Any coding agent can call `ogrewatch status --json`, `ogrewatch game --json`, `ogrewatch doctor --json`, or `ogrewatch gpu-probe --json` in **~120–155 ms** to inspect live GPU `dmem` cgroup VRAM, PCIe spillover, RAM/PSI stalls, `/dev/shm` leaks, and every pass/warn/fail check with remediation hints.
4. **Zero hardcoding, zero desktop bloat:** Discovers single or multi-GPU setups dynamically from `/sys/class/drm` and Linux cgroup v2 `dmem`, discovers running Steam/Proton/Wayland/native games automatically (even while alt-tabbed), adapts system checks to the hardware/services present on your machine, and runs **zero background timers** when the popup is closed.

---

## ✨ What It Watches

### 🎮 Live Game Telemetry & Dynamic Per-Game Checklists
- **Zero-config game discovery:** Detects running Steam/Proton/Wine and Hyprland `"game"`-tagged titles from cgroup v2 scopes and `/proc`, auto-identifying the game name, runtime stack (`Proton · Wayland · DX12` / `DX11` / `Vulkan` / `Native`), and uptime — even when alt-tabbed.
- **Calm at a glance, deep on demand:** Top card shows VRAM usage + `GPU` (`MHz · °C`), `RAM`, and `PCIe` (`rxpci MB/s` spillover watch). Expand **Details** for a clean 2-column grid (`Game VRAM`, `Peak VRAM`, `Power`, `GPU Load`, `BAR1`, `Swap`, `Disk Read`, `PID`, and formatted `Last Load` duration).
- **Composable check primitives** (configured per game in `~/.config/ogrewatch/games/<id>.json` — created and updated dynamically by you or your agent):
  - **Custom patch verification (`patch_checks`):** Byte-for-byte `diff_orig` checks against `.orig` backups with optional live `/proc/<pid>/maps` loaded-module verification, plus `contains` binary/text signature checks — so updates never silently wipe custom patches.
  - **Config drift guards (`config_checks`):** Key/value assertions on any `.ini` or `.conf` file, grouped cleanly per file and flagging exact drifted keys.
  - **Live runtime assertions (`required_env`, `required_args`, overlay injection guard):** Verifies active environment variables and command-line flags against `/proc/<pid>/environ` and `/proc/<pid>/cmdline`, and scans running Wayland Proton games' `/proc/<pid>/maps` to catch sneaky Steam overlay injection (`gameoverlayrenderer.so` / `libVkLayer_GE_Wayland_SteamOverlay.so` / `liblsteamclient_overlay_bridge.so`) that can stall `vkQueuePresentKHR` even when Vulkan overlay layers are disabled.
  - **Filesystem cache guards (`nocow_paths`):** Verifies Btrfs NoCoW (`+C`) attributes directly via `ioctl(FS_IOC_GETFLAGS)` on pipeline and shader caches.
  - **Memory & log watchers (`vram_warn_mib`, `swap_warn_mib`, `log_*`):** Tracks session peak VRAM, distinguishes cold swap from active memory pressure, and watches game logs scoped to the current session.

### 🐉 GPU Watch & Hardware-Adaptive System Health
- **Auto-discovered GPU bars:** Discovers every GPU via Linux cgroup v2 `dmem` and `/sys/class/drm` with zero NVML linking — showing your GPU's VRAM and spillover state on single-GPU desktops, or both `dGPU` and `iGPU` (VRAM + GTT) side-by-side on hybrid systems.
- **Readable 2×3 System Stats card:** Shows `RAM Free`, `Swap Used` (auto `MiB`/`GiB`), `CPU / ACPI` thermals, and `CPU / Mem / IO Stall` (PSI) in a clean aligned grid with amber threshold highlights instead of cramped single-line readouts.
- **Adaptive system health checks** (auto-collapsed when passing, auto-expanded on any `WARN`/`FAIL`, skipping checks that don't apply to your hardware):
  - **GPU & compositor health:** cgroup v2 `dmem` delegation (including `app-graphical.slice` and non-fatal `ExecStartPost=-` login-safety verification), live Hyprland VRR/cursor/scanout rules, stray non-game dGPU VRAM consumers (ignoring compositor/shell processes and offline `fossilize_replay`), focus-gated PCIe VRAM spillover (zero false alerts when idle or alt-tabbed), plus automatic hybrid iGPU offload guards (catching pre-compositor Mesa EGL login crashes, `DRI_PRIME=1` Vulkan GPU 0 hijacks, missing `UWSM_APP_UNIT_TYPE=service`, and compositor `UnsetEnvironment` isolation) & cross-GPU DMA-BUF checks when both an iGPU and dGPU are present.
  - **Kernel, memory & storage:** scheduler/VM/THP/`ntsync` sanity, Btrfs readahead tuning (on Btrfs systems), swap/`zram`/`zswap` & cgroup `memory.low` guards, global NoCoW shader caches, live RAM/PSI stalls, and orphaned Steam `/dev/shm` leak cleanup.
  - **Power, thermals & audio:** adapts automatically to whatever platform profile, DKMS modules, fan/power daemons, PipeWire quantum config, and background timers exist on the host.
  - **Optional shader-cache warmth (`shader-rewarm`):** If [`shader-rewarm`](https://github.com/nmyers217/shader-rewarm) is installed, Ogrewatch checks `shader-rewarm status --json` to warn when a GPU driver bump makes a game's Fossilize shader cache stale (or when newly recorded `.foz` pipelines are unwarmed) and surfaces a one-click **`Rewarm`** pill in the footer (zero coupling, zero forks, and zero UI when `shader-rewarm` is not installed or all games are warm).

---

## ⚡ Measured Live Footprint

Measured live on Omarchy Linux while actively tracking a running DX12 game at 99% GPU SM:

| Metric | Ogrewatch (`v0.4.1`) |
| :--- | :---: |
| **Daemon `VmRSS` / `PSS`** | **`312 KiB`** / **`308 KiB`** |
| **Daemon `Private_Dirty` / `VmSwap`** | **`164 KiB`** / **`0 KiB`** |
| **Daemon GPU VRAM** | **`0 B`** |
| **Daemon CPU (idle & event-driven)** | **`0%`** (`1` thread, `poll()` on Hyprland `.socket2.sock`) |
| **Static binary size** | **`158 KiB`** (`musl-gcc -static -Os`, stripped) |
| **Dynamic `.so` dependencies (`ldd`)** | **`0`** *(not a dynamic executable — no `glibc`, no NVML)* |
| **CLI speed (`status` / `game` / `doctor --fast`)** | **`122 ms`** / **`133 ms`** / **`157 ms`** |

---

## 🚀 Install

### What you need
- 🖥️ **Omarchy 4.5+** (Hyprland + Quickshell)
- 🛠️ **`musl` + `make`** *(optional on `x86_64` — ships with a verified static `158 KiB` binary in `bin/ogrewatch`, or rebuild locally in `<1s` with `make -C c`)*
- 📊 **`nvidia-smi`** *(optional — used on-demand for NVIDIA clocks/power/BAR1/`rxpci` spillover probes; zero link-time dependency and works cleanly on AMD/Intel GPUs without it)*
- 🔥 **`shader-rewarm`** *(optional — if installed on `PATH` or `~/.local/bin/shader-rewarm`, adds stale shader-cache detection after GPU driver upgrades and a one-click `Rewarm` pill)*

### Install in two commands

```bash
omarchy plugin add https://github.com/nmyers217/ogrewatch --enable
omarchy restart shell
```

### Optional: CLI symlink & background session-peak daemon

The bar widget works immediately on its own. To also expose `ogrewatch` on your `PATH` (for terminal & agent use) and enable the `312 KiB` event-driven session peak VRAM daemon:

```bash
mkdir -p ~/.local/bin ~/.config/systemd/user ~/.config/ogrewatch/games
ln -sf ~/.config/omarchy/plugins/ogremagi.ogrewatch/bin/ogrewatch ~/.local/bin/ogrewatch
ln -sf ~/.config/omarchy/plugins/ogremagi.ogrewatch/ogrewatch.service ~/.config/systemd/user/ogrewatch.service
systemctl --user daemon-reload
systemctl --user enable --now ogrewatch.service
```

### 🔄 Update & Build from Source

```bash
omarchy plugin update ogremagi.ogrewatch
omarchy restart shell
```

To rebuild the static `musl` binary from source and run the full check suite:

```bash
./scripts/check.sh
```

### Dynamic Per-Game Checklists (`~/.config/ogrewatch/games/`)

Ask your Omarchy agent to register or update a checklist for any game, or drop a JSON profile in `~/.config/ogrewatch/games/<id>.json` (see [examples/2694490.json](examples/2694490.json) for a real-world example):

```json
{
  "id": "123456",
  "name": "My Game",
  "appid": "123456",
  "match_class": "steam_app_123456",
  "match_exe": "MyGame.exe",
  "vram_warn_mib": 6200,
  "swap_warn_mib": 512,
  "rxpci_spill_mb_s": 400,
  "patch_checks": [
    "Custom Proton patch|~/.local/share/Steam/.../patched.so|diff_orig|loaded",
    "Custom DLL signature|~/.local/share/Steam/.../dxgi.dll|contains|my-patch-marker"
  ],
  "nocow_paths": ["~/.cache/nvidia/my-game"],
  "required_env": ["PROTON_ENABLE_WAYLAND=1", "VKD3D_CONFIG~no_upload_hvv"],
  "required_args": ["--nologo"],
  "config_checks": ["~/.local/share/Steam/.../game.ini|renderer|DirectX12"],
  "log_path": "~/.local/share/Steam/.../game.log",
  "log_session_marker": "LOG FILE OPENING",
  "log_error_pattern": "Out of video memory",
  "log_load_pattern": "[LOADING]"
}
```

---

## 💻 CLI Reference (Humans & Agents)

```bash
ogrewatch status [--json]                        # GPU dmem + RAM/PSI/thermals + active game + profiles
ogrewatch game [--json] [--fast]                 # Deep live telemetry + per-game checklist for running game
ogrewatch doctor [--game <id>] [--json] [--fast] # All system + per-game health checks with remediation hints
ogrewatch games [--json]                         # List registered game profiles & pre-flight summaries
ogrewatch gpu-probe [--json]                     # On-demand dGPU spillover, BAR1, clocks, power, SM, procs
ogrewatch troubleshoot [--game <id>]             # Write live JSON snapshot & launch default Omarchy agent
ogrewatch clean-shm [--json]                     # Safely remove unreferenced dead Steam /dev/shm files
ogrewatch daemon                                 # Event-driven Hyprland watcher ($XDG_RUNTIME_DIR/ogrewatch.sock)
```

---

## 🏗️ Under the Hood

```text
BarWidget.qml (Omarchy Quickshell PopupCard + native PanelActionButton)
  ├── Watches ~/.config/omarchy/defaults/agent ─▶ omarchy-agent-logo (live default agent SVG)
  ├── Zero idle polling (refreshes only while PopupCard is open)
  └── Invokes static C11 binary (`bin/ogrewatch`, 150 KiB musl ELF, 0 .so deps)
        ├── daemon.c  ── poll() on Hyprland .socket2.sock + $XDG_RUNTIME_DIR/ogrewatch.sock (312 KiB RSS)
        ├── gpu.c     ── /sys/class/drm + cgroup v2 dmem.capacity/dmem.current + on-demand nvidia-smi probe
        ├── game.c    ── /proc + cgroup scope game detection, ~/.config/ogrewatch/games/*.json evaluator
        ├── sys.c     ── Hyprland IPC, kernel VM/THP/sched_ext/ntsync, Btrfs BDI, FS_IOC_GETFLAGS, /dev/shm, optional shader-rewarm
        └── doctor.c  ── adaptive system checks + shader warmth + dynamic per-game checklists + omarchy-agent-prompt handoff
```

## 📄 License

[MIT](LICENSE)
