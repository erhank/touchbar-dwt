#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char *const DEFAULT_TB_NAMES[] = {
    "Apple Inc. Touch Bar Display Touchpad",
    "MacBookPro17,1 Touch Bar",
    "Mac14,7 Touch Bar",
    NULL,
};

#define DEFAULT_KBD_NAME "Apple Inc. Apple Internal Keyboard / Trackpad"

static volatile sig_atomic_t g_running = 1;

static void handle_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool read_sysfs_line(const char *path, char *buf, size_t len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;
    ssize_t n = read(fd, buf, len - 1);
    close(fd);
    if (n <= 0)
        return false;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    return true;
}

static bool matches_touchbar_name(const char *name, const char *override) {
    if (override)
        return strcmp(name, override) == 0;
    for (int i = 0; DEFAULT_TB_NAMES[i] != NULL; i++) {
        if (strcmp(name, DEFAULT_TB_NAMES[i]) == 0)
            return true;
    }
    return false;
}

static bool find_touchbar_inhibit(char *out_path, size_t out_len, const char *tb_override) {
    DIR *dir = opendir("/sys/class/input");
    if (!dir)
        return false;

    struct dirent *ent;
    bool found = false;
    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "input", 5) != 0)
            continue;
        char name_path[512], name[256];
        snprintf(name_path, sizeof(name_path), "/sys/class/input/%s/name", ent->d_name);
        if (!read_sysfs_line(name_path, name, sizeof(name)))
            continue;
        if (matches_touchbar_name(name, tb_override)) {
            snprintf(out_path, out_len, "/sys/class/input/%s/inhibited", ent->d_name);
            found = true;
            break;
        }
    }
    closedir(dir);
    return found;
}

static bool find_keyboard_event(char *out_path, size_t out_len, const char *kbd_name) {
    DIR *dir = opendir("/sys/class/input");
    if (!dir)
        return false;

    struct dirent *ent;
    bool found = false;
    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "input", 5) != 0)
            continue;
        char path[512], val[256];
        snprintf(path, sizeof(path), "/sys/class/input/%s/name", ent->d_name);
        if (!read_sysfs_line(path, val, sizeof(val)) || strcmp(val, kbd_name) != 0)
            continue;

        /* Distinguish internal keyboard from trackpad (both share the same name):
         * keyboard has capabilities/abs == "0" and capabilities/led != "0". */
        snprintf(path, sizeof(path), "/sys/class/input/%s/capabilities/abs", ent->d_name);
        if (!read_sysfs_line(path, val, sizeof(val)) || strcmp(val, "0") != 0)
            continue;

        snprintf(path, sizeof(path), "/sys/class/input/%s", ent->d_name);
        DIR *sub = opendir(path);
        if (!sub)
            continue;
        struct dirent *sent;
        while ((sent = readdir(sub)) != NULL) {
            if (strncmp(sent->d_name, "event", 5) == 0) {
                snprintf(out_path, out_len, "/dev/input/%s", sent->d_name);
                found = true;
                break;
            }
        }
        closedir(sub);
        if (found)
            break;
    }
    closedir(dir);
    return found;
}

static bool set_inhibited(char *inhibit_path, size_t path_len, const char *tb_override,
                          bool state, bool verbose) {
    const char *v = state ? "1\n" : "0\n";
    int fd = open(inhibit_path, O_WRONLY);
    if (fd < 0 && (errno == ENOENT || errno == ENODEV)) {
        if (find_touchbar_inhibit(inhibit_path, path_len, tb_override))
            fd = open(inhibit_path, O_WRONLY);
    }
    if (fd < 0)
        return false;
    ssize_t n = write(fd, v, 2);
    close(fd);
    if (n == 2) {
        if (verbose)
            fprintf(stderr, "[touchbar-dwt] inhibited=%d\n", state ? 1 : 0);
        return true;
    }
    return false;
}

static bool is_modifier_or_fn(uint16_t code) {
    switch (code) {
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL:
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT:
    case KEY_LEFTALT:
    case KEY_RIGHTALT:
    case KEY_LEFTMETA:
    case KEY_RIGHTMETA:
    case KEY_FN:
        return true;
    default:
        return false;
    }
}

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [options]\n"
            "  --timeout-ms N     Cooldown after last keypress in ms (default: 300, range: 50-5000)\n"
            "  --keyboard NAME    Internal keyboard input device name\n"
            "  --touchbar NAME    Touch Bar input device name\n"
            "  --verbose          Log inhibit state transitions to stderr\n"
            "  -h, --help         Show this help\n",
            prog);
}

int main(int argc, char **argv) {
    int timeout_ms = 300;
    const char *kbd_name = DEFAULT_KBD_NAME;
    const char *tb_override = NULL;
    bool verbose = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--timeout-ms") == 0 && i + 1 < argc) {
            timeout_ms = atoi(argv[++i]);
            if (timeout_ms < 50 || timeout_ms > 5000) {
                fprintf(stderr, "timeout-ms must be between 50 and 5000\n");
                return 1;
            }
        } else if (strcmp(argv[i], "--keyboard") == 0 && i + 1 < argc) {
            kbd_name = argv[++i];
        } else if (strcmp(argv[i], "--touchbar") == 0 && i + 1 < argc) {
            tb_override = argv[++i];
        } else if (strcmp(argv[i], "--verbose") == 0) {
            verbose = true;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    char kbd_path[512] = {0};
    char inhibit_path[512] = {0};
    bool inhibited = false;

    while (g_running) {
        if (!find_keyboard_event(kbd_path, sizeof(kbd_path), kbd_name) ||
            !find_touchbar_inhibit(inhibit_path, sizeof(inhibit_path), tb_override)) {
            if (verbose)
                fprintf(stderr, "[touchbar-dwt] waiting for keyboard & Touch Bar devices...\n");
            sleep(2);
            continue;
        }

        int kbd_fd = open(kbd_path, O_RDONLY | O_NONBLOCK);
        if (kbd_fd < 0) {
            if (verbose)
                perror("[touchbar-dwt] open keyboard");
            sleep(2);
            continue;
        }

        if (verbose) {
            fprintf(stderr, "[touchbar-dwt] watching %s -> %s (timeout=%dms)\n",
                    kbd_path, inhibit_path, timeout_ms);
        }

        /* Ensure Touch Bar starts enabled */
        set_inhibited(inhibit_path, sizeof(inhibit_path), tb_override, false, false);
        inhibited = false;
        int64_t deadline = 0;

        while (g_running) {
            int poll_timeout = -1; /* Sleep indefinitely when idle (0 wakeups/sec) */
            if (inhibited) {
                int64_t rem = deadline - now_ms();
                if (rem <= 0) {
                    set_inhibited(inhibit_path, sizeof(inhibit_path), tb_override, false, verbose);
                    inhibited = false;
                    continue;
                }
                poll_timeout = (int)rem;
            }

            struct pollfd pfd = { .fd = kbd_fd, .events = POLLIN };
            int rc = poll(&pfd, 1, poll_timeout);
            if (rc < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (rc == 0) {
                /* Cooldown expired */
                if (inhibited) {
                    set_inhibited(inhibit_path, sizeof(inhibit_path), tb_override, false, verbose);
                    inhibited = false;
                }
                continue;
            }
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
                break;

            struct input_event evs[64];
            ssize_t n = read(kbd_fd, evs, sizeof(evs));
            if (n < 0) {
                if (errno == EAGAIN || errno == EINTR)
                    continue;
                break;
            }
            if (n == 0)
                break;

            bool trigger = false;
            size_t count = (size_t)n / sizeof(evs[0]);
            for (size_t i = 0; i < count; i++) {
                if (evs[i].type == EV_KEY &&
                    (evs[i].value == 1 || evs[i].value == 2) &&
                    !is_modifier_or_fn(evs[i].code)) {
                    trigger = true;
                }
            }

            if (trigger) {
                deadline = now_ms() + timeout_ms;
                if (!inhibited) {
                    if (set_inhibited(inhibit_path, sizeof(inhibit_path), tb_override, true, verbose))
                        inhibited = true;
                }
            }
        }

        close(kbd_fd);
        if (inhibited) {
            set_inhibited(inhibit_path, sizeof(inhibit_path), tb_override, false, verbose);
            inhibited = false;
        }
        if (g_running)
            sleep(1);
    }

    if (inhibit_path[0])
        set_inhibited(inhibit_path, sizeof(inhibit_path), tb_override, false, verbose);

    return 0;
}
