/* Key bindings from the [keybindings] schema section (AER_CFG_KEYS settings). Pure: keysyms are
 * resolved with the in-tree name table (keysym.h), no keyboard state. */
#ifndef AER_KEYMAP_H
#define AER_KEYMAP_H
#include <stddef.h>
#include <stdint.h>

#include "aer/config.h"

#define AER_KEYMAP_MAX 64u

typedef struct aer_binding {
    uint32_t ks;   /* lower-case keysym */
    unsigned mods; /* AER_MOD_* */
    int action;    /* AER_SET_KEY_* setting index */
} aer_binding;

typedef struct aer_keymap {
    aer_binding b[AER_KEYMAP_MAX];
    size_t n;
} aer_keymap;

/* Build from every KEYS setting in c. Unknown key names, duplicate chords (the first setting in
 * schema order keeps it) and overflow are reported via rep and skipped. */
void aer_keymap_build(aer_keymap *km, const aer_config *c, aer_cfg_report rep, void *ctx);

/* The action bound to (ks, mods), or -1. Lock modifiers are not part of mods. */
int aer_keymap_lookup(const aer_keymap *km, uint32_t ks, unsigned mods);

#endif
