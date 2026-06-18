#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>
#include <sys/inotify.h>
#include <limits.h>

// Z_LOG_IMPLEMENTATION in exactly one translation unit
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
static char *g_watch_path = NULL;

static void handle_signal(int sig) {
    (void)sig;
    g_wl.running = false;
}

static void setup_signals(void) {
    struct sigaction sa = {0};
    sa.sa_handler = handle_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

static int setup_inotify(const char *path) {
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) return -1;

    if (inotify_add_watch(fd, path, IN_CLOSE_WRITE | IN_MOVED_TO) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void handle_inotify(void) {
    char buf[4096]
        __attribute__((aligned(__alignof__(struct inotify_event))));
    if (read(g_inotify_fd, buf, sizeof(buf)) > 0) {
        g_needs_reload = true;
    }
}

static void reload_wallpapers(void) {
    INFO("Reloading wallpapers...");
    output_manager_apply_config(&g_output_mgr, &g_wl, &g_config);
    g_needs_reload = false;
}

int main(int argc, char **argv) {
    Z_LOG_INIT();

    int ret = config_parse(&g_config, argc, argv);
    if (ret < 0) { Z_LOG_EXIT(); return 1; }
    if (ret == 1) { Z_LOG_EXIT(); return 0; }
    config_print(&g_config);

    output_manager_init(&g_output_mgr);

    // Bridge wayland output globals -> output manager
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
    output_manager_apply_config(&g_output_mgr, &g_wl, &g_config);

    // Setup inotify on first wallpaper image
    for (int i = 0; i < g_config.output_count; i++) {
        if (g_config.outputs[i].image_path) {
            g_watch_path = strdup(g_config.outputs[i].image_path);
            g_inotify_fd = setup_inotify(g_watch_path);
            if (g_inotify_fd < 0)
                WARN("Cannot watch file: %s", g_watch_path);
            break;
        }
    }

    // Event loop: proper poll() + wl_display_prepare_read pattern
    while (g_wl.running) {
        struct pollfd fds[2];
        int nfds = 0;

        // Prepare wayland display for reading
        while (wl_display_prepare_read(g_wl.display) < 0) {
            wl_display_dispatch_pending(g_wl.display);
        }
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

        if (g_inotify_fd >= 0 && (fds[1].revents & POLLIN))
            handle_inotify();

        if (g_needs_reload) reload_wallpapers();
    }

    output_manager_destroy(&g_output_mgr);
    wayland_destroy(&g_wl);
    config_free(&g_config);
    free(g_watch_path);
    if (g_inotify_fd >= 0) close(g_inotify_fd);

    Z_LOG_EXIT();
    return 0;
}
