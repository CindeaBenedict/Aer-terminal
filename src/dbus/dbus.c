#include "dbus.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_FIELDS 65536u /* header field array bytes */
#define MAX_DEPTH 16      /* container/variant nesting */
#define MAX_QUEUE 8
#define MAX_PENDING 8
#define MAX_TX (256u * 1024u)
#define MAX_AUTH_LINE 512u
#define RETRY_MS 5000
#define HANDSHAKE_MS 5000 /* a bus that accepts but never completes authentication/Hello */
#define MSG_BUF 4096u /* stack buffer for outgoing messages */

#define NAME_NOTIF "org.freedesktop.Notifications"
#define PATH_NOTIF "/org/freedesktop/Notifications"
#define NAME_PORTAL "org.freedesktop.portal.Desktop"
#define PATH_PORTAL "/org/freedesktop/portal/desktop"
#define IFACE_SETTINGS "org.freedesktop.portal.Settings"
#define NS_APPEARANCE "org.freedesktop.appearance"
#define KEY_SCHEME "color-scheme"
#define NAME_BUS "org.freedesktop.DBus"
#define PATH_BUS "/org/freedesktop/DBus"
#define APP_ID "dev.aer.terminal"

/* ======================= UTF-8 / text ======================= */

static size_t utf8_next(const uint8_t *s, size_t n, uint32_t *cp)
{
  if (n == 0) return 0;
  uint8_t c = s[0];
  if (c < 0x80) { *cp = c; return 1; }
  size_t l;
  uint32_t v, min;
  if (c >= 0xC2 && c <= 0xDF) { l = 2; v = c & 0x1Fu; min = 0x80; }
  else if ((c & 0xF0) == 0xE0) { l = 3; v = c & 0x0Fu; min = 0x800; }
  else if (c >= 0xF0 && c <= 0xF4) { l = 4; v = c & 0x07u; min = 0x10000; }
  else return 0;
  if (n < l) return 0;
  for (size_t i = 1; i < l; i++) {
    if ((s[i] & 0xC0) != 0x80) return 0;
    v = (v << 6) | (s[i] & 0x3Fu);
  }
  if (v < min || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return 0;
  *cp = v;
  return l;
}

/* Valid UTF-8 without NUL (D-Bus string rules). */
static int utf8_valid(const uint8_t *s, size_t n)
{
  size_t i = 0;
  while (i < n) {
    uint32_t cp;
    size_t l = utf8_next(s + i, n - i, &cp);
    if (l == 0 || cp == 0) return 0;
    i += l;
  }
  return 1;
}

static size_t utf8_put(uint32_t cp, char *o)
{
  if (cp < 0x80) { o[0] = (char)cp; return 1; }
  if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
  if (cp < 0x10000) {
    o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    o[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
  }
  o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F));
  return 4;
}

static size_t sanitize(char *out, size_t cap, const char *in, size_t max_bytes, int markup)
{
  if (cap == 0) return 0;
  if (max_bytes > cap - 1) max_bytes = cap - 1;
  const uint8_t *s = (const uint8_t *)(in ? in : "");
  size_t n = strlen((const char *)s), i = 0, o = 0;
  while (i < n) {
    uint32_t cp;
    size_t l = utf8_next(s + i, n - i, &cp);
    if (l == 0) { cp = 0xFFFD; l = 1; }
    i += l;
    if (cp == '\t' || cp == '\n' || cp == '\r') cp = ' ';
    else if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) continue;
    char tmp[5];
    size_t tl;
    if (markup && (cp == '&' || cp == '<' || cp == '>')) { /* never split an entity */
      tl = cp == '&' ? 5 : 4;
      memcpy(tmp, cp == '&' ? "&amp;" : cp == '<' ? "&lt;" : "&gt;", tl);
    } else {
      tl = utf8_put(cp, tmp);
    }
    if (o + tl > max_bytes) break;
    memcpy(out + o, tmp, tl);
    o += tl;
  }
  out[o] = '\0';
  return o;
}

size_t aer_dbus_sanitize(char *out, size_t cap, const char *in, size_t max_bytes)
{
  return sanitize(out, cap, in, max_bytes, 0);
}

size_t aer_dbus_sanitize_markup(char *out, size_t cap, const char *in, size_t max_bytes)
{
  return sanitize(out, cap, in, max_bytes, 1);
}

/* ======================= Writer ======================= */

typedef struct { uint8_t *b; size_t cap, len; int err; } wr;

static void w_put(wr *w, const void *p, size_t n)
{
  if (w->err) return;
  if (n > w->cap - w->len) { w->err = 1; return; }
  if (n) memcpy(w->b + w->len, p, n);
  w->len += n;
}
static void w_pad(wr *w, size_t a)
{
  static const uint8_t z[8] = {0};
  size_t m = w->len % a;
  if (m) w_put(w, z, a - m);
}
static void w_u8(wr *w, unsigned v) { uint8_t b = (uint8_t)v; w_put(w, &b, 1); }
static void w_u32(wr *w, uint32_t v)
{
  w_pad(w, 4);
  uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
  w_put(w, b, 4);
}
static void w_str(wr *w, const char *s)
{
  size_t n = strlen(s);
  if (n > UINT32_MAX - 1u) { w->err = 1; return; }
  w_u32(w, (uint32_t)n);
  w_put(w, s, n + 1);
}
static void w_sig(wr *w, const char *s)
{
  size_t n = strlen(s);
  if (n > 255) { w->err = 1; return; }
  w_u8(w, (unsigned)n);
  w_put(w, s, n + 1);
}
/* Array: length placeholder, pad to element alignment; returns offset of the length. */
static size_t w_arr_begin(wr *w, size_t elem_align, size_t *start)
{
  w_u32(w, 0);
  size_t at = w->len >= 4 ? w->len - 4 : 0;
  w_pad(w, elem_align);
  *start = w->len;
  return at;
}
static void w_arr_end(wr *w, size_t at, size_t start)
{
  if (w->err) return;
  uint32_t n = (uint32_t)(w->len - start);
  w->b[at] = (uint8_t)n; w->b[at + 1] = (uint8_t)(n >> 8);
  w->b[at + 2] = (uint8_t)(n >> 16); w->b[at + 3] = (uint8_t)(n >> 24);
}
static void w_field(wr *w, unsigned code, char type, const char *val)
{
  w_pad(w, 8);
  w_u8(w, code);
  char s[2] = {type, 0};
  w_sig(w, s);
  if (type == 'g') w_sig(w, val);
  else w_str(w, val);
}

typedef struct { const char *path, *iface, *member, *dest, *sig; } hdr_in;

static size_t build_msg(uint8_t *out, size_t cap, unsigned type, unsigned flags, uint32_t serial,
                        const hdr_in *h, const uint8_t *body, size_t blen)
{
  if (blen > AER_DBUS_MAX_MSG || cap > AER_DBUS_MAX_MSG) return 0;
  wr w = {out, cap, 0, 0};
  w_u8(&w, 'l'); w_u8(&w, type); w_u8(&w, flags); w_u8(&w, 1);
  w_u32(&w, (uint32_t)blen);
  w_u32(&w, serial);
  size_t start, at = w_arr_begin(&w, 8, &start);
  w_field(&w, 1, 'o', h->path);
  if (h->iface) w_field(&w, 2, 's', h->iface);
  w_field(&w, 3, 's', h->member);
  if (h->dest) w_field(&w, 6, 's', h->dest);
  if (h->sig && *h->sig) w_field(&w, 8, 'g', h->sig);
  w_arr_end(&w, at, start);
  w_pad(&w, 8);
  w_put(&w, body, blen);
  return w.err ? 0 : w.len;
}

size_t aer_dbus_build_hello(uint8_t *out, size_t cap, uint32_t serial)
{
  hdr_in h = {PATH_BUS, NAME_BUS, "Hello", NAME_BUS, NULL};
  return build_msg(out, cap, AER_DBUS_CALL, 0, serial, &h, NULL, 0);
}

size_t aer_dbus_build_get_id(uint8_t *out, size_t cap, uint32_t serial)
{
  hdr_in h = {PATH_BUS, NAME_BUS, "GetId", NAME_BUS, NULL};
  return build_msg(out, cap, AER_DBUS_CALL, 0, serial, &h, NULL, 0);
}

size_t aer_dbus_build_add_match(uint8_t *out, size_t cap, uint32_t serial)
{
  uint8_t body[256];
  wr w = {body, sizeof body, 0, 0};
  w_str(&w, "type='signal',sender='" NAME_PORTAL "',interface='" IFACE_SETTINGS
            "',member='SettingChanged',arg0='" NS_APPEARANCE "'");
  if (w.err) return 0;
  hdr_in h = {PATH_BUS, NAME_BUS, "AddMatch", NAME_BUS, "s"};
  return build_msg(out, cap, AER_DBUS_CALL, 0, serial, &h, body, w.len);
}

size_t aer_dbus_build_read_one(uint8_t *out, size_t cap, uint32_t serial, int legacy_read)
{
  uint8_t body[128];
  wr w = {body, sizeof body, 0, 0};
  w_str(&w, NS_APPEARANCE);
  w_str(&w, KEY_SCHEME);
  if (w.err) return 0;
  hdr_in h = {PATH_PORTAL, IFACE_SETTINGS, legacy_read ? "Read" : "ReadOne", NAME_PORTAL, "ss"};
  return build_msg(out, cap, AER_DBUS_CALL, 0, serial, &h, body, w.len);
}

size_t aer_dbus_build_notify(uint8_t *out, size_t cap, uint32_t serial, const char *summary,
                             const char *text)
{
  uint8_t body[2560];
  wr w = {body, sizeof body, 0, 0};
  w_str(&w, "aer");
  w_u32(&w, 0); /* replaces_id */
  w_str(&w, APP_ID);
  w_str(&w, summary);
  w_str(&w, text);
  w_u32(&w, 0); /* actions: empty as */
  size_t start, at = w_arr_begin(&w, 8, &start); /* hints a{sv} */
  w_pad(&w, 8);
  w_str(&w, "desktop-entry");
  w_sig(&w, "s");
  w_str(&w, APP_ID);
  w_pad(&w, 8);
  w_str(&w, "urgency");
  w_sig(&w, "y");
  w_u8(&w, 1);
  w_arr_end(&w, at, start);
  w_u32(&w, 0xFFFFFFFFu); /* expire_timeout -1 */
  if (w.err) return 0;
  hdr_in h = {PATH_NOTIF, NAME_NOTIF, "Notify", NAME_NOTIF, "susssasa{sv}i"};
  return build_msg(out, cap, AER_DBUS_CALL, 1 /* NO_REPLY_EXPECTED */, serial, &h, body, w.len);
}

/* ======================= Signatures and reader ======================= */

/* Returns the end of the single complete type starting at s, or NULL if invalid. */
static const char *sig_one(const char *s, const char *e, int depth)
{
  if (s >= e || depth > MAX_DEPTH) return NULL;
  switch (*s) {
  case 'y': case 'b': case 'n': case 'q': case 'i': case 'u': case 'x': case 't':
  case 'd': case 'h': case 's': case 'o': case 'g': case 'v':
    return s + 1;
  case 'a':
    if (s + 1 < e && s[1] == '{') {
      s += 2;
      if (s >= e || *s == 0 || !strchr("ybnqiuxtdhsog", *s)) return NULL;
      s = sig_one(s + 1, e, depth + 1);
      if (!s || s >= e || *s != '}') return NULL;
      return s + 1;
    }
    return sig_one(s + 1, e, depth + 1);
  case '(':
    s++;
    if (s < e && *s == ')') return NULL;
    while (s < e && *s != ')') {
      s = sig_one(s, e, depth + 1);
      if (!s) return NULL;
    }
    return s < e ? s + 1 : NULL;
  default:
    return NULL;
  }
}

static int sig_valid(const char *s, size_t n)
{
  if (n > 255) return 0;
  const char *e = s + n, *p = s;
  while (p < e) {
    p = sig_one(p, e, 0);
    if (!p) return 0;
  }
  return 1;
}

static size_t sig_align(char c)
{
  switch (c) {
  case 'y': case 'g': case 'v': return 1;
  case 'n': case 'q': return 2;
  case 'x': case 't': case 'd': case '(': case '{': return 8;
  default: return 4;
  }
}

typedef struct { const uint8_t *b; size_t len, pos; int err; } rd;

static int r_need(rd *r, size_t n)
{
  if (r->err || n > r->len - r->pos) { r->err = 1; return 0; }
  return 1;
}
static void r_align(rd *r, size_t a)
{
  while (!r->err && r->pos % a) {
    if (!r_need(r, 1)) return;
    if (r->b[r->pos] != 0) { r->err = 1; return; }
    r->pos++;
  }
}
static uint8_t r_u8(rd *r)
{
  if (!r_need(r, 1)) return 0;
  return r->b[r->pos++];
}
static uint32_t r_u32(rd *r)
{
  r_align(r, 4);
  if (!r_need(r, 4)) return 0;
  const uint8_t *p = r->b + r->pos;
  r->pos += 4;
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static const char *r_str(rd *r, size_t *np)
{
  uint32_t n = r_u32(r);
  if (r->err || n >= r->len - r->pos) { r->err = 1; return NULL; }
  const uint8_t *p = r->b + r->pos;
  if (p[n] != 0 || !utf8_valid(p, n)) { r->err = 1; return NULL; }
  r->pos += (size_t)n + 1;
  if (np) *np = n;
  return (const char *)p;
}
static const char *r_sig(rd *r, size_t *np)
{
  uint8_t n = r_u8(r);
  if (r->err || (size_t)n >= r->len - r->pos) { r->err = 1; return NULL; }
  const uint8_t *p = r->b + r->pos;
  if (p[n] != 0 || !sig_valid((const char *)p, n)) { r->err = 1; return NULL; }
  r->pos += (size_t)n + 1;
  *np = n;
  return (const char *)p;
}

static int path_valid(const char *s, size_t n)
{
  if (n == 0 || s[0] != '/') return 0;
  if (n == 1) return 1;
  if (s[n - 1] == '/') return 0;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (c == '/') { if (i + 1 < n && s[i + 1] == '/') return 0; continue; }
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
      return 0;
  }
  return 1;
}
/* kind: 0 member, 1 interface/error name, 2 bus name */
static int name_valid(const char *s, size_t n, int kind)
{
  if (n == 0 || n > 255) return 0;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
      continue;
    if (kind >= 1 && c == '.') continue;
    if (kind == 2 && (c == ':' || c == '-')) continue;
    return 0;
  }
  return 1;
}

static void r_skip(rd *r, const char **sp, const char *e, int depth)
{
  if (r->err) return;
  if (depth > MAX_DEPTH || *sp >= e) { r->err = 1; return; }
  char c = **sp;
  switch (c) {
  case 'y': (void)r_u8(r); (*sp)++; break;
  case 'b': if (r_u32(r) > 1) r->err = 1; (*sp)++; break;
  case 'n': case 'q':
    r_align(r, 2);
    if (r_need(r, 2)) r->pos += 2;
    (*sp)++;
    break;
  case 'i': case 'u': case 'h': (void)r_u32(r); (*sp)++; break;
  case 'x': case 't': case 'd':
    r_align(r, 8);
    if (r_need(r, 8)) r->pos += 8;
    (*sp)++;
    break;
  case 's': (void)r_str(r, NULL); (*sp)++; break;
  case 'o': {
    size_t n = 0;
    const char *s = r_str(r, &n);
    if (!r->err && !path_valid(s, n)) r->err = 1;
    (*sp)++;
    break;
  }
  case 'g': { size_t n; (void)r_sig(r, &n); (*sp)++; break; }
  case 'v': {
    size_t n = 0;
    const char *s = r_sig(r, &n);
    if (r->err) break;
    if (n == 0 || sig_one(s, s + n, 0) != s + n) { r->err = 1; break; }
    const char *sub = s;
    r_skip(r, &sub, s + n, depth + 1);
    (*sp)++;
    break;
  }
  case 'a': {
    /* The element type ends where the whole array type ends (a dict entry "{..}" is only
     * valid directly inside "a", so it cannot be measured on its own). */
    const char *el = *sp + 1, *elend = sig_one(*sp, e, 0);
    if (!elend) { r->err = 1; break; }
    uint32_t len = r_u32(r);
    r_align(r, sig_align(*el));
    if (r->err || len > r->len - r->pos) { r->err = 1; break; }
    size_t end = r->pos + len;
    while (!r->err && r->pos < end) {
      const char *q = el;
      r_skip(r, &q, elend, depth + 1);
    }
    if (r->pos != end) r->err = 1;
    *sp = elend;
    break;
  }
  case '(': case '{': {
    char close = c == '(' ? ')' : '}';
    r_align(r, 8);
    (*sp)++;
    while (!r->err && *sp < e && **sp != close) r_skip(r, sp, e, depth + 1);
    if (*sp >= e) r->err = 1;
    (*sp)++;
    break;
  }
  default: r->err = 1; break;
  }
}

/* ======================= Message parsing ======================= */

static uint32_t le32(const uint8_t *p)
{
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int aer_dbus_msg_parse(const uint8_t *buf, size_t len, aer_dbus_msg *m, size_t *consumed)
{
  memset(m, 0, sizeof *m);
  m->sig = "";
  if (len > 0 && buf[0] != 'l') return -1; /* big-endian peers are not supported */
  if (len >= 4 && (buf[3] != 1 || buf[1] < 1)) return -1;
  if (len < 16) return 0;
  uint32_t blen = le32(buf + 4), serial = le32(buf + 8), flen = le32(buf + 12);
  if (serial == 0 || flen > MAX_FIELDS || blen > AER_DBUS_MAX_MSG) return -1;
  uint64_t hdr = 16u + (((uint64_t)flen + 7u) & ~(uint64_t)7);
  uint64_t total = hdr + blen;
  if (total > AER_DBUS_MAX_MSG) return -1;
  if (len < total) return 0;

  rd r = {buf, 16u + (size_t)flen, 16, 0};
  unsigned seen = 0;
  while (!r.err && r.pos < r.len) {
    r_align(&r, 8);
    unsigned code = r_u8(&r);
    size_t vn = 0, n = 0;
    const char *vs = r_sig(&r, &vn);
    if (r.err) break;
    if (code == 0 || code > 31 || vn == 0 || (seen & (1u << code))) { r.err = 1; break; }
    seen |= 1u << code;
    char want = 0;
    switch (code) {
    case 1: want = 'o'; break;
    case 2: case 3: case 4: case 6: case 7: want = 's'; break;
    case 5: case 9: want = 'u'; break;
    case 8: want = 'g'; break;
    default: break;
    }
    if (!want) { /* unknown field: validate and skip */
      const char *sub = vs;
      if (sig_one(vs, vs + vn, 0) != vs + vn) { r.err = 1; break; }
      r_skip(&r, &sub, vs + vn, 1);
      continue;
    }
    if (vn != 1 || vs[0] != want) { r.err = 1; break; }
    if (want == 'u') {
      uint32_t v = r_u32(&r);
      if (code == 5) { if (v == 0) r.err = 1; m->reply_serial = v; }
      continue;
    }
    const char *s = want == 'g' ? r_sig(&r, &n) : r_str(&r, &n);
    if (r.err) break;
    int ok = 1;
    switch (code) {
    case 1: ok = path_valid(s, n); m->path = s; break;
    case 2: ok = name_valid(s, n, 1); m->iface = s; break;
    case 3: ok = name_valid(s, n, 0); m->member = s; break;
    case 4: ok = name_valid(s, n, 1); m->error = s; break;
    case 6: ok = name_valid(s, n, 2); m->dest = s; break;
    case 7: ok = name_valid(s, n, 2); m->sender = s; break;
    default: m->sig = s; break;
    }
    if (!ok) r.err = 1;
  }
  if (r.err || r.pos != r.len) return -1;
  for (size_t i = r.len; i < hdr; i++)
    if (buf[i] != 0) return -1;
  m->type = buf[1];
  m->flags = buf[2];
  m->serial = serial;
  m->body = buf + hdr;
  m->body_len = blen;
  switch (m->type) {
  case AER_DBUS_CALL: if (!m->path || !m->member) return -1; break;
  case AER_DBUS_RETURN: if (!m->reply_serial) return -1; break;
  case AER_DBUS_ERROR: if (!m->reply_serial || !m->error) return -1; break;
  case AER_DBUS_SIGNAL: if (!m->path || !m->iface || !m->member) return -1; break;
  default: break; /* unknown types are skipped by the caller */
  }
  *consumed = (size_t)total;
  return 1;
}

int aer_dbus_body_check(const aer_dbus_msg *m)
{
  rd r = {m->body, m->body_len, 0, 0};
  const char *s = m->sig, *e = s + strlen(s);
  while (s < e && !r.err) r_skip(&r, &s, e, 0);
  return (r.err || r.pos != r.len) ? -1 : 0;
}

static int scheme_from(uint32_t v) { return v == 1 ? AER_SCHEME_DARK : v == 2 ? AER_SCHEME_LIGHT : AER_SCHEME_NONE; }

/* Reads variant(s) until a u. Returns 1 ok, 0 other shape. Body already validated. */
static int r_variant_u32(rd *r, uint32_t *out)
{
  for (int depth = 0; depth < 4; depth++) {
    size_t n = 0;
    const char *s = r_sig(r, &n);
    if (r->err || n != 1) return 0;
    if (s[0] == 'u') { *out = r_u32(r); return !r->err; }
    if (s[0] != 'v') return 0;
  }
  return 0;
}

int aer_dbus_parse_scheme_reply(const aer_dbus_msg *m, int *scheme)
{
  if (aer_dbus_body_check(m) < 0) return -1;
  if (strcmp(m->sig, "v") != 0) return 0;
  rd r = {m->body, m->body_len, 0, 0};
  uint32_t v;
  if (!r_variant_u32(&r, &v)) return 0;
  *scheme = scheme_from(v);
  return 1;
}

int aer_dbus_parse_setting_changed(const aer_dbus_msg *m, int *scheme)
{
  if (aer_dbus_body_check(m) < 0) return -1;
  if (strcmp(m->sig, "ssv") != 0) return 0;
  rd r = {m->body, m->body_len, 0, 0};
  const char *ns = r_str(&r, NULL), *key = r_str(&r, NULL);
  if (r.err) return -1;
  if (strcmp(ns, NS_APPEARANCE) != 0 || strcmp(key, KEY_SCHEME) != 0) return 0;
  uint32_t v;
  if (!r_variant_u32(&r, &v)) return 0;
  *scheme = scheme_from(v);
  return 1;
}

/* ======================= Address ======================= */

static int hexval(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int set_unix(struct sockaddr_un *sa, socklen_t *slen, const char *v, size_t n, int abstract)
{
  if (n == 0 || n >= sizeof sa->sun_path) return -1;
  memset(sa, 0, sizeof *sa);
  sa->sun_family = AF_UNIX;
  if (abstract) {
    memcpy(sa->sun_path + 1, v, n);
    *slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n);
  } else {
    memcpy(sa->sun_path, v, n);
    *slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
  }
  return 0;
}

/* Decodes "%xx" escapes of one value [p,q) into out (cap bytes); returns length or -1. */
static int addr_unescape(const char *p, const char *q, char *out, size_t cap)
{
  size_t o = 0;
  while (p < q) {
    char c = *p++;
    if (c == '%') {
      if (q - p < 2) return -1;
      int h = hexval(p[0]), l = hexval(p[1]);
      if (h < 0 || l < 0) return -1;
      c = (char)(h * 16 + l);
      p += 2;
      if (c == 0) return -1;
    }
    if (o >= cap) return -1;
    out[o++] = c;
  }
  return (int)o;
}

int aer_dbus_parse_address(const char *addr, struct sockaddr_un *sa, socklen_t *slen)
{
  if (!addr || strnlen(addr, 4097) > 4096) return -1;
  const char *p = addr;
  while (*p) {
    const char *end = strchr(p, ';');
    if (!end) end = p + strlen(p);
    if (end - p > 5 && strncmp(p, "unix:", 5) == 0) {
      const char *kv = p + 5;
      while (kv < end) {
        const char *ke = memchr(kv, ',', (size_t)(end - kv));
        if (!ke) ke = end;
        const char *eq = memchr(kv, '=', (size_t)(ke - kv));
        if (eq) {
          size_t kl = (size_t)(eq - kv);
          int abstract = (kl == 8 && strncmp(kv, "abstract", 8) == 0);
          if (abstract || (kl == 4 && strncmp(kv, "path", 4) == 0)) {
            char val[sizeof sa->sun_path];
            int n = addr_unescape(eq + 1, ke, val, sizeof val);
            if (n > 0 && set_unix(sa, slen, val, (size_t)n, abstract) == 0) return 0;
          }
        }
        kv = ke + 1;
      }
    }
    if (!*end) break;
    p = end + 1;
  }
  return -1;
}

/* ======================= Connection ======================= */

enum { S_IDLE, S_CONNECTING, S_AUTH, S_HELLO, S_READY };
enum { K_NOTIFY = 1, K_READONE, K_READ, K_ADDMATCH, K_GETID };

struct aer_dbus {
  void (*on_scheme)(void *, int);
  void *ud;
  int fd, state;
  uint8_t *rx;
  size_t rx_len, rx_cap;
  uint8_t *tx;
  size_t tx_len, tx_off, tx_cap;
  uint32_t serial, hello_serial;
  struct { uint32_t serial; int kind; } pend[MAX_PENDING];
  size_t npend;
  struct { int kind; char *a, *b; } q[MAX_QUEUE];
  size_t nq;
  int want_watch, watch_sent, ping;
  int failed;
  int64_t fail_ms;
  int64_t start_ms; /* connection attempt began (handshake deadline) */
  int injected; /* test hook: next connection attempt uses injected fd */
  char err[96];
};

static int64_t now_ms(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void queue_clear(aer_dbus *d)
{
  for (size_t i = 0; i < d->nq; i++) { free(d->q[i].a); free(d->q[i].b); }
  d->nq = 0;
}

static int fail(aer_dbus *d, const char *why)
{
  snprintf(d->err, sizeof d->err, "%s", why);
  if (d->fd >= 0) close(d->fd);
  d->fd = -1;
  free(d->rx); d->rx = NULL; d->rx_len = d->rx_cap = 0;
  free(d->tx); d->tx = NULL; d->tx_len = d->tx_off = d->tx_cap = 0;
  queue_clear(d);
  d->npend = 0;
  d->state = S_IDLE;
  d->watch_sent = 0;
  if (d->ping == 0) d->ping = -1;
  d->failed = 1;
  d->fail_ms = now_ms();
  return -1;
}

static int tx_append(aer_dbus *d, const void *p, size_t n)
{
  size_t used = d->tx_len - d->tx_off;
  if (n > MAX_TX - used) return -1;
  if (d->tx_len + n > d->tx_cap) {
    if (d->tx_off) {
      memmove(d->tx, d->tx + d->tx_off, used);
      d->tx_len = used;
      d->tx_off = 0;
    }
    if (d->tx_len + n > d->tx_cap) {
      size_t nc = d->tx_cap ? d->tx_cap : 1024;
      while (nc < d->tx_len + n) nc *= 2;
      uint8_t *t = realloc(d->tx, nc);
      if (!t) return -1;
      d->tx = t;
      d->tx_cap = nc;
    }
  }
  memcpy(d->tx + d->tx_len, p, n);
  d->tx_len += n;
  return 0;
}

static int flush_tx(aer_dbus *d)
{
  while (d->tx_off < d->tx_len) {
    ssize_t n = send(d->fd, d->tx + d->tx_off, d->tx_len - d->tx_off, MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
      return fail(d, "send failed");
    }
    d->tx_off += (size_t)n;
  }
  d->tx_len = d->tx_off = 0;
  return 0;
}

static void pend_add(aer_dbus *d, uint32_t serial, int kind)
{
  if (d->npend == MAX_PENDING) {
    memmove(d->pend, d->pend + 1, (MAX_PENDING - 1) * sizeof d->pend[0]);
    d->npend--;
  }
  d->pend[d->npend].serial = serial;
  d->pend[d->npend].kind = kind;
  d->npend++;
}

static int send_now(aer_dbus *d, int kind, const char *a, const char *b)
{
  uint8_t buf[MSG_BUF];
  if (++d->serial == 0) d->serial = 1;
  uint32_t s = d->serial;
  size_t n = 0;
  switch (kind) {
  case K_NOTIFY: n = aer_dbus_build_notify(buf, sizeof buf, s, a, b); break;
  case K_READONE: n = aer_dbus_build_read_one(buf, sizeof buf, s, 0); break;
  case K_READ: n = aer_dbus_build_read_one(buf, sizeof buf, s, 1); break;
  case K_ADDMATCH: n = aer_dbus_build_add_match(buf, sizeof buf, s); break;
  case K_GETID: n = aer_dbus_build_get_id(buf, sizeof buf, s); break;
  default: break;
  }
  if (n == 0) return fail(d, "message build failed");
  if (kind != K_NOTIFY) pend_add(d, s, kind);
  if (tx_append(d, buf, n) < 0) return fail(d, "send queue overflow");
  return flush_tx(d);
}

static int submit(aer_dbus *d, int kind, const char *a, const char *b)
{
  if (d->state == S_READY) return send_now(d, kind, a, b);
  if (d->nq == MAX_QUEUE) { /* drop the oldest notification */
    size_t i = 0;
    while (i < d->nq && d->q[i].kind != K_NOTIFY) i++;
    if (i == d->nq) return -1;
    free(d->q[i].a); free(d->q[i].b);
    memmove(d->q + i, d->q + i + 1, (d->nq - i - 1) * sizeof d->q[0]);
    d->nq--;
  }
  char *ca = a ? strdup(a) : NULL, *cb = b ? strdup(b) : NULL;
  if ((a && !ca) || (b && !cb)) { free(ca); free(cb); return -1; }
  d->q[d->nq].kind = kind; d->q[d->nq].a = ca; d->q[d->nq].b = cb;
  d->nq++;
  return 0;
}

static int begin_auth(aer_dbus *d)
{
  char line[64], dec[24];
  int n = snprintf(dec, sizeof dec, "%u", (unsigned)getuid());
  size_t o = 0;
  line[o++] = '\0';
  memcpy(line + o, "AUTH EXTERNAL ", 14);
  o += 14;
  for (int i = 0; i < n; i++) {
    static const char hx[] = "0123456789abcdef";
    line[o++] = hx[(uint8_t)dec[i] >> 4];
    line[o++] = hx[(uint8_t)dec[i] & 15];
  }
  line[o++] = '\r';
  line[o++] = '\n';
  d->state = S_AUTH;
  if (tx_append(d, line, o) < 0) return fail(d, "send queue overflow");
  return flush_tx(d);
}

static int start_conn(aer_dbus *d, int fd_in)
{
  d->start_ms = now_ms();
  int fd = fd_in;
  int pending = 0;
  if (fd < 0) {
    struct sockaddr_un sa;
    socklen_t sl = 0;
    const char *env = getenv("DBUS_SESSION_BUS_ADDRESS");
    int ok = -1;
    if (env && *env) ok = aer_dbus_parse_address(env, &sa, &sl);
    else {
      const char *xr = getenv("XDG_RUNTIME_DIR");
      char path[sizeof sa.sun_path];
      if (xr && xr[0] == '/' && snprintf(path, sizeof path, "%s/bus", xr) < (int)sizeof path)
        ok = set_unix(&sa, &sl, path, strlen(path), 0);
    }
    if (ok < 0) return fail(d, "no usable session bus address");
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return fail(d, "socket failed");
    if (connect(fd, (struct sockaddr *)&sa, sl) < 0) {
      if (errno != EINPROGRESS) { close(fd); return fail(d, "connect failed"); }
      pending = 1;
    }
  }
  d->fd = fd;
  d->err[0] = '\0';
  d->rx_len = d->tx_len = d->tx_off = 0;
  if (pending) { d->state = S_CONNECTING; return 0; }
  return begin_auth(d);
}

/* Starts (lazily) or reuses the connection and re-arms the portal watch. */
static int begin_call(aer_dbus *d)
{
  if (d->state != S_IDLE && d->state != S_READY && now_ms() - d->start_ms > HANDSHAKE_MS)
    fail(d, "handshake timeout");
  if (d->state == S_IDLE) {
    if (d->failed && now_ms() - d->fail_ms < RETRY_MS) return -1;
    if (start_conn(d, -1) < 0) return -1;
  }
  if (d->want_watch && !d->watch_sent) {
    d->watch_sent = 1;
    if (submit(d, K_READONE, NULL, NULL) < 0 || submit(d, K_ADDMATCH, NULL, NULL) < 0) return -1;
  }
  return d->state == S_IDLE ? -1 : 0;
}

aer_dbus *aer_dbus_new(void (*on_scheme)(void *, int), void *ud)
{
  aer_dbus *d = calloc(1, sizeof *d);
  if (!d) return NULL;
  d->fd = -1;
  d->on_scheme = on_scheme;
  d->ud = ud;
  return d;
}

aer_dbus *aer_dbus_new_with_fd(void (*on_scheme)(void *, int), void *ud, int fd)
{
  aer_dbus *d = aer_dbus_new(on_scheme, ud);
  if (!d) return NULL;
  if (start_conn(d, fd) < 0 && d->fd < 0) { /* start_conn does not own fd on failure */
    free(d);
    return NULL;
  }
  return d;
}

void aer_dbus_free(aer_dbus *d)
{
  if (!d) return;
  if (d->fd >= 0) close(d->fd);
  free(d->rx);
  free(d->tx);
  queue_clear(d);
  free(d);
}

int aer_dbus_fd(const aer_dbus *d) { return d->fd; }

uint32_t aer_dbus_events(const aer_dbus *d)
{
  if (d->fd < 0) return 0;
  if (d->state == S_CONNECTING) return EPOLLOUT;
  return EPOLLIN | (d->tx_off < d->tx_len ? (uint32_t)EPOLLOUT : 0u);
}

const char *aer_dbus_last_error(const aer_dbus *d) { return d->err[0] ? d->err : NULL; }

int aer_dbus_notify(aer_dbus *d, const char *summary, const char *body)
{
  char s[AER_DBUS_MAX_SUMMARY + 1], b[AER_DBUS_MAX_BODY + 1];
  aer_dbus_sanitize(s, sizeof s, summary, AER_DBUS_MAX_SUMMARY);
  /* The body may be interpreted as markup (body-markup: GNOME, KDE, dunst, mako...): escaped,
   * so a program cannot add links or styling to a notification shown under aer's name. */
  aer_dbus_sanitize_markup(b, sizeof b, body, AER_DBUS_MAX_BODY);
  if (begin_call(d) < 0) return -1;
  return submit(d, K_NOTIFY, s, b);
}

int aer_dbus_watch_scheme(aer_dbus *d)
{
  d->want_watch = 1;
  return begin_call(d);
}

int aer_dbus_ping(aer_dbus *d)
{
  d->ping = 0;
  if (begin_call(d) < 0) { d->ping = -1; return -1; }
  return submit(d, K_GETID, NULL, NULL);
}

int aer_dbus_ping_done(const aer_dbus *d) { return d->ping; }

static void report_scheme(aer_dbus *d, int s)
{
  if (d->on_scheme) d->on_scheme(d->ud, s);
}

static int become_ready(aer_dbus *d)
{
  d->state = S_READY;
  d->err[0] = '\0';
  d->failed = 0;
  struct { int kind; char *a, *b; } local[MAX_QUEUE];
  size_t n = d->nq;
  memcpy(local, d->q, n * sizeof local[0]);
  d->nq = 0;
  int rc = 0;
  for (size_t i = 0; i < n; i++) {
    if (rc == 0 && d->state == S_READY) rc = send_now(d, local[i].kind, local[i].a, local[i].b);
    free(local[i].a);
    free(local[i].b);
  }
  return rc;
}

/* 0 continue, -1 connection closed. */
static int handle_msg(aer_dbus *d, const aer_dbus_msg *m)
{
  if (d->state == S_HELLO) {
    if ((m->type != AER_DBUS_RETURN && m->type != AER_DBUS_ERROR) || m->reply_serial != d->hello_serial)
      return 0;
    if (m->type == AER_DBUS_ERROR) return fail(d, "Hello rejected");
    if (aer_dbus_body_check(m) < 0 || strcmp(m->sig, "s") != 0) return fail(d, "bad Hello reply");
    return become_ready(d);
  }
  if (m->type == AER_DBUS_SIGNAL) {
    if (m->dest || !m->path || !m->iface || !m->member) return 0; /* broadcasts only */
    if (strcmp(m->path, PATH_PORTAL) || strcmp(m->iface, IFACE_SETTINGS) ||
        strcmp(m->member, "SettingChanged"))
      return 0;
    int s = 0, rc = aer_dbus_parse_setting_changed(m, &s);
    if (rc < 0) return fail(d, "malformed SettingChanged");
    if (rc == 1) report_scheme(d, s);
    return 0;
  }
  if (m->type != AER_DBUS_RETURN && m->type != AER_DBUS_ERROR) return 0;
  size_t i = 0;
  while (i < d->npend && d->pend[i].serial != m->reply_serial) i++;
  if (i == d->npend) return 0;
  int kind = d->pend[i].kind;
  memmove(d->pend + i, d->pend + i + 1, (d->npend - i - 1) * sizeof d->pend[0]);
  d->npend--;
  if (m->type == AER_DBUS_ERROR) {
    if (aer_dbus_body_check(m) < 0) return fail(d, "malformed error reply");
    if (kind == K_READONE) return send_now(d, K_READ, NULL, NULL); /* older portal */
    if (kind == K_READ) report_scheme(d, AER_SCHEME_NONE);
    if (kind == K_GETID && d->ping == 0) d->ping = -1;
    return 0;
  }
  if (kind == K_READONE || kind == K_READ) {
    int s = 0, rc = aer_dbus_parse_scheme_reply(m, &s);
    if (rc < 0) return fail(d, "malformed scheme reply");
    report_scheme(d, rc == 1 ? s : AER_SCHEME_NONE);
    return 0;
  }
  if (aer_dbus_body_check(m) < 0) return fail(d, "malformed reply");
  if (kind == K_GETID) {
    if (strcmp(m->sig, "s") != 0) return fail(d, "bad GetId reply");
    d->ping = 1;
  }
  return 0;
}

static int auth_line(aer_dbus *d, const char *line, size_t n)
{
  for (size_t i = 0; i < n; i++)
    if ((uint8_t)line[i] < 0x20 || (uint8_t)line[i] > 0x7E) return fail(d, "bad auth reply");
  if (!(n >= 2 && memcmp(line, "OK", 2) == 0 && (n == 2 || line[2] == ' ')))
    return fail(d, "authentication rejected");
  uint8_t buf[MSG_BUF];
  d->hello_serial = ++d->serial;
  size_t hn = aer_dbus_build_hello(buf, sizeof buf, d->hello_serial);
  if (hn == 0 || tx_append(d, "BEGIN\r\n", 7) < 0 || tx_append(d, buf, hn) < 0)
    return fail(d, "send queue overflow");
  d->state = S_HELLO;
  return flush_tx(d);
}

/* Consumes complete items from rx. 0 ok, -1 closed. */
static int process_rx(aer_dbus *d)
{
  size_t off = 0;
  while (off < d->rx_len) {
    if (d->state == S_AUTH) {
      const uint8_t *p = d->rx + off;
      size_t avail = d->rx_len - off, i = 0;
      while (i + 1 < avail && !(p[i] == '\r' && p[i + 1] == '\n')) i++;
      if (i + 1 >= avail) {
        if (avail > MAX_AUTH_LINE) return fail(d, "auth line too long");
        break;
      }
      off += i + 2;
      if (auth_line(d, (const char *)p, i) < 0) return -1;
      continue;
    }
    aer_dbus_msg m;
    size_t used = 0;
    int rc = aer_dbus_msg_parse(d->rx + off, d->rx_len - off, &m, &used);
    if (rc < 0) return fail(d, "protocol error");
    if (rc == 0) break;
    if (handle_msg(d, &m) < 0) return -1;
    if (d->fd < 0) return -1; /* the callback failed the connection: rx is gone */
    off += used;
  }
  if (off) {
    memmove(d->rx, d->rx + off, d->rx_len - off);
    d->rx_len -= off;
  }
  return 0;
}

static int do_read(aer_dbus *d)
{
  for (int iter = 0; iter < 64; iter++) {
    if (d->rx_cap - d->rx_len < 4096) {
      if (d->rx_len >= AER_DBUS_MAX_MSG + 4096u) return fail(d, "receive buffer full");
      size_t nc = d->rx_cap ? d->rx_cap * 2 : 8192;
      uint8_t *t = realloc(d->rx, nc);
      if (!t) return fail(d, "out of memory");
      d->rx = t;
      d->rx_cap = nc;
    }
    ssize_t n = recv(d->fd, d->rx + d->rx_len, d->rx_cap - d->rx_len, 0);
    if (n < 0) {
      if (errno == EINTR) continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
      return fail(d, "recv failed");
    }
    if (n == 0) return fail(d, "connection closed by peer");
    d->rx_len += (size_t)n;
    if (process_rx(d) < 0) return -1;
  }
  return 0;
}

void aer_dbus_dispatch(aer_dbus *d, uint32_t revents)
{
  if (d->fd < 0) return;
  if (d->state == S_CONNECTING) {
    if (!(revents & (EPOLLOUT | EPOLLERR | EPOLLHUP))) return;
    int e = 0;
    socklen_t el = sizeof e;
    if (getsockopt(d->fd, SOL_SOCKET, SO_ERROR, &e, &el) < 0 || e) {
      fail(d, "connect failed");
      return;
    }
    (void)begin_auth(d);
    return;
  }
  if (revents & (EPOLLIN | EPOLLERR | EPOLLHUP)) {
    if (do_read(d) < 0) return;
  }
  if (d->fd >= 0 && (revents & EPOLLOUT)) (void)flush_tx(d);
}
