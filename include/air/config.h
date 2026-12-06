/* air_config: schema-driven settings. One list (include/air/settings_list.h) defines every setting:
 * the config file, validation, reset-to-default and the Settings UI are all derived from it.
 * Only settings wired to real behaviour may appear in the schema.
 * File format: INI-style "[section]" + "key = value", '#' comments. Saving rewrites values in
 * place and preserves comments, unknown keys and ordering; writes are atomic (tmp + rename). */
#ifndef AIR_CONFIG_H
#define AIR_CONFIG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* KEYS: key chords separated by spaces, e.g. "ctrl+shift+c ctrl+insert", or "none". Each chord is
 * modifiers (ctrl, shift, alt, super) and one key name (xkb keysym name, checked by the app). */
enum air_cfg_type { AIR_CFG_BOOL, AIR_CFG_INT, AIR_CFG_NUM, AIR_CFG_STR, AIR_CFG_ENUM, AIR_CFG_COLOR, AIR_CFG_KEYS };

typedef struct air_setting_def {
    const char *section, *key; /* file location: [section] key */
    const char *label, *help;  /* UI text */
    enum air_cfg_type type;
    double min, max;           /* INT/NUM bounds; STR: max is the byte limit */
    const char *const *choices; /* ENUM: NULL-terminated */
    const char *def;           /* default, in file syntax */
    uint32_t apply;            /* AIR_APPLY_* : what must be refreshed when it changes */
} air_setting_def;

enum { AIR_APPLY_LIVE = 0, AIR_APPLY_RENDER = 1u << 0, AIR_APPLY_FONT = 1u << 1,
       AIR_APPLY_LAYOUT = 1u << 2, AIR_APPLY_NEW_SESSION = 1u << 3 };

typedef union air_cfg_value {
    bool b;
    int64_t i;
    double n;
    char *s;      /* owned, NUL-terminated (STR, KEYS) */
    int e;        /* index into choices (ENUM) */
    uint32_t rgb; /* 0xRRGGBB (COLOR) */
} air_cfg_value;

extern const char *const air_choice_cursor[];
extern const char *const air_choice_theme[];
extern const char *const air_choice_allow[];

#include "air/settings_list.h"
enum air_setting_id {
#define AIR_X_ID(id, ...) AIR_SET_##id,
    AIR_SETTINGS(AIR_X_ID)
#undef AIR_X_ID
    AIR_SET_COUNT
};

extern const air_setting_def air_settings[];
extern const size_t air_settings_count;

typedef struct air_config {
    air_cfg_value *v; /* air_settings_count entries */
    bool *set;       /* true if explicitly present in the file (vs default) */
} air_config;

/* Report callback for load problems: line number (0 = n/a) and message. */
typedef void (*air_cfg_report)(void *ctx, unsigned line, const char *msg);

int air_config_init(air_config *c);   /* all defaults; 0 or -1 (ENOMEM) */
void air_config_free(air_config *c);
/* Parse text. Invalid lines/values are reported and skipped (the default is kept). */
void air_config_parse(air_config *c, const char *text, size_t len, air_cfg_report rep, void *ctx);
/* Load from path. Missing file is not an error (returns 0, defaults). -1 on read error. */
int air_config_load(air_config *c, const char *path, air_cfg_report rep, void *ctx);
/* Save: merges current values into the existing file text (preserving comments). 0 or -1. */
int air_config_save(const air_config *c, const char *path);

int air_config_find(const char *section, const char *key); /* index or -1 */
/* Validate and set from text. Returns 0, or -1 with a message in err. */
int air_config_set(air_config *c, size_t idx, const char *text, char *err, size_t errcap);
void air_config_reset(air_config *c, size_t idx);
/* Format a value in file syntax into out. Returns length (truncated to cap-1). */
size_t air_config_format(const air_config *c, size_t idx, char *out, size_t cap);

/* $XDG_CONFIG_HOME/air/air.conf or ~/.config/air/air.conf into out; falls back to an existing
 * pre-rename nt/nt.conf when air.conf does not exist. 0 or -1. */
int air_config_default_path(char *out, size_t cap);

/* Typed accessors by AIR_SET_* index. */
static inline bool air_cfg_b(const air_config *c, size_t i) { return c->v[i].b; }
static inline int64_t air_cfg_i(const air_config *c, size_t i) { return c->v[i].i; }
static inline double air_cfg_n(const air_config *c, size_t i) { return c->v[i].n; }
static inline const char *air_cfg_s(const air_config *c, size_t i) { return c->v[i].s; }
static inline int air_cfg_e(const air_config *c, size_t i) { return c->v[i].e; }
static inline uint32_t air_cfg_rgb(const air_config *c, size_t i) { return c->v[i].rgb; }

#endif
