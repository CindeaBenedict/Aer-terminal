/* Key bindings from the [keybindings] schema section (AIR_CFG_KEYS settings). Pure: keysyms are
 * resolved with xkbcommon's name table, no keyboard state. */
#ifndef AIR_KEYMAP_H
#define AIR_KEYMAP_H
#include <stddef.h>
#include <stdint.h>

#include "air/config.h"

#define AIR_KEYMAP_MAX 64u

typedef struct air_binding {
    uint32_t ks;   /* lower-case keysym */
    unsigned mods; /* AIR_MOD_* */
    int action;    /* AIR_SET_KEY_* setting index */
} air_binding;

typedef struct air_keymap {
    air_binding b[AIR_KEYMAP_MAX];
    size_t n;
} air_keymap;

/* Build from every KEYS setting in c. Unknown key names, duplicate chords (the first setting in
 * schema order keeps it) and overflow are reported via rep and skipped. */
void air_keymap_build(air_keymap *km, const air_config *c, air_cfg_report rep, void *ctx);

/* The action bound to (ks, mods), or -1. Lock modifiers are not part of mods. */
int air_keymap_lookup(const air_keymap *km, uint32_t ks, unsigned mods);

#endif
