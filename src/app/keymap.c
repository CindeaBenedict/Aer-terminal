#include "keymap.h"

#include <stdio.h>
#include <string.h>

#include "keysym.h"
#include "input.h"

static uint32_t norm(uint32_t ks) { return aer_keysym_to_lower(ks); }

void aer_keymap_build(aer_keymap *km, const aer_config *c, aer_cfg_report rep, void *ctx)
{
    km->n = 0;
    char msg[160];
    for (size_t i = 0; i < aer_settings_count; i++) {
        const aer_setting_def *d = &aer_settings[i];
        if (d->type != AER_CFG_KEYS) continue;
        const char *p = aer_cfg_s(c, i);
        if (!p || !strcmp(p, "none")) continue;
        while (*p) {
            while (*p == ' ') p++;
            if (!*p) break;
            unsigned mods = 0;
            for (;;) {
                if (!strncmp(p, "ctrl+", 5)) { mods |= AER_MOD_CTRL; p += 5; }
                else if (!strncmp(p, "shift+", 6)) { mods |= AER_MOD_SHIFT; p += 6; }
                else if (!strncmp(p, "alt+", 4)) { mods |= AER_MOD_ALT; p += 4; }
                else if (!strncmp(p, "super+", 6)) { mods |= AER_MOD_SUPER; p += 6; }
                else break;
            }
            char name[40];
            size_t n = 0;
            while (p[n] && p[n] != ' ' && n < sizeof name - 1) { name[n] = p[n]; n++; }
            name[n] = 0;
            while (*p && *p != ' ') p++;
            uint32_t ks = aer_keysym_from_name(name, false);
            if (ks == AER_KS_NoSymbol) ks = aer_keysym_from_name(name, true);
            if (ks == AER_KS_NoSymbol) {
                snprintf(msg, sizeof msg, "keybindings.%s: unknown key name \"%s\"", d->key, name);
                if (rep) rep(ctx, 0, msg);
                continue;
            }
            int prev = aer_keymap_lookup(km, ks, mods);
            if (prev >= 0) {
                snprintf(msg, sizeof msg, "keybindings.%s: %s is already bound to %s", d->key, name, aer_settings[prev].key);
                if (rep) rep(ctx, 0, msg);
                continue;
            }
            if (km->n == AER_KEYMAP_MAX) {
                if (rep) rep(ctx, 0, "keybindings: too many bindings");
                return;
            }
            km->b[km->n++] = (aer_binding){ norm(ks), mods, (int)i };
        }
    }
}

int aer_keymap_lookup(const aer_keymap *km, uint32_t ks, unsigned mods)
{
    uint32_t k = norm(ks);
    mods &= AER_MOD_CTRL | AER_MOD_SHIFT | AER_MOD_ALT | AER_MOD_SUPER;
    for (size_t i = 0; i < km->n; i++)
        if (km->b[i].ks == k && km->b[i].mods == mods) return km->b[i].action;
    return -1;
}
