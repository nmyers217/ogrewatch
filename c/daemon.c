#define _GNU_SOURCE
#include "ogrewatch.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static void get_ctl_sock_path(char *out, size_t cap) {
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    if (xdg && xdg[0])
        snprintf(out, cap, "%s/ogrewatch.sock", xdg);
    else
        snprintf(out, cap, "/run/user/%u/ogrewatch.sock", (unsigned)getuid());
}

static int connect_hypr_events(void) {
    char path[OW_MAX_PATH];
    if (!ow_find_hypr_socket(".socket2.sock", path, sizeof(path)))
        return -1;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    strcpy(addr.sun_path, path);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    return fd;
}

static int bind_ctl_socket(const char *path) {
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    strcpy(addr.sun_path, path);

    mode_t old_mask = umask(0177);
    int brc = bind(fd, (struct sockaddr *)&addr, sizeof(addr));
    umask(old_mask);
    if (brc != 0) {
        close(fd);
        return -1;
    }
    chmod(path, 0600);
    if (listen(fd, 8) != 0) {
        close(fd);
        unlink(path);
        return -1;
    }
    return fd;
}

static void handle_ctl_client(int cfd, const ow_status_t *cached, uint64_t peak_dgpu_mib) {
    char req[64];
    ssize_t n = read(cfd, req, sizeof(req) - 1);
    if (n <= 0) {
        close(cfd);
        return;
    }
    req[n] = '\0';
    ow_trim(req);

    FILE *fp = fdopen(cfd, "w");
    if (!fp) {
        close(cfd);
        return;
    }

    if (strcmp(req, "PING") == 0) {
        fprintf(fp, "{\"ok\":true,\"version\":\"%s\",\"game_running\":%s,\"game_pid\":%d,\"peak_dgpu_mib\":%llu,\"game_name\":",
                OW_VERSION,
                cached->game.running ? "true" : "false",
                cached->game.pid,
                (unsigned long long)(cached->game.running ? peak_dgpu_mib : 0ULL));
        ow_json_str(fp, cached->game.name);
        fputs("}\n", fp);
    } else {
        fputs("{\"error\":\"unknown command\"}\n", fp);
    }
    fclose(fp);
}

int ow_run_daemon(void) {
    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN);

    char ctl_path[OW_MAX_PATH];
    get_ctl_sock_path(ctl_path, sizeof(ctl_path));

    int ctl_fd = bind_ctl_socket(ctl_path);
    if (ctl_fd < 0) {
        fprintf(stderr, "ogrewatch daemon: failed to bind %s\n", ctl_path);
        return 1;
    }

    int hypr_fd = connect_hypr_events();
    ow_status_t st;
    memset(&st, 0, sizeof(st));
    ow_discover_gpus(&st);
    ow_collect_focus(&st);
    ow_detect_running_game(&st, NULL);

    int tracked_pid = st.game.running ? st.game.pid : 0;
    uint64_t peak_dgpu_mib = st.game.running ? st.game.dgpu_vram_mib : 0;
    char ev_buf[2048];
    size_t ev_len = 0;

    while (!g_stop) {
        struct pollfd pfds[2];
        nfds_t nfds = 0;
        pfds[nfds++] = (struct pollfd){ .fd = ctl_fd, .events = POLLIN };
        if (hypr_fd >= 0)
            pfds[nfds++] = (struct pollfd){ .fd = hypr_fd, .events = POLLIN };

        /* 0% idle CPU: block indefinitely when no game is running; sample dmem every 3s while a game is running. */
        int timeout_ms = st.game.running ? 3000 : (hypr_fd < 0 ? 5000 : -1);
        int rc = poll(pfds, nfds, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            break;
        }

        if (rc == 0) {
            if (hypr_fd < 0)
                hypr_fd = connect_hypr_events();
            ow_discover_gpus(&st);
            ow_collect_focus(&st);
            ow_detect_running_game(&st, NULL);
            if (!st.game.running) {
                tracked_pid = 0;
                peak_dgpu_mib = 0;
            } else {
                if (st.game.pid != tracked_pid) {
                    tracked_pid = st.game.pid;
                    peak_dgpu_mib = st.game.dgpu_vram_mib;
                } else if (st.game.dgpu_vram_mib > peak_dgpu_mib) {
                    peak_dgpu_mib = st.game.dgpu_vram_mib;
                }
            }
            continue;
        }

        if (pfds[0].revents & POLLIN) {
            for (;;) {
                int cfd = accept4(ctl_fd, NULL, NULL, SOCK_CLOEXEC);
                if (cfd < 0)
                    break;
                handle_ctl_client(cfd, &st, peak_dgpu_mib);
            }
        }

        if (nfds > 1 && (pfds[1].revents & (POLLIN | POLLHUP | POLLERR))) {
            ssize_t n = read(hypr_fd, ev_buf + ev_len, sizeof(ev_buf) - 1 - ev_len);
            if (n <= 0) {
                close(hypr_fd);
                hypr_fd = -1;
                ev_len = 0;
                continue;
            }
            ev_len += (size_t)n;
            ev_buf[ev_len] = '\0';

            bool window_event = false;
            char *line = ev_buf;
            char *nl;
            while ((nl = strchr(line, '\n')) != NULL) {
                *nl = '\0';
                if (strncmp(line, "activewindowv2>>", 16) == 0 ||
                    strncmp(line, "openwindow>>", 12) == 0 ||
                    strncmp(line, "closewindow>>", 13) == 0) {
                    window_event = true;
                }
                line = nl + 1;
            }
            size_t rem = strlen(line);
            if (rem > 0 && line != ev_buf)
                memmove(ev_buf, line, rem);
            ev_len = rem;

            if (window_event) {
                ow_discover_gpus(&st);
                ow_collect_focus(&st);
                ow_detect_running_game(&st, NULL);
                if (!st.game.running) {
                    tracked_pid = 0;
                    peak_dgpu_mib = 0;
                } else if (st.game.pid != tracked_pid) {
                    tracked_pid = st.game.pid;
                    peak_dgpu_mib = st.game.dgpu_vram_mib;
                } else if (st.game.dgpu_vram_mib > peak_dgpu_mib) {
                    peak_dgpu_mib = st.game.dgpu_vram_mib;
                }
            }
        }
    }

    if (hypr_fd >= 0)
        close(hypr_fd);
    close(ctl_fd);
    unlink(ctl_path);
    return 0;
}

bool ow_daemon_query(const char *req, char *out, size_t cap) {
    char ctl_path[OW_MAX_PATH];
    get_ctl_sock_path(ctl_path, sizeof(ctl_path));

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(ctl_path) >= sizeof(addr.sun_path)) {
        close(fd);
        return false;
    }
    strcpy(addr.sun_path, ctl_path);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return false;
    }

    size_t len = strlen(req);
    if (write(fd, req, len) != (ssize_t)len) {
        close(fd);
        return false;
    }

    size_t off = 0;
    while (off + 1 < cap) {
        struct pollfd p = { .fd = fd, .events = POLLIN };
        if (poll(&p, 1, 1000) <= 0)
            break;
        ssize_t n = read(fd, out + off, cap - 1 - off);
        if (n <= 0)
            break;
        off += (size_t)n;
    }
    out[off] = '\0';
    close(fd);
    return off > 0;
}
