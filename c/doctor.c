#define _GNU_SOURCE
#include "ogrewatch.h"

#include <stdlib.h>
#include <string.h>

void ow_add_check(ow_doctor_t *doc, const char *id, const char *title,
                  ow_severity_t sev, const char *detail, const char *hint) {
    if (doc->count >= OW_MAX_CHECKS)
        return;
    ow_check_t *c = &doc->checks[doc->count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->id, sizeof(c->id), "%s", id);
    snprintf(c->title, sizeof(c->title), "%s", title);
    c->sev = sev;
    snprintf(c->detail, sizeof(c->detail), "%s", detail ? detail : "");
    snprintf(c->hint, sizeof(c->hint), "%s", hint ? hint : "");
    if (sev == OW_PASS) doc->n_pass++;
    else if (sev == OW_WARN) doc->n_warn++;
    else doc->n_fail++;
}

static void add_check(ow_doctor_t *doc, const char *id, const char *title,
                      ow_severity_t sev, const char *detail, const char *hint) {
    ow_add_check(doc, id, title, sev, detail, hint);
}

static const char *sev_str(ow_severity_t s) {
    switch (s) {
        case OW_PASS: return "pass";
        case OW_WARN: return "warn";
        default:      return "fail";
    }
}

void ow_run_doctor(const ow_status_t *st, const ow_gpu_probe_t *probe, ow_doctor_t *doc) {
    memset(doc, 0, sizeof(*doc));
    char det[256];

    /* 1. cgroup v2 dmem delegation */
    if (st->dmem_delegated) {
        add_check(doc, "dmem_delegation", "cgroup v2 dmem delegation", OW_PASS,
                  "dmem controller delegated into user app.slice", "");
    } else {
        add_check(doc, "dmem_delegation", "cgroup v2 dmem delegation", OW_WARN,
                  "dmem not delegated to user app.slice",
                  "Run /usr/local/bin/dmem-delegate and verify user@.service.d/40-dmem-delegate.conf");
    }

    /* 2. Hybrid iGPU desktop offload */
    if (st->igpu_idx >= 0 && st->dgpu_idx >= 0) {
        if (st->hybrid_env_active) {
            const ow_gpu_t *ig = &st->gpus[st->igpu_idx];
            snprintf(det, sizeof(det), "Desktop default on %s iGPU (%llu/%llu MiB VRAM, %llu MiB GTT)",
                     ig->vendor_name,
                     (unsigned long long)(ig->vram_used_bytes >> 20),
                     (unsigned long long)(ig->vram_total_bytes >> 20),
                     (unsigned long long)(ig->gtt_used_bytes >> 20));
            add_check(doc, "hybrid_offload", "Hybrid iGPU desktop offload", OW_PASS, det, "");
        } else {
            add_check(doc, "hybrid_offload", "Hybrid iGPU desktop offload", OW_WARN,
                      "Secondary iGPU detected but desktop EGL/DRI_PRIME offload is not active",
                      "Enable dynamic Mesa iGPU env defaults in ~/.config/hypr/hyprland.lua");
        }
    } else {
        add_check(doc, "hybrid_offload", "Hybrid iGPU desktop offload", OW_PASS,
                  "Single-GPU system (hybrid offload not applicable)", "");
    }

    /* 3. Hyprland external-only DMA-BUF support (required for AMD/Intel iGPU -> NVIDIA compositor) */
    if (st->igpu_idx >= 0 && st->dgpu_idx >= 0 && st->gpus[st->dgpu_idx].vendor_id == 0x10de) {
        if (ow_check_hyprland_external_dmabuf()) {
            add_check(doc, "hyprland_dmabuf", "Hyprland external DMA-BUF patch", OW_PASS,
                      "GL_TEXTURE_EXTERNAL_OES linear DMA-BUF patch active", "");
        } else {
            add_check(doc, "hyprland_dmabuf", "Hyprland external DMA-BUF patch", OW_FAIL,
                      "Stock Hyprland binary detected (missing isDmaExternalOnly — iGPU clients render blank)",
                      "Install a Hyprland build with external_only DMA-BUF (GL_TEXTURE_EXTERNAL_OES) support");
        }
    }

    /* 3b. Hyprland NVIDIA Wayland + VRR gaming options */
    {
        char hdet[256], hhint[256];
        ow_severity_t hs = ow_check_hyprland_gaming(hdet, sizeof(hdet), hhint, sizeof(hhint));
        add_check(doc, "hyprland_gaming", "Hyprland VRR & cursor rules", hs, hdet, hhint);
    }

    /* 4. Stray desktop apps on dGPU + spillover check */
    if (probe && probe->available) {
        int stray_cnt = 0;
        uint64_t stray_mib = 0;
        char stray_names[160] = "";
        for (size_t i = 0; i < probe->proc_count; i++) {
            const ow_gpu_proc_t *gp = &probe->procs[i];
            if (gp->is_compositor || gp->is_game || gp->vram_mib < 20 ||
                strstr(gp->name, "fossilize_replay") != NULL)
                continue;
            stray_cnt++;
            stray_mib += gp->vram_mib;
            const char *base = strrchr(gp->name, '/');
            base = base ? (base + 1) : gp->name;
            if (strlen(stray_names) + strlen(base) + 16 < sizeof(stray_names)) {
                if (stray_names[0]) strcat(stray_names, ", ");
                char item[64];
                snprintf(item, sizeof(item), "%.24s(%lluM)", base, (unsigned long long)gp->vram_mib);
                strcat(stray_names, item);
            }
        }
        if (stray_cnt == 0) {
            snprintf(det, sizeof(det), "Clean dGPU (%llu/%llu MiB used, BAR1 %llu MiB)",
                     (unsigned long long)probe->fb_used_mib,
                     (unsigned long long)probe->fb_total_mib,
                     (unsigned long long)probe->bar1_mib);
            add_check(doc, "dgpu_stray_apps", "dGPU desktop cleanliness", OW_PASS, det, "");
        } else {
            snprintf(det, sizeof(det), "%d non-game app(s) using %llu MiB on dGPU: %s",
                     stray_cnt, (unsigned long long)stray_mib, stray_names);
            add_check(doc, "dgpu_stray_apps", "dGPU desktop cleanliness", OW_WARN, det,
                      "Restart those apps so they inherit the iGPU desktop environment");
        }

        bool game_focused = (st->game.running && st->game.focused) || st->focus.is_game;
        if (probe->spillover_detected && game_focused) {
            snprintf(det, sizeof(det), "PCIe spillover active! rxpci=%d txpci=%d MB/s at %llu/%llu MiB VRAM (%d MHz, %d%% SM)",
                     probe->rxpci_mb_s, probe->txpci_mb_s,
                     (unsigned long long)probe->fb_used_mib,
                     (unsigned long long)probe->fb_total_mib,
                     probe->pclk_mhz, probe->sm_pct);
            add_check(doc, "vram_spillover", "dGPU VRAM & PCIe spillover", OW_FAIL, det,
                      "Active GPU resources are thrashing over PCIe; close background dGPU consumers or restart game");
        } else {
            uint64_t pct = probe->fb_total_mib ? (probe->fb_used_mib * 100 / probe->fb_total_mib) : 0;
            snprintf(det, sizeof(det), "%llu/%llu MiB (%llu%%), rxpci=%d txpci=%d MB/s%s, BAR1=%llu MiB, %d°C",
                     (unsigned long long)probe->fb_used_mib,
                     (unsigned long long)probe->fb_total_mib,
                     (unsigned long long)pct,
                     probe->rxpci_mb_s, probe->txpci_mb_s,
                     (probe->spillover_detected && !game_focused) ? " (unfocused/compositor)" : "",
                     (unsigned long long)probe->bar1_mib,
                     probe->temp_c);
            add_check(doc, "vram_spillover", "dGPU VRAM & PCIe spillover",
                      pct >= 84 ? OW_WARN : OW_PASS, det,
                      pct >= 84 ? "Approaching VRAM threshold — monitor rxpci closely" : "");
        }
    } else if (st->dgpu_idx >= 0) {
        const ow_gpu_t *dg = &st->gpus[st->dgpu_idx];
        uint64_t used_m = dg->vram_used_bytes >> 20;
        uint64_t tot_m  = dg->vram_total_bytes >> 20;
        uint64_t pct    = tot_m ? (used_m * 100 / tot_m) : 0;
        snprintf(det, sizeof(det), "%llu/%llu MiB (%llu%% via dmem)",
                 (unsigned long long)used_m, (unsigned long long)tot_m, (unsigned long long)pct);
        add_check(doc, "vram_headroom", "dGPU VRAM headroom", pct >= 84 ? OW_WARN : OW_PASS, det,
                  pct >= 84 ? "Run `ogrewatch gpu-probe` to inspect rxpci spillover and per-PID VRAM" : "");
    }

    /* 5. Kernel scheduler, VM tunables, THP & ntsync */
    {
        char kdet[256], khint[256];
        ow_severity_t ks = ow_check_kernel_vm(kdet, sizeof(kdet), khint, sizeof(khint));
        add_check(doc, "kernel_vm_sched", "Kernel VM, EEVDF & ntsync", ks, kdet, khint);
    }

    /* 5b. Btrfs BDI read_ahead_kb */
    int max_ra = 0, btrfs_cnt = 0;
    if (ow_check_btrfs_readahead(&max_ra, &btrfs_cnt) > 0) {
        if (max_ra <= 256) {
            snprintf(det, sizeof(det), "%d Btrfs BDI(s) at <= %d KiB (no 4 MiB read amplification)", btrfs_cnt, max_ra);
            add_check(doc, "btrfs_readahead", "Btrfs readahead tuning", OW_PASS, det, "");
        } else {
            snprintf(det, sizeof(det), "Btrfs BDI read_ahead_kb regressed to %d KiB!", max_ra);
            add_check(doc, "btrfs_readahead", "Btrfs readahead tuning", OW_FAIL, det,
                      "Check /etc/tmpfiles.d/99-btrfs-readahead.conf & /etc/udev/rules.d/99-btrfs-readahead.rules (target: 128 KiB)");
        }
    }

    /* 6. zram0 disabled + zswap awareness (keep full RAM unpinned on <=16 GiB gaming machines) */
    if (!ow_check_zram_active()) {
        char zcomp[32];
        int zpct = 0;
        if (ow_check_zswap(zcomp, sizeof(zcomp), &zpct)) {
            snprintf(det, sizeof(det), "zram0 inactive; bounded zswap active (%s, max %d%% RAM) in front of disk swap",
                     zcomp, zpct);
            add_check(doc, "zram_disabled", "Swap / zram0 configuration", OW_PASS, det, "");
        } else {
            add_check(doc, "zram_disabled", "Swap / zram0 configuration", OW_PASS,
                      "zram0 inactive (disk swap handles cold overflow with 0 MiB pinned RAM)", "");
        }
    } else {
        add_check(doc, "zram_disabled", "Swap / zram0 configuration", OW_WARN,
                  "/dev/zram0 is active and pinning host RAM",
                  "Disable via /etc/systemd/zram-generator.conf.d/90-omarchy.conf -> /dev/null if using NVMe swapfile");
    }

    /* 6b. Universal Wayland Proton Steam overlay guard for unprofiled running games */
    if (st->game.running && !st->game.has_profile && st->game.pid > 0 &&
        strcmp(st->game.stack_runtime, "Proton") == 0 &&
        strcmp(st->game.stack_display, "Wayland") == 0) {
        char hits[180];
        if (ow_check_wayland_steam_overlay(st->game.pid, hits, sizeof(hits))) {
            snprintf(det, sizeof(det), "Injected into Wayland Proton PID %d: %s", st->game.pid, hits);
            add_check(doc, "wayland_steam_overlay", "Wayland Steam overlay guard", OW_FAIL, det,
                      "Add LD_PRELOAD= DISABLE_WINE_WAYLAND_STEAM_OVERLAY_LAYER=1 to Steam launch options (avoids vkQueuePresentKHR IPC futex stalls)");
        } else {
            snprintf(det, sizeof(det), "Clean Wayland Proton PID %d (no gameoverlayrenderer / GE Wayland overlay)", st->game.pid);
            add_check(doc, "wayland_steam_overlay", "Wayland Steam overlay guard", OW_PASS, det, "");
        }
    }

    /* 7. Orphaned cgroup memory.low on app.slice */
    uint64_t app_mlow = 0;
    if (ow_check_app_memory_low(&app_mlow)) {
        if (app_mlow == 0) {
            add_check(doc, "app_memory_low", "app.slice memory.low guard", OW_PASS,
                      "app.slice memory.low = 0 (cold file cache not pinned above compositor)", "");
        } else {
            snprintf(det, sizeof(det), "app.slice memory.low = %llu MiB (protects cold cache over compositor!)",
                     (unsigned long long)(app_mlow >> 20));
            add_check(doc, "app_memory_low", "app.slice memory.low guard", OW_FAIL, det,
                      "Remove stale MemoryLow drop-ins from user.control / app.slice.d");
        }
    }

    /* 8. Orphaned Steam /dev/shm files */
    if (st->shm.orphan_count == 0) {
        add_check(doc, "dev_shm_orphans", "Orphaned /dev/shm leaks", OW_PASS,
                  "0 orphaned u<uid>-Shm_* files in /dev/shm", "");
    } else {
        uint64_t mib = st->shm.orphan_bytes >> 20;
        snprintf(det, sizeof(det), "%d orphaned file(s) leaking %llu MiB in /dev/shm",
                 st->shm.orphan_count, (unsigned long long)mib);
        add_check(doc, "dev_shm_orphans", "Orphaned /dev/shm leaks",
                  mib >= 64 ? OW_WARN : OW_PASS, det,
                  "Run `ogrewatch clean-shm` to reclaim leaked /dev/shm memory");
    }

    /* 9. NoCoW (+C) shader caches & global shader cache env */
    const char *home = getenv("HOME");
    if (home && home[0]) {
        char p1[OW_MAX_PATH], p2[OW_MAX_PATH];
        snprintf(p1, sizeof(p1), "%s/.cache/nvidia", home);
        snprintf(p2, sizeof(p2), "%s/.cache/nvidia/GLCache", home);
        int c1 = ow_check_nocow(p1);
        int c2 = ow_check_nocow(p2);
        bool env_ok = ow_check_global_shader_cache_env();
        if (c1 == 1 && (c2 == 1 || c2 == -1) && env_ok) {
            add_check(doc, "nocow_caches", "NoCoW (+C) & 10 GiB shader cache", OW_PASS,
                      "~/.cache/nvidia (+ GLCache) NoCoW (+C), skip-cleanup active", "");
        } else if (c1 == 0 || c2 == 0) {
            add_check(doc, "nocow_caches", "NoCoW (+C) & 10 GiB shader cache", OW_WARN,
                      "~/.cache/nvidia or GLCache is missing NoCoW (+C) attribute",
                      "Run `chattr +C ~/.cache/nvidia ~/.cache/nvidia/GLCache` and copy/replace existing files");
        } else if (!env_ok) {
            add_check(doc, "nocow_caches", "NoCoW (+C) & 10 GiB shader cache", OW_WARN,
                      "Global __GL_SHADER_DISK_CACHE_SKIP_CLEANUP=1 not detected",
                      "Check ~/.config/uwsm/env.d/20-gpu");
        }
    }

    /* 10. System PSI & RAM pressure */
    uint64_t avail_m = st->sys.mem_avail_kib >> 10;
    if (st->sys.psi_mem_10 >= 5.0 || st->sys.psi_io_10 >= 10.0 || avail_m < 1024) {
        snprintf(det, sizeof(det), "MemAvail %llu MiB | PSI cpu=%.2f%% mem=%.2f%% io=%.2f%%",
                 (unsigned long long)avail_m, st->sys.psi_cpu_10, st->sys.psi_mem_10, st->sys.psi_io_10);
        add_check(doc, "sys_pressure", "System RAM & PSI stalls", OW_WARN, det,
                  "Elevated memory/IO pressure detected — check heavy browser tabs or swap churn");
    } else {
        snprintf(det, sizeof(det), "MemAvail %.1f GiB | PSI cpu=%.2f%% mem=%.2f%% io=%.2f%%",
                 (double)st->sys.mem_avail_kib / 1048576.0,
                 st->sys.psi_cpu_10, st->sys.psi_mem_10, st->sys.psi_io_10);
        add_check(doc, "sys_pressure", "System RAM & PSI stalls", OW_PASS, det, "");
    }

    /* 11. Platform profile, DKMS, fan daemon, nvidia-powerd & thermals */
    {
        bool is_nv = (st->dgpu_idx >= 0 && st->gpus[st->dgpu_idx].vendor_id == 0x10de);
        char pdet[256], phint[256];
        ow_severity_t ps = ow_check_power_and_cooling(&st->sys, is_nv, pdet, sizeof(pdet), phint, sizeof(phint));
        add_check(doc, "power_cooling", "Power, DKMS & cooling", ps, pdet, phint);
    }

    /* 12. PipeWire min-quantum */
    {
        int pw_q = 0;
        bool pw_ok = ow_check_pipewire_quantum(&pw_q);
        snprintf(det, sizeof(det), "PipeWire default.clock.min-quantum = %d", pw_q);
        if (!pw_ok || pw_q < 512) {
            add_check(doc, "audio_quantum", "PipeWire min-quantum", OW_WARN, det,
                      "Set default.clock.min-quantum = 1024 in ~/.config/pipewire/pipewire.conf.d/");
        } else {
            add_check(doc, "audio_quantum", "PipeWire min-quantum", OW_PASS, det, "");
        }
    }

    /* 13. Background services & Steam lean flags */
    {
        char bdet[256], bhint[256];
        ow_severity_t bs = ow_check_bg_services(bdet, sizeof(bdet), bhint, sizeof(bhint));
        add_check(doc, "bg_services", "Steam lean & background timers", bs, bdet, bhint);
    }

    /* 14. Optional shader-rewarm cache warmth (zero coupling if not installed) */
    if (st->shader_rewarm.available && st->shader_rewarm.total_games > 0) {
        const ow_shader_rewarm_t *sr = &st->shader_rewarm;
        uint64_t dead_mib = sr->dead_cache_bytes >> 20;
        if (sr->stale_games > 0) {
            snprintf(det, sizeof(det), "%d stale game(s) after GPU driver bump (%s)%s",
                     sr->stale_games,
                     sr->stale_names[0] ? sr->stale_names : "tracked",
                     dead_mib >= 64 ? " + dead old-driver cache" : "");
            add_check(doc, "shader_rewarm", "Shader cache warmth", OW_WARN, det,
                      "Run `shader-rewarm rewarm --all --prune-old` or click Rewarm");
        } else if (sr->unwarmed_games > 0) {
            snprintf(det, sizeof(det), "%d game(s) with recorded .foz not yet prewarmed (%s)",
                     sr->unwarmed_games,
                     sr->stale_names[0] ? sr->stale_names : "tracked");
            add_check(doc, "shader_rewarm", "Shader cache warmth", OW_WARN, det,
                      "Run `shader-rewarm rewarm --all --prune-old` or click Rewarm");
        } else if (dead_mib >= 256) {
            snprintf(det, sizeof(det), "%d/%d game(s) warm · %llu MiB dead old-driver cache reclaimable",
                     sr->warm_games, sr->total_games, (unsigned long long)dead_mib);
            add_check(doc, "shader_rewarm", "Shader cache warmth", OW_PASS, det,
                      "Run `shader-rewarm prune --all` to reclaim old-driver GLCache");
        } else {
            snprintf(det, sizeof(det), "%d/%d game(s) warm on active GPU driver",
                     sr->warm_games, sr->total_games);
            add_check(doc, "shader_rewarm", "Shader cache warmth", OW_PASS, det, "");
        }
    }
}

void ow_print_status_json(FILE *f, const ow_status_t *st) {
    fputs("{\n", f);
    fprintf(f, "  \"version\": \"%s\",\n", OW_VERSION);
    fprintf(f, "  \"daemon_running\": %s,\n", st->daemon_running ? "true" : "false");
    fprintf(f, "  \"dmem_delegated\": %s,\n", st->dmem_delegated ? "true" : "false");
    fprintf(f, "  \"hybrid_env_active\": %s,\n", st->hybrid_env_active ? "true" : "false");

    fputs("  \"gpus\": [\n", f);
    for (size_t i = 0; i < st->gpu_count; i++) {
        const ow_gpu_t *g = &st->gpus[i];
        fputs("    {", f);
        fputs("\"role\": ", f); ow_json_str(f, g->role);
        fputs(", \"vendor\": ", f); ow_json_str(f, g->vendor_name);
        fprintf(f, ", \"vendor_id\": \"0x%04x\", \"device_id\": \"0x%04x\"", g->vendor_id, g->device_id);
        fputs(", \"card\": ", f); ow_json_str(f, g->card_name);
        fputs(", \"render\": ", f); ow_json_str(f, g->render_name);
        fputs(", \"pci_bdf\": ", f); ow_json_str(f, g->pci_bdf);
        fputs(", \"dmem_key\": ", f); ow_json_str(f, g->dmem_key);
        fprintf(f, ", \"vram_used_mib\": %llu, \"vram_total_mib\": %llu",
                (unsigned long long)(g->vram_used_bytes >> 20),
                (unsigned long long)(g->vram_total_bytes >> 20));
        fprintf(f, ", \"gtt_used_mib\": %llu, \"gtt_total_mib\": %llu",
                (unsigned long long)(g->gtt_used_bytes >> 20),
                (unsigned long long)(g->gtt_total_bytes >> 20));
        fprintf(f, "}%s\n", (i + 1 < st->gpu_count) ? "," : "");
    }
    fputs("  ],\n", f);

    fputs("  \"scopes\": [\n", f);
    for (size_t i = 0; i < st->scope_count; i++) {
        const ow_scope_t *sc = &st->scopes[i];
        fputs("    {\"name\": ", f); ow_json_str(f, sc->name);
        fputs(", \"slice\": ", f); ow_json_str(f, sc->slice);
        fprintf(f, ", \"dgpu_mib\": %llu, \"igpu_mib\": %llu}%s\n",
                (unsigned long long)(sc->dgpu_bytes >> 20),
                (unsigned long long)(sc->igpu_bytes >> 20),
                (i + 1 < st->scope_count) ? "," : "");
    }
    fputs("  ],\n", f);

    fprintf(f, "  \"memory\": {\"total_mib\": %llu, \"avail_mib\": %llu, \"swap_used_mib\": %llu, \"swap_total_mib\": %llu},\n",
            (unsigned long long)(st->sys.mem_total_kib >> 10),
            (unsigned long long)(st->sys.mem_avail_kib >> 10),
            (unsigned long long)((st->sys.swap_total_kib - st->sys.swap_free_kib) >> 10),
            (unsigned long long)(st->sys.swap_total_kib >> 10));

    fprintf(f, "  \"psi\": {\"cpu_avg10\": %.2f, \"mem_avg10\": %.2f, \"io_avg10\": %.2f},\n",
            st->sys.psi_cpu_10, st->sys.psi_mem_10, st->sys.psi_io_10);

    fputs("  \"thermal\": {\"platform_profile\": ", f);
    ow_json_str(f, st->sys.platform_profile);
    fprintf(f, ", \"cpu_c\": %d, \"acpi_c\": %d},\n", st->sys.cpu_temp_c, st->sys.acpi_temp_c);

    fprintf(f, "  \"shm_orphans\": {\"count\": %d, \"bytes\": %llu, \"mib\": %llu},\n",
            st->shm.orphan_count,
            (unsigned long long)st->shm.orphan_bytes,
            (unsigned long long)(st->shm.orphan_bytes >> 20));

    fputs("  \"shader_rewarm\": {", f);
    fprintf(f, "\"available\": %s, \"bin\": ", st->shader_rewarm.available ? "true" : "false");
    ow_json_str(f, st->shader_rewarm.bin_path);
    fprintf(f, ", \"total\": %d, \"warm\": %d, \"stale\": %d, \"unwarmed\": %d, \"dead_cache_mib\": %llu, \"stale_names\": ",
            st->shader_rewarm.total_games,
            st->shader_rewarm.warm_games,
            st->shader_rewarm.stale_games,
            st->shader_rewarm.unwarmed_games,
            (unsigned long long)(st->shader_rewarm.dead_cache_bytes >> 20));
    ow_json_str(f, st->shader_rewarm.stale_names);
    fputs("},\n", f);

    fputs("  \"focus\": {", f);
    fprintf(f, "\"active\": %s, \"is_game\": %s, \"pid\": %d, \"class\": ",
            st->focus.active ? "true" : "false",
            st->focus.is_game ? "true" : "false",
            st->focus.pid);
    ow_json_str(f, st->focus.win_class);
    fputs(", \"title\": ", f);
    ow_json_str(f, st->focus.win_title);
    fputs(", \"cgroup\": ", f);
    ow_json_str(f, st->focus.cgroup_path);
    fprintf(f, ", \"dgpu_mib\": %llu},\n", (unsigned long long)(st->focus.dgpu_bytes >> 20));

    fputs("  \"game\": {", f);
    fprintf(f, "\"running\": %s, \"focused\": %s, \"pid\": %d, \"appid\": ",
            st->game.running ? "true" : "false",
            st->game.focused ? "true" : "false",
            st->game.pid);
    ow_json_str(f, st->game.appid);
    fputs(", \"name\": ", f); ow_json_str(f, st->game.name);
    fputs(", \"runtime\": ", f); ow_json_str(f, st->game.stack_runtime);
    fputs(", \"display\": ", f); ow_json_str(f, st->game.stack_display);
    fputs(", \"api\": ", f); ow_json_str(f, st->game.stack_api);
    fprintf(f, ", \"uptime_sec\": %llu, \"dgpu_mib\": %llu, \"peak_dgpu_mib\": %llu, \"rss_mib\": %llu, \"swap_mib\": %llu, \"threads\": %d, \"majflt\": %llu, \"read_mib\": %llu, \"profile_id\": ",
            (unsigned long long)st->game.uptime_sec,
            (unsigned long long)st->game.dgpu_vram_mib,
            (unsigned long long)st->game.peak_dgpu_mib,
            (unsigned long long)(st->game.rss_kib >> 10),
            (unsigned long long)(st->game.swap_kib >> 10),
            st->game.threads,
            (unsigned long long)st->game.majflt,
            (unsigned long long)(st->game.read_bytes >> 20));
    ow_json_str(f, st->game.profile_id);
    fprintf(f, ", \"log_errors\": %d, \"last_load\": ", st->game.log_error_count);
    ow_json_str(f, st->game.last_load_line);
    fputs("},\n", f);

    fputs("  \"profiles\": [\n", f);
    for (size_t i = 0; i < st->profile_count; i++) {
        const ow_profile_summary_t *ps = &st->profiles[i];
        fputs("    {\"id\": ", f); ow_json_str(f, ps->id);
        fputs(", \"name\": ", f); ow_json_str(f, ps->name);
        fputs(", \"appid\": ", f); ow_json_str(f, ps->appid);
        fprintf(f, ", \"pass\": %d, \"warn\": %d, \"fail\": %d}%s\n",
                ps->pass, ps->warn, ps->fail,
                (i + 1 < st->profile_count) ? "," : "");
    }
    fputs("  ]\n", f);
    fputs("}\n", f);
}

void ow_print_status_human(FILE *f, const ow_status_t *st) {
    fprintf(f, "ogrewatch v%s  |  dmem: %s  |  hybrid-igpu: %s\n",
            OW_VERSION,
            st->dmem_delegated ? "delegated" : "off",
            st->hybrid_env_active ? "active" : "off");
    for (size_t i = 0; i < st->gpu_count; i++) {
        const ow_gpu_t *g = &st->gpus[i];
        fprintf(f, "  [%s] %-6s %-6s (%s)  VRAM %llu / %llu MiB",
                g->role, g->vendor_name, g->card_name, g->pci_bdf,
                (unsigned long long)(g->vram_used_bytes >> 20),
                (unsigned long long)(g->vram_total_bytes >> 20));
        if (g->gtt_total_bytes > 0) {
            fprintf(f, "  |  GTT %llu / %llu MiB",
                    (unsigned long long)(g->gtt_used_bytes >> 20),
                    (unsigned long long)(g->gtt_total_bytes >> 20));
        }
        fputc('\n', f);
    }
    fprintf(f, "  RAM: %.1f / %.1f GiB avail  |  Swap used: %llu MiB  |  PSI: cpu %.2f%% mem %.2f%% io %.2f%%\n",
            (double)st->sys.mem_avail_kib / 1048576.0,
            (double)st->sys.mem_total_kib / 1048576.0,
            (unsigned long long)((st->sys.swap_total_kib - st->sys.swap_free_kib) >> 10),
            st->sys.psi_cpu_10, st->sys.psi_mem_10, st->sys.psi_io_10);
    fprintf(f, "  Thermal: profile=%s  CPU=%d°C  ACPI=%d°C  |  /dev/shm orphans: %d (%llu MiB)\n",
            st->sys.platform_profile, st->sys.cpu_temp_c, st->sys.acpi_temp_c,
            st->shm.orphan_count, (unsigned long long)(st->shm.orphan_bytes >> 20));
    if (st->focus.active) {
        fprintf(f, "  Focus: %s (pid %d%s, dGPU %llu MiB)\n",
                st->focus.win_class[0] ? st->focus.win_class : st->focus.win_title,
                st->focus.pid,
                st->focus.is_game ? ", GAME" : "",
                (unsigned long long)(st->focus.dgpu_bytes >> 20));
    }
    if (st->scope_count > 0) {
        fputs("  Active GPU scopes (dmem.current):\n", f);
        for (size_t i = 0; i < st->scope_count && i < 8; i++) {
            const ow_scope_t *sc = &st->scopes[i];
            fprintf(f, "    - %-42s  dGPU=%4llu MiB  iGPU=%4llu MiB\n",
                    sc->name,
                    (unsigned long long)(sc->dgpu_bytes >> 20),
                    (unsigned long long)(sc->igpu_bytes >> 20));
        }
    }
}

void ow_print_doctor_json(FILE *f, const ow_doctor_t *sys_doc, const ow_doctor_t *game_doc, const char *game_name) {
    int total_pass = sys_doc->n_pass + (game_doc ? game_doc->n_pass : 0);
    int total_warn = sys_doc->n_warn + (game_doc ? game_doc->n_warn : 0);
    int total_fail = sys_doc->n_fail + (game_doc ? game_doc->n_fail : 0);
    const char *overall = total_fail > 0 ? "fail" : (total_warn > 0 ? "warn" : "pass");
    fputs("{\n", f);
    fprintf(f, "  \"summary\": {\"status\": \"%s\", \"pass\": %d, \"warn\": %d, \"fail\": %d},\n",
            overall, total_pass, total_warn, total_fail);
    fprintf(f, "  \"system_summary\": {\"pass\": %d, \"warn\": %d, \"fail\": %d},\n",
            sys_doc->n_pass, sys_doc->n_warn, sys_doc->n_fail);
    fputs("  \"checks\": [\n", f);
    for (size_t i = 0; i < sys_doc->count; i++) {
        const ow_check_t *c = &sys_doc->checks[i];
        fputs("    {\"id\": ", f); ow_json_str(f, c->id);
        fputs(", \"title\": ", f); ow_json_str(f, c->title);
        fprintf(f, ", \"status\": \"%s\", \"detail\": ", sev_str(c->sev));
        ow_json_str(f, c->detail);
        fputs(", \"hint\": ", f);
        ow_json_str(f, c->hint);
        fprintf(f, "}%s\n", (i + 1 < sys_doc->count) ? "," : "");
    }
    fputs("  ],\n", f);
    if (game_doc && game_doc->count > 0) {
        const char *gsev = game_doc->n_fail > 0 ? "fail" : (game_doc->n_warn > 0 ? "warn" : "pass");
        fputs("  \"game_checklist\": {\"name\": ", f);
        ow_json_str(f, game_name ? game_name : "");
        fprintf(f, ", \"summary\": {\"status\": \"%s\", \"pass\": %d, \"warn\": %d, \"fail\": %d}, \"checks\": [\n",
                gsev, game_doc->n_pass, game_doc->n_warn, game_doc->n_fail);
        for (size_t i = 0; i < game_doc->count; i++) {
            const ow_check_t *c = &game_doc->checks[i];
            fputs("    {\"id\": ", f); ow_json_str(f, c->id);
            fputs(", \"title\": ", f); ow_json_str(f, c->title);
            fprintf(f, ", \"status\": \"%s\", \"detail\": ", sev_str(c->sev));
            ow_json_str(f, c->detail);
            fputs(", \"hint\": ", f);
            ow_json_str(f, c->hint);
            fprintf(f, "}%s\n", (i + 1 < game_doc->count) ? "," : "");
        }
        fputs("  ]}\n", f);
    } else {
        fputs("  \"game_checklist\": null\n", f);
    }
    fputs("}\n", f);
}

void ow_print_doctor_human(FILE *f, const ow_doctor_t *sys_doc, const ow_doctor_t *game_doc, const char *game_name) {
    int total_pass = sys_doc->n_pass + (game_doc ? game_doc->n_pass : 0);
    int total_warn = sys_doc->n_warn + (game_doc ? game_doc->n_warn : 0);
    int total_fail = sys_doc->n_fail + (game_doc ? game_doc->n_fail : 0);
    const char *overall = total_fail > 0 ? "FAIL" : (total_warn > 0 ? "WARN" : "PASS");
    fprintf(f, "ogrewatch doctor: %s (%d pass, %d warn, %d fail)\n",
            overall, total_pass, total_warn, total_fail);
    fputs("System checks:\n", f);
    for (size_t i = 0; i < sys_doc->count; i++) {
        const ow_check_t *c = &sys_doc->checks[i];
        const char *tag = c->sev == OW_PASS ? "[PASS]" : (c->sev == OW_WARN ? "[WARN]" : "[FAIL]");
        fprintf(f, "  %s %-34s %s\n", tag, c->title, c->detail);
        if (c->hint[0])
            fprintf(f, "         -> %s\n", c->hint);
    }
    if (game_doc && game_doc->count > 0) {
        fprintf(f, "Game checks (%s):\n", game_name ? game_name : "active");
        for (size_t i = 0; i < game_doc->count; i++) {
            const ow_check_t *c = &game_doc->checks[i];
            const char *tag = c->sev == OW_PASS ? "[PASS]" : (c->sev == OW_WARN ? "[WARN]" : "[FAIL]");
            fprintf(f, "  %s %-34s %s\n", tag, c->title, c->detail);
            if (c->hint[0])
                fprintf(f, "         -> %s\n", c->hint);
        }
    }
}

void ow_print_probe_json(FILE *f, const ow_gpu_probe_t *pr) {
    fputs("{\n", f);
    fprintf(f, "  \"available\": %s,\n", pr->available ? "true" : "false");
    fprintf(f, "  \"temp_c\": %d,\n", pr->temp_c);
    fprintf(f, "  \"power_w\": %.1f,\n", pr->power_w);
    fprintf(f, "  \"pclk_mhz\": %d,\n", pr->pclk_mhz);
    fprintf(f, "  \"mclk_mhz\": %d,\n", pr->mclk_mhz);
    fprintf(f, "  \"sm_pct\": %d,\n", pr->sm_pct);
    fprintf(f, "  \"mem_pct\": %d,\n", pr->mem_pct);
    fprintf(f, "  \"fb_used_mib\": %llu,\n", (unsigned long long)pr->fb_used_mib);
    fprintf(f, "  \"fb_total_mib\": %llu,\n", (unsigned long long)pr->fb_total_mib);
    fprintf(f, "  \"bar1_mib\": %llu,\n", (unsigned long long)pr->bar1_mib);
    fprintf(f, "  \"rxpci_mb_s\": %d,\n", pr->rxpci_mb_s);
    fprintf(f, "  \"txpci_mb_s\": %d,\n", pr->txpci_mb_s);
    fprintf(f, "  \"spillover_detected\": %s,\n", pr->spillover_detected ? "true" : "false");
    fputs("  \"procs\": [\n", f);
    for (size_t i = 0; i < pr->proc_count; i++) {
        const ow_gpu_proc_t *gp = &pr->procs[i];
        fputs("    {\"pid\": ", f);
        fprintf(f, "%d, \"name\": ", gp->pid);
        ow_json_str(f, gp->name);
        fprintf(f, ", \"vram_mib\": %llu, \"is_compositor\": %s, \"is_game\": %s}%s\n",
                (unsigned long long)gp->vram_mib,
                gp->is_compositor ? "true" : "false",
                gp->is_game ? "true" : "false",
                (i + 1 < pr->proc_count) ? "," : "");
    }
    fputs("  ]\n}\n", f);
}

void ow_print_probe_human(FILE *f, const ow_gpu_probe_t *pr) {
    if (!pr->available) {
        fputs("dGPU probe unavailable (nvidia-smi not found or no NVIDIA GPU).\n", f);
        return;
    }
    fprintf(f, "dGPU: %llu/%llu MiB  |  BAR1: %llu MiB  |  %d MHz  |  %.1f W  |  %d%% SM  |  %d°C\n",
            (unsigned long long)pr->fb_used_mib,
            (unsigned long long)pr->fb_total_mib,
            (unsigned long long)pr->bar1_mib,
            pr->pclk_mhz, pr->power_w, pr->sm_pct, pr->temp_c);
    fprintf(f, "PCIe: rxpci=%d MB/s  txpci=%d MB/s  |  spillover=%s\n",
            pr->rxpci_mb_s, pr->txpci_mb_s,
            pr->spillover_detected ? "DETECTED" : "none");
    for (size_t i = 0; i < pr->proc_count; i++) {
        const ow_gpu_proc_t *gp = &pr->procs[i];
        const char *kind = gp->is_game ? "game" : (gp->is_compositor ? "comp" : "app ");
        fprintf(f, "  [%s] pid %-7d  %4llu MiB  %s\n",
                kind, gp->pid, (unsigned long long)gp->vram_mib, gp->name);
    }
}
