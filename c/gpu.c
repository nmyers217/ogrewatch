#define _GNU_SOURCE
#include "ogrewatch.h"

#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *vendor_name_from_id(uint32_t vid) {
    switch (vid) {
        case 0x10de: return "nvidia";
        case 0x1002: return "amd";
        case 0x8086: return "intel";
        default:     return "other";
    }
}

/* Match a dmem key like "nvidia/00000000:01:00.0/vidmem" or "drm/0000:06:00.0/vram"
 * against a PCI BDF like "0000:01:00.0" by comparing bus:dev.func suffix ("01:00.0"). */
static bool dmem_key_matches_bdf(const char *key, const char *bdf) {
    if (!key || !bdf || !bdf[0])
        return false;
    const char *colon = strchr(bdf, ':');
    const char *needle = colon ? (colon + 1) : bdf; /* e.g. "01:00.0" */
    const char *hit = strstr(key, needle);
    if (!hit)
        return false;
    /* Ensure preceded by ':' and followed by '/' */
    if (hit == key || *(hit - 1) != ':')
        return false;
    char after = hit[strlen(needle)];
    return after == '/' || after == '\0';
}

static void parse_dmem_kv_for_gpus(const char *path, ow_status_t *st, bool is_capacity) {
    char buf[4096];
    if (!ow_read_file(path, buf, sizeof(buf)))
        return;

    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char key[128];
        unsigned long long val = 0;
        if (sscanf(line, "%127s %llu", key, &val) != 2)
            continue;
        for (size_t i = 0; i < st->gpu_count; i++) {
            if (dmem_key_matches_bdf(key, st->gpus[i].pci_bdf)) {
                if (!st->gpus[i].dmem_key[0])
                    snprintf(st->gpus[i].dmem_key, sizeof(st->gpus[i].dmem_key), "%s", key);
                if (is_capacity) {
                    if (st->gpus[i].vram_total_bytes == 0 || val > st->gpus[i].vram_total_bytes)
                        st->gpus[i].vram_total_bytes = (uint64_t)val;
                } else {
                    if (st->gpus[i].vram_used_bytes == 0 || st->gpus[i].vendor_id == 0x10de)
                        st->gpus[i].vram_used_bytes = (uint64_t)val;
                }
            }
        }
    }
}

static void find_render_node_for_bdf(const char *bdf, char *out, size_t cap) {
    out[0] = '\0';
    DIR *d = opendir("/sys/class/drm");
    if (!d)
        return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "renderD", 7) != 0)
            continue;
        char linkp[OW_MAX_PATH], target[OW_MAX_PATH];
        snprintf(linkp, sizeof(linkp), "/sys/class/drm/%s/device", de->d_name);
        ssize_t n = readlink(linkp, target, sizeof(target) - 1);
        if (n <= 0)
            continue;
        target[n] = '\0';
        const char *base = strrchr(target, '/');
        base = base ? (base + 1) : target;
        if (strcmp(base, bdf) == 0) {
            snprintf(out, cap, "%s", de->d_name);
            break;
        }
    }
    closedir(d);
}

void ow_discover_gpus(ow_status_t *st) {
    st->gpu_count = 0;
    st->dgpu_idx  = -1;
    st->igpu_idx  = -1;

    DIR *d = opendir("/sys/class/drm");
    if (!d)
        return;

    struct dirent *de;
    while ((de = readdir(d)) != NULL && st->gpu_count < OW_MAX_GPUS) {
        if (strncmp(de->d_name, "card", 4) != 0)
            continue;
        if (strchr(de->d_name, '-') != NULL)
            continue; /* skip connector entries like card1-HDMI-A-1 */
        if (!isdigit((unsigned char)de->d_name[4]))
            continue;

        char dev_link[OW_MAX_PATH], target[OW_MAX_PATH], p[OW_MAX_PATH];
        snprintf(dev_link, sizeof(dev_link), "/sys/class/drm/%s/device", de->d_name);
        ssize_t n = readlink(dev_link, target, sizeof(target) - 1);
        if (n <= 0)
            continue;
        target[n] = '\0';
        const char *bdf = strrchr(target, '/');
        bdf = bdf ? (bdf + 1) : target;

        uint32_t vid = 0, did = 0;
        snprintf(p, sizeof(p), "%s/vendor", dev_link);
        if (!ow_read_hex_u32(p, &vid))
            continue;
        snprintf(p, sizeof(p), "%s/device", dev_link);
        ow_read_hex_u32(p, &did);

        ow_gpu_t *g = &st->gpus[st->gpu_count++];
        memset(g, 0, sizeof(*g));
        snprintf(g->card_name, sizeof(g->card_name), "%s", de->d_name);
        snprintf(g->pci_bdf, sizeof(g->pci_bdf), "%s", bdf);
        find_render_node_for_bdf(bdf, g->render_name, sizeof(g->render_name));
        g->vendor_id = vid;
        g->device_id = did;
        snprintf(g->vendor_name, sizeof(g->vendor_name), "%s", vendor_name_from_id(vid));

        uint64_t bv = 0;
        snprintf(p, sizeof(p), "%s/boot_vga", dev_link);
        if (ow_read_u64(p, &bv))
            g->boot_vga = (int)bv;

        snprintf(p, sizeof(p), "%s/mem_info_vram_total", dev_link);
        ow_read_u64(p, &g->vram_total_bytes);
        snprintf(p, sizeof(p), "%s/mem_info_vram_used", dev_link);
        ow_read_u64(p, &g->vram_used_bytes);
        snprintf(p, sizeof(p), "%s/mem_info_gtt_total", dev_link);
        ow_read_u64(p, &g->gtt_total_bytes);
        snprintf(p, sizeof(p), "%s/mem_info_gtt_used", dev_link);
        ow_read_u64(p, &g->gtt_used_bytes);
    }
    closedir(d);

    /* Overlay kernel dmem.capacity & dmem.current (gives live NVIDIA VRAM with 0 NVML!) */
    parse_dmem_kv_for_gpus("/sys/fs/cgroup/dmem.capacity", st, true);
    parse_dmem_kv_for_gpus("/sys/fs/cgroup/dmem.current", st, false);

    /* Classify dGPU vs iGPU dynamically by largest VRAM capacity / vendor */
    if (st->gpu_count == 1) {
        st->dgpu_idx = 0;
        snprintf(st->gpus[0].role, sizeof(st->gpus[0].role), "dgpu");
        return;
    }

    int best_dgpu = -1;
    uint64_t best_vram = 0;
    for (size_t i = 0; i < st->gpu_count; i++) {
        uint64_t score = st->gpus[i].vram_total_bytes;
        if (st->gpus[i].vendor_id == 0x10de && score == 0)
            score = 1ULL << 32; /* fallback if dmem not mounted */
        if (best_dgpu < 0 || score > best_vram) {
            best_vram = score;
            best_dgpu = (int)i;
        }
    }
    st->dgpu_idx = best_dgpu;

    for (size_t i = 0; i < st->gpu_count; i++) {
        if ((int)i == st->dgpu_idx) {
            snprintf(st->gpus[i].role, sizeof(st->gpus[i].role), "dgpu");
        } else {
            snprintf(st->gpus[i].role, sizeof(st->gpus[i].role), "igpu");
            if (st->igpu_idx < 0)
                st->igpu_idx = (int)i;
        }
    }
}

static bool parse_scope_dmem_file(const char *path, const ow_status_t *st, uint64_t *dgpu_out, uint64_t *igpu_out) {
    *dgpu_out = 0;
    *igpu_out = 0;
    char buf[1024];
    if (!ow_read_file(path, buf, sizeof(buf)))
        return false;

    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char key[128];
        unsigned long long val = 0;
        if (sscanf(line, "%127s %llu", key, &val) != 2)
            continue;
        if (st->dgpu_idx >= 0 && st->gpus[st->dgpu_idx].dmem_key[0] &&
            strcmp(key, st->gpus[st->dgpu_idx].dmem_key) == 0)
            *dgpu_out = (uint64_t)val;
        else if (st->igpu_idx >= 0 && st->gpus[st->igpu_idx].dmem_key[0] &&
                 strcmp(key, st->gpus[st->igpu_idx].dmem_key) == 0)
            *igpu_out = (uint64_t)val;
    }
    return (*dgpu_out > 0 || *igpu_out > 0);
}

static void walk_dmem_dir(const char *dir_path, const char *slice_name, ow_status_t *st, int depth) {
    if (depth > 6 || st->scope_count >= OW_MAX_SCOPES)
        return;

    DIR *d = opendir(dir_path);
    if (!d)
        return;

    size_t before = st->scope_count;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.')
            continue;
        char sub[OW_MAX_PATH];
        snprintf(sub, sizeof(sub), "%s/%s", dir_path, de->d_name);
        struct stat sb;
        if (stat(sub, &sb) != 0 || !S_ISDIR(sb.st_mode))
            continue;
        walk_dmem_dir(sub, slice_name, st, depth + 1);
    }
    closedir(d);

    /* Record this unit if no descendant already accounted for its dmem charge
     * (handles both leaf scopes and slices whose children don't have +dmem yet). */
    if (st->scope_count == before && depth > 0 && st->scope_count < OW_MAX_SCOPES) {
        char cur_path[OW_MAX_PATH];
        snprintf(cur_path, sizeof(cur_path), "%s/dmem.current", dir_path);
        uint64_t dg = 0, ig = 0;
        if (parse_scope_dmem_file(cur_path, st, &dg, &ig)) {
            const char *base = strrchr(dir_path, '/');
            base = base ? (base + 1) : dir_path;
            ow_scope_t *sc = &st->scopes[st->scope_count++];
            memset(sc, 0, sizeof(*sc));
            snprintf(sc->name, sizeof(sc->name), "%s", base);
            snprintf(sc->slice, sizeof(sc->slice), "%s", slice_name);
            sc->dgpu_bytes = dg;
            sc->igpu_bytes = ig;
        }
    }
}

static int cmp_scope_desc(const void *a, const void *b) {
    const ow_scope_t *sa = (const ow_scope_t *)a;
    const ow_scope_t *sb = (const ow_scope_t *)b;
    uint64_t ta = sa->dgpu_bytes + sa->igpu_bytes;
    uint64_t tb = sb->dgpu_bytes + sb->igpu_bytes;
    if (sb->dgpu_bytes != sa->dgpu_bytes)
        return (sb->dgpu_bytes > sa->dgpu_bytes) ? 1 : -1;
    return (tb > ta) ? 1 : (tb < ta ? -1 : 0);
}

void ow_scan_dmem_scopes(ow_status_t *st) {
    st->scope_count = 0;
    unsigned uid = (unsigned)getuid();
    const char *slices[] = { "app.slice", "session.slice", "background.slice" };
    for (size_t i = 0; i < 3; i++) {
        char p[OW_MAX_PATH];
        snprintf(p, sizeof(p), "/sys/fs/cgroup/user.slice/user-%u.slice/user@%u.service/%s", uid, uid, slices[i]);
        walk_dmem_dir(p, slices[i], st, 0);
    }
    if (st->scope_count > 1)
        qsort(st->scopes, st->scope_count, sizeof(ow_scope_t), cmp_scope_desc);
}

static bool is_compositor_proc(const char *name) {
    return strstr(name, "Hyprland") != NULL ||
           strstr(name, "Xwayland") != NULL ||
           strstr(name, "kwin") != NULL ||
           strstr(name, "sway") != NULL ||
           strstr(name, "gnome-shell") != NULL;
}

static bool is_game_proc(int pid, const char *name) {
    if (strstr(name, ".exe") != NULL || strstr(name, "steamapps/common") != NULL)
        return true;
    char cgpath[64], buf[256];
    snprintf(cgpath, sizeof(cgpath), "/proc/%d/cgroup", pid);
    if (ow_read_file(cgpath, buf, sizeof(buf))) {
        if (strstr(buf, "app-steam-app") != NULL || strstr(buf, "gamemode") != NULL)
            return true;
    }
    return false;
}

void ow_probe_nvidia_gpu(ow_gpu_probe_t *pr) {
    memset(pr, 0, sizeof(*pr));

    /* 1. Single fast query for temp, power, clocks, SM, mem, FB */
    const char *const q_argv[] = {
        "nvidia-smi",
        "--query-gpu=temperature.gpu,power.draw,clocks.gr,clocks.mem,utilization.gpu,utilization.memory,memory.used,memory.total",
        "--format=csv,noheader,nounits",
        NULL
    };
    char out[4096];
    if (!ow_run_cmd_capture(q_argv, out, sizeof(out), 2500))
        return;

    double temp = 0.0, pwr = 0.0;
    int pclk = 0, mclk = 0, sm = 0, memu = 0;
    unsigned long long fbu = 0, fbt = 0;
    if (sscanf(out, "%lf, %lf, %d, %d, %d, %d, %llu, %llu",
               &temp, &pwr, &pclk, &mclk, &sm, &memu, &fbu, &fbt) < 8)
        return;

    pr->available    = true;
    pr->temp_c       = (int)(temp + 0.5);
    pr->power_w      = pwr;
    pr->pclk_mhz     = pclk;
    pr->mclk_mhz     = mclk;
    pr->sm_pct       = sm;
    pr->mem_pct      = memu;
    pr->fb_used_mib  = (uint64_t)fbu;
    pr->fb_total_mib = (uint64_t)fbt;

    /* 2. Single 1-sample dmon for BAR1 + live PCIe rxpci/txpci spillover! */
    const char *const dmon_argv[] = { "nvidia-smi", "dmon", "-s", "mt", "-c", "1", NULL };
    if (ow_run_cmd_capture(dmon_argv, out, sizeof(out), 2500)) {
        char *save = NULL;
        for (char *line = strtok_r(out, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            ow_trim(line);
            if (!line[0] || line[0] == '#')
                continue;
            int idx = 0, fb = 0, bar1 = 0, ccpm = 0, rx = 0, tx = 0;
            if (sscanf(line, "%d %d %d %d %d %d", &idx, &fb, &bar1, &ccpm, &rx, &tx) >= 6) {
                pr->bar1_mib   = (uint64_t)bar1;
                pr->rxpci_mb_s = rx;
                pr->txpci_mb_s = tx;
                break;
            }
        }
    }

    /* Spillover heuristic:
     * 1) Classic high-VRAM spillover: rxpci >= 400 MB/s while total VRAM >= 82% full.
     * 2) Sysmem-resident active GPU buffers/RTs at ANY VRAM % (e.g. unrecovered post-spike
     *    fallback allocations): rxpci >= 1500 MB/s, OR bi-directional rxpci >= 1000 && txpci >= 250
     *    (normal DX12 no_upload_hvv legitimately streams ~750-1050 MB/s rxpci + ~120-175 MB/s txpci at 99% SM). */
    if (pr->fb_total_mib > 0) {
        uint64_t vram_pct = pr->fb_used_mib * 100 / pr->fb_total_mib;
        if ((pr->rxpci_mb_s >= 400 && vram_pct >= 82) ||
            pr->rxpci_mb_s >= 1500 ||
            (pr->rxpci_mb_s >= 1000 && pr->txpci_mb_s >= 250)) {
            pr->spillover_detected = true;
        }
    }

    /* 3. Per-process VRAM table from standard nvidia-smi output (includes G + C+G!) */
    const char *const proc_argv[] = { "nvidia-smi", NULL };
    char pout[16384];
    if (ow_run_cmd_capture(proc_argv, pout, sizeof(pout), 2500)) {
        bool in_procs = false;
        char *save = NULL;
        for (char *line = strtok_r(pout, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            if (strstr(line, "Processes:") != NULL) {
                in_procs = true;
                continue;
            }
            if (!in_procs || line[0] != '|')
                continue;
            /* Format: |  0  N/A  N/A  1236771  G  Hyprland  211MiB | */
            int gpu_i = 0, pid = 0;
            char gi[16], ci[16], type[16], rest[256];
            if (sscanf(line, "| %d %15s %15s %d %15s %255[^\n]", &gpu_i, gi, ci, &pid, type, rest) == 6) {
                char *mib = strstr(rest, "MiB");
                if (!mib)
                    continue;
                /* Walk backwards from "MiB" to find the VRAM number */
                char *num_end = mib;
                while (num_end > rest && isspace((unsigned char)*(num_end - 1)))
                    num_end--;
                char *num_start = num_end;
                while (num_start > rest && isdigit((unsigned char)*(num_start - 1)))
                    num_start--;
                if (num_start == num_end)
                    continue;
                uint64_t vram = (uint64_t)strtoull(num_start, NULL, 10);
                *num_start = '\0';
                ow_trim(rest);
                if (pr->proc_count < OW_MAX_PROCS) {
                    ow_gpu_proc_t *gp = &pr->procs[pr->proc_count++];
                    gp->pid = pid;
                    snprintf(gp->name, sizeof(gp->name), "%s", rest);
                    gp->vram_mib = vram;
                    gp->is_compositor = is_compositor_proc(rest);
                    gp->is_game = is_game_proc(pid, rest);
                }
            }
        }
    }
}
