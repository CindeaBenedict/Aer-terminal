#include "keymap.h"

#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>

#include "input.h"

static uint32_t norm(uint32_t ks) { return xkb_keysym_to_lower(ks); }

void air_keymap_build(air_keymap *km, const air_config *c, air_cfg_report rep, void *ctx)
{
    km->n = 0;
    char msg[160];
    for (size_t i = 0; i < air_settings_count; i++) {
        const air_setting_def *d = &air_settings[i];
        if (d->type != AIR_CFG_KEYS) continue;
        const char *p = air_cfg_s(c, i);
        if (!p || !strcmp(p, "none")) continue;
        while (*p) {
            while (*p == ' ') p++;
            if (!*p) break;
            unsigned mods = 0;
            for (;;) {
                if (!strncmp(p, "ctrl+", 5)) { mods |= AIR_MOD_CTRL; p += 5; }
                else if (!strncmp(p, "shift+", 6)) { mods |= AIR_MOD_SHIFT; p += 6; }
                else if (!strncmp(p, "alt+", 4)) { mods |= AIR_MOD_ALT; p += 4; }
                else if (!strncmp(p, "super+", 6)) { mods |= AIR_MOD_SUPER; p += 6; }
                else break;
            }
            char name[40];
            size_t n = 0;
            while (p[n] && p[n] != ' ' && n < sizeof name - 1) { name[n] = p[n]; n++; }
            name[n] = 0;
            while (*p && *p != ' ') p++;
            xkb_keysym_t ks = xkb_keysym_from_name(name, XKB_KEYSYM_NO_FLAGS);
            if (ks == XKB_KEY_NoSymbol) ks = xkb_keysym_from_name(name, XKB_KEYSYM_CASE_INSENSITIVE);
            if (ks == XKB_KEY_NoSymbol) {
                snprintf(msg, sizeof msg, "keybindings.%s: unknown key name \"%s\"", d->key, name);
                if (rep) rep(ctx, 0, msg);
                continue;
            }
            int prev = air_keymap_lookup(km, ks, mods);
            if (prev >= 0) {
                snprintf(msg, sizeof msg, "keybindings.%s: %s is already bound to %s", d->key, name, air_settings[prev].key);
                if (rep) rep(ctx, 0, msg);
                continue;
            }
            if (km->n == AIR_KEYMAP_MAX) {
                if (rep) rep(ctx, 0, "keybindings: too many bindings");
                return;
            }
            km->b[km->n++] = (air_binding){ norm(ks), mods, (int)i };
        }
    }
}

int air_keymap_lookup(const air_keymap *km, uint32_t ks, unsigned mods)
{
    uint32_t k = norm(ks);
    mods &= AIR_MOD_CTRL | AIR_MOD_SHIFT | AIR_MOD_ALT | AIR_MOD_SUPER;
    for (size_t i = 0; i < km->n; i++)
        if (km->b[i].ks == k && km->b[i].mods == mods) return km->b[i].action;
    return -1;
}
