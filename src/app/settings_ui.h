/* Settings page: an in-window tab drawn with the app's own primitives. Every row is a setting of
 * the config schema (include/aer/settings_list.h); edits are validated by aer_config_set, written
 * to the config file (comments preserved, atomic) and then applied live by the caller's reload.
 * State is allocated only while the tab is open. Coordinates are device pixels. */
#ifndef AER_SETTINGS_UI_H
#define AER_SETTINGS_UI_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "aer/config.h"
#include "aer/layout.h"
#include "aer/render.h"
#include "aer/theme.h"
#include "font.h"

typedef struct sui sui;

typedef struct sui_env {
    aer_font *font;           /* NULL: no drawing (tests) */
    const aer_palette *pal;
    double scale;             /* device px per logical px */
    const aer_config *cfg;    /* live values */
    const char *cfg_path;     /* file that edits are written to */
    const char *about[8];     /* About page lines "Label\tvalue", NULL-terminated (caller-owned) */
} sui_env;

/* What the caller must do after an event. */
enum sui_cmd { SUI_NONE = 0, SUI_REDRAW, SUI_CHANGED /* file written: reload, then redraw */,
               SUI_OPEN_CONFIG, SUI_RELOAD, SUI_CLOSE };

enum sui_page { SUI_GENERAL, SUI_APPEARANCE, SUI_TYPOGRAPHY, SUI_KEYBINDINGS, SUI_PERFORMANCE, SUI_PRIVACY,
                SUI_ABOUT, SUI_NPAGES };

sui *sui_new(void);
void sui_free(sui *s);

/* Page that schema setting idx is shown on (never SUI_ABOUT). */
enum sui_page sui_page_of(size_t idx);
const char *sui_page_name(enum sui_page p);

void sui_draw(sui *s, const sui_env *e, aer_canvas *cv, aer_rect area);
/* ev: 0 motion, 1 press, 2 release, 3 leave (button 1 = left). */
int sui_pointer(sui *s, const sui_env *e, aer_rect area, int ev, int x, int y, int button);
int sui_scroll(sui *s, const sui_env *e, aer_rect area, double lines);
/* ks: xkb keysym; text: UTF-8 the key produced (may be empty); mods: AER_MOD_*. */
int sui_key(sui *s, const sui_env *e, uint32_t ks, const char *text, size_t len, unsigned mods);
int sui_paste(sui *s, const sui_env *e, const char *data, size_t len);

/* Introspection for tests and for the caller. */
enum sui_page sui_current_page(const sui *s);
const char *sui_status(const sui *s); /* last error or confirmation message, "" if none */

#endif
