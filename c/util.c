#define _GNU_SOURCE
#include "ogrewatch.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef FS_IOC_GETFLAGS
#define FS_IOC_GETFLAGS _IOR('f', 1, long)
#endif
#ifndef FS_NOCOW_FL
#define FS_NOCOW_FL 0x00800000
#endif

bool ow_read_file(const char *path, char *buf, size_t cap) {
    if (!path || !buf || cap == 0)
        return false;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    size_t off = 0;
    while (off + 1 < cap) {
        ssize_t n = read(fd, buf + off, cap - 1 - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            return false;
        }
        if (n == 0)
            break;
        off += (size_t)n;
    }
    close(fd);
    buf[off] = '\0';
    return true;
}

void ow_trim(char *s) {
    if (!s)
        return;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        s[--len] = '\0';
    char *p = s;
    while (*p && isspace((unsigned char)*p))
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
}

void ow_expand_home(const char *in, char *out, size_t cap) {
    if (!in || !out || cap == 0)
        return;
    if (in[0] == '~' && (in[1] == '/' || in[1] == '\0')) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(out, cap, "%s%s", home, in + 1);
            return;
        }
    }
    snprintf(out, cap, "%s", in);
}

bool ow_read_u64(const char *path, uint64_t *out) {
    char buf[64];
    if (!ow_read_file(path, buf, sizeof(buf)))
        return false;
    ow_trim(buf);
    if (!buf[0] || !isdigit((unsigned char)buf[0]))
        return false;
    char *end = NULL;
    errno = 0;
    unsigned long long v = strtoull(buf, &end, 10);
    if (errno != 0 || end == buf)
        return false;
    *out = (uint64_t)v;
    return true;
}

bool ow_read_hex_u32(const char *path, uint32_t *out) {
    char buf[64];
    if (!ow_read_file(path, buf, sizeof(buf)))
        return false;
    ow_trim(buf);
    if (!buf[0])
        return false;
    char *end = NULL;
    errno = 0;
    unsigned long v = strtoul(buf, &end, 0);
    if (errno != 0 || end == buf)
        return false;
    *out = (uint32_t)v;
    return true;
}

void ow_json_str(FILE *f, const char *s) {
    fputc('"', f);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            switch (*p) {
                case '"':  fputs("\\\"", f); break;
                case '\\': fputs("\\\\", f); break;
                case '\b': fputs("\\b", f); break;
                case '\f': fputs("\\f", f); break;
                case '\n': fputs("\\n", f); break;
                case '\r': fputs("\\r", f); break;
                case '\t': fputs("\\t", f); break;
                default:
                    if (*p < 0x20)
                        fprintf(f, "\\u%04x", *p);
                    else
                        fputc(*p, f);
            }
        }
    }
    fputc('"', f);
}

int ow_check_nocow(const char *path) {
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return -1;
    long flags = 0;
    int rc = ioctl(fd, FS_IOC_GETFLAGS, &flags);
    close(fd);
    if (rc < 0)
        return -1;
    return (flags & FS_NOCOW_FL) ? 1 : 0;
}

bool ow_run_cmd_capture(const char *const argv[], char *out, size_t cap, int timeout_ms) {
    if (!argv || !argv[0] || !out || cap == 0)
        return false;
    out[0] = '\0';

    int pfd[2];
    if (pipe2(pfd, O_CLOEXEC) != 0)
        return false;

    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(pfd[0]);
        close(pfd[1]);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }

    close(pfd[1]);
    int flags = fcntl(pfd[0], F_GETFL, 0);
    if (flags >= 0)
        fcntl(pfd[0], F_SETFL, flags | O_NONBLOCK);

    size_t off = 0;
    int remaining = timeout_ms > 0 ? timeout_ms : 4000;
    while (off + 1 < cap) {
        struct pollfd p = { .fd = pfd[0], .events = POLLIN };
        int pr = poll(&p, 1, remaining);
        if (pr <= 0) {
            if (pr < 0 && errno == EINTR)
                continue;
            break;
        }
        ssize_t n = read(pfd[0], out + off, cap - 1 - off);
        if (n > 0) {
            off += (size_t)n;
        } else if (n == 0) {
            break;
        } else if (errno != EAGAIN && errno != EINTR) {
            break;
        }
    }
    out[off] = '\0';
    close(pfd[0]);

    int status = 0;
    int waited = 0;
    while (waited < 50) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid)
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (r < 0)
            return false;
        usleep(10000);
        waited++;
    }
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    return false;
}

bool ow_find_hypr_socket(const char *sock_name, char *out, size_t cap) {
    const char *xdg = getenv("XDG_RUNTIME_DIR");
    char xdg_buf[64];
    if (!xdg || !xdg[0]) {
        snprintf(xdg_buf, sizeof(xdg_buf), "/run/user/%u", (unsigned)getuid());
        xdg = xdg_buf;
    }

    const char *his = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (his && his[0]) {
        snprintf(out, cap, "%s/hypr/%s/%s", xdg, his, sock_name);
        struct stat st;
        if (stat(out, &st) == 0 && S_ISSOCK(st.st_mode))
            return true;
    }

    char dir_path[OW_MAX_PATH];
    snprintf(dir_path, sizeof(dir_path), "%s/hypr", xdg);
    DIR *d = opendir(dir_path);
    if (!d)
        return false;

    time_t best_mtime = 0;
    bool found = false;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.')
            continue;
        char cand[OW_MAX_PATH * 2];
        int cn = snprintf(cand, sizeof(cand), "%s/%s/%s", dir_path, de->d_name, sock_name);
        if (cn < 0 || (size_t)cn >= sizeof(cand))
            continue;
        struct stat st;
        if (stat(cand, &st) == 0 && S_ISSOCK(st.st_mode)) {
            if (!found || st.st_mtime >= best_mtime) {
                best_mtime = st.st_mtime;
                if ((size_t)cn < cap) {
                    memcpy(out, cand, (size_t)cn + 1);
                    found = true;
                }
            }
        }
    }
    closedir(d);
    return found;
}

bool ow_hypr_query(const char *cmd, char *out, size_t cap) {
    if (!cmd || !out || cap == 0)
        return false;
    out[0] = '\0';

    char sock_path[OW_MAX_PATH];
    if (!ow_find_hypr_socket(".socket.sock", sock_path, sizeof(sock_path)))
        return false;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(sock_path) >= sizeof(addr.sun_path)) {
        close(fd);
        return false;
    }
    strcpy(addr.sun_path, sock_path);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return false;
    }

    size_t len = strlen(cmd);
    if (write(fd, cmd, len) != (ssize_t)len) {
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
