#ifndef ZPAPER_CONFIG_H
#define ZPAPER_CONFIG_H

#include <stdbool.h>

#define ZPAPER_MAX_OUTPUTS 16

typedef struct {
    char *name;        // output name (e.g. "eDP-1")
    char *image_path;  // wallpaper image path
    char *mode;        // "cover", "fill", "fit", "center", "tile" (NULL = use default)
    bool has_mode;
} OutputEntry;

typedef struct {
    char *default_mode;       // global default mode
    OutputEntry outputs[ZPAPER_MAX_OUTPUTS];
    int output_count;
    char *config_path;        // path to config file (~/.config/zpaper/config.json)
    bool reload;              // --reload flag
    bool has_cli;             // true if CLI args produced output entries
} ZpConfig;

int  config_parse(ZpConfig *cfg, int argc, char **argv);
void config_save(ZpConfig *cfg);
void config_reload(ZpConfig *cfg);
void config_free(ZpConfig *cfg);
void config_print(ZpConfig *cfg); // debug print

#endif
