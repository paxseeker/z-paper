#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <limits.h>

#define Z_LOG_IMPLEMENTATION
#include "z-log.h"

#include "wayland.h"
#include "config.h"
#include "output.h"

static ZpWayland g_wl;
static ZpOutputManager g_output_mgr;
static ZpConfig g_config;
static int g_inotify_fd = -1;
static bool g_needs_reload = false;
static char g_pid_path[1024];

/* Returns pid of a running daemon via $XDG_RUNTIME_DIR/zpaper.pid, or 0. */
static pid_t find_running_daemon(void) {
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime) return 0;
    char path[1024];
    snprintf(path, sizeof(path), "%s/zpaper.pid", runtime);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    pid_t pid = 0;
    if (fscanf(f, "%d", &pid) != 1) pid = 0;
    fclose(f);
    if (pid <= 0) return 0;
    if (kill(pid, 0) != 0) return 0; // not running (or not ours)
    return pid;
}

static void write_pid_file(void) {
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime) return;
    snprintf(g_pid_path, sizeof(g_pid_path), "%s/zpaper.pid", runtime);
    FILE *f = fopen(g_pid_path, "w");
    if (!f) {
        WARN("Cannot write pid file: %s", g_pid_path);
        return;
    }
    fprintf(f, "%d\n", (int)getpid());
    fclose(f);
}

static void remove_pid_file(void) {
    if (g_pid_path[0]) unlink(g_pid_path);
}

static void handle_signal_exit(int sig) {
    (void)sig;
    g_wl.running = false;
}

static void handle_signal_reload(int sig) {
    (void)sig;
    g_needs_reload = true;
}

static void setup_signals(void) {
    struct sigaction sa = {0};
    sigemptyset(&sa.sa_mask);
    sa.sa_handler = handle_signal_exit;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    struct sigaction sa_rl = {0};
    sigemptyset(&sa_rl.sa_mask);
    sa_rl.sa_handler = handle_signal_reload;
    sigaction(SIGUSR1, &sa_rl, NULL);
}

static void setup_inotify(void) {
    if (g_inotify_fd >= 0) close(g_inotify_fd);
    g_inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (g_inotify_fd < 0) return;

    int flags = IN_CLOSE_WRITE | IN_MOVED_TO;

    if (g_config.config_path)
        inotify_add_watch(g_inotify_fd, g_config.config_path, flags);

    for (int i = 0; i < g_config.output_count; i++) {
        if (g_config.outputs[i].image_path)
            inotify_add_watch(g_inotify_fd, g_config.outputs[i].image_path, flags);
    }
}

static void handle_inotify(void) {
    char buf[4096]
        __attribute__((aligned(__alignof__(struct inotify_event))));
    if (read(g_inotify_fd, buf, sizeof(buf)) > 0)
        g_needs_reload = true;
}

static void reload_wallpapers(void) {
    INFO("Reloading wallpapers...");
    config_reload(&g_config);
    setup_inotify();
    output_manager_apply_config(&g_output_mgr, &g_wl, &g_config);
    g_needs_reload = false;
}

int main(int argc, char **argv) {
    Z_LOG_INIT();

    int ret = config_parse(&g_config, argc, argv);
    if (ret < 0) { Z_LOG_EXIT(); return 1; }
    if (ret == 1) { Z_LOG_EXIT(); return 0; }
    config_print(&g_config);

    if (g_config.reload) {
        INFO("Reload via --reload, exiting");
        config_free(&g_config);
        Z_LOG_EXIT();
        return 0;
    }

    /* If a daemon is already running, delegate to it: persist config and
     * signal a reload, then exit. The daemon's inotify watch picks up the
     * config change automatically. */
    if (!g_config.reload) {
        pid_t daemon = find_running_daemon();
        if (daemon > 0) {
            INFO("Daemon running (pid %d), asking it to reload", (int)daemon);
            if (g_config.has_cli) config_save(&g_config);
            kill(daemon, SIGUSR1);
            config_free(&g_config);
            Z_LOG_EXIT();
            return 0;
        }
    }

    output_manager_init(&g_output_mgr);

    g_wl.output_mgr_data = &g_output_mgr;
    g_wl.output_global_add = output_manager_global_add;
    g_wl.output_global_remove = output_manager_global_remove;

    if (wayland_init(&g_wl) < 0) {
        ERROR("Cannot connect to Wayland compositor");
        config_free(&g_config);
        Z_LOG_EXIT();
        return 1;
    }

    setup_signals();
    setup_inotify();
    output_manager_apply_config(&g_output_mgr, &g_wl, &g_config);

    if (g_config.has_cli) config_save(&g_config);
    write_pid_file();

    while (g_wl.running) {
        struct pollfd fds[2];
        int nfds = 0;

        while (wl_display_prepare_read(g_wl.display) < 0)
            wl_display_dispatch_pending(g_wl.display);

        wl_display_flush(g_wl.display);

        int wl_fd = wl_display_get_fd(g_wl.display);
        fds[nfds].fd = wl_fd;
        fds[nfds].events = POLLIN;
        nfds++;

        if (g_inotify_fd >= 0) {
            fds[nfds].fd = g_inotify_fd;
            fds[nfds].events = POLLIN;
            nfds++;
        }

        if (poll(fds, nfds, -1) < 0) {
            if (errno == EINTR) {
                wl_display_cancel_read(g_wl.display);
                continue;
            }
            wl_display_cancel_read(g_wl.display);
            break;
        }

        wl_display_read_events(g_wl.display);
        wl_display_dispatch_pending(g_wl.display);

        if (g_inotify_fd >= 0 && nfds > 1 && (fds[1].revents & POLLIN))
            handle_inotify();

        if (g_needs_reload) reload_wallpapers();
    }

    remove_pid_file();
    output_manager_destroy(&g_output_mgr);
    wayland_destroy(&g_wl);
    config_free(&g_config);
    if (g_inotify_fd >= 0) close(g_inotify_fd);

    Z_LOG_EXIT();
    return 0;
}
