/* VT byte-stream parser: DEC ANSI state machine (vt100.net/emu/dec_ansi_parser model, xterm ctlseqs
 * for the final-byte meanings). Clean-room from the specifications.
 *
 * Decisions (see docs/adr/0002):
 *  - UTF-8 only: bytes 0x80..0xFF are never C1 controls; 8-bit CSI/OSC/ST are NOT recognised.
 *  - Ground state decodes UTF-8 with a bounded decoder; invalid input => one U+FFFD per
 *    maximal subpart, then the offending byte is reprocessed.
 *  - Bounds: 32 params (overflow => sequence ignored), 2 intermediates, OSC 4 KiB (overflow =>
 *    ignored), DCS/SOS/PM/APC consumed and discarded.
 *  - Parser only decides *what* arrived; semantics live in dispatch.c. No allocation, no I/O. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static void csi_clear(aer_parser *p)
{
    p->priv = 0;
    p->ninter = 0;
    p->inter[0] = p->inter[1] = 0;
    p->nparams = 0;
    p->have_cur = p->cur_sub = p->overflow = false;
    p->cur = 0;
    p->sub_mask = 0;
}

static void param_push(aer_parser *p)
{
    if (p->nparams >= AER_MAX_PARAMS) {
        p->overflow = true;
    } else {
        p->params[p->nparams] = (uint16_t)p->cur;
        if (p->cur_sub) p->sub_mask |= 1u << p->nparams;
        p->nparams++;
    }
    p->cur = 0;
    p->have_cur = false;
}

static void utf8_start(aer_term *t, uint8_t c)
{
    aer_parser *p = &t->p;
    p->u_lo = 0x80;
    p->u_hi = 0xbf;
    if (c >= 0xc2 && c <= 0xdf) {
        p->u_need = 1;
        p->u_cp = c & 0x1fu;
    } else if (c >= 0xe0 && c <= 0xef) {
        p->u_need = 2;
        p->u_cp = c & 0x0fu;
        if (c == 0xe0) p->u_lo = 0xa0;
        if (c == 0xed) p->u_hi = 0x9f;
    } else if (c >= 0xf0 && c <= 0xf4) {
        p->u_need = 3;
        p->u_cp = c & 0x07u;
        if (c == 0xf0) p->u_lo = 0x90;
        if (c == 0xf4) p->u_hi = 0x8f;
    } else {
        aer_grid_print(t, 0xfffd); /* 0x80..0xC1, 0xF5..0xFF */
    }
}

static void esc_enter(aer_parser *p)
{
    csi_clear(p);
    p->state = PS_ESC;
}

/* C0 handling common to all non-string states. Returns true if consumed. */
static bool c0(aer_term *t, uint8_t c)
{
    aer_parser *p = &t->p;
    if (c == 0x1b) {
        esc_enter(p);
        return true;
    }
    if (c == 0x18 || c == 0x1a) {
        p->state = PS_GROUND;
        return true;
    }
    aer_do_execute(t, c);
    return true;
}

/* OSC 52 (clipboard) payloads are the one OSC allowed to exceed AER_OSC_MAX: they move to a heap
 * buffer that grows geometrically up to AER_OSC52_MAX and is freed when the sequence ends. */
static void osc_ext_put(aer_parser *p, uint8_t c)
{
    if (!p->osc_ext) {
        if (memcmp(p->osc, "52;", 3) != 0) { p->osc_overflow = true; return; }
        size_t cap = (size_t)AER_OSC_MAX * 4;
        p->osc_ext = malloc(cap);
        if (!p->osc_ext) { p->osc_overflow = true; return; }
        memcpy(p->osc_ext, p->osc, AER_OSC_MAX);
        p->osc_ext_len = AER_OSC_MAX;
        p->osc_ext_cap = cap;
    }
    if (p->osc_ext_len == p->osc_ext_cap) {
        if (p->osc_ext_cap >= AER_OSC52_MAX) { p->osc_overflow = true; return; }
        size_t cap = p->osc_ext_cap * 2 > AER_OSC52_MAX ? AER_OSC52_MAX : p->osc_ext_cap * 2;
        uint8_t *nb = realloc(p->osc_ext, cap);
        if (!nb) { p->osc_overflow = true; return; }
        p->osc_ext = nb;
        p->osc_ext_cap = cap;
    }
    p->osc_ext[p->osc_ext_len++] = c;
}

void aer_osc_end(aer_parser *p)
{
    free(p->osc_ext);
    p->osc_ext = NULL;
    p->osc_ext_len = p->osc_ext_cap = 0;
}

void aer_parser_feed(aer_term *t, const uint8_t *s, size_t n)
{
    aer_parser *p = &t->p;
    size_t i = 0;
    while (i < n) {
        uint8_t c = s[i];
        switch (p->state) {
        case PS_GROUND:
            if (p->u_need) {
                if (c >= p->u_lo && c <= p->u_hi) {
                    p->u_cp = (p->u_cp << 6) | (c & 0x3fu);
                    p->u_lo = 0x80;
                    p->u_hi = 0xbf;
                    if (--p->u_need == 0) aer_grid_print(t, p->u_cp);
                    i++;
                } else {
                    p->u_need = 0;
                    aer_grid_print(t, 0xfffd);
                    /* reprocess c */
                }
                break;
            }
            if (c >= 0x20 && c < 0x7f) {
                size_t j = i + 1;
                while (j < n && s[j] >= 0x20 && s[j] < 0x7f) j++;
                aer_grid_print_ascii(t, s + i, j - i);
                i = j;
            } else if (c >= 0x80) {
                size_t k = aer_grid_print_text(t, s + i, n - i);
                if (k) { i += k; break; }
                utf8_start(t, c); /* invalid, incomplete at the end of s, or fast path off */
                i++;
            } else {
                if (c != 0x7f) c0(t, c);
                i++;
            }
            break;

        case PS_ESC:
        case PS_ESC_INTER:
            if (c < 0x20) {
                c0(t, c);
                i++;
            } else if (c <= 0x2f) {
                if (p->ninter < 2) p->inter[p->ninter] = c;
                if (p->ninter < 255) p->ninter++;
                p->state = PS_ESC_INTER;
                i++;
            } else if (c <= 0x7e) {
                if (p->state == PS_ESC && c == '[') {
                    csi_clear(p);
                    p->state = PS_CSI_ENTRY;
                } else if (p->state == PS_ESC && c == ']') {
                    p->osc_len = 0;
                    p->osc_overflow = false;
                    p->state = PS_OSC;
                } else if (p->state == PS_ESC && c == 'P') {
                    p->osc_len = 0; /* DCS shares the OSC buffer: the two never overlap */
                    p->osc_overflow = false;
                    p->state = PS_DCS;
                } else if (p->state == PS_ESC && (c == 'X' || c == '^' || c == '_')) {
                    p->state = PS_STR_IGNORE;
                } else {
                    if (p->ninter <= 2) aer_do_esc(t, p->inter[0], p->ninter, c);
                    p->state = PS_GROUND;
                }
                i++;
            } else if (c == 0x7f) {
                i++;
            } else {
                p->state = PS_GROUND; /* >= 0x80: abort, reprocess as text */
            }
            break;

        case PS_CSI_ENTRY:
        case PS_CSI_PARAM:
        case PS_CSI_INTER:
        case PS_CSI_IGNORE:
            if ((p->state == PS_CSI_PARAM || p->state == PS_CSI_ENTRY) &&
                ((unsigned)(c - '0') <= 9u || c == ';')) {
                /* Fast path for digits and ';' (the bulk of SGR parameters); identical semantics
                 * to the general branches below, with the accumulator kept in a register. */
                uint32_t cur = p->cur;
                bool have = p->have_cur;
                for (;;) {
                    if ((unsigned)(c - '0') <= 9u) {
                        cur = cur * 10u + (uint32_t)(c - '0');
                        if (cur > 65535u) cur = 65535u;
                        have = true;
                    } else if (c == ';') {
                        p->cur = cur;
                        param_push(p);
                        p->cur_sub = false;
                        cur = 0;
                        have = false;
                    } else {
                        break;
                    }
                    if (++i == n) break;
                    c = s[i];
                }
                p->cur = cur;
                p->have_cur = have;
                p->state = PS_CSI_PARAM;
                break;
            }
            if (c < 0x20) {
                c0(t, c);
                i++;
            } else if (c >= 0x80) {
                p->state = PS_GROUND;
            } else if (c == 0x7f) {
                i++;
            } else if (c >= 0x40) { /* final */
                if (p->state != PS_CSI_IGNORE) {
                    if (p->have_cur || p->nparams > 0 || p->cur_sub) param_push(p);
                    if (p->overflow) aer_note_unsupported(t, 'C', p->priv, p->inter[0], c, 0);
                    else aer_do_csi(t, c);
                }
                p->state = PS_GROUND;
                i++;
            } else if (c >= 0x30) { /* 0-9 : ; < = > ? */
                if (p->state == PS_CSI_INTER) {
                    p->state = PS_CSI_IGNORE;
                } else if (c <= 0x39) {
                    if (p->state != PS_CSI_IGNORE) {
                        p->cur = p->cur * 10u + (uint32_t)(c - '0');
                        if (p->cur > 65535u) p->cur = 65535u;
                        p->have_cur = true;
                        p->state = PS_CSI_PARAM;
                    }
                } else if (c == ';' || c == ':') {
                    if (p->state != PS_CSI_IGNORE) {
                        param_push(p);
                        p->cur_sub = (c == ':');
                        p->state = PS_CSI_PARAM;
                    }
                } else { /* < = > ? : private marker, only valid first */
                    if (p->state == PS_CSI_ENTRY) {
                        p->priv = c;
                        p->state = PS_CSI_PARAM;
                    } else {
                        p->state = PS_CSI_IGNORE;
                    }
                }
                i++;
            } else { /* 0x20..0x2f intermediate */
                if (p->state != PS_CSI_IGNORE) {
                    if (p->ninter < 2) {
                        p->inter[p->ninter++] = c;
                        p->state = PS_CSI_INTER;
                    } else {
                        p->state = PS_CSI_IGNORE;
                    }
                }
                i++;
            }
            break;

        case PS_OSC:
            if (c == 0x07 || c == 0x1b) {
                p->osc_bel = c == 0x07;
                if (!p->osc_overflow) aer_do_osc(t);
                else aer_note_unsupported(t, 'O', 0, 0, 0, 0);
                aer_osc_end(p);
                if (c == 0x1b) esc_enter(p); /* following '\' is a no-op ESC dispatch */
                else p->state = PS_GROUND;
                i++;
            } else if (c == 0x18 || c == 0x1a) {
                aer_osc_end(p);
                p->state = PS_GROUND;
                i++;
            } else {
                if (c >= 0x20 && c != 0x7f) {
                    if (p->osc_len < AER_OSC_MAX) p->osc[p->osc_len++] = c;
                    else if (!p->osc_overflow) osc_ext_put(p, c);
                }
                i++;
            }
            break;

        case PS_DCS: /* ends only at ST; CAN/SUB abort; other C0 and DEL are dropped */
            if (c == 0x1b) {
                if (!p->osc_overflow) aer_do_dcs(t);
                esc_enter(p);
            } else if (c == 0x18 || c == 0x1a) {
                p->state = PS_GROUND;
            } else if (c >= 0x20 && c != 0x7f) {
                if (p->osc_len < AER_OSC_MAX) p->osc[p->osc_len++] = c;
                else p->osc_overflow = true;
            }
            i++;
            break;

        case PS_STR_IGNORE:
            if (c == 0x1b) esc_enter(p);
            else if (c == 0x18 || c == 0x1a) p->state = PS_GROUND;
            i++;
            break;

        default:
            p->state = PS_GROUND;
            break;
        }
    }
}
