#define _POSIX_C_SOURCE 200809L
#include "config.h"
#include "z-log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define Z_CLI_IMPLEMENTATION
#include "z-cli.h"
#define Z_JSON_IMPLEMENTATION
#include "z-json.h"

static void config_merge_json(ZpConfig *cfg, const char *path) {
    ZJson *root = z_json_parse_file(path);
    if (!root) {
        WARN("Cannot read config file: %s", path);
        return;
    }

    ZJson *gm = z_json_object_get(root, "mode");
    const char *global_mode = gm && gm->type == Z_JSON_STRING ? gm->value.str_val : NULL;
    if (global_mode) {
        free(cfg->default_mode);
        cfg->default_mode = strdup(global_mode);
    }

    ZJson *outputs = z_json_object_get(root, "outputs");
    if (outputs && outputs->type == Z_JSON_OBJECT) {
        for (size_t i = 0; i < outputs->value.object.count; i++) {
            const char *out_name = outputs->value.object.keys[i];
            ZJson *out_cfg = outputs->value.object.values[i];

            if (cfg->output_count >= ZPAPER_MAX_OUTPUTS) break;

            OutputEntry *entry = &cfg->outputs[cfg->output_count];
            entry->name = strdup(out_name);
            entry->has_mode = false;

            ZJson *img_j = z_json_object_get(out_cfg, "image");
            const char *img = img_j && img_j->type == Z_JSON_STRING ? img_j->value.str_val : NULL;
            entry->image_path = img ? strdup(img) : NULL;

            ZJson *mode_j = z_json_object_get(out_cfg, "mode");
            const char *mode = mode_j && mode_j->type == Z_JSON_STRING ? mode_j->value.str_val : NULL;
            if (mode) {
                entry->mode = strdup(mode);
                entry->has_mode = true;
            }

            cfg->output_count++;
        }
    }

    z_json_free(root);
}

int config_parse(ZpConfig *cfg, int argc, char **argv) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->default_mode = strdup("cover");

    z_cli_t cli;
    z_cli_init(&cli, "zpaper", "0.1.0");
    z_cli_set_description(&cli, "Wayland wallpaper daemon");

    char *cli_image = NULL;
    char *cli_output = NULL;
    char *cli_mode = NULL;
    char *cli_config = NULL;

    z_cli_add_option(&cli, 'o', "output", "Output name (e.g. eDP-1)", Z_CLI_STRING, &cli_output);
    z_cli_add_option(&cli, 'i', "image", "Path to wallpaper image", Z_CLI_STRING, &cli_image);
    z_cli_add_option(&cli, 'm', "mode", "Fit mode: cover/fill/fit/center/tile", Z_CLI_STRING, &cli_mode);
    z_cli_add_option(&cli, 'c', "config", "Config file path", Z_CLI_STRING, &cli_config);
    z_cli_add_flag(&cli, 'r', "reload", "Reload config and wallpapers", &cfg->reload);
    z_cli_add_flag(&cli, 'h', "help", "Show this help", NULL);

    if (z_cli_parse(&cli, argc, argv) != 0) {
        z_cli_print_help(&cli);
        z_cli_destroy(&cli);
        return -1;
    }

    for (int i = 0; i < cli.arg_count; i++) {
        if (cli.args[i].found && cli.args[i].long_name &&
            strcmp(cli.args[i].long_name, "help") == 0) {
            z_cli_print_help(&cli);
            z_cli_destroy(&cli);
            return 1;
        }
    }

    const char *home = getenv("HOME");
    if (cli_config) {
        cfg->config_path = strdup(cli_config);
    } else if (home) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/.config/zpaper/config.json", home);
        cfg->config_path = strdup(path);
    }

    if (cfg->config_path) {
        FILE *f = fopen(cfg->config_path, "r");
        if (f) {
            fclose(f);
            config_merge_json(cfg, cfg->config_path);
        }
    }

    cfg->has_cli = cli_output && cli_image;

    if (cli_output && cli_image) {
        OutputEntry *entry = NULL;
        for (int i = 0; i < cfg->output_count; i++) {
            if (strcmp(cfg->outputs[i].name, cli_output) == 0) {
                entry = &cfg->outputs[i];
                break;
            }
        }
        if (!entry && cfg->output_count < ZPAPER_MAX_OUTPUTS) {
            entry = &cfg->outputs[cfg->output_count++];
            entry->name = strdup(cli_output);
        }
        if (entry) {
            free(entry->image_path);
            entry->image_path = strdup(cli_image);
            if (cli_mode) {
                free(entry->mode);
                entry->mode = strdup(cli_mode);
                entry->has_mode = true;
            }
        }
    } else if (cli_image && !cli_output) {
        for (int i = 0; i < cfg->output_count; i++) {
            free(cfg->outputs[i].image_path);
            cfg->outputs[i].image_path = strdup(cli_image);
            if (cli_mode) {
                free(cfg->outputs[i].mode);
                cfg->outputs[i].mode = strdup(cli_mode);
                cfg->outputs[i].has_mode = true;
            }
        }
    }

    if (cli_mode && !cli_image) {
        free(cfg->default_mode);
        cfg->default_mode = strdup(cli_mode);
    }

    z_cli_destroy(&cli);
    return 0;
}

void config_save(ZpConfig *cfg) {
    if (!cfg->config_path || cfg->output_count == 0) return;

    // Don't overwrite an existing file
    FILE *check = fopen(cfg->config_path, "r");
    if (check) { fclose(check); return; }

    // Ensure directory exists
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", cfg->config_path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = '\0';
        char cmd[2048];
        snprintf(cmd, sizeof(cmd), "mkdir -p '%s'", dir);
        system(cmd);
    }

    FILE *f = fopen(cfg->config_path, "w");
    if (!f) {
        WARN("Cannot write config: %s", cfg->config_path);
        return;
    }

    fprintf(f, "{\n");
    if (cfg->default_mode && strcmp(cfg->default_mode, "cover") != 0)
        fprintf(f, "  \"mode\": \"%s\",\n", cfg->default_mode);
    fprintf(f, "  \"outputs\": {\n");
    for (int i = 0; i < cfg->output_count; i++) {
        OutputEntry *e = &cfg->outputs[i];
        fprintf(f, "    \"%s\": {\n", e->name);
        fprintf(f, "      \"image\": \"%s\"", e->image_path ? e->image_path : "");
        if (e->has_mode)
            fprintf(f, ",\n      \"mode\": \"%s\"", e->mode);
        fprintf(f, "\n    }");
        if (i < cfg->output_count - 1) fputc(',', f);
        fputc('\n', f);
    }
    fprintf(f, "  }\n}\n");
    fclose(f);

    INFO("Config saved to %s", cfg->config_path);
}

void config_free(ZpConfig *cfg) {
    free(cfg->default_mode);
    free(cfg->config_path);
    for (int i = 0; i < cfg->output_count; i++) {
        free(cfg->outputs[i].name);
        free(cfg->outputs[i].image_path);
        free(cfg->outputs[i].mode);
    }
    memset(cfg, 0, sizeof(*cfg));
}

void config_reload(ZpConfig *cfg) {
    char *saved_path = cfg->config_path ? strdup(cfg->config_path) : NULL;
    char *saved_mode = cfg->default_mode ? strdup(cfg->default_mode) : NULL;

    for (int i = 0; i < cfg->output_count; i++) {
        free(cfg->outputs[i].name);
        free(cfg->outputs[i].image_path);
        free(cfg->outputs[i].mode);
    }
    cfg->output_count = 0;

    free(cfg->config_path);
    free(cfg->default_mode);
    cfg->config_path = saved_path;
    cfg->default_mode = saved_mode ? saved_mode : strdup("cover");

    if (cfg->config_path) {
        FILE *f = fopen(cfg->config_path, "r");
        if (f) {
            fclose(f);
            config_merge_json(cfg, cfg->config_path);
        }
    }
}

void config_print(ZpConfig *cfg) {
    INFO("Config: mode=%s outputs=%d", cfg->default_mode, cfg->output_count);
    for (int i = 0; i < cfg->output_count; i++) {
        INFO("  output[%d]: name=%s image=%s mode=%s", i,
            cfg->outputs[i].name,
            cfg->outputs[i].image_path ? cfg->outputs[i].image_path : "(null)",
            cfg->outputs[i].has_mode ? cfg->outputs[i].mode : cfg->default_mode);
    }
}
