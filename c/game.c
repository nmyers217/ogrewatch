#define _GNU_SOURCE
#include "ogrewatch.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---------------- Minimal, safe JSON field helpers for game profiles ---------------- */

static const char *skip_ws(const char *p) {
    while (*p && isspace((unsigned char)*p))
        p++;
    return p;
}

static const char *parse_json_string(const char *p, char *out, size_t cap) {
    p = skip_ws(p);
    if (*p != '"')
        return NULL;
    p++;
    size_t i = 0;
    while (*p && *p != '"') {
        char c = *p++;
        if (c == '\\' && *p) {
            char e = *p++;
            switch (e) {
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case '"': c = '"'; break;
                case '\\': c = '\\'; break;
                default: c = e; break;
            }
        }
        if (out && i + 1 < cap)
            out[i++] = c;
    }
    if (out && cap > 0)
        out[i] = '\0';
    if (*p == '"')
        p++;
    return p;
}

static const char *find_json_key_val(const char *json, const char *key) {
    char pat[80];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = json;
    while ((p = strstr(p, pat)) != NULL) {
        const char *q = skip_ws(p + strlen(pat));
        if (*q == ':')
            return skip_ws(q + 1);
        p += strlen(pat);
    }
    return NULL;
}

static void json_get_str(const char *json, const char *key, char *out, size_t cap) {
    out[0] = '\0';
    const char *v = find_json_key_val(json, key);
    if (v && *v == '"')
        parse_json_string(v, out, cap);
}

static uint64_t json_get_u64(const char *json, const char *key, uint64_t def) {
    const char *v = find_json_key_val(json, key);
    if (!v || !isdigit((unsigned char)*v))
        return def;
    return (uint64_t)strtoull(v, NULL, 10);
}

static size_t json_get_fixed_array(const char *json, const char *key, char *out_base, size_t max_items, size_t stride) {
    size_t count = 0;
    const char *v = find_json_key_val(json, key);
    if (!v || *v != '[')
        return 0;
    v++;
    while (*v && count < max_items) {
        v = skip_ws(v);
        if (*v == ']')
            break;
        if (*v == ',') {
            v++;
            continue;
        }
        if (*v == '"') {
            v = parse_json_string(v, out_base + count * stride, stride);
            if (!v)
                break;
            count++;
        } else {
            break;
        }
    }
    return count;
}

static bool parse_game_profile_file(const char *path, ow_game_profile_t *prof) {
    char buf[32768];
    if (!ow_read_file(path, buf, sizeof(buf)))
        return false;

    memset(prof, 0, sizeof(*prof));
    snprintf(prof->profile_path, sizeof(prof->profile_path), "%s", path);
    json_get_str(buf, "id", prof->id, sizeof(prof->id));
    json_get_str(buf, "name", prof->name, sizeof(prof->name));
    json_get_str(buf, "appid", prof->appid, sizeof(prof->appid));
    json_get_str(buf, "match_class", prof->match_class, sizeof(prof->match_class));
    json_get_str(buf, "match_exe", prof->match_exe, sizeof(prof->match_exe));
    prof->vram_warn_mib    = json_get_u64(buf, "vram_warn_mib", 0);
    prof->swap_warn_mib    = json_get_u64(buf, "swap_warn_mib", 512);
    prof->rxpci_spill_mb_s = (int)json_get_u64(buf, "rxpci_spill_mb_s", 400);
    prof->nocow_count      = json_get_fixed_array(buf, "nocow_paths", &prof->nocow_paths[0][0], OW_MAX_PROFILE_ITEMS, OW_MAX_PATH);
    prof->env_count        = json_get_fixed_array(buf, "required_env", &prof->required_env[0][0], OW_MAX_PROFILE_ITEMS, 256);
    prof->arg_count        = json_get_fixed_array(buf, "required_args", &prof->required_args[0][0], OW_MAX_PROFILE_ITEMS, 128);
    prof->config_count     = json_get_fixed_array(buf, "config_checks", &prof->config_checks[0][0], OW_MAX_PROFILE_ITEMS, OW_MAX_PATH);
    prof->patch_count      = json_get_fixed_array(buf, "patch_checks", &prof->patch_checks[0][0], OW_MAX_PROFILE_ITEMS, OW_MAX_PATH);
    json_get_str(buf, "log_path", prof->log_path, sizeof(prof->log_path));
    json_get_str(buf, "log_session_marker", prof->log_session_marker, sizeof(prof->log_session_marker));
    json_get_str(buf, "log_error_pattern", prof->log_error_pattern, sizeof(prof->log_error_pattern));
    json_get_str(buf, "log_load_pattern", prof->log_load_pattern, sizeof(prof->log_load_pattern));

    if (!prof->id[0]) {
        const char *base = strrchr(path, '/');
        base = base ? (base + 1) : path;
        snprintf(prof->id, sizeof(prof->id), "%s", base);
        char *dot = strstr(prof->id, ".json");
        if (dot)
            *dot = '\0';
    }
    if (!prof->name[0])
        snprintf(prof->name, sizeof(prof->name), "%s", prof->id);
    return true;
}

size_t ow_load_game_profiles(ow_game_profile_t *out, size_t max_count) {
    char dirp[OW_MAX_PATH];
    ow_expand_home("~/.config/ogrewatch/games", dirp, sizeof(dirp));
    DIR *d = opendir(dirp);
    if (!d)
        return 0;

    size_t count = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && count < max_count) {
        size_t len = strlen(de->d_name);
        if (len < 6 || strcmp(de->d_name + len - 5, ".json") != 0)
            continue;
        char fp[OW_MAX_PATH];
        snprintf(fp, sizeof(fp), "%s/%s", dirp, de->d_name);
        if (parse_game_profile_file(fp, &out[count]))
            count++;
    }
    closedir(d);
    return count;
}

bool ow_find_game_profile(const char *id_or_appid, ow_game_profile_t *out) {
    if (!id_or_appid || !id_or_appid[0])
        return false;
    ow_game_profile_t *all = calloc(OW_MAX_PROFILES, sizeof(*all));
    if (!all)
        return false;
    size_t n = ow_load_game_profiles(all, OW_MAX_PROFILES);
    bool found = false;
    for (size_t i = 0; i < n; i++) {
        if (strcmp(all[i].id, id_or_appid) == 0 ||
            (all[i].appid[0] && strcmp(all[i].appid, id_or_appid) == 0) ||
            strcasecmp(all[i].name, id_or_appid) == 0) {
            *out = all[i];
            found = true;
            break;
        }
    }
    free(all);
    return found;
}

/* ---------------- Steam appmanifest name auto-discovery ---------------- */

static bool lookup_steam_game_name(const char *appid, char *out, size_t cap) {
    if (!appid || !appid[0])
        return false;
    char p[OW_MAX_PATH], buf[8192];
    char steam_dir[OW_MAX_PATH];
    ow_expand_home("~/.local/share/Steam/steamapps", steam_dir, sizeof(steam_dir));
    snprintf(p, sizeof(p), "%s/appmanifest_%s.acf", steam_dir, appid);
    if (!ow_read_file(p, buf, sizeof(buf)))
        return false;

    const char *hit = strstr(buf, "\"name\"");
    if (!hit)
        return false;
    hit += 6;
    while (*hit && isspace((unsigned char)*hit))
        hit++;
    if (*hit != '"')
        return false;
    return parse_json_string(hit, out, cap) != NULL && out[0] != '\0';
}

/* ---------------- Running game detection & /proc telemetry ---------------- */

static bool is_wrapper_comm(const char *comm) {
    return strcmp(comm, "reaper") == 0 ||
           strcmp(comm, "srt-bwrap") == 0 ||
           strcmp(comm, "bwrap") == 0 ||
           strcmp(comm, "pressure-vessel") == 0 ||
           strcmp(comm, "pv-adverb") == 0 ||
           strcmp(comm, "wineserver") == 0 ||
           strcmp(comm, "wine64-preloader") == 0 ||
           strcmp(comm, "services.exe") == 0 ||
           strcmp(comm, "winedevice.exe") == 0 ||
           strcmp(comm, "plugplay.exe") == 0 ||
           strcmp(comm, "svchost.exe") == 0 ||
           strcmp(comm, "rpcss.exe") == 0 ||
           strcmp(comm, "explorer.exe") == 0 ||
           strcmp(comm, "tabtip.exe") == 0 ||
           strcmp(comm, "conhost.exe") == 0 ||
           strcmp(comm, "steam.exe") == 0 ||
           strcmp(comm, "python3") == 0 ||
           strcmp(comm, "bash") == 0 ||
           strcmp(comm, "sh") == 0;
}

static uint64_t read_proc_rss_kib(int pid) {
    char p[64], buf[4096];
    snprintf(p, sizeof(p), "/proc/%d/status", pid);
    if (!ow_read_file(p, buf, sizeof(buf)))
        return 0;
    const char *v = strstr(buf, "VmRSS:");
    if (!v)
        return 0;
    return (uint64_t)strtoull(v + 6, NULL, 10);
}

static void read_proc_comm(int pid, char *out, size_t cap) {
    out[0] = '\0';
    char p[64];
    snprintf(p, sizeof(p), "/proc/%d/comm", pid);
    if (ow_read_file(p, out, cap))
        ow_trim(out);
}

/* Given a cgroup directory (e.g. /sys/fs/cgroup/.../app-steam-app2694490-1234.scope),
 * pick the primary game binary PID (heaviest non-wrapper VmRSS). */
static int pick_primary_pid_in_cgroup(const char *cg_rel) {
    char p[OW_MAX_PATH], buf[8192];
    snprintf(p, sizeof(p), "/sys/fs/cgroup%s/cgroup.procs", cg_rel);
    if (!ow_read_file(p, buf, sizeof(buf)))
        return 0;

    int best_pid = 0;
    uint64_t best_rss = 0;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        int pid = (int)strtol(line, NULL, 10);
        if (pid <= 0)
            continue;
        char comm[64];
        read_proc_comm(pid, comm, sizeof(comm));
        if (is_wrapper_comm(comm))
            continue;
        uint64_t rss = read_proc_rss_kib(pid);
        if (rss > best_rss || best_pid == 0) {
            best_rss = rss;
            best_pid = pid;
        }
    }
    return best_pid;
}

static bool read_proc_env_val(int pid, const char *key, char *out, size_t cap) {
    out[0] = '\0';
    char p[64];
    snprintf(p, sizeof(p), "/proc/%d/environ", pid);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;

    static char ebuf[65536];
    ssize_t total = 0;
    while (total + 1 < (ssize_t)sizeof(ebuf)) {
        ssize_t n = read(fd, ebuf + total, sizeof(ebuf) - 1 - (size_t)total);
        if (n <= 0)
            break;
        total += n;
    }
    close(fd);
    if (total <= 0)
        return false;
    ebuf[total] = '\0';

    size_t klen = strlen(key);
    ssize_t off = 0;
    while (off < total) {
        const char *entry = ebuf + off;
        size_t elen = strlen(entry);
        if (strncmp(entry, key, klen) == 0 && entry[klen] == '=') {
            snprintf(out, cap, "%s", entry + klen + 1);
            return true;
        }
        off += (ssize_t)elen + 1;
    }
    return false;
}

static void populate_game_proc_metrics(ow_running_game_t *g, const ow_status_t *st, const ow_gpu_probe_t *probe) {
    char p[64], buf[8192];

    /* /proc/<pid>/status -> RSS, Anon, File, Swap, Threads */
    snprintf(p, sizeof(p), "/proc/%d/status", g->pid);
    if (ow_read_file(p, buf, sizeof(buf))) {
        char *save = NULL;
        for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
            unsigned long long v = 0;
            if (sscanf(line, "VmRSS: %llu kB", &v) == 1) g->rss_kib = (uint64_t)v;
            else if (sscanf(line, "RssAnon: %llu kB", &v) == 1) g->anon_kib = (uint64_t)v;
            else if (sscanf(line, "RssFile: %llu kB", &v) == 1) g->file_kib = (uint64_t)v;
            else if (sscanf(line, "VmSwap: %llu kB", &v) == 1) g->swap_kib = (uint64_t)v;
            else if (sscanf(line, "Threads: %llu", &v) == 1) g->threads = (int)v;
        }
    }

    /* /proc/<pid>/stat -> majflt (field 12), starttime (field 22) */
    snprintf(p, sizeof(p), "/proc/%d/stat", g->pid);
    if (ow_read_file(p, buf, sizeof(buf))) {
        char *rparen = strrchr(buf, ')');
        if (rparen && rparen[1] == ' ') {
            /* Field 3 starts right after ") " */
            char *q = rparen + 2;
            unsigned long long majflt = 0, starttime = 0;
            int field = 3;
            char *save = NULL;
            for (char *tok = strtok_r(q, " ", &save); tok; tok = strtok_r(NULL, " ", &save), field++) {
                if (field == 12) majflt = strtoull(tok, NULL, 10);
                else if (field == 22) { starttime = strtoull(tok, NULL, 10); break; }
            }
            g->majflt = (uint64_t)majflt;
            char upbuf[64];
            if (ow_read_file("/proc/uptime", upbuf, sizeof(upbuf))) {
                double up_sec = strtod(upbuf, NULL);
                long hz = sysconf(_SC_CLK_TCK);
                if (hz > 0) {
                    double start_sec = (double)starttime / (double)hz;
                    if (up_sec > start_sec)
                        g->uptime_sec = (uint64_t)(up_sec - start_sec);
                }
            }
        }
    }

    /* /proc/<pid>/io -> read_bytes */
    snprintf(p, sizeof(p), "/proc/%d/io", g->pid);
    if (ow_read_file(p, buf, sizeof(buf))) {
        const char *rb = strstr(buf, "read_bytes:");
        if (rb)
            g->read_bytes = (uint64_t)strtoull(rb + 11, NULL, 10);
    }

    /* Executable name (handle Wine .exe in cmdline!) */
    snprintf(p, sizeof(p), "/proc/%d/cmdline", g->pid);
    if (ow_read_file(p, buf, sizeof(buf)) && buf[0]) {
        const char *base = strrchr(buf, '\\');
        const char *base2 = strrchr(buf, '/');
        if (base2 && (!base || base2 > base))
            base = base2;
        base = base ? (base + 1) : buf;
        snprintf(g->exe_name, sizeof(g->exe_name), "%s", base);
    } else {
        read_proc_comm(g->pid, g->exe_name, sizeof(g->exe_name));
    }

    /* Runtime stack detection from env & exe */
    char ev[256];
    if (read_proc_env_val(g->pid, "SteamCompatDataPath", ev, sizeof(ev)) ||
        strstr(g->exe_name, ".exe") != NULL) {
        snprintf(g->stack_runtime, sizeof(g->stack_runtime), "Proton");
    } else {
        snprintf(g->stack_runtime, sizeof(g->stack_runtime), "Native");
    }

    if (!g->stack_display[0]) {
        if (read_proc_env_val(g->pid, "PROTON_ENABLE_WAYLAND", ev, sizeof(ev)) && strcmp(ev, "1") == 0)
            snprintf(g->stack_display, sizeof(g->stack_display), "Wayland");
        else
            snprintf(g->stack_display, sizeof(g->stack_display), "XWayland");
    }

    /* Renderer API detection from /proc/<pid>/maps (d3d12core / d3d11 / vulkan) */
    snprintf(p, sizeof(p), "/proc/%d/maps", g->pid);
    FILE *mf = fopen(p, "r");
    if (mf) {
        char line[512];
        bool has_dx12 = false, has_dx11 = false, has_vk = false;
        while (fgets(line, sizeof(line), mf)) {
            if (strstr(line, "d3d12core") || strstr(line, "vkd3d")) has_dx12 = true;
            else if (strstr(line, "d3d11.dll")) has_dx11 = true;
            else if (strstr(line, "libvulkan")) has_vk = true;
        }
        fclose(mf);
        if (has_dx12) snprintf(g->stack_api, sizeof(g->stack_api), "DX12");
        else if (has_dx11) snprintf(g->stack_api, sizeof(g->stack_api), "DX11");
        else if (has_vk) snprintf(g->stack_api, sizeof(g->stack_api), "Vulkan");
        else snprintf(g->stack_api, sizeof(g->stack_api), "OpenGL");
    }

    /* Game dGPU VRAM: prefer nvidia-smi exact PID VRAM, fallback to cgroup dmem.current */
    if (probe && probe->available) {
        for (size_t i = 0; i < probe->proc_count; i++) {
            if (probe->procs[i].pid == g->pid) {
                g->dgpu_vram_mib = probe->procs[i].vram_mib;
                break;
            }
        }
    }
    if (g->dgpu_vram_mib == 0 && g->cgroup_path[0] && st->dgpu_idx >= 0 && st->gpus[st->dgpu_idx].dmem_key[0]) {
        char dp[OW_MAX_PATH], db[1024];
        snprintf(dp, sizeof(dp), "/sys/fs/cgroup%s/dmem.current", g->cgroup_path);
        if (ow_read_file(dp, db, sizeof(db))) {
            char *save = NULL;
            for (char *line = strtok_r(db, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
                char key[128];
                unsigned long long val = 0;
                if (sscanf(line, "%127s %llu", key, &val) == 2 &&
                    strcmp(key, st->gpus[st->dgpu_idx].dmem_key) == 0) {
                    g->dgpu_vram_mib = (uint64_t)(val >> 20);
                    break;
                }
            }
        }
    }
}

static void scan_game_log_tail(const ow_game_profile_t *prof, ow_running_game_t *g) {
    if (!prof->log_path[0])
        return;
    char path[OW_MAX_PATH];
    ow_expand_home(prof->log_path, path, sizeof(path));
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return;

    struct stat sb;
    if (fstat(fd, &sb) != 0 || sb.st_size <= 0) {
        close(fd);
        return;
    }
    /* Read last 64 KiB only (<1 ms even on 500 MB log files!) */
    off_t want = 65536;
    off_t start = sb.st_size > want ? (sb.st_size - want) : 0;
    lseek(fd, start, SEEK_SET);

    static char lbuf[65536 + 1];
    ssize_t n = read(fd, lbuf, 65536);
    close(fd);
    if (n <= 0)
        return;
    lbuf[n] = '\0';

    char *scan_start = lbuf;
    if (prof->log_session_marker[0]) {
        /* Start counting errors only after the latest session start marker in the tail */
        char *p = lbuf;
        char *last_mark = NULL;
        size_t mlen = strlen(prof->log_session_marker);
        while ((p = strstr(p, prof->log_session_marker)) != NULL) {
            last_mark = p + mlen;
            p += mlen;
        }
        if (last_mark)
            scan_start = last_mark;
    }

    char *save = NULL;
    for (char *line = strtok_r(scan_start, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        if (prof->log_error_pattern[0] && strstr(line, prof->log_error_pattern) != NULL)
            g->log_error_count++;
        if (prof->log_load_pattern[0]) {
            const char *hit = strstr(line, prof->log_load_pattern);
            if (hit) {
                char tmp[160];
                snprintf(tmp, sizeof(tmp), "%s", hit);
                ow_trim(tmp);
                snprintf(g->last_load_line, sizeof(g->last_load_line), "%s", tmp);
            }
        }
    }
}

void ow_detect_running_game(ow_status_t *st, const ow_gpu_probe_t *probe) {
    ow_running_game_t *g = &st->game;
    memset(g, 0, sizeof(*g));

    /* 1. Scan active Steam game scopes in user app.slice (works even before window maps or when alt-tabbed!) */
    unsigned uid = (unsigned)getuid();
    char app_slice[OW_MAX_PATH];
    snprintf(app_slice, sizeof(app_slice), "/sys/fs/cgroup/user.slice/user-%u.slice/user@%u.service/app.slice", uid, uid);
    DIR *d = opendir(app_slice);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (strncmp(de->d_name, "app-steam-app", 13) != 0)
                continue;
            char cg_rel[256];
            snprintf(cg_rel, sizeof(cg_rel), "/user.slice/user-%u.slice/user@%u.service/app.slice/%s", uid, uid, de->d_name);
            int pid = pick_primary_pid_in_cgroup(cg_rel);
            if (pid > 0) {
                g->running = true;
                g->pid = pid;
                snprintf(g->cgroup_path, sizeof(g->cgroup_path), "%s", cg_rel);
                /* Extract appid from app-steam-app<appid>-... */
                const char *id_s = de->d_name + 13;
                size_t k = 0;
                while (isdigit((unsigned char)id_s[k]) && k + 1 < sizeof(g->appid)) {
                    g->appid[k] = id_s[k];
                    k++;
                }
                g->appid[k] = '\0';
                snprintf(g->win_class, sizeof(g->win_class), "steam_app_%s", g->appid);
                break;
            }
        }
        closedir(d);
    }

    /* 2. Fallback: check Hyprland focus if a non-Steam game tagged "game" is running */
    if (!g->running && st->focus.active && st->focus.is_game && st->focus.pid > 0) {
        g->running = true;
        g->pid = st->focus.pid;
        snprintf(g->win_class, sizeof(g->win_class), "%s", st->focus.win_class);
        snprintf(g->name, sizeof(g->name), "%s", st->focus.win_title[0] ? st->focus.win_title : st->focus.win_class);
        snprintf(g->cgroup_path, sizeof(g->cgroup_path), "%s", st->focus.cgroup_path);
    }

    /* 3. Fallback: check nvidia-smi game PID (if probe provided) */
    if (!g->running && probe && probe->available) {
        for (size_t i = 0; i < probe->proc_count; i++) {
            if (probe->procs[i].is_game && probe->procs[i].pid > 0) {
                g->running = true;
                g->pid = probe->procs[i].pid;
                g->dgpu_vram_mib = probe->procs[i].vram_mib;
                break;
            }
        }
    }

    if (!g->running)
        return;

    /* Check if focused */
    if (st->focus.active && st->focus.is_game &&
        (st->focus.pid == g->pid ||
         (g->cgroup_path[0] && strcmp(st->focus.cgroup_path, g->cgroup_path) == 0) ||
         (g->win_class[0] && strcmp(st->focus.win_class, g->win_class) == 0))) {
        g->focused = true;
    }

    /* Populate /proc telemetry, stack, VRAM */
    populate_game_proc_metrics(g, st, probe);

    /* Query daemon for tracked session peak VRAM */
    char ping_out[256];
    if (ow_daemon_query("PING\n", ping_out, sizeof(ping_out))) {
        st->daemon_running = true;
        const char *pk = strstr(ping_out, "\"peak_dgpu_mib\":");
        if (pk)
            g->peak_dgpu_mib = (uint64_t)strtoull(pk + 16, NULL, 10);
    }
    if (g->dgpu_vram_mib > g->peak_dgpu_mib)
        g->peak_dgpu_mib = g->dgpu_vram_mib;

    /* Auto-discover name from Steam appmanifest if not yet set */
    if (!g->name[0] && g->appid[0])
        lookup_steam_game_name(g->appid, g->name, sizeof(g->name));
    if (!g->name[0])
        snprintf(g->name, sizeof(g->name), "%s", g->exe_name[0] ? g->exe_name : g->win_class);

    /* Match against registered game profiles in ~/.config/ogrewatch/games/ */
    ow_game_profile_t *profs = calloc(OW_MAX_PROFILES, sizeof(*profs));
    if (profs) {
        size_t np = ow_load_game_profiles(profs, OW_MAX_PROFILES);
        for (size_t i = 0; i < np; i++) {
            bool match = false;
            if (g->appid[0] && profs[i].appid[0] && strcmp(g->appid, profs[i].appid) == 0)
                match = true;
            else if (g->win_class[0] && profs[i].match_class[0] && strcmp(g->win_class, profs[i].match_class) == 0)
                match = true;
            else if (g->exe_name[0] && profs[i].match_exe[0] && strcasecmp(g->exe_name, profs[i].match_exe) == 0)
                match = true;

            if (match) {
                g->has_profile = true;
                snprintf(g->profile_id, sizeof(g->profile_id), "%s", profs[i].id);
                snprintf(g->profile_path, sizeof(g->profile_path), "%s", profs[i].profile_path);
                if (profs[i].name[0])
                    snprintf(g->name, sizeof(g->name), "%s", profs[i].name);
                scan_game_log_tail(&profs[i], g);
                break;
            }
        }
        free(profs);
    }
}

/* ---------------- Per-game registered checklist evaluator ---------------- */

static bool check_ini_kv(const char *path, const char *key, const char *expected, char *actual_out, size_t actual_cap) {
    actual_out[0] = '\0';
    FILE *f = fopen(path, "r");
    if (!f)
        return false;

    size_t klen = strlen(key);
    char line[512];
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        ow_trim(line);
        if (!line[0] || line[0] == '#' || line[0] == ';' || line[0] == '[')
            continue;
        if (strncmp(line, key, klen) != 0)
            continue;
        char *p = line + klen;
        while (*p && isspace((unsigned char)*p))
            p++;
        if (*p != '=')
            continue;
        p++;
        while (*p && isspace((unsigned char)*p))
            p++;
        /* Strip trailing inline comment */
        char *c = strpbrk(p, "#;");
        if (c)
            *c = '\0';
        ow_trim(p);
        snprintf(actual_out, actual_cap, "%s", p);
        found = true;
        break;
    }
    fclose(f);
    if (!found)
        return false;
    return strcasecmp(actual_out, expected) == 0;
}

static bool proc_maps_contains(int pid, const char *needle) {
    char p[64];
    snprintf(p, sizeof(p), "/proc/%d/maps", pid);
    FILE *f = fopen(p, "r");
    if (!f)
        return false;
    char line[512];
    bool hit = false;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, needle) != NULL) {
            hit = true;
            break;
        }
    }
    fclose(f);
    return hit;
}

/* Detect injected Linux Steam overlay libs on Wayland Proton games (causes periodic
 * vkQueuePresentKHR -> ValveIPCSharedObj-Steam FUTEX_WAIT timeouts on GE-Proton Wayland). */
bool ow_check_wayland_steam_overlay(int pid, char *found, size_t fcap) {
    if (found && fcap > 0) found[0] = '\0';
    if (pid <= 0)
        return false;
    static const char *const needles[] = {
        "gameoverlayrenderer.so",
        "libVkLayer_GE_Wayland_SteamOverlay.so",
        "liblsteamclient_overlay_bridge.so",
    };
    bool any = false;
    for (size_t i = 0; i < sizeof(needles) / sizeof(needles[0]); i++) {
        if (proc_maps_contains(pid, needles[i])) {
            any = true;
            if (found && strlen(found) + strlen(needles[i]) + 4 < fcap) {
                if (found[0]) strcat(found, ", ");
                strcat(found, needles[i]);
            }
        }
    }
    return any;
}

static bool read_proc_cmdline_flat(int pid, char *out, size_t cap) {
    out[0] = '\0';
    char p[64];
    snprintf(p, sizeof(p), "/proc/%d/cmdline", pid);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0)
        return false;
    for (ssize_t i = 0; i < n; i++)
        if (out[i] == '\0') out[i] = ' ';
    out[n] = '\0';
    return true;
}

void ow_eval_game_profile(const ow_game_profile_t *prof, const ow_running_game_t *game,
                          const ow_sys_t *sys, const ow_gpu_probe_t *probe, ow_doctor_t *doc) {
    memset(doc, 0, sizeof(*doc));
    char det[256], hint[256];

    /* 1. Custom binary / patch checks ("Label|path|mode|arg") */
    for (size_t i = 0; i < prof->patch_count; i++) {
        char copy[OW_MAX_PATH];
        snprintf(copy, sizeof(copy), "%s", prof->patch_checks[i]);
        char *p1 = strchr(copy, '|');
        char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
        if (!p1 || !p2)
            continue;
        *p1 = '\0';
        *p2 = '\0';
        char *p3 = strchr(p2 + 1, '|');
        if (p3) *p3 = '\0';

        const char *label = copy;
        const char *raw_p = p1 + 1;
        const char *mode  = p2 + 1;
        const char *arg   = p3 ? (p3 + 1) : "";

        char exp_path[OW_MAX_PATH];
        ow_expand_home(raw_p, exp_path, sizeof(exp_path));
        char cid[48];
        snprintf(cid, sizeof(cid), "game_patch_%zu", i);

        if (strcmp(mode, "diff_orig") == 0) {
            char orig_path[OW_MAX_PATH];
            snprintf(orig_path, sizeof(orig_path), "%s.orig", exp_path);
            if (access(exp_path, F_OK) != 0) {
                snprintf(det, sizeof(det), "Missing patched binary: %s", raw_p);
                ow_add_check(doc, cid, label, OW_FAIL, det, "Reinstall custom patch binary");
            } else if (access(orig_path, F_OK) != 0) {
                snprintf(det, sizeof(det), "Missing .orig backup alongside %s (cannot verify patch)", raw_p);
                ow_add_check(doc, cid, label, OW_WARN, det, "Keep .orig stock backup alongside patched binary");
            } else if (!ow_files_differ(exp_path, orig_path)) {
                snprintf(det, sizeof(det), "Binary matches stock .orig (patch overwritten!)");
                ow_add_check(doc, cid, label, OW_FAIL, det, "Re-apply custom patch and verify Proton version");
            } else if (game && game->running && game->pid > 0 && strcmp(arg, "loaded") == 0 &&
                       !proc_maps_contains(game->pid, exp_path)) {
                snprintf(det, sizeof(det), "Patch intact on disk, but PID %d is NOT using it!", game->pid);
                ow_add_check(doc, cid, label, OW_FAIL, det, "Check Steam Compatibility tool selection for this game");
            } else {
                bool live_loaded = (game && game->running && game->pid > 0 && strcmp(arg, "loaded") == 0);
                snprintf(det, sizeof(det), live_loaded ? "Custom patch verified & loaded in live PID %d" : "Custom patch verified on disk (differs from .orig)",
                         game ? game->pid : 0);
                ow_add_check(doc, cid, label, OW_PASS, det, "");
            }
        } else if (strcmp(mode, "contains") == 0) {
            if (ow_file_contains_bytes(exp_path, arg)) {
                snprintf(det, sizeof(det), "Signature '%s' present in %s", arg, raw_p);
                ow_add_check(doc, cid, label, OW_PASS, det, "");
            } else {
                snprintf(det, sizeof(det), "Signature '%s' missing from %s", arg, raw_p);
                ow_add_check(doc, cid, label, OW_FAIL, det, "Re-apply custom patch");
            }
        }
    }

    /* 2. NoCoW (+C) cache paths */
    if (prof->nocow_count > 0) {
        int ok_cnt = 0, bad_cnt = 0, miss_cnt = 0;
        char bad_name[128] = "";
        for (size_t i = 0; i < prof->nocow_count; i++) {
            char exp[OW_MAX_PATH];
            ow_expand_home(prof->nocow_paths[i], exp, sizeof(exp));
            int r = ow_check_nocow(exp);
            if (r == 1) ok_cnt++;
            else if (r == 0) {
                bad_cnt++;
                if (!bad_name[0]) {
                    const char *b = strrchr(exp, '/');
                    snprintf(bad_name, sizeof(bad_name), "%s", b ? (b + 1) : exp);
                }
            } else miss_cnt++;
        }
        if (bad_cnt == 0 && ok_cnt > 0) {
            snprintf(det, sizeof(det), "%d/%zu game cache path(s) NoCoW (+C)", ok_cnt, prof->nocow_count);
            ow_add_check(doc, "game_nocow", "Game NoCoW (+C) caches", OW_PASS, det, "");
        } else if (bad_cnt > 0) {
            snprintf(det, sizeof(det), "%d cache path(s) missing +C (e.g. %s)", bad_cnt, bad_name);
            ow_add_check(doc, "game_nocow", "Game NoCoW (+C) caches", OW_WARN, det,
                         "Set chattr +C on parent cache dir and copy-replace fragmented files");
        } else {
            snprintf(det, sizeof(det), "%d configured path(s) not created yet", miss_cnt);
            ow_add_check(doc, "game_nocow", "Game NoCoW (+C) caches", OW_PASS, det, "");
        }
    }

    /* 3. Config file key=value checks grouped cleanly per file (pre-flight & live!) */
    bool cfg_done[OW_MAX_PROFILE_ITEMS];
    memset(cfg_done, 0, sizeof(cfg_done));
    size_t grp_idx = 0;
    for (size_t i = 0; i < prof->config_count; i++) {
        if (cfg_done[i])
            continue;
        char copy_i[OW_MAX_PATH];
        snprintf(copy_i, sizeof(copy_i), "%s", prof->config_checks[i]);
        char *p1_i = strchr(copy_i, '|');
        if (!p1_i)
            continue;
        *p1_i = '\0';
        const char *grp_path = copy_i;

        char exp_path[OW_MAX_PATH];
        ow_expand_home(grp_path, exp_path, sizeof(exp_path));
        const char *fname = strrchr(exp_path, '/');
        fname = fname ? (fname + 1) : exp_path;

        int total_k = 0, pass_k = 0;
        char bad_keys[180] = "";
        for (size_t j = i; j < prof->config_count; j++) {
            if (cfg_done[j])
                continue;
            char copy_j[OW_MAX_PATH];
            snprintf(copy_j, sizeof(copy_j), "%s", prof->config_checks[j]);
            char *p1 = strchr(copy_j, '|');
            char *p2 = p1 ? strchr(p1 + 1, '|') : NULL;
            if (!p1 || !p2)
                continue;
            *p1 = '\0';
            *p2 = '\0';
            if (strcmp(copy_j, grp_path) != 0)
                continue;
            cfg_done[j] = true;
            total_k++;
            const char *key = p1 + 1;
            const char *expected = p2 + 1;
            char actual[128];
            if (check_ini_kv(exp_path, key, expected, actual, sizeof(actual))) {
                pass_k++;
            } else {
                char item[96];
                snprintf(item, sizeof(item), "%s=%s(want %s)", key, actual[0] ? actual : "missing", expected);
                if (strlen(bad_keys) + strlen(item) + 4 < sizeof(bad_keys)) {
                    if (bad_keys[0]) strcat(bad_keys, ", ");
                    strcat(bad_keys, item);
                }
            }
        }

        char cid[48], ctitle[96];
        snprintf(cid, sizeof(cid), "game_cfg_%zu", grp_idx++);
        snprintf(ctitle, sizeof(ctitle), "%.64s (%d/%d)", fname, pass_k, total_k);
        if (pass_k == total_k) {
            snprintf(det, sizeof(det), "All %d verified key(s) match in %s", total_k, fname);
            ow_add_check(doc, cid, ctitle, OW_PASS, det, "");
        } else {
            snprintf(det, sizeof(det), "Drift in %s: %s", fname, bad_keys);
            snprintf(hint, sizeof(hint), "Update %s while game is closed", fname);
            ow_add_check(doc, cid, ctitle, OW_WARN, det, hint);
        }
    }

    /* 4. Live environment & command-line flags checks (when running) */
    if (game && game->running && game->pid > 0 && prof->env_count > 0) {
        int pass_e = 0, fail_e = 0;
        char missing[180] = "";
        for (size_t i = 0; i < prof->env_count; i++) {
            const char *rule = prof->required_env[i];
            const char *eq   = strchr(rule, '=');
            const char *til  = strchr(rule, '~');
            const char *sep  = (eq && (!til || eq < til)) ? eq : til;
            if (!sep)
                continue;
            char k[96];
            size_t kl = (size_t)(sep - rule);
            if (kl >= sizeof(k)) kl = sizeof(k) - 1;
            memcpy(k, rule, kl);
            k[kl] = '\0';
            const char *want = sep + 1;

            char got[256];
            bool ok = false;
            if (read_proc_env_val(game->pid, k, got, sizeof(got))) {
                if (*sep == '=')
                    ok = (strcmp(got, want) == 0);
                else
                    ok = (want[0] == '\0' ? got[0] != '\0' : strstr(got, want) != NULL);
            }
            if (ok) {
                pass_e++;
            } else {
                fail_e++;
                if (strlen(missing) + strlen(rule) + 4 < sizeof(missing)) {
                    if (missing[0]) strcat(missing, ", ");
                    strcat(missing, rule);
                }
            }
        }
        if (fail_e == 0) {
            snprintf(det, sizeof(det), "%d/%zu live launch env rules verified on PID %d", pass_e, prof->env_count, game->pid);
            ow_add_check(doc, "game_env", "Launch environment", OW_PASS, det, "");
        } else {
            snprintf(det, sizeof(det), "Missing/mismatched env on PID %d: %s", game->pid, missing);
            ow_add_check(doc, "game_env", "Launch environment", OW_WARN, det,
                         "Check Steam launch options for this game");
        }
    }

    if (game && game->running && game->pid > 0 && prof->arg_count > 0) {
        char cmdline[4096];
        if (read_proc_cmdline_flat(game->pid, cmdline, sizeof(cmdline))) {
            int pass_a = 0, fail_a = 0;
            char missing[160] = "";
            for (size_t i = 0; i < prof->arg_count; i++) {
                if (strstr(cmdline, prof->required_args[i]) != NULL) {
                    pass_a++;
                } else {
                    fail_a++;
                    if (strlen(missing) + strlen(prof->required_args[i]) + 4 < sizeof(missing)) {
                        if (missing[0]) strcat(missing, ", ");
                        strcat(missing, prof->required_args[i]);
                    }
                }
            }
            if (fail_a == 0) {
                snprintf(det, sizeof(det), "%d/%zu game CLI flags active on PID %d", pass_a, prof->arg_count, game->pid);
                ow_add_check(doc, "game_args", "Game CLI launch flags", OW_PASS, det, "");
            } else {
                snprintf(det, sizeof(det), "Missing flags on PID %d: %s", game->pid, missing);
                ow_add_check(doc, "game_args", "Game CLI launch flags", OW_WARN, det,
                             "Check Steam launch options after %command%");
            }
        }
    }

    /* 4b. Wayland Proton Steam overlay injection guard */
    if (game && game->running && game->pid > 0 &&
        strcmp(game->stack_runtime, "Proton") == 0 &&
        strcmp(game->stack_display, "Wayland") == 0) {
        char hits[180];
        if (ow_check_wayland_steam_overlay(game->pid, hits, sizeof(hits))) {
            snprintf(det, sizeof(det), "Injected into Wayland Proton PID %d: %s", game->pid, hits);
            ow_add_check(doc, "game_wayland_overlay", "Wayland Steam overlay guard", OW_FAIL, det,
                         "Add LD_PRELOAD= DISABLE_WINE_WAYLAND_STEAM_OVERLAY_LAYER=1 to Steam launch options (avoids vkQueuePresentKHR IPC futex stalls)");
        } else {
            snprintf(det, sizeof(det), "Clean Wayland Proton PID %d (no gameoverlayrenderer / GE Wayland overlay)", game->pid);
            ow_add_check(doc, "game_wayland_overlay", "Wayland Steam overlay guard", OW_PASS, det, "");
        }
    }

    /* 5. Per-game VRAM & Swap guard (when running; gate PCIe spillover on focus so
     * alt-tabbed desktop/compositor DMA-BUF traffic does not false-positive) */
    if (game && game->running && prof->vram_warn_mib > 0) {
        uint64_t cur = game->dgpu_vram_mib;
        int rx = (probe && probe->available) ? probe->rxpci_mb_s : 0;
        int tx = (probe && probe->available) ? probe->txpci_mb_s : 0;
        if (probe && probe->available && probe->spillover_detected && game->focused && rx >= prof->rxpci_spill_mb_s) {
            snprintf(det, sizeof(det), "Game at %llu MiB (peak %llu MiB) with focused rxpci=%d txpci=%d MB/s spillover!",
                     (unsigned long long)cur, (unsigned long long)game->peak_dgpu_mib, rx, tx);
            ow_add_check(doc, "game_vram", "Game VRAM cliff guard", OW_FAIL, det,
                         "Troubleshoot active VRAM/PCIe spillover with your default Omarchy agent");
        } else if (cur >= prof->vram_warn_mib) {
            snprintf(det, sizeof(det), "Game VRAM %llu MiB >= warn %llu MiB (peak %llu MiB)",
                     (unsigned long long)cur, (unsigned long long)prof->vram_warn_mib,
                     (unsigned long long)game->peak_dgpu_mib);
            ow_add_check(doc, "game_vram", "Game VRAM cliff guard", OW_WARN, det,
                         "Approaching configured VRAM warning threshold");
        } else {
            snprintf(det, sizeof(det), "Game VRAM %llu MiB (peak %llu MiB, warn at %llu MiB%s)",
                     (unsigned long long)cur, (unsigned long long)game->peak_dgpu_mib,
                     (unsigned long long)prof->vram_warn_mib,
                     game->focused ? "" : ", unfocused");
            ow_add_check(doc, "game_vram", "Game VRAM cliff guard", OW_PASS, det, "");
        }
    }

    if (game && game->running && prof->swap_warn_mib > 0) {
        uint64_t sw = game->swap_kib >> 10;
        double mem_psi = sys ? sys->psi_mem_10 : 0.0;
        uint64_t avail_m = sys ? (sys->mem_avail_kib >> 10) : 4096;
        bool active_pressure = (mem_psi >= 1.0 || avail_m < 1536);
        bool excessive_swap  = (sw >= 4096);
        if (excessive_swap || (sw >= prof->swap_warn_mib && active_pressure)) {
            snprintf(det, sizeof(det), "Game swapped %llu MiB under pressure (PSI mem=%.2f%%, avail %llu MiB)",
                     (unsigned long long)sw, mem_psi, (unsigned long long)avail_m);
            ow_add_check(doc, "game_swap", "Game swap pressure", OW_WARN, det,
                         "Close heavy background browser tabs to keep game pages resident in RAM");
        } else {
            snprintf(det, sizeof(det), "VmSwap %llu MiB cold (RSS %llu MiB, mem PSI %.2f%%)",
                     (unsigned long long)sw, (unsigned long long)(game->rss_kib >> 10), mem_psi);
            ow_add_check(doc, "game_swap", "Game swap pressure", OW_PASS, det, "");
        }
    }

    /* 6. Log watch (e.g. Insufficient VRAM warnings in Client.txt) */
    if (prof->log_path[0] && prof->log_error_pattern[0]) {
        ow_running_game_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        if (game && game->running) {
            tmp.log_error_count = game->log_error_count;
            snprintf(tmp.last_load_line, sizeof(tmp.last_load_line), "%s", game->last_load_line);
        } else {
            scan_game_log_tail(prof, &tmp);
        }
        if (tmp.log_error_count == 0) {
            snprintf(det, sizeof(det), "0 '%s' matches in recent log tail", prof->log_error_pattern);
            ow_add_check(doc, "game_log", "Game log health", OW_PASS, det, "");
        } else {
            snprintf(det, sizeof(det), "%d '%s' match(es) in recent log tail!", tmp.log_error_count, prof->log_error_pattern);
            ow_add_check(doc, "game_log", "Game log health", OW_WARN, det,
                         "Inspect game log or launch Troubleshoot");
        }
    }
}

void ow_collect_profile_summaries(ow_status_t *st) {
    st->profile_count = 0;
    ow_game_profile_t *profs = calloc(OW_MAX_PROFILES, sizeof(*profs));
    if (!profs)
        return;
    size_t np = ow_load_game_profiles(profs, OW_MAX_PROFILES);
    for (size_t i = 0; i < np && st->profile_count < OW_MAX_PROFILES; i++) {
        ow_doctor_t gd;
        const ow_running_game_t *rg = (st->game.running && st->game.has_profile &&
                                       strcmp(st->game.profile_id, profs[i].id) == 0)
                                      ? &st->game : NULL;
        ow_eval_game_profile(&profs[i], rg, &st->sys, NULL, &gd);
        ow_profile_summary_t *ps = &st->profiles[st->profile_count++];
        memset(ps, 0, sizeof(*ps));
        snprintf(ps->id, sizeof(ps->id), "%s", profs[i].id);
        snprintf(ps->name, sizeof(ps->name), "%s", profs[i].name);
        snprintf(ps->appid, sizeof(ps->appid), "%s", profs[i].appid);
        ps->pass = gd.n_pass;
        ps->warn = gd.n_warn;
        ps->fail = gd.n_fail;
    }
    free(profs);
}

void ow_print_game_json(FILE *f, const ow_running_game_t *g, const ow_doctor_t *game_doc) {
    fputs("{\n", f);
    fprintf(f, "  \"running\": %s,\n", g->running ? "true" : "false");
    fprintf(f, "  \"focused\": %s,\n", g->focused ? "true" : "false");
    fprintf(f, "  \"pid\": %d,\n", g->pid);
    fputs("  \"appid\": ", f); ow_json_str(f, g->appid); fputs(",\n", f);
    fputs("  \"name\": ", f); ow_json_str(f, g->name); fputs(",\n", f);
    fputs("  \"exe\": ", f); ow_json_str(f, g->exe_name); fputs(",\n", f);
    fputs("  \"class\": ", f); ow_json_str(f, g->win_class); fputs(",\n", f);
    fputs("  \"cgroup\": ", f); ow_json_str(f, g->cgroup_path); fputs(",\n", f);
    fputs("  \"stack\": {\"runtime\": ", f); ow_json_str(f, g->stack_runtime);
    fputs(", \"display\": ", f); ow_json_str(f, g->stack_display);
    fputs(", \"api\": ", f); ow_json_str(f, g->stack_api); fputs("},\n", f);
    fprintf(f, "  \"uptime_sec\": %llu,\n", (unsigned long long)g->uptime_sec);
    fprintf(f, "  \"memory\": {\"rss_mib\": %llu, \"anon_mib\": %llu, \"file_mib\": %llu, \"swap_mib\": %llu, \"threads\": %d, \"majflt\": %llu, \"read_mib\": %llu},\n",
            (unsigned long long)(g->rss_kib >> 10),
            (unsigned long long)(g->anon_kib >> 10),
            (unsigned long long)(g->file_kib >> 10),
            (unsigned long long)(g->swap_kib >> 10),
            g->threads,
            (unsigned long long)g->majflt,
            (unsigned long long)(g->read_bytes >> 20));
    fprintf(f, "  \"vram\": {\"dgpu_mib\": %llu, \"peak_dgpu_mib\": %llu},\n",
            (unsigned long long)g->dgpu_vram_mib,
            (unsigned long long)g->peak_dgpu_mib);
    fprintf(f, "  \"profile\": {\"registered\": %s, \"id\": ", g->has_profile ? "true" : "false");
    ow_json_str(f, g->profile_id);
    fputs(", \"path\": ", f); ow_json_str(f, g->profile_path); fputs("},\n", f);
    fprintf(f, "  \"log\": {\"error_count\": %d, \"last_load\": ", g->log_error_count);
    ow_json_str(f, g->last_load_line); fputs("},\n", f);

    if (game_doc && game_doc->count > 0) {
        const char *overall = game_doc->n_fail > 0 ? "fail" : (game_doc->n_warn > 0 ? "warn" : "pass");
        fprintf(f, "  \"checklist\": {\"summary\": {\"status\": \"%s\", \"pass\": %d, \"warn\": %d, \"fail\": %d}, \"checks\": [\n",
                overall, game_doc->n_pass, game_doc->n_warn, game_doc->n_fail);
        for (size_t i = 0; i < game_doc->count; i++) {
            const ow_check_t *c = &game_doc->checks[i];
            const char *ss = c->sev == OW_PASS ? "pass" : (c->sev == OW_WARN ? "warn" : "fail");
            fputs("    {\"id\": ", f); ow_json_str(f, c->id);
            fputs(", \"title\": ", f); ow_json_str(f, c->title);
            fprintf(f, ", \"status\": \"%s\", \"detail\": ", ss); ow_json_str(f, c->detail);
            fputs(", \"hint\": ", f); ow_json_str(f, c->hint);
            fprintf(f, "}%s\n", (i + 1 < game_doc->count) ? "," : "");
        }
        fputs("  ]}\n", f);
    } else {
        fputs("  \"checklist\": null\n", f);
    }
    fputs("}\n", f);
}

void ow_print_game_human(FILE *f, const ow_running_game_t *g, const ow_doctor_t *game_doc) {
    if (!g->running) {
        fputs("No running game detected.\n", f);
        return;
    }
    fprintf(f, "Running Game: %s (AppID %s, PID %d, %s)\n",
            g->name, g->appid[0] ? g->appid : "n/a", g->pid,
            g->focused ? "focused" : "background");
    fprintf(f, "  Stack:   %s · %s · %s  |  Uptime: %llum %llus\n",
            g->stack_runtime, g->stack_display, g->stack_api,
            (unsigned long long)(g->uptime_sec / 60), (unsigned long long)(g->uptime_sec % 60));
    fprintf(f, "  VRAM:    %llu MiB dGPU (session peak: %llu MiB)\n",
            (unsigned long long)g->dgpu_vram_mib, (unsigned long long)g->peak_dgpu_mib);
    fprintf(f, "  Memory:  RSS %llu MiB (anon %llu, file %llu) · Swap %llu MiB · Threads %d · MajFlt %llu · Read %llu MiB\n",
            (unsigned long long)(g->rss_kib >> 10),
            (unsigned long long)(g->anon_kib >> 10),
            (unsigned long long)(g->file_kib >> 10),
            (unsigned long long)(g->swap_kib >> 10),
            g->threads,
            (unsigned long long)g->majflt,
            (unsigned long long)(g->read_bytes >> 20));
    if (g->last_load_line[0])
        fprintf(f, "  Log:     %s (errors: %d)\n", g->last_load_line, g->log_error_count);
    if (game_doc && game_doc->count > 0) {
        fprintf(f, "  Registered Checklist (%s): %d pass, %d warn, %d fail\n",
                g->profile_id, game_doc->n_pass, game_doc->n_warn, game_doc->n_fail);
        for (size_t i = 0; i < game_doc->count; i++) {
            const ow_check_t *c = &game_doc->checks[i];
            const char *tag = c->sev == OW_PASS ? "[PASS]" : (c->sev == OW_WARN ? "[WARN]" : "[FAIL]");
            fprintf(f, "    %s %-32s %s\n", tag, c->title, c->detail);
            if (c->hint[0])
                fprintf(f, "           -> %s\n", c->hint);
        }
    }
}
