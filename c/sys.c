#define _GNU_SOURCE
#include "ogrewatch.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

static double parse_psi_avg10(const char *path) {
    char buf[512];
    if (!ow_read_file(path, buf, sizeof(buf)))
        return 0.0;
    const char *p = strstr(buf, "avg10=");
    if (!p)
        return 0.0;
    return strtod(p + 6, NULL);
}

static void collect_temps(ow_sys_t *sys) {
    sys->cpu_temp_c  = -1;
    sys->acpi_temp_c = -1;

    DIR *d = opendir("/sys/class/hwmon");
    if (!d)
        return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "hwmon", 5) != 0)
            continue;
        char p[OW_MAX_PATH], name[64];
        snprintf(p, sizeof(p), "/sys/class/hwmon/%s/name", de->d_name);
        if (!ow_read_file(p, name, sizeof(name)))
            continue;
        ow_trim(name);

        uint64_t milli = 0;
        snprintf(p, sizeof(p), "/sys/class/hwmon/%s/temp1_input", de->d_name);
        if (!ow_read_u64(p, &milli))
            continue;
        int c = (int)(milli / 1000ULL);

        if (strcmp(name, "k10temp") == 0 || strcmp(name, "coretemp") == 0 || strcmp(name, "zenpower") == 0) {
            if (sys->cpu_temp_c < 0 || c > sys->cpu_temp_c)
                sys->cpu_temp_c = c;
        } else if (strcmp(name, "acpitz") == 0) {
            if (sys->acpi_temp_c < 0 || c > sys->acpi_temp_c)
                sys->acpi_temp_c = c;
        }
    }
    closedir(d);
}

void ow_collect_sys(ow_sys_t *sys) {
    memset(sys, 0, sizeof(*sys));
    sys->cpu_temp_c  = -1;
    sys->acpi_temp_c = -1;

    char buf[8192];
    if (ow_read_file("/proc/meminfo", buf, sizeof(buf))) {
        char *save = NULL;
        for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            unsigned long long v = 0;
            if (sscanf(line, "MemTotal: %llu kB", &v) == 1)
                sys->mem_total_kib = (uint64_t)v;
            else if (sscanf(line, "MemAvailable: %llu kB", &v) == 1)
                sys->mem_avail_kib = (uint64_t)v;
            else if (sscanf(line, "SwapTotal: %llu kB", &v) == 1)
                sys->swap_total_kib = (uint64_t)v;
            else if (sscanf(line, "SwapFree: %llu kB", &v) == 1)
                sys->swap_free_kib = (uint64_t)v;
        }
    }

    sys->psi_cpu_10 = parse_psi_avg10("/proc/pressure/cpu");
    sys->psi_mem_10 = parse_psi_avg10("/proc/pressure/memory");
    sys->psi_io_10  = parse_psi_avg10("/proc/pressure/io");

    if (ow_read_file("/sys/firmware/acpi/platform_profile", sys->platform_profile, sizeof(sys->platform_profile)))
        ow_trim(sys->platform_profile);
    else
        snprintf(sys->platform_profile, sizeof(sys->platform_profile), "unknown");

    collect_temps(sys);
}

static bool extract_json_str(const char *json, const char *key, char *out, size_t cap) {
    out[0] = '\0';
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(json, pat);
    if (!p)
        return false;
    p += strlen(pat);
    while (*p && isspace((unsigned char)*p))
        p++;
    if (*p != '"')
        return false;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < cap) {
        if (*p == '\\' && p[1]) {
            p++;
        }
        out[i++] = *p++;
    }
    out[i] = '\0';
    return true;
}

static bool extract_json_int(const char *json, const char *key, int *out) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(json, pat);
    if (!p)
        return false;
    p += strlen(pat);
    while (*p && isspace((unsigned char)*p))
        p++;
    if (!isdigit((unsigned char)*p) && *p != '-')
        return false;
    *out = (int)strtol(p, NULL, 10);
    return true;
}

void ow_collect_focus(ow_status_t *st) {
    memset(&st->focus, 0, sizeof(st->focus));
    char json[8192];
    if (!ow_hypr_query("j/activewindow", json, sizeof(json)))
        return;

    int pid = 0;
    if (!extract_json_int(json, "pid", &pid) || pid <= 0)
        return;

    st->focus.active = true;
    st->focus.pid    = pid;
    extract_json_str(json, "class", st->focus.win_class, sizeof(st->focus.win_class));
    extract_json_str(json, "title", st->focus.win_title, sizeof(st->focus.win_title));

    /* Check Hyprland "tags": [..., "game", ...] or steam_app_* class */
    const char *tags = strstr(json, "\"tags\":");
    if (tags) {
        const char *end = strchr(tags, ']');
        const char *g = strstr(tags, "\"game\"");
        if (g && (!end || g < end))
            st->focus.is_game = true;
    }
    if (strncmp(st->focus.win_class, "steam_app_", 10) == 0 ||
        strstr(st->focus.win_class, "gamescope") != NULL)
        st->focus.is_game = true;

    char cg_file[64], cg_buf[320];
    snprintf(cg_file, sizeof(cg_file), "/proc/%d/cgroup", pid);
    if (ow_read_file(cg_file, cg_buf, sizeof(cg_buf))) {
        char *p = strstr(cg_buf, "0::");
        if (p) {
            p += 3;
            char *nl = strchr(p, '\n');
            if (nl)
                *nl = '\0';
            snprintf(st->focus.cgroup_path, sizeof(st->focus.cgroup_path), "%s", p);
            if (strstr(p, "app-steam-app") != NULL)
                st->focus.is_game = true;

            if (st->dgpu_idx >= 0 && st->gpus[st->dgpu_idx].dmem_key[0]) {
                char dmem_p[OW_MAX_PATH], dm_buf[1024];
                snprintf(dmem_p, sizeof(dmem_p), "/sys/fs/cgroup%s/dmem.current", p);
                if (ow_read_file(dmem_p, dm_buf, sizeof(dm_buf))) {
                    char *save = NULL;
                    for (char *line = strtok_r(dm_buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
                        char key[128];
                        unsigned long long val = 0;
                        if (sscanf(line, "%127s %llu", key, &val) == 2 &&
                            strcmp(key, st->gpus[st->dgpu_idx].dmem_key) == 0) {
                            st->focus.dgpu_bytes = (uint64_t)val;
                            break;
                        }
                    }
                }
            }
        }
    }
}

/* Single-pass /proc scan: collect all /dev/shm/u<uid>-Shm_* names currently
 * referenced by any live process (via maps or fd symlinks). O(procs), <20 ms! */
#define OW_MAX_LIVE_SHM 256
typedef struct {
    char   names[OW_MAX_LIVE_SHM][128];
    size_t count;
} ow_live_shm_t;

static void live_shm_add(ow_live_shm_t *ls, const char *name) {
    for (size_t i = 0; i < ls->count; i++) {
        if (strcmp(ls->names[i], name) == 0)
            return;
    }
    if (ls->count < OW_MAX_LIVE_SHM) {
        snprintf(ls->names[ls->count++], sizeof(ls->names[0]), "%s", name);
    }
}

static bool live_shm_contains(const ow_live_shm_t *ls, const char *name) {
    for (size_t i = 0; i < ls->count; i++) {
        if (strcmp(ls->names[i], name) == 0)
            return true;
    }
    return false;
}

static bool collect_live_shm_refs(const char *full_prefix, ow_live_shm_t *ls) {
    memset(ls, 0, sizeof(*ls));
    DIR *proc = opendir("/proc");
    if (!proc)
        return false;

    size_t fplen = strlen(full_prefix);
    struct dirent *de;
    while ((de = readdir(proc)) != NULL) {
        if (!isdigit((unsigned char)de->d_name[0]))
            continue;

        char p[OW_MAX_PATH];
        snprintf(p, sizeof(p), "/proc/%s/maps", de->d_name);
        FILE *mf = fopen(p, "r");
        if (mf) {
            char line[512];
            while (fgets(line, sizeof(line), mf)) {
                char *hit = strstr(line, full_prefix);
                if (!hit)
                    continue;
                const char *name = hit + strlen("/dev/shm/");
                char clean[128];
                size_t k = 0;
                while (name[k] && !isspace((unsigned char)name[k]) && k + 1 < sizeof(clean)) {
                    clean[k] = name[k];
                    k++;
                }
                clean[k] = '\0';
                if (clean[0])
                    live_shm_add(ls, clean);
            }
            fclose(mf);
        }

        snprintf(p, sizeof(p), "/proc/%s/fd", de->d_name);
        DIR *fd_dir = opendir(p);
        if (fd_dir) {
            struct dirent *fde;
            while ((fde = readdir(fd_dir)) != NULL) {
                if (fde->d_name[0] == '.')
                    continue;
                char lpath[OW_MAX_PATH], target[OW_MAX_PATH];
                snprintf(lpath, sizeof(lpath), "%s/%s", p, fde->d_name);
                ssize_t n = readlink(lpath, target, sizeof(target) - 1);
                if (n > (ssize_t)fplen) {
                    target[n] = '\0';
                    if (strncmp(target, full_prefix, fplen) == 0) {
                        const char *name = target + strlen("/dev/shm/");
                        char clean[128];
                        size_t k = 0;
                        while (name[k] && !isspace((unsigned char)name[k]) && k + 1 < sizeof(clean)) {
                            clean[k] = name[k];
                            k++;
                        }
                        clean[k] = '\0';
                        if (clean[0])
                            live_shm_add(ls, clean);
                    }
                }
            }
            closedir(fd_dir);
        }
    }
    closedir(proc);
    return true;
}

void ow_scan_dev_shm(ow_shm_stats_t *shm, bool do_clean, int *cleaned_count, uint64_t *cleaned_bytes) {
    memset(shm, 0, sizeof(*shm));
    if (cleaned_count) *cleaned_count = 0;
    if (cleaned_bytes) *cleaned_bytes = 0;

    char prefix[32], full_prefix[48];
    snprintf(prefix, sizeof(prefix), "u%u-Shm_", (unsigned)getuid());
    snprintf(full_prefix, sizeof(full_prefix), "/dev/shm/%s", prefix);
    size_t plen = strlen(prefix);

    /* Quick pre-check: if no matching files exist in /dev/shm, skip /proc entirely! */
    DIR *d = opendir("/dev/shm");
    if (!d)
        return;

    bool any = false;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, prefix, plen) == 0) {
            any = true;
            break;
        }
    }
    if (!any) {
        closedir(d);
        return;
    }

    ow_live_shm_t live;
    if (!collect_live_shm_refs(full_prefix, &live)) {
        closedir(d);
        return;
    }

    rewinddir(d);
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, prefix, plen) != 0)
            continue;
        if (live_shm_contains(&live, de->d_name))
            continue;
        char full[OW_MAX_PATH];
        snprintf(full, sizeof(full), "/dev/shm/%s", de->d_name);
        struct stat sb;
        if (stat(full, &sb) != 0 || !S_ISREG(sb.st_mode))
            continue;

        shm->orphan_count++;
        shm->orphan_bytes += (uint64_t)sb.st_size;
        if (do_clean) {
            if (unlink(full) == 0) {
                if (cleaned_count) (*cleaned_count)++;
                if (cleaned_bytes) (*cleaned_bytes) += (uint64_t)sb.st_size;
            }
        }
    }
    closedir(d);
}

bool ow_check_dmem_delegated(void) {
    char p[OW_MAX_PATH], buf[256];
    unsigned uid = (unsigned)getuid();
    snprintf(p, sizeof(p), "/sys/fs/cgroup/user.slice/user-%u.slice/user@%u.service/app.slice/cgroup.subtree_control", uid, uid);
    if (!ow_read_file(p, buf, sizeof(buf)))
        return false;
    return strstr(buf, "dmem") != NULL;
}

bool ow_check_hybrid_env(void) {
    const char *egl   = getenv("__EGL_VENDOR_LIBRARY_FILENAMES");
    const char *prime = getenv("DRI_PRIME");
    if (egl && strstr(egl, "mesa") && prime && strcmp(prime, "1") == 0)
        return true;

    /* Fallback: check systemd --user environment via systemctl --user show-environment */
    const char *const argv[] = { "systemctl", "--user", "show-environment", NULL };
    char out[8192];
    if (ow_run_cmd_capture(argv, out, sizeof(out), 1500)) {
        if (strstr(out, "DRI_PRIME=1") != NULL && strstr(out, "mesa") != NULL)
            return true;
    }
    return false;
}

int ow_check_btrfs_readahead(int *max_kb, int *count) {
    *max_kb = 0;
    *count  = 0;
    DIR *d = opendir("/sys/class/bdi");
    if (!d)
        return 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "btrfs-", 6) != 0)
            continue;
        char p[OW_MAX_PATH];
        uint64_t kb = 0;
        snprintf(p, sizeof(p), "/sys/class/bdi/%s/read_ahead_kb", de->d_name);
        if (ow_read_u64(p, &kb)) {
            (*count)++;
            if ((int)kb > *max_kb)
                *max_kb = (int)kb;
        }
    }
    closedir(d);
    return *count;
}

bool ow_check_zram_active(void) {
    char buf[2048];
    if (!ow_read_file("/proc/swaps", buf, sizeof(buf)))
        return false;
    return strstr(buf, "/dev/zram") != NULL;
}

bool ow_check_zswap(char *comp_out, size_t comp_cap, int *max_pct_out) {
    if (comp_out && comp_cap > 0) comp_out[0] = '\0';
    if (max_pct_out) *max_pct_out = 0;
    char en[16];
    if (!ow_read_file("/sys/module/zswap/parameters/enabled", en, sizeof(en)))
        return false;
    ow_trim(en);
    if (en[0] != 'Y' && en[0] != 'y' && en[0] != '1')
        return false;
    if (comp_out && comp_cap > 0) {
        if (ow_read_file("/sys/module/zswap/parameters/compressor", comp_out, comp_cap))
            ow_trim(comp_out);
        else
            snprintf(comp_out, comp_cap, "unknown");
    }
    if (max_pct_out) {
        uint64_t pct = 0;
        if (ow_read_u64("/sys/module/zswap/parameters/max_pool_percent", &pct))
            *max_pct_out = (int)pct;
    }
    return true;
}

bool ow_check_app_memory_low(uint64_t *bytes_out) {
    *bytes_out = 0;
    char p[OW_MAX_PATH];
    unsigned uid = (unsigned)getuid();
    snprintf(p, sizeof(p), "/sys/fs/cgroup/user.slice/user-%u.slice/user@%u.service/app.slice/memory.low", uid, uid);
    return ow_read_u64(p, bytes_out);
}

bool ow_file_contains_bytes(const char *path, const char *needle) {
    if (!path || !needle || !needle[0])
        return false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    char buf[65536];
    size_t nlen = strlen(needle);
    if (nlen >= sizeof(buf)) {
        fclose(f);
        return false;
    }
    size_t carry = 0;
    bool found = false;
    for (;;) {
        size_t n = fread(buf + carry, 1, sizeof(buf) - carry, f);
        if (n == 0)
            break;
        size_t total = carry + n;
        if (memmem(buf, total, needle, nlen) != NULL) {
            found = true;
            break;
        }
        carry = (total >= nlen) ? nlen : total;
        memmove(buf, buf + total - carry, carry);
    }
    fclose(f);
    return found;
}

bool ow_files_differ(const char *path_a, const char *path_b) {
    struct stat sa, sb;
    if (stat(path_a, &sa) != 0 || stat(path_b, &sb) != 0)
        return false;
    if (sa.st_size != sb.st_size)
        return true;

    int fa = open(path_a, O_RDONLY | O_CLOEXEC);
    int fb = open(path_b, O_RDONLY | O_CLOEXEC);
    if (fa < 0 || fb < 0) {
        if (fa >= 0) close(fa);
        if (fb >= 0) close(fb);
        return false;
    }
    char ba[16384], bb[16384];
    bool diff = false;
    for (;;) {
        ssize_t na = read(fa, ba, sizeof(ba));
        ssize_t nb = read(fb, bb, sizeof(bb));
        if (na != nb) {
            diff = true;
            break;
        }
        if (na <= 0)
            break;
        if (memcmp(ba, bb, (size_t)na) != 0) {
            diff = true;
            break;
        }
    }
    close(fa);
    close(fb);
    return diff;
}

bool ow_check_hyprland_external_dmabuf(void) {
    char out[2048];
    if (ow_hypr_query("version", out, sizeof(out))) {
        if (strstr(out, "external-only-dmabuf") != NULL)
            return true;
    }
    /* Also check binary symbol table for isDmaExternalOnly (works even if branch renamed) */
    return ow_file_contains_bytes("/usr/bin/Hyprland", "isDmaExternalOnly");
}

static bool hypr_opt_int(const char *opt, int *out) {
    char cmd[128], json[512];
    snprintf(cmd, sizeof(cmd), "j/getoption %s", opt);
    if (!ow_hypr_query(cmd, json, sizeof(json)))
        return false;
    return extract_json_int(json, "int", out);
}

static bool hypr_opt_bool(const char *opt, bool *out) {
    char cmd[128], json[512];
    snprintf(cmd, sizeof(cmd), "j/getoption %s", opt);
    if (!ow_hypr_query(cmd, json, sizeof(json)))
        return false;
    if (strstr(json, "\"bool\": true") || strstr(json, "\"bool\":true")) {
        *out = true;
        return true;
    }
    if (strstr(json, "\"bool\": false") || strstr(json, "\"bool\":false")) {
        *out = false;
        return true;
    }
    int iv = 0;
    if (extract_json_int(json, "int", &iv)) {
        *out = (iv != 0);
        return true;
    }
    return false;
}

ow_severity_t ow_check_hyprland_gaming(char *detail, size_t dcap, char *hint, size_t hcap) {
    detail[0] = '\0';
    hint[0] = '\0';
    int ds = -1, nhc = -1, vrr = -1, nbfv = -1;
    bool tearing = false;
    bool have_ds   = hypr_opt_int("render:direct_scanout", &ds);
    bool have_nhc  = hypr_opt_int("cursor:no_hardware_cursors", &nhc);
    bool have_vrr  = hypr_opt_int("misc:vrr", &vrr);
    bool have_nbfv = hypr_opt_int("cursor:no_break_fs_vrr", &nbfv);
    bool have_tear = hypr_opt_bool("general:allow_tearing", &tearing);

    if (!have_ds && !have_nhc && !have_vrr) {
        snprintf(detail, dcap, "Hyprland IPC unavailable");
        return OW_PASS;
    }

    char issues[192] = "";
    if (have_ds && ds != 0)
        strcat(issues, "direct_scanout!=0 ");
    if (have_nhc && nhc == 0)
        strcat(issues, "no_hardware_cursors=0 ");
    if (have_nbfv && nbfv != 0)
        strcat(issues, "no_break_fs_vrr!=0 ");
    if (have_tear && tearing)
        strcat(issues, "allow_tearing=true ");

    char lnf[OW_MAX_PATH];
    ow_expand_home("~/.config/hypr/looknfeel.lua", lnf, sizeof(lnf));
    bool has_cursor_hook = ow_file_contains_bytes(lnf, "hide_on_key_press");

    if (issues[0]) {
        snprintf(detail, dcap, "Regression: %s(vrr=%d)", issues, vrr);
        snprintf(hint, hcap, "Check ~/.config/hypr/looknfeel.lua (direct_scanout=0, no_hardware_cursors=2, no_break_fs_vrr=0, allow_tearing=false)");
        return OW_WARN;
    }
    snprintf(detail, dcap, "direct_scanout=%d, sw_cursor=%d, vrr=%d, tearing=false%s",
             ds, nhc, vrr, has_cursor_hook ? ", game cursor hook" : "");
    return OW_PASS;
}

ow_severity_t ow_check_kernel_vm(char *detail, size_t dcap, char *hint, size_t hcap) {
    detail[0] = '\0';
    hint[0] = '\0';

    char scx[64] = "none";
    if (ow_read_file("/sys/kernel/sched_ext/state", scx, sizeof(scx)))
        ow_trim(scx);

    uint64_t swappiness = 0, min_free = 0, mglru_ttl = 0;
    bool have_swap = ow_read_u64("/proc/sys/vm/swappiness", &swappiness);
    bool have_mfk  = ow_read_u64("/proc/sys/vm/min_free_kbytes", &min_free);
    bool have_ttl  = ow_read_u64("/sys/kernel/mm/lru_gen/min_ttl_ms", &mglru_ttl);

    char thp[128] = "";
    bool have_thp = ow_read_file("/sys/kernel/mm/transparent_hugepage/enabled", thp, sizeof(thp));
    bool thp_always = have_thp && (strstr(thp, "[always]") != NULL);
    bool has_ntsync = (access("/dev/ntsync", F_OK) == 0);

    char issues[192] = "";
    if (strcmp(scx, "enabled") == 0)
        strcat(issues, "sched_ext=enabled ");
    if (have_swap && swappiness > 10)
        strcat(issues, "swappiness>10 ");
    if (have_mfk && min_free > 98304)
        strcat(issues, "min_free_kbytes>96M ");
    if (thp_always)
        strcat(issues, "THP=always ");
    if (have_ttl && mglru_ttl > 0)
        strcat(issues, "mglru_ttl>0 ");
    if (!has_ntsync)
        strcat(issues, "no_/dev/ntsync ");

    if (issues[0]) {
        snprintf(detail, dcap, "Regressed: %s(swap=%llu, min_free=%lluK)",
                 issues, (unsigned long long)swappiness, (unsigned long long)min_free);
        snprintf(hint, hcap, "Restore EEVDF, THP=madvise, swappiness=1, min_free_kbytes=67584, mglru min_ttl_ms=0");
        return OW_WARN;
    }

    snprintf(detail, dcap, "EEVDF, THP=madvise, swappiness=%llu, min_free=%lluK, MGLRU=0, ntsync",
             (unsigned long long)swappiness, (unsigned long long)min_free);
    return OW_PASS;
}

static bool unit_is_active(const char *unit, bool user_bus) {
    const char *argv_sys[]  = { "systemctl", "is-active", unit, NULL };
    const char *argv_user[] = { "systemctl", "--user", "is-active", unit, NULL };
    char out[64];
    if (!ow_run_cmd_capture(user_bus ? argv_user : argv_sys, out, sizeof(out), 1000))
        return false;
    ow_trim(out);
    return strcmp(out, "active") == 0;
}

ow_severity_t ow_check_power_and_cooling(const ow_sys_t *sys, bool is_nvidia, char *detail, size_t dcap, char *hint, size_t hcap) {
    detail[0] = '\0';
    hint[0] = '\0';

    bool hp_platform = (access("/sys/devices/platform/hp-wmi", F_OK) == 0);
    bool has_hp_dkms = false;
    if (hp_platform) {
        struct utsname u;
        if (uname(&u) == 0) {
            char p1[OW_MAX_PATH], p2[OW_MAX_PATH];
            snprintf(p1, sizeof(p1), "/lib/modules/%s/updates/dkms/hp-wmi.ko.zst", u.release);
            snprintf(p2, sizeof(p2), "/lib/modules/%s/updates/dkms/hp-wmi.ko", u.release);
            has_hp_dkms = (access(p1, F_OK) == 0 || access(p2, F_OK) == 0);
        }
    }

    bool has_omen_fand = (access("/etc/systemd/system/omen-fand.service", F_OK) == 0);
    bool omen_active   = has_omen_fand && unit_is_active("omen-fand.service", false);

    bool has_nv_powerd = is_nvidia && (access("/usr/lib/systemd/system/nvidia-powerd.service", F_OK) == 0);
    bool nv_active     = has_nv_powerd && unit_is_active("nvidia-powerd.service", false);

    snprintf(detail, dcap, "profile=%s, CPU=%d°C, ACPI=%d°C%s%s%s",
             sys->platform_profile, sys->cpu_temp_c, sys->acpi_temp_c,
             hp_platform ? (has_hp_dkms ? ", hp-wmi DKMS" : ", hp-wmi MISSING") : "",
             has_omen_fand ? (omen_active ? ", omen-fand" : ", omen-fand DOWN") : "",
             has_nv_powerd ? (nv_active ? ", nvidia-powerd" : ", nvidia-powerd DOWN") : "");

    if (sys->acpi_temp_c >= 80 || sys->cpu_temp_c >= 92) {
        snprintf(hint, hcap, "High thermal reading — check omen-fand or cooling clearance");
        return OW_WARN;
    }
    if (hp_platform && !has_hp_dkms) {
        snprintf(hint, hcap, "Rebuild hp-wmi DKMS module for current kernel (dkms autoinstall)");
        return OW_WARN;
    }
    if (has_omen_fand && !omen_active) {
        snprintf(hint, hcap, "Start omen-fand.service for Performance auto fan curve");
        return OW_WARN;
    }
    if (has_nv_powerd && !nv_active) {
        snprintf(hint, hcap, "Enable/start nvidia-powerd.service for full GPU dynamic boost");
        return OW_WARN;
    }
    if (strcmp(sys->platform_profile, "unknown") != 0 && strcmp(sys->platform_profile, "performance") != 0) {
        snprintf(hint, hcap, "Switch platform_profile to performance for full GPU power cap");
        return OW_WARN;
    }
    return OW_PASS;
}

bool ow_check_global_shader_cache_env(void) {
    const char *skip = getenv("__GL_SHADER_DISK_CACHE_SKIP_CLEANUP");
    const char *sz   = getenv("__GL_SHADER_DISK_CACHE_SIZE");
    if (skip && strcmp(skip, "1") == 0 && sz && sz[0])
        return true;

    char envp[OW_MAX_PATH];
    ow_expand_home("~/.config/uwsm/env.d/20-gpu", envp, sizeof(envp));
    if (ow_file_contains_bytes(envp, "__GL_SHADER_DISK_CACHE_SKIP_CLEANUP=1"))
        return true;
    return false;
}

ow_severity_t ow_check_bg_services(char *detail, size_t dcap, char *hint, size_t hcap) {
    detail[0] = '\0';
    hint[0] = '\0';

    char st_timer[OW_MAX_PATH];
    ow_expand_home("~/.config/systemd/user/steam-tray-sleep.timer", st_timer, sizeof(st_timer));
    bool bad_tray_sleep = (access(st_timer, F_OK) == 0) && unit_is_active("steam-tray-sleep.timer", true);

    bool daily_snapper = (access("/etc/systemd/system/snapper-cleanup.timer.d/50-daily-gaming.conf", F_OK) == 0);

    /* Check if running Steam uses lean flags (no GPU CEF) */
    bool steam_running = false;
    bool steam_lean = false;
    DIR *proc = opendir("/proc");
    if (proc) {
        struct dirent *de;
        while ((de = readdir(proc)) != NULL) {
            if (!isdigit((unsigned char)de->d_name[0]))
                continue;
            char cp[64], comm[64];
            snprintf(cp, sizeof(cp), "/proc/%s/comm", de->d_name);
            if (!ow_read_file(cp, comm, sizeof(comm)))
                continue;
            ow_trim(comm);
            if (strcmp(comm, "steam") != 0)
                continue;
            steam_running = true;
            char cmdp[64];
            snprintf(cmdp, sizeof(cmdp), "/proc/%s/cmdline", de->d_name);
            int fd = open(cmdp, O_RDONLY | O_CLOEXEC);
            if (fd >= 0) {
                char buf[2048];
                ssize_t n = read(fd, buf, sizeof(buf) - 1);
                close(fd);
                if (n > 0) {
                    for (ssize_t i = 0; i < n; i++)
                        if (buf[i] == '\0') buf[i] = ' ';
                    buf[n] = '\0';
                    if (strstr(buf, "-cef-disable-gpu") != NULL)
                        steam_lean = true;
                }
            }
            if (steam_lean)
                break;
        }
        closedir(proc);
    }

    if (bad_tray_sleep) {
        snprintf(detail, dcap, "steam-tray-sleep.timer is active (causes encrypted swap storms without zram)");
        snprintf(hint, hcap, "Disable: systemctl --user disable --now steam-tray-sleep.timer");
        return OW_WARN;
    }
    if (steam_running && !steam_lean) {
        snprintf(detail, dcap, "Steam running without -cef-disable-gpu (extra dGPU/RAM overhead)");
        snprintf(hint, hcap, "Launch Steam via ~/.local/bin/steam-lean");
        return OW_WARN;
    }

    snprintf(detail, dcap, "%s%s%s",
             steam_running ? "steam-lean active" : "Steam idle",
             daily_snapper ? ", Snapper daily 04:00" : "",
             ", no tray-sleep storms");
    return OW_PASS;
}

bool ow_check_pipewire_quantum(int *min_quantum_out) {
    *min_quantum_out = 0;
    const char *home = getenv("HOME");
    if (!home)
        return false;
    char dirp[OW_MAX_PATH];
    snprintf(dirp, sizeof(dirp), "%s/.config/pipewire/pipewire.conf.d", home);
    DIR *d = opendir(dirp);
    if (!d)
        return false;
    bool found = false;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.')
            continue;
        char fp[OW_MAX_PATH], buf[4096];
        snprintf(fp, sizeof(fp), "%s/%s", dirp, de->d_name);
        if (!ow_read_file(fp, buf, sizeof(buf)))
            continue;
        const char *p = strstr(buf, "default.clock.min-quantum");
        if (p) {
            const char *eq = strchr(p, '=');
            if (eq) {
                int v = (int)strtol(eq + 1, NULL, 10);
                if (v > 0) {
                    *min_quantum_out = v;
                    found = true;
                }
            }
        }
    }
    closedir(d);
    return found;
}

static bool find_shader_rewarm_bin(char *out, size_t cap) {
    out[0] = '\0';
    struct stat st;

    const char *path_env = getenv("PATH");
    if (path_env && path_env[0]) {
        char *copy = strdup(path_env);
        if (copy) {
            char *save = NULL;
            for (char *dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
                if (!dir[0])
                    continue;
                char cand[OW_MAX_PATH];
                int n = snprintf(cand, sizeof(cand), "%s/shader-rewarm", dir);
                if (n > 0 && (size_t)n < sizeof(cand) &&
                    stat(cand, &st) == 0 && S_ISREG(st.st_mode) && access(cand, X_OK) == 0) {
                    snprintf(out, cap, "%s", cand);
                    free(copy);
                    return true;
                }
            }
            free(copy);
        }
    }

    char local_bin[OW_MAX_PATH];
    ow_expand_home("~/.local/bin/shader-rewarm", local_bin, sizeof(local_bin));
    if (stat(local_bin, &st) == 0 && S_ISREG(st.st_mode) && access(local_bin, X_OK) == 0) {
        snprintf(out, cap, "%s", local_bin);
        return true;
    }
    return false;
}

static bool json_extract_u64(const char *obj, const char *key, uint64_t *out) {
    char pat[96];
    int n = snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (n <= 0 || (size_t)n >= sizeof(pat))
        return false;
    const char *p = strstr(obj, pat);
    if (!p)
        return false;
    p += n;
    while (*p && (isspace((unsigned char)*p) || *p == ':'))
        p++;
    if (!isdigit((unsigned char)*p))
        return false;
    *out = (uint64_t)strtoull(p, NULL, 10);
    return true;
}

static bool json_extract_str(const char *obj, const char *end, const char *key, char *out, size_t cap) {
    out[0] = '\0';
    char pat[96];
    int n = snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (n <= 0 || (size_t)n >= sizeof(pat))
        return false;
    const char *p = strstr(obj, pat);
    if (!p || (end && p >= end))
        return false;
    p += n;
    while (*p && (!end || p < end) && (isspace((unsigned char)*p) || *p == ':'))
        p++;
    if (*p != '"')
        return false;
    p++;
    size_t pos = 0;
    while (*p && (!end || p < end) && *p != '"') {
        if (*p == '\\' && p[1])
            p++;
        if (pos + 1 < cap)
            out[pos++] = *p;
        p++;
    }
    out[pos] = '\0';
    return true;
}

void ow_collect_shader_rewarm(ow_shader_rewarm_t *sr) {
    memset(sr, 0, sizeof(*sr));
    if (!find_shader_rewarm_bin(sr->bin_path, sizeof(sr->bin_path)))
        return;

    const char *const argv[] = { sr->bin_path, "status", "--json", NULL };
    char buf[16384];
    if (!ow_run_cmd_capture(argv, buf, sizeof(buf), 2000))
        return;

    const char *summary = strstr(buf, "\"summary\"");
    if (!summary)
        return;

    uint64_t v = 0;
    if (json_extract_u64(summary, "total", &v))            sr->total_games = (int)v;
    if (json_extract_u64(summary, "warm", &v))             sr->warm_games = (int)v;
    if (json_extract_u64(summary, "stale", &v))            sr->stale_games = (int)v;
    if (json_extract_u64(summary, "unwarmed", &v))         sr->unwarmed_games = (int)v;
    if (json_extract_u64(summary, "dead_cache_bytes", &v)) sr->dead_cache_bytes = v;
    sr->available = true;

    const char *games = strstr(buf, "\"games\"");
    if (!games)
        return;
    const char *p = strchr(games, '[');
    while (p && (p = strchr(p, '{')) != NULL) {
        const char *q = strchr(p, '}');
        if (!q)
            break;
        char st_str[32], gname[96], gid[64];
        if (json_extract_str(p, q, "status", st_str, sizeof(st_str)) &&
            (strcmp(st_str, "stale") == 0 || strcmp(st_str, "unwarmed") == 0)) {
            json_extract_str(p, q, "name", gname, sizeof(gname));
            json_extract_str(p, q, "id", gid, sizeof(gid));
            const char *label = gname[0] ? gname : gid;
            if (label[0] && strlen(sr->stale_names) + strlen(label) + 4 < sizeof(sr->stale_names)) {
                if (sr->stale_names[0])
                    strcat(sr->stale_names, ", ");
                strcat(sr->stale_names, label);
            }
        }
        p = q + 1;
    }
}
