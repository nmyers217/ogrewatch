#define _GNU_SOURCE
#include "ogrewatch.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void print_usage(FILE *f) {
    fprintf(f,
            "ogrewatch v%s — two-headed static C11 gaming & dual-GPU sentinel\n"
            "Usage:\n"
            "  ogrewatch status [--json]                      Live GPU/dmem/RAM/PSI + running game + profiles\n"
            "  ogrewatch game [--json]                        Deep live telemetry & checklist for the running game\n"
            "  ogrewatch doctor [--game <id>] [--json] [--fast] System + per-game health checks\n"
            "  ogrewatch games [--json]                       List registered per-game checklists (~/.config/ogrewatch/games/)\n"
            "  ogrewatch gpu-probe [--json]                   On-demand dGPU spillover (rxpci/BAR1/clocks/procs)\n"
            "  ogrewatch troubleshoot [--game <id>]           Write fresh snapshot & launch default Omarchy agent\n"
            "  ogrewatch clean-shm [--json]                   Remove orphaned dead Steam /dev/shm files\n"
            "  ogrewatch daemon                               Run event-driven Hyprland watcher (0%% idle CPU)\n",
            OW_VERSION);
}

static void collect_full_status(ow_status_t *st, const ow_gpu_probe_t *probe) {
    memset(st, 0, sizeof(*st));
    st->dmem_delegated    = ow_check_dmem_delegated();
    st->hybrid_env_active = ow_check_hybrid_env();
    ow_discover_gpus(st);
    ow_scan_dmem_scopes(st);
    ow_collect_sys(&st->sys);
    ow_collect_focus(st);
    ow_scan_dev_shm(&st->shm, false, NULL, NULL);
    ow_collect_shader_rewarm(&st->shader_rewarm);
    ow_detect_running_game(st, probe);
    if (!st->daemon_running) {
        char ping[128];
        if (ow_daemon_query("PING\n", ping, sizeof(ping)))
            st->daemon_running = true;
    }
    ow_collect_profile_summaries(st);
}

static int run_troubleshoot(const char *game_arg) {
    ow_gpu_probe_t pr;
    ow_probe_nvidia_gpu(&pr);

    ow_status_t st;
    collect_full_status(&st, &pr);

    ow_doctor_t sys_doc;
    ow_run_doctor(&st, &pr, &sys_doc);

    ow_game_profile_t prof;
    ow_doctor_t game_doc;
    memset(&game_doc, 0, sizeof(game_doc));
    bool have_game_doc = false;
    const char *game_name = st.game.running ? st.game.name : "";

    if (game_arg && game_arg[0]) {
        if (ow_find_game_profile(game_arg, &prof)) {
            ow_eval_game_profile(&prof, st.game.running ? &st.game : NULL, &st.sys, &pr, &game_doc);
            have_game_doc = true;
            game_name = prof.name;
        }
    } else if (st.game.running && st.game.has_profile && ow_find_game_profile(st.game.profile_id, &prof)) {
        ow_eval_game_profile(&prof, &st.game, &st.sys, &pr, &game_doc);
        have_game_doc = true;
        game_name = prof.name;
    }

    const char *xdg = getenv("XDG_RUNTIME_DIR");
    char snap_path[OW_MAX_PATH];
    if (xdg && xdg[0])
        snprintf(snap_path, sizeof(snap_path), "%s/ogrewatch-troubleshoot.json", xdg);
    else
        snprintf(snap_path, sizeof(snap_path), "/run/user/%u/ogrewatch-troubleshoot.json", (unsigned)getuid());

    int sfd = open(snap_path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    FILE *sf = (sfd >= 0) ? fdopen(sfd, "w") : NULL;
    if (sf) {
        fputs("{\n  \"status\": ", sf);
        ow_print_status_json(sf, &st);
        fputs(",\n  \"gpu_probe\": ", sf);
        ow_print_probe_json(sf, &pr);
        fputs(",\n  \"game\": ", sf);
        ow_print_game_json(sf, &st.game, have_game_doc ? &game_doc : NULL);
        fputs(",\n  \"doctor\": ", sf);
        ow_print_doctor_json(sf, &sys_doc, have_game_doc ? &game_doc : NULL, game_name);
        fputs("}\n", sf);
        fclose(sf);
    } else if (sfd >= 0) {
        close(sfd);
    }

    char prompt[1024];
    int total_warn = sys_doc.n_warn + (have_game_doc ? game_doc.n_warn : 0);
    int total_fail = sys_doc.n_fail + (have_game_doc ? game_doc.n_fail : 0);

    if (st.game.running) {
        snprintf(prompt, sizeof(prompt),
                 "Ogrewatch live troubleshoot for running game %s (AppID %s, PID %d, %s/%s/%s). "
                 "Live state: dGPU %llu/%llu MiB (game %llu MiB, peak %llu MiB, BAR1 %llu MiB, rxpci %d txpci %d MB/s, spillover=%s), "
                 "RAM avail %.1f GiB, doctor %d fail / %d warn. "
                 "Read the full live snapshot at %s (and run `ogrewatch game --json` / `ogrewatch doctor --json` if needed), "
                 "diagnose any issues, and recommend the next step.",
                 st.game.name, st.game.appid[0] ? st.game.appid : "n/a", st.game.pid,
                 st.game.stack_runtime, st.game.stack_display, st.game.stack_api,
                 (unsigned long long)pr.fb_used_mib, (unsigned long long)pr.fb_total_mib,
                 (unsigned long long)st.game.dgpu_vram_mib, (unsigned long long)st.game.peak_dgpu_mib,
                 (unsigned long long)pr.bar1_mib, pr.rxpci_mb_s, pr.txpci_mb_s,
                 pr.spillover_detected ? "YES" : "no",
                 (double)st.sys.mem_avail_kib / 1048576.0,
                 total_fail, total_warn, snap_path);
    } else if (have_game_doc) {
        snprintf(prompt, sizeof(prompt),
                 "Ogrewatch pre-flight troubleshoot for %s: doctor reported %d fail / %d warn (dGPU %llu/%llu MiB, RAM avail %.1f GiB). "
                 "Read the full snapshot at %s and help me review or fix any warnings before launching.",
                 game_name, total_fail, total_warn,
                 (unsigned long long)pr.fb_used_mib, (unsigned long long)pr.fb_total_mib,
                 (double)st.sys.mem_avail_kib / 1048576.0, snap_path);
    } else {
        snprintf(prompt, sizeof(prompt),
                 "Ogrewatch system gaming troubleshoot: doctor reported %d fail / %d warn (dGPU %llu/%llu MiB, RAM avail %.1f GiB). "
                 "Read the full snapshot at %s (or run `ogrewatch doctor --json`) and help me diagnose and fix any issues.",
                 total_fail, total_warn,
                 (unsigned long long)pr.fb_used_mib, (unsigned long long)pr.fb_total_mib,
                 (double)st.sys.mem_avail_kib / 1048576.0, snap_path);
    }

    /* Spawn default Omarchy agent detached via omarchy-agent-prompt */
    pid_t pid = fork();
    if (pid < 0)
        return 1;
    if (pid == 0) {
        setsid();
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDOUT_FILENO);
            dup2(dn, STDERR_FILENO);
            close(dn);
        }
        const char *const argv[] = { "omarchy-agent-prompt", prompt, NULL };
        execvp("omarchy-agent-prompt", (char *const *)argv);
        _exit(127);
    }
    printf("Snapshot saved to %s and launched default Omarchy agent.\n", snap_path);
    return 0;
}

int main(int argc, char **argv) {
    const char *cmd = (argc >= 2) ? argv[1] : "status";
    const char *game_arg = NULL;
    bool json = false;
    bool fast = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0)
            json = true;
        else if (strcmp(argv[i], "--fast") == 0)
            fast = true;
        else if (strcmp(argv[i], "--game") == 0 && i + 1 < argc)
            game_arg = argv[++i];
        else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(stdout);
            return 0;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            printf("ogrewatch %s\n", OW_VERSION);
            return 0;
        }
    }

    if (strcmp(cmd, "daemon") == 0)
        return ow_run_daemon();

    if (strcmp(cmd, "troubleshoot") == 0)
        return run_troubleshoot(game_arg);

    if (strcmp(cmd, "status") == 0 || cmd[0] == '-') {
        ow_status_t st;
        collect_full_status(&st, NULL);
        if (json)
            ow_print_status_json(stdout, &st);
        else
            ow_print_status_human(stdout, &st);
        return 0;
    }

    if (strcmp(cmd, "game") == 0) {
        ow_gpu_probe_t pr;
        memset(&pr, 0, sizeof(pr));
        if (!fast)
            ow_probe_nvidia_gpu(&pr);
        ow_status_t st;
        collect_full_status(&st, fast ? NULL : &pr);

        ow_game_profile_t prof;
        ow_doctor_t gdoc;
        memset(&gdoc, 0, sizeof(gdoc));
        bool has_doc = false;
        if (st.game.running && st.game.has_profile && ow_find_game_profile(st.game.profile_id, &prof)) {
            ow_eval_game_profile(&prof, &st.game, &st.sys, fast ? NULL : &pr, &gdoc);
            has_doc = true;
        }
        if (json)
            ow_print_game_json(stdout, &st.game, has_doc ? &gdoc : NULL);
        else
            ow_print_game_human(stdout, &st.game, has_doc ? &gdoc : NULL);
        return 0;
    }

    if (strcmp(cmd, "games") == 0) {
        ow_status_t st;
        collect_full_status(&st, NULL);
        if (json) {
            fputs("[\n", stdout);
            for (size_t i = 0; i < st.profile_count; i++) {
                const ow_profile_summary_t *ps = &st.profiles[i];
                fputs("  {\"id\": ", stdout); ow_json_str(stdout, ps->id);
                fputs(", \"name\": ", stdout); ow_json_str(stdout, ps->name);
                fputs(", \"appid\": ", stdout); ow_json_str(stdout, ps->appid);
                fprintf(stdout, ", \"pass\": %d, \"warn\": %d, \"fail\": %d}%s\n",
                        ps->pass, ps->warn, ps->fail,
                        (i + 1 < st.profile_count) ? "," : "");
            }
            fputs("]\n", stdout);
        } else {
            if (st.profile_count == 0) {
                fputs("No registered game profiles in ~/.config/ogrewatch/games/\n", stdout);
            } else {
                for (size_t i = 0; i < st.profile_count; i++) {
                    const ow_profile_summary_t *ps = &st.profiles[i];
                    fprintf(stdout, "  %-10s %-26s  %d pass, %d warn, %d fail\n",
                            ps->id, ps->name, ps->pass, ps->warn, ps->fail);
                }
            }
        }
        return 0;
    }

    if (strcmp(cmd, "gpu-probe") == 0) {
        ow_gpu_probe_t pr;
        ow_probe_nvidia_gpu(&pr);
        if (json)
            ow_print_probe_json(stdout, &pr);
        else
            ow_print_probe_human(stdout, &pr);
        return pr.available ? 0 : 1;
    }

    if (strcmp(cmd, "doctor") == 0) {
        ow_gpu_probe_t pr;
        memset(&pr, 0, sizeof(pr));
        if (!fast)
            ow_probe_nvidia_gpu(&pr);
        ow_status_t st;
        collect_full_status(&st, fast ? NULL : &pr);

        ow_doctor_t sys_doc;
        ow_run_doctor(&st, fast ? NULL : &pr, &sys_doc);

        ow_game_profile_t prof;
        ow_doctor_t game_doc;
        memset(&game_doc, 0, sizeof(game_doc));
        bool have_game = false;
        const char *gname = NULL;
        if (game_arg && game_arg[0]) {
            if (ow_find_game_profile(game_arg, &prof)) {
                ow_eval_game_profile(&prof, st.game.running ? &st.game : NULL, &st.sys, fast ? NULL : &pr, &game_doc);
                have_game = true;
                gname = prof.name;
            }
        } else if (st.game.running && st.game.has_profile && ow_find_game_profile(st.game.profile_id, &prof)) {
            ow_eval_game_profile(&prof, &st.game, &st.sys, fast ? NULL : &pr, &game_doc);
            have_game = true;
            gname = prof.name;
        }

        if (json)
            ow_print_doctor_json(stdout, &sys_doc, have_game ? &game_doc : NULL, gname);
        else
            ow_print_doctor_human(stdout, &sys_doc, have_game ? &game_doc : NULL, gname);

        int fails = sys_doc.n_fail + (have_game ? game_doc.n_fail : 0);
        int warns = sys_doc.n_warn + (have_game ? game_doc.n_warn : 0);
        return fails > 0 ? 2 : (warns > 0 ? 1 : 0);
    }

    if (strcmp(cmd, "clean-shm") == 0) {
        ow_shm_stats_t shm;
        int cleaned = 0;
        uint64_t freed = 0;
        ow_scan_dev_shm(&shm, true, &cleaned, &freed);
        if (json) {
            printf("{\"found\": %d, \"cleaned\": %d, \"freed_bytes\": %llu, \"freed_mib\": %llu}\n",
                   shm.orphan_count, cleaned,
                   (unsigned long long)freed, (unsigned long long)(freed >> 20));
        } else {
            printf("Cleaned %d / %d orphaned /dev/shm files (freed %llu MiB).\n",
                   cleaned, shm.orphan_count, (unsigned long long)(freed >> 20));
        }
        return 0;
    }

    print_usage(stderr);
    return 1;
}
