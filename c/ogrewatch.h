#ifndef OGREWATCH_H
#define OGREWATCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define OW_VERSION "0.4.1"
#define OW_MAX_GPUS 8
#define OW_MAX_SCOPES 64
#define OW_MAX_PROCS 32
#define OW_MAX_CHECKS 40
#define OW_MAX_PATH 512
#define OW_MAX_PROFILE_ITEMS 24
#define OW_MAX_PROFILES 16

typedef struct {
    char     card_name[32];
    char     render_name[32];
    char     pci_bdf[32];
    char     dmem_key[64];
    uint32_t vendor_id;
    uint32_t device_id;
    char     role[16];          /* "dgpu" or "igpu" */
    char     vendor_name[16];   /* "nvidia", "amd", "intel", "other" */
    uint64_t vram_total_bytes;
    uint64_t vram_used_bytes;
    uint64_t gtt_total_bytes;
    uint64_t gtt_used_bytes;
    int      boot_vga;
} ow_gpu_t;

typedef struct {
    char     name[128];
    char     slice[32];
    uint64_t dgpu_bytes;
    uint64_t igpu_bytes;
} ow_scope_t;

typedef struct {
    int      pid;
    char     name[128];
    uint64_t vram_mib;
    bool     is_compositor;
    bool     is_game;
} ow_gpu_proc_t;

typedef struct {
    bool          available;
    int           temp_c;
    double        power_w;
    int           pclk_mhz;
    int           mclk_mhz;
    int           sm_pct;
    int           mem_pct;
    uint64_t      fb_used_mib;
    uint64_t      fb_total_mib;
    uint64_t      bar1_mib;
    int           rxpci_mb_s;
    int           txpci_mb_s;
    bool          spillover_detected;
    ow_gpu_proc_t procs[OW_MAX_PROCS];
    size_t        proc_count;
} ow_gpu_probe_t;

typedef struct {
    uint64_t mem_total_kib;
    uint64_t mem_avail_kib;
    uint64_t swap_total_kib;
    uint64_t swap_free_kib;
    double   psi_cpu_10;
    double   psi_mem_10;
    double   psi_io_10;
    int      cpu_temp_c;
    int      acpi_temp_c;
    char     platform_profile[32];
} ow_sys_t;

typedef struct {
    bool     active;
    int      pid;
    char     win_class[128];
    char     win_title[128];
    char     cgroup_path[256];
    uint64_t dgpu_bytes;
    bool     is_game;
} ow_focus_t;

typedef struct {
    int      orphan_count;
    uint64_t orphan_bytes;
} ow_shm_stats_t;

typedef struct {
    bool     available;
    char     bin_path[OW_MAX_PATH];
    int      total_games;
    int      warm_games;
    int      stale_games;
    int      unwarmed_games;
    uint64_t dead_cache_bytes;
    char     stale_names[192];
} ow_shader_rewarm_t;

typedef enum {
    OW_PASS = 0,
    OW_WARN = 1,
    OW_FAIL = 2,
} ow_severity_t;

typedef struct {
    char          id[48];
    char          title[96];
    ow_severity_t sev;
    char          detail[256];
    char          hint[256];
} ow_check_t;

typedef struct {
    ow_check_t checks[OW_MAX_CHECKS];
    size_t     count;
    int        n_pass;
    int        n_warn;
    int        n_fail;
} ow_doctor_t;

/* Per-game profile loaded from ~/.config/ogrewatch/games/<id>.json */
typedef struct {
    char     id[64];
    char     name[128];
    char     appid[32];
    char     match_class[128];
    char     match_exe[128];
    char     profile_path[OW_MAX_PATH];
    uint64_t vram_warn_mib;
    uint64_t swap_warn_mib;
    int      rxpci_spill_mb_s;
    char     nocow_paths[OW_MAX_PROFILE_ITEMS][OW_MAX_PATH];
    size_t   nocow_count;
    char     required_env[OW_MAX_PROFILE_ITEMS][256];
    size_t   env_count;
    char     required_args[OW_MAX_PROFILE_ITEMS][128];
    size_t   arg_count;
    char     config_checks[OW_MAX_PROFILE_ITEMS][OW_MAX_PATH];
    size_t   config_count;
    char     patch_checks[OW_MAX_PROFILE_ITEMS][OW_MAX_PATH];
    size_t   patch_count;
    char     log_path[OW_MAX_PATH];
    char     log_session_marker[128];
    char     log_error_pattern[128];
    char     log_load_pattern[128];
} ow_game_profile_t;

/* Live running game state (detected even when alt-tabbed!) */
typedef struct {
    bool     running;
    bool     focused;
    int      pid;
    char     appid[32];
    char     name[128];
    char     exe_name[128];
    char     win_class[128];
    char     cgroup_path[256];
    char     stack_runtime[32];   /* "Proton" or "Native" */
    char     stack_display[32];   /* "Wayland" or "XWayland" */
    char     stack_api[32];       /* "DX12", "DX11", "Vulkan", "OpenGL", "" */
    uint64_t uptime_sec;
    uint64_t rss_kib;
    uint64_t anon_kib;
    uint64_t file_kib;
    uint64_t swap_kib;
    int      threads;
    uint64_t majflt;
    uint64_t read_bytes;
    uint64_t dgpu_vram_mib;
    uint64_t peak_dgpu_mib;
    bool     has_profile;
    char     profile_id[64];
    char     profile_path[OW_MAX_PATH];
    int      log_error_count;
    char     last_load_line[160];
} ow_running_game_t;

typedef struct {
    char id[64];
    char name[128];
    char appid[32];
    int  pass;
    int  warn;
    int  fail;
} ow_profile_summary_t;

typedef struct {
    ow_gpu_t             gpus[OW_MAX_GPUS];
    size_t               gpu_count;
    int                  dgpu_idx;
    int                  igpu_idx;
    ow_scope_t           scopes[OW_MAX_SCOPES];
    size_t               scope_count;
    ow_sys_t             sys;
    ow_focus_t           focus;
    ow_shm_stats_t       shm;
    ow_shader_rewarm_t   shader_rewarm;
    ow_running_game_t    game;
    ow_profile_summary_t profiles[OW_MAX_PROFILES];
    size_t               profile_count;
    bool                 dmem_delegated;
    bool                 hybrid_env_active;
    bool                 daemon_running;
} ow_status_t;

/* util.c */
bool ow_read_file(const char *path, char *buf, size_t cap);
bool ow_read_u64(const char *path, uint64_t *out);
bool ow_read_hex_u32(const char *path, uint32_t *out);
void ow_trim(char *s);
void ow_expand_home(const char *in, char *out, size_t cap);
void ow_json_str(FILE *f, const char *s);
int  ow_check_nocow(const char *path);
bool ow_run_cmd_capture(const char *const argv[], char *out, size_t cap, int timeout_ms);
bool ow_find_hypr_socket(const char *sock_name, char *out, size_t cap);
bool ow_hypr_query(const char *cmd, char *out, size_t cap);

/* gpu.c */
void ow_discover_gpus(ow_status_t *st);
void ow_scan_dmem_scopes(ow_status_t *st);
void ow_probe_nvidia_gpu(ow_gpu_probe_t *pr);

/* sys.c */
void ow_collect_sys(ow_sys_t *sys);
void ow_collect_focus(ow_status_t *st);
void ow_scan_dev_shm(ow_shm_stats_t *shm, bool do_clean, int *cleaned_count, uint64_t *cleaned_bytes);
bool ow_check_dmem_delegated(void);
ow_severity_t ow_check_dmem_health(char *detail, size_t dcap, char *hint, size_t hcap);
bool ow_check_hybrid_env(void);
ow_severity_t ow_check_hybrid_health(const ow_status_t *st, char *detail, size_t dcap, char *hint, size_t hcap);
int  ow_check_btrfs_readahead(int *max_kb, int *count);
bool ow_check_zram_active(void);
bool ow_check_zswap(char *comp_out, size_t comp_cap, int *max_pct_out);
bool ow_check_app_memory_low(uint64_t *bytes_out);
bool ow_check_hyprland_external_dmabuf(void);
bool ow_check_pipewire_quantum(int *min_quantum_out);
ow_severity_t ow_check_hyprland_gaming(char *detail, size_t dcap, char *hint, size_t hcap);
ow_severity_t ow_check_kernel_vm(char *detail, size_t dcap, char *hint, size_t hcap);
ow_severity_t ow_check_power_and_cooling(const ow_sys_t *sys, bool is_nvidia, char *detail, size_t dcap, char *hint, size_t hcap);
ow_severity_t ow_check_bg_services(char *detail, size_t dcap, char *hint, size_t hcap);
bool ow_check_global_shader_cache_env(void);
void ow_collect_shader_rewarm(ow_shader_rewarm_t *sr);
bool ow_file_contains_bytes(const char *path, const char *needle);
bool ow_files_differ(const char *path_a, const char *path_b);

/* game.c */
size_t ow_load_game_profiles(ow_game_profile_t *out, size_t max_count);
bool   ow_find_game_profile(const char *id_or_appid, ow_game_profile_t *out);
void   ow_detect_running_game(ow_status_t *st, const ow_gpu_probe_t *probe);
void   ow_eval_game_profile(const ow_game_profile_t *prof, const ow_running_game_t *game,
                            const ow_sys_t *sys, const ow_gpu_probe_t *probe, ow_doctor_t *doc);
bool   ow_check_wayland_steam_overlay(int pid, char *found, size_t fcap);
void   ow_collect_profile_summaries(ow_status_t *st);
void   ow_print_game_json(FILE *f, const ow_running_game_t *g, const ow_doctor_t *game_doc);
void   ow_print_game_human(FILE *f, const ow_running_game_t *g, const ow_doctor_t *game_doc);

/* doctor.c */
void ow_add_check(ow_doctor_t *doc, const char *id, const char *title,
                  ow_severity_t sev, const char *detail, const char *hint);
void ow_run_doctor(const ow_status_t *st, const ow_gpu_probe_t *probe, ow_doctor_t *doc);
void ow_print_status_json(FILE *f, const ow_status_t *st);
void ow_print_status_human(FILE *f, const ow_status_t *st);
void ow_print_doctor_json(FILE *f, const ow_doctor_t *sys_doc, const ow_doctor_t *game_doc, const char *game_name);
void ow_print_doctor_human(FILE *f, const ow_doctor_t *sys_doc, const ow_doctor_t *game_doc, const char *game_name);
void ow_print_probe_json(FILE *f, const ow_gpu_probe_t *pr);
void ow_print_probe_human(FILE *f, const ow_gpu_probe_t *pr);

/* daemon.c */
int  ow_run_daemon(void);
bool ow_daemon_query(const char *req, char *out, size_t cap);

#endif
