/* nt_config: schema-driven settings. One list (include/nt/settings_list.h) defines every setting:
 * the config file, validation, reset-to-default and the Settings UI are all derived from it.
 * Only settings wired to real behaviour may appear in the schema.
 * File format: INI-style "[section]" + "key = value", '#' comments. Saving rewrites values in
 * place and preserves comments, unknown keys and ordering; writes are atomic (tmp + rename). */
#ifndef NT_CONFIG_H
#define NT_CONFIG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum nt_cfg_type { NT_CFG_BOOL, NT_CFG_INT, NT_CFG_NUM, NT_CFG_STR, NT_CFG_ENUM, NT_CFG_COLOR };

typedef struct nt_setting_def {
    const char *section, *key; /* file location: [section] key */
    const char *label, *help;  /* UI text */
    enum nt_cfg_type type;
    double min, max;           /* INT/NUM bounds; STR: max is the byte limit */
    const char *const *choices; /* ENUM: NULL-terminated */
    const char *def;           /* default, in file syntax */
    uint32_t apply;            /* NT_APPLY_* : what must be refreshed when it changes */
} nt_setting_def;

enum { NT_APPLY_LIVE = 0, NT_APPLY_RENDER = 1u << 0, NT_APPLY_FONT = 1u << 1,
       NT_APPLY_LAYOUT = 1u << 2, NT_APPLY_NEW_SESSION = 1u << 3 };

typedef union nt_cfg_value {
    bool b;
    int64_t i;
    double n;
    char *s;      /* owned, NUL-terminated (STR) */
    int e;        /* index into choices (ENUM) */
    uint32_t rgb; /* 0xRRGGBB (COLOR) */
} nt_cfg_value;

extern const char *const nt_choice_cursor[];
extern const char *const nt_choice_theme[];

#include "nt/settings_list.h"
enum nt_setting_id {
#define NT_X_ID(id, ...) NT_SET_##id,
    NT_SETTINGS(NT_X_ID)
#undef NT_X_ID
    NT_SET_COUNT
};

extern const nt_setting_def nt_settings[];
extern const size_t nt_settings_count;

typedef struct nt_config {
    nt_cfg_value *v; /* nt_settings_count entries */
    bool *set;       /* true if explicitly present in the file (vs default) */
} nt_config;

/* Report callback for load problems: line number (0 = n/a) and message. */
typedef void (*nt_cfg_report)(void *ctx, unsigned line, const char *msg);

int nt_config_init(nt_config *c);   /* all defaults; 0 or -1 (ENOMEM) */
void nt_config_free(nt_config *c);
/* Parse text. Invalid lines/values are reported and skipped (the default is kept). */
void nt_config_parse(nt_config *c, const char *text, size_t len, nt_cfg_report rep, void *ctx);
/* Load from path. Missing file is not an error (returns 0, defaults). -1 on read error. */
int nt_config_load(nt_config *c, const char *path, nt_cfg_report rep, void *ctx);
/* Save: merges current values into the existing file text (preserving comments). 0 or -1. */
int nt_config_save(const nt_config *c, const char *path);

int nt_config_find(const char *section, const char *key); /* index or -1 */
/* Validate and set from text. Returns 0, or -1 with a message in err. */
int nt_config_set(nt_config *c, size_t idx, const char *text, char *err, size_t errcap);
void nt_config_reset(nt_config *c, size_t idx);
/* Format a value in file syntax into out. Returns length (truncated to cap-1). */
size_t nt_config_format(const nt_config *c, size_t idx, char *out, size_t cap);

/* $XDG_CONFIG_HOME/nt/nt.conf or ~/.config/nt/nt.conf into out. 0 or -1. */
int nt_config_default_path(char *out, size_t cap);

/* Typed accessors by NT_SET_* index. */
static inline bool nt_cfg_b(const nt_config *c, size_t i) { return c->v[i].b; }
static inline int64_t nt_cfg_i(const nt_config *c, size_t i) { return c->v[i].i; }
static inline double nt_cfg_n(const nt_config *c, size_t i) { return c->v[i].n; }
static inline const char *nt_cfg_s(const nt_config *c, size_t i) { return c->v[i].s; }
static inline int nt_cfg_e(const nt_config *c, size_t i) { return c->v[i].e; }
static inline uint32_t nt_cfg_rgb(const nt_config *c, size_t i) { return c->v[i].rgb; }

#endif
