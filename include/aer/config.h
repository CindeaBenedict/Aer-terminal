/* aer_config: schema-driven settings. One list (include/aer/settings_list.h) defines every setting:
 * the config file, validation, reset-to-default and the Settings UI are all derived from it.
 * Only settings wired to real behaviour may appear in the schema.
 * File format: INI-style "[section]" + "key = value", '#' comments. Saving rewrites values in
 * place and preserves comments, unknown keys and ordering; writes are atomic (tmp + rename). */
#ifndef AER_CONFIG_H
#define AER_CONFIG_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* KEYS: key chords separated by spaces, e.g. "ctrl+shift+c ctrl+insert", or "none". Each chord is
 * modifiers (ctrl, shift, alt, super) and one key name (xkb keysym name, checked by the app). */
enum aer_cfg_type { AER_CFG_BOOL, AER_CFG_INT, AER_CFG_NUM, AER_CFG_STR, AER_CFG_ENUM, AER_CFG_COLOR, AER_CFG_KEYS };

typedef struct aer_setting_def {
    const char *section, *key; /* file location: [section] key */
    const char *label, *help;  /* UI text */
    enum aer_cfg_type type;
    double min, max;           /* INT/NUM bounds; STR: max is the byte limit */
    const char *const *choices; /* ENUM: NULL-terminated */
    const char *def;           /* default, in file syntax */
    uint32_t apply;            /* AER_APPLY_* : what must be refreshed when it changes */
} aer_setting_def;

enum { AER_APPLY_LIVE = 0, AER_APPLY_RENDER = 1u << 0, AER_APPLY_FONT = 1u << 1,
       AER_APPLY_LAYOUT = 1u << 2, AER_APPLY_NEW_SESSION = 1u << 3 };

typedef union aer_cfg_value {
    bool b;
    int64_t i;
    double n;
    char *s;      /* owned, NUL-terminated (STR, KEYS) */
    int e;        /* index into choices (ENUM) */
    uint32_t rgb; /* 0xRRGGBB (COLOR) */
} aer_cfg_value;

extern const char *const aer_choice_cursor[];
extern const char *const aer_choice_theme[];
extern const char *const aer_choice_allow[];
extern const char *const aer_choice_notify[];

#include "aer/settings_list.h"
enum aer_setting_id {
#define AER_X_ID(id, ...) AER_SET_##id,
    AER_SETTINGS(AER_X_ID)
#undef AER_X_ID
    AER_SET_COUNT
};

extern const aer_setting_def aer_settings[];
extern const size_t aer_settings_count;

typedef struct aer_config {
    aer_cfg_value *v; /* aer_settings_count entries */
    bool *set;       /* true if explicitly present in the file (vs default) */
} aer_config;

/* Report callback for load problems: line number (0 = n/a) and message. */
typedef void (*aer_cfg_report)(void *ctx, unsigned line, const char *msg);

int aer_config_init(aer_config *c);   /* all defaults; 0 or -1 (ENOMEM) */
void aer_config_free(aer_config *c);
/* Parse text. Invalid lines/values are reported and skipped (the default is kept). */
void aer_config_parse(aer_config *c, const char *text, size_t len, aer_cfg_report rep, void *ctx);
/* Load from path. Missing file is not an error (returns 0, defaults). -1 on read error. */
int aer_config_load(aer_config *c, const char *path, aer_cfg_report rep, void *ctx);
/* Save: merges current values into the existing file text (preserving comments). 0 or -1. */
int aer_config_save(const aer_config *c, const char *path);

int aer_config_find(const char *section, const char *key); /* index or -1 */
/* Validate and set from text. Returns 0, or -1 with a message in err. */
int aer_config_set(aer_config *c, size_t idx, const char *text, char *err, size_t errcap);
void aer_config_reset(aer_config *c, size_t idx);
/* Format a value in file syntax into out. Returns length (truncated to cap-1). */
size_t aer_config_format(const aer_config *c, size_t idx, char *out, size_t cap);

/* $XDG_CONFIG_HOME/aer/aer.conf or ~/.config/aer/aer.conf into out; falls back to an existing
 * pre-rename nt/nt.conf when aer.conf does not exist. 0 or -1. */
int aer_config_default_path(char *out, size_t cap);

/* Typed accessors by AER_SET_* index. */
static inline bool aer_cfg_b(const aer_config *c, size_t i) { return c->v[i].b; }
static inline int64_t aer_cfg_i(const aer_config *c, size_t i) { return c->v[i].i; }
static inline double aer_cfg_n(const aer_config *c, size_t i) { return c->v[i].n; }
static inline const char *aer_cfg_s(const aer_config *c, size_t i) { return c->v[i].s; }
static inline int aer_cfg_e(const aer_config *c, size_t i) { return c->v[i].e; }
static inline uint32_t aer_cfg_rgb(const aer_config *c, size_t i) { return c->v[i].rgb; }

#endif
