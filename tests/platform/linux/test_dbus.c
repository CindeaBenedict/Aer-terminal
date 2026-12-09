/* Tests for the minimal D-Bus client. `test_dbus` runs the offline suite;
 * `test_dbus live` talks to the real session bus (read-only GetId) and exits 77
 * when no bus is reachable. A real Notify is never sent from here. */
#include "dbus.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ---------- independent mini writer used to craft peer messages ---------- */
typedef struct { uint8_t b[8192]; size_t n; } tb;

static void tput(tb *t, const void *p, size_t n) { memcpy(t->b + t->n, p, n); t->n += n; }
static void tpad(tb *t, size_t a) { while (t->n % a) t->b[t->n++] = 0; }
static void tu8(tb *t, unsigned v) { t->b[t->n++] = (uint8_t)v; }
static void tu32(tb *t, uint32_t v)
{
  tpad(t, 4);
  for (int i = 0; i < 4; i++) t->b[t->n++] = (uint8_t)(v >> (8 * i));
}
static void tstr(tb *t, const char *s) { tu32(t, (uint32_t)strlen(s)); tput(t, s, strlen(s) + 1); }
static void tsig(tb *t, const char *s) { tu8(t, (unsigned)strlen(s)); tput(t, s, strlen(s) + 1); }
static void thex(tb *t, const char *hex)
{
  for (const char *p = hex; *p;) {
    if (*p == ' ') { p++; continue; }
    char h[3] = {p[0], p[1], 0};
    tu8(t, (unsigned)strtoul(h, NULL, 16));
    p += 2;
  }
}
static void tfield(tb *t, unsigned code, char type, const char *v)
{
  tpad(t, 8);
  tu8(t, code);
  char s[2] = {type, 0};
  tsig(t, s);
  if (type == 'g') tsig(t, v); else tstr(t, v);
}

/* Crafts a message; fields NULL when absent. Returns length. */
static size_t mk(uint8_t *out, unsigned type, uint32_t serial, uint32_t reply, const char *path,
                 const char *iface, const char *member, const char *err, const char *sig,
                 const char *dest, const uint8_t *body, size_t blen)
{
  tb t = {{0}, 0};
  thex(&t, "6c");
  tu8(&t, type); tu8(&t, 0); tu8(&t, 1);
  tu32(&t, (uint32_t)blen);
  tu32(&t, serial);
  tu32(&t, 0);
  size_t start = t.n;
  if (path) tfield(&t, 1, 'o', path);
  if (iface) tfield(&t, 2, 's', iface);
  if (member) tfield(&t, 3, 's', member);
  if (err) tfield(&t, 4, 's', err);
  if (reply) { tpad(&t, 8); tu8(&t, 5); tsig(&t, "u"); tu32(&t, reply); }
  if (dest) tfield(&t, 6, 's', dest);
  if (sig) tfield(&t, 8, 'g', sig);
  uint32_t fl = (uint32_t)(t.n - start);
  for (int i = 0; i < 4; i++) t.b[12 + i] = (uint8_t)(fl >> (8 * i));
  tpad(&t, 8);
  tput(&t, body, blen);
  memcpy(out, t.b, t.n);
  return t.n;
}

static size_t body_vu(uint8_t *out, uint32_t v, int nested)
{
  tb t = {{0}, 0};
  if (nested) { tsig(&t, "v"); }
  tsig(&t, "u");
  tu32(&t, v);
  memcpy(out, t.b, t.n);
  return t.n;
}

static size_t mk_scheme_reply(uint8_t *out, uint32_t serial, uint32_t v, int nested)
{
  uint8_t body[64];
  size_t bl = body_vu(body, v, nested);
  return mk(out, AER_DBUS_RETURN, 9, serial, NULL, NULL, NULL, NULL, "v", NULL, body, bl);
}

static size_t mk_signal(uint8_t *out, const char *ns, const char *key, uint32_t v, const char *dest)
{
  tb t = {{0}, 0};
  tstr(&t, ns);
  tstr(&t, key);
  tsig(&t, "u");
  tu32(&t, v);
  return mk(out, AER_DBUS_SIGNAL, 7, 0, "/org/freedesktop/portal/desktop",
            "org.freedesktop.portal.Settings", "SettingChanged", NULL, "ssv", dest, t.b, t.n);
}

/* ---------- exact byte tests ---------- */
static void test_hello_bytes(void)
{
  tb e = {{0}, 0};
  thex(&e, "6c 01 00 01  00 00 00 00  01 00 00 00  6d 00 00 00");
  thex(&e, "01 01 6f 00  15 00 00 00"); tput(&e, "/org/freedesktop/DBus", 22); thex(&e, "00 00");
  thex(&e, "02 01 73 00  14 00 00 00"); tput(&e, "org.freedesktop.DBus", 21); thex(&e, "00 00 00");
  thex(&e, "03 01 73 00  05 00 00 00"); tput(&e, "Hello", 6); thex(&e, "00 00");
  thex(&e, "06 01 73 00  14 00 00 00"); tput(&e, "org.freedesktop.DBus", 21); thex(&e, "00 00 00");
  uint8_t out[256];
  size_t n = aer_dbus_build_hello(out, sizeof out, 1);
  CHECK(n == 128 && e.n == 128);
  CHECK(n == e.n && memcmp(out, e.b, e.n) == 0);
  { uint8_t small[100]; CHECK(aer_dbus_build_hello(small, sizeof small, 1) == 0); } /* cap too small */

  aer_dbus_msg m;
  size_t used;
  CHECK(aer_dbus_msg_parse(out, n, &m, &used) == 1 && used == n);
  CHECK(m.type == AER_DBUS_CALL && m.serial == 1 && !strcmp(m.member, "Hello"));
  CHECK(!strcmp(m.dest, "org.freedesktop.DBus") && !strcmp(m.path, "/org/freedesktop/DBus"));
  CHECK(m.body_len == 0 && aer_dbus_body_check(&m) == 0);
}

static void test_notify_bytes(void)
{
  uint8_t out[1024];
  size_t n = aer_dbus_build_notify(out, sizeof out, 4, "Hi", "yo");
  CHECK(n > 0);
  aer_dbus_msg m;
  size_t used;
  CHECK(aer_dbus_msg_parse(out, n, &m, &used) == 1 && used == n);
  CHECK(m.type == AER_DBUS_CALL && m.flags == 1 && m.serial == 4);
  CHECK(!strcmp(m.path, "/org/freedesktop/Notifications"));
  CHECK(!strcmp(m.iface, "org.freedesktop.Notifications") && !strcmp(m.member, "Notify"));
  CHECK(!strcmp(m.dest, "org.freedesktop.Notifications"));
  CHECK(!strcmp(m.sig, "susssasa{sv}i"));
  CHECK(aer_dbus_body_check(&m) == 0);

  tb e = {{0}, 0};
  tput(&e, "\x03\x00\x00\x00" "aer\0", 8);
  thex(&e, "00 00 00 00");
  thex(&e, "10 00 00 00"); tput(&e, "dev.aer.terminal", 17); thex(&e, "00 00 00");
  thex(&e, "02 00 00 00"); tput(&e, "Hi", 3); thex(&e, "00");
  thex(&e, "02 00 00 00"); tput(&e, "yo", 3); thex(&e, "00");
  thex(&e, "00 00 00 00");             /* actions */
  thex(&e, "40 00 00 00  00 00 00 00"); /* hints: 64 bytes, pad to 8 */
  thex(&e, "0d 00 00 00"); tput(&e, "desktop-entry", 14); thex(&e, "01 73 00 00 00 00");
  thex(&e, "10 00 00 00"); tput(&e, "dev.aer.terminal", 17); thex(&e, "00 00 00");
  thex(&e, "07 00 00 00"); tput(&e, "urgency", 8); thex(&e, "01 79 00 01");
  thex(&e, "ff ff ff ff");
  CHECK(e.n == 132);
  CHECK(m.body_len == e.n && memcmp(m.body, e.b, e.n) == 0);
  if (m.body_len != e.n || memcmp(m.body, e.b, e.n) != 0) {
    for (size_t i = 0; i < m.body_len && i < e.n; i++)
      if (m.body[i] != e.b[i]) { fprintf(stderr, "first body diff at %zu\n", i); break; }
  }
}

static void test_other_builders(void)
{
  uint8_t out[1024];
  aer_dbus_msg m;
  size_t used, n = aer_dbus_build_read_one(out, sizeof out, 2, 0);
  CHECK(aer_dbus_msg_parse(out, n, &m, &used) == 1 && !strcmp(m.member, "ReadOne"));
  CHECK(!strcmp(m.sig, "ss") && !strcmp(m.dest, "org.freedesktop.portal.Desktop"));
  CHECK(!strcmp(m.path, "/org/freedesktop/portal/desktop") && aer_dbus_body_check(&m) == 0);
  CHECK(memmem(m.body, m.body_len, "color-scheme", 12) != NULL);
  n = aer_dbus_build_read_one(out, sizeof out, 3, 1);
  CHECK(aer_dbus_msg_parse(out, n, &m, &used) == 1 && !strcmp(m.member, "Read"));
  n = aer_dbus_build_add_match(out, sizeof out, 4);
  CHECK(aer_dbus_msg_parse(out, n, &m, &used) == 1 && !strcmp(m.member, "AddMatch"));
  CHECK(!strcmp(m.sig, "s") && aer_dbus_body_check(&m) == 0);
  CHECK(memmem(m.body, m.body_len, "arg0='org.freedesktop.appearance'", 32) != NULL);
  n = aer_dbus_build_get_id(out, sizeof out, 5);
  CHECK(aer_dbus_msg_parse(out, n, &m, &used) == 1 && !strcmp(m.member, "GetId"));
}

/* ---------- incoming replies and signals ---------- */
static void test_parse_replies(void)
{
  uint8_t buf[512];
  aer_dbus_msg m;
  size_t used, n;
  int s;
  static const struct { uint32_t v; int want; } cases[] = {{0, 0}, {1, 1}, {2, 2}, {7, 0}};
  for (int nested = 0; nested < 2; nested++) {
    for (size_t i = 0; i < 4; i++) {
      s = -1;
      n = mk_scheme_reply(buf, 2, cases[i].v, nested);
      CHECK(aer_dbus_msg_parse(buf, n, &m, &used) == 1 && used == n);
      CHECK(m.type == AER_DBUS_RETURN && m.reply_serial == 2);
      CHECK(aer_dbus_parse_scheme_reply(&m, &s) == 1 && s == cases[i].want);
    }
  }
  for (size_t i = 0; i < 4; i++) {
    s = -1;
    n = mk_signal(buf, "org.freedesktop.appearance", "color-scheme", cases[i].v, NULL);
    CHECK(aer_dbus_msg_parse(buf, n, &m, &used) == 1);
    CHECK(aer_dbus_parse_setting_changed(&m, &s) == 1 && s == cases[i].want);
  }
  n = mk_signal(buf, "org.freedesktop.appearance", "accent-color", 1, NULL);
  CHECK(aer_dbus_msg_parse(buf, n, &m, &used) == 1 && aer_dbus_parse_setting_changed(&m, &s) == 0);
  n = mk_signal(buf, "org.gnome.desktop", "color-scheme", 1, NULL);
  CHECK(aer_dbus_msg_parse(buf, n, &m, &used) == 1 && aer_dbus_parse_setting_changed(&m, &s) == 0);
  /* other shapes: reply holding a string, reply with plain u */
  tb t = {{0}, 0};
  tsig(&t, "s"); tstr(&t, "x");
  n = mk(buf, AER_DBUS_RETURN, 9, 2, NULL, NULL, NULL, NULL, "v", NULL, t.b, t.n);
  CHECK(aer_dbus_msg_parse(buf, n, &m, &used) == 1 && aer_dbus_parse_scheme_reply(&m, &s) == 0);
  /* unknown message type 9 and unknown header field are skipped, not errors */
  n = mk(buf, 9, 3, 0, "/a", NULL, "X", NULL, NULL, NULL, NULL, 0);
  CHECK(aer_dbus_msg_parse(buf, n, &m, &used) == 1 && m.type == 9);
}

/* ---------- negative tests ---------- */
static void test_negative(void)
{
  uint8_t good[512], bad[2048];
  aer_dbus_msg m;
  size_t used;
  int s;
  size_t g = mk_signal(good, "org.freedesktop.appearance", "color-scheme", 1, NULL);
  CHECK(aer_dbus_msg_parse(good, g, &m, &used) == 1);

  memcpy(bad, good, g); bad[0] = 'B';
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);
  memcpy(bad, good, g); bad[3] = 2;
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);
  memcpy(bad, good, g); bad[1] = 0;
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);
  memcpy(bad, good, g); memset(bad + 8, 0, 4);
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1); /* serial 0 */

  for (size_t l = 0; l < g; l++) { /* every truncation just needs more data */
    CHECK(aer_dbus_msg_parse(good, l, &m, &used) == 0);
  }

  /* header field array shorter than its content / absurdly long */
  memcpy(bad, good, g);
  bad[12] = (uint8_t)(good[12] - 1);
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);
  memcpy(bad, good, g); bad[12] = 0xff; bad[13] = 0xff; bad[14] = 0x7f;
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);

  /* oversized */
  memcpy(bad, good, g); bad[4] = 0; bad[5] = 0; bad[6] = 0x20; bad[7] = 0; /* 2 MiB body */
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);
  memcpy(bad, good, g);
  uint32_t almost = AER_DBUS_MAX_MSG - 16;
  for (int i = 0; i < 4; i++) bad[4 + i] = (uint8_t)(almost >> (8 * i));
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);
  /* below the limit it merely waits for more data */
  uint32_t ok_len = 4096;
  for (int i = 0; i < 4; i++) bad[4 + i] = (uint8_t)(ok_len >> (8 * i));
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == 0);

  /* non-zero padding between header and body */
  uint32_t flen = (uint32_t)good[12] | (uint32_t)good[13] << 8;
  size_t hdr_end = 16 + flen, hdr = (hdr_end + 7) & ~(size_t)7;
  CHECK(hdr > hdr_end);
  memcpy(bad, good, g); bad[hdr_end] = 1;
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == -1);

  /* misaligned body: padding byte after the first string made non-zero */
  memcpy(bad, good, g); bad[hdr + 31] = 0x55;
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == 1);
  CHECK(aer_dbus_parse_setting_changed(&m, &s) == -1);
  /* missing NUL terminator */
  memcpy(bad, good, g); bad[hdr + 30] = 'x';
  CHECK(aer_dbus_msg_parse(bad, g, &m, &used) == 1 && aer_dbus_parse_setting_changed(&m, &s) == -1);
  /* trailing garbage in body */
  size_t g2 = mk_signal(bad, "org.freedesktop.appearance", "color-scheme", 1, NULL);
  bad[g2] = 0; bad[4] = (uint8_t)(bad[4] + 1);
  CHECK(aer_dbus_msg_parse(bad, g2 + 1, &m, &used) == 1 && aer_dbus_body_check(&m) == -1);

  /* bad UTF-8 in body strings and header fields */
  size_t n = mk_signal(bad, "org.freedesktop.appearanc\xc0", "color-scheme", 1, NULL);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == 1 && aer_dbus_parse_setting_changed(&m, &s) == -1);
  n = mk_signal(bad, "org.freedesktop.appearance", "color-sch\xed\xa0\x80", 1, NULL);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == 1 && aer_dbus_parse_setting_changed(&m, &s) == -1);
  n = mk(bad, AER_DBUS_SIGNAL, 7, 0, "/a", "a.b", "Se\xff", NULL, NULL, NULL, NULL, 0);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == -1);
  n = mk(bad, AER_DBUS_SIGNAL, 7, 0, "/a//b", "a.b", "X", NULL, NULL, NULL, NULL, 0);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == -1); /* invalid object path */

  /* invalid signatures in the header */
  static const char *badsigs[] = {"a", "(", "a{", "{ss}", "a{(s)s}", "()", "z", "a{sv", "(s",
                                  "aaaaaaaaaaaaaaaaaaaay"};
  for (size_t i = 0; i < sizeof badsigs / sizeof *badsigs; i++) {
    n = mk(bad, AER_DBUS_SIGNAL, 7, 0, "/a", "a.b", "X", NULL, badsigs[i], NULL, NULL, 0);
    CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == -1);
  }

  /* deeply nested variants */
  tb t = {{0}, 0};
  for (int i = 0; i < 40; i++) tsig(&t, "v");
  tsig(&t, "y");
  tu8(&t, 1);
  n = mk(bad, AER_DBUS_RETURN, 9, 2, NULL, NULL, NULL, NULL, "v", NULL, t.b, t.n);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == 1);
  CHECK(aer_dbus_body_check(&m) == -1 && aer_dbus_parse_scheme_reply(&m, &s) == -1);

  /* array length lies */
  tb a = {{0}, 0};
  tu32(&a, 100);
  n = mk(bad, AER_DBUS_RETURN, 9, 2, NULL, NULL, NULL, NULL, "ay", NULL, a.b, a.n);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == 1 && aer_dbus_body_check(&m) == -1);
  tb a2 = {{0}, 0};
  tu32(&a2, 3); tu32(&a2, 50); /* element string claims 50 bytes */
  n = mk(bad, AER_DBUS_RETURN, 9, 2, NULL, NULL, NULL, NULL, "as", NULL, a2.b, a2.n);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == 1 && aer_dbus_body_check(&m) == -1);
  /* body present but no signature */
  n = mk(bad, AER_DBUS_RETURN, 9, 2, NULL, NULL, NULL, NULL, NULL, NULL, a.b, a.n);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == 1 && aer_dbus_body_check(&m) == -1);
  /* required fields */
  n = mk(bad, AER_DBUS_RETURN, 9, 0, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 0);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == -1);
  n = mk(bad, AER_DBUS_ERROR, 9, 2, NULL, NULL, NULL, NULL, NULL, NULL, NULL, 0);
  CHECK(aer_dbus_msg_parse(bad, n, &m, &used) == -1);
}

/* ---------- address and sanitizer ---------- */
static void test_address(void)
{
  struct sockaddr_un sa;
  socklen_t sl;
  CHECK(aer_dbus_parse_address("unix:path=/run/user/1000/bus", &sa, &sl) == 0);
  CHECK(!strcmp(sa.sun_path, "/run/user/1000/bus") && sa.sun_family == AF_UNIX);
  CHECK(aer_dbus_parse_address("unix:guid=ab,path=/x/y,foo=bar", &sa, &sl) == 0 && !strcmp(sa.sun_path, "/x/y"));
  CHECK(aer_dbus_parse_address("unix:abstract=/tmp/dbus-AB,guid=zz", &sa, &sl) == 0);
  CHECK(sa.sun_path[0] == 0 && !strcmp(sa.sun_path + 1, "/tmp/dbus-AB"));
  CHECK(sl == offsetof(struct sockaddr_un, sun_path) + 1 + strlen("/tmp/dbus-AB"));
  CHECK(aer_dbus_parse_address("unix:path=/tmp/a%2cb%25", &sa, &sl) == 0 && !strcmp(sa.sun_path, "/tmp/a,b%"));
  CHECK(aer_dbus_parse_address("unix:path=/tmp/a%zz", &sa, &sl) == -1);
  CHECK(aer_dbus_parse_address("unix:path=/tmp/a%2", &sa, &sl) == -1);
  CHECK(aer_dbus_parse_address("unix:path=/tmp/a%00b", &sa, &sl) == -1);
  CHECK(aer_dbus_parse_address("tcp:host=localhost,port=1;unix:path=/x/y", &sa, &sl) == 0 && !strcmp(sa.sun_path, "/x/y"));
  CHECK(aer_dbus_parse_address("unix:path=/a;unix:path=/b", &sa, &sl) == 0 && !strcmp(sa.sun_path, "/a"));
  CHECK(aer_dbus_parse_address("tcp:host=x,port=2", &sa, &sl) == -1);
  CHECK(aer_dbus_parse_address("unix:guid=abc", &sa, &sl) == -1);
  CHECK(aer_dbus_parse_address("unix:path=", &sa, &sl) == -1);
  CHECK(aer_dbus_parse_address("", &sa, &sl) == -1);
  CHECK(aer_dbus_parse_address(NULL, &sa, &sl) == -1);
  char longp[300] = "unix:path=/";
  memset(longp + 11, 'a', 200); longp[211] = 0;
  CHECK(aer_dbus_parse_address(longp, &sa, &sl) == -1);
  static char huge[5000];
  memset(huge, 'a', sizeof huge - 1);
  memcpy(huge, "unix:path=/", 11);
  CHECK(aer_dbus_parse_address(huge, &sa, &sl) == -1);
}

static void test_sanitize(void)
{
  char o[2048];
  size_t n = aer_dbus_sanitize(o, sizeof o, "a\x1b[31mb\x07\tc\nd\x7f", 1024);
  CHECK(n == strlen(o) && !strcmp(o, "a[31mb c d"));
  aer_dbus_sanitize(o, sizeof o, "x\xc2\x85y\xc2\x9fz\xc3\xa9", 1024);
  CHECK(!strcmp(o, "xyz\xc3\xa9"));
  aer_dbus_sanitize(o, sizeof o, "a\xff" "b\xc0\x80", 1024);
  CHECK(!strcmp(o, "a\xef\xbf\xbd" "b\xef\xbf\xbd\xef\xbf\xbd"));
  aer_dbus_sanitize(o, sizeof o, "a\xed\xa0\x80z", 1024); /* surrogate */
  CHECK(strstr(o, "\xed\xa0") == NULL);
  char big[1500];
  for (size_t i = 0; i + 1 < sizeof big; i += 2) { big[i] = (char)0xc3; big[i + 1] = (char)0xa9; }
  big[sizeof big - 1] = 0;
  n = aer_dbus_sanitize(o, sizeof o, big, 256);
  CHECK(n == 256);
  n = aer_dbus_sanitize(o, sizeof o, big, 255);
  CHECK(n == 254 && ((uint8_t)o[n - 1] & 0xC0) == 0x80 && ((uint8_t)o[n - 2]) == 0xc3);
  n = aer_dbus_sanitize(o, 8, "abcdefghijkl", 1024); /* limited by cap */
  CHECK(n == 7 && !strcmp(o, "abcdefg"));
  CHECK(aer_dbus_sanitize(o, sizeof o, NULL, 10) == 0 && o[0] == 0);
  /* notification body: markup characters become entities, never split at the limit */
  n = aer_dbus_sanitize_markup(o, sizeof o, "<a href=\"x\">a & b</a>\x1b", 1024);
  CHECK(n == strlen(o) && !strcmp(o, "&lt;a href=\"x\"&gt;a &amp; b&lt;/a&gt;"));
  n = aer_dbus_sanitize_markup(o, sizeof o, "ab&c", 6);
  CHECK(n == 2 && !strcmp(o, "ab"));
  n = aer_dbus_sanitize_markup(o, sizeof o, "ab&c", 7);
  CHECK(n == 7 && !strcmp(o, "ab&amp;"));
  CHECK(aer_dbus_sanitize(o, 0, "x", 10) == 0);
}

/* ---------- fake server over a socketpair ---------- */
typedef struct { int fd; uint8_t buf[16384]; size_t n, consume; } srv;

static void srv_fill(srv *s)
{
  ssize_t r = recv(s->fd, s->buf + s->n, sizeof s->buf - s->n, MSG_DONTWAIT);
  if (r > 0) s->n += (size_t)r;
}
static void srv_eat(srv *s)
{
  if (s->consume) { memmove(s->buf, s->buf + s->consume, s->n - s->consume); s->n -= s->consume; s->consume = 0; }
}
/* Next complete message from the client (valid until the next srv_ call). */
static int srv_next(srv *s, aer_dbus_msg *m)
{
  srv_eat(s);
  srv_fill(s);
  size_t used;
  int rc = aer_dbus_msg_parse(s->buf, s->n, m, &used);
  if (rc == 1) s->consume = used;
  return rc;
}
static void srv_send(srv *s, const uint8_t *p, size_t n)
{
  CHECK(send(s->fd, p, n, MSG_NOSIGNAL) == (ssize_t)n);
}
static void srv_sends(srv *s, const char *str) { srv_send(s, (const uint8_t *)str, strlen(str)); }

typedef struct { int calls, last; } cb;
static void on_scheme(void *ud, int sch) { cb *c = ud; c->calls++; c->last = sch; }

static void pump(aer_dbus *d)
{
  if (aer_dbus_fd(d) >= 0) aer_dbus_dispatch(d, EPOLLIN | EPOLLOUT);
}

/* Runs auth + Hello; leaves the client READY (queued calls flushed). */
static aer_dbus *connect_fake(srv *s, cb *c, int pre_notifies, int watch)
{
  int sv[2];
  CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
  s->fd = sv[1]; s->n = s->consume = 0;
  aer_dbus *d = aer_dbus_new_with_fd(on_scheme, c, sv[0]);
  CHECK(d != NULL);
  if (!d) return NULL;
  if (watch) CHECK(aer_dbus_watch_scheme(d) == 0); /* first: its calls get serials 2 and 3 (FIFO) */
  for (int i = 0; i < pre_notifies; i++) {
    char sum[16];
    snprintf(sum, sizeof sum, "n%d", i);
    CHECK(aer_dbus_notify(d, sum, "body") == 0);
  }
  srv_fill(s);
  char want[64];
  snprintf(want, sizeof want, "AUTH EXTERNAL ");
  size_t wl = strlen(want);
  CHECK(s->n > wl + 2 && s->buf[0] == 0 && memcmp(s->buf + 1, want, wl) == 0);
  char hex[48];
  char dec[24];
  snprintf(dec, sizeof dec, "%u", (unsigned)getuid());
  size_t o = 0;
  for (size_t i = 0; dec[i]; i++) o += (size_t)snprintf(hex + o, sizeof hex - o, "%02x", (unsigned)(uint8_t)dec[i]);
  char line[96];
  int ll = snprintf(line, sizeof line, "%s\r\n", hex);
  CHECK(s->n == 1 + wl + (size_t)ll && memcmp(s->buf + 1 + wl, line, (size_t)ll) == 0);
  s->n = 0;
  srv_sends(s, "OK 00112233445566778899aabbccddeeff\r\n");
  pump(d);
  srv_fill(s);
  CHECK(s->n > 7 && memcmp(s->buf, "BEGIN\r\n", 7) == 0);
  memmove(s->buf, s->buf + 7, s->n - 7);
  s->n -= 7;
  aer_dbus_msg m;
  CHECK(srv_next(s, &m) == 1 && m.serial == 1 && !strcmp(m.member, "Hello"));
  uint8_t r[256];
  tb t = {{0}, 0};
  tstr(&t, ":1.42");
  size_t rl = mk(r, AER_DBUS_RETURN, 1, 1, NULL, NULL, NULL, NULL, "s", NULL, t.b, t.n);
  srv_send(s, r, rl);
  pump(d);
  return d;
}

static void test_fake_happy(void)
{
  srv s;
  cb c = {0, -1};
  aer_dbus *d = connect_fake(&s, &c, 1, 1);
  if (!d) return;
  CHECK(aer_dbus_fd(d) >= 0 && (aer_dbus_events(d) & EPOLLIN));
  aer_dbus_msg m;
  /* queue order: ReadOne, AddMatch, then the pre-queued Notify */
  CHECK(srv_next(&s, &m) == 1 && !strcmp(m.member, "ReadOne") && m.serial == 2);
  CHECK(srv_next(&s, &m) == 1 && !strcmp(m.member, "AddMatch") && m.serial == 3);
  CHECK(srv_next(&s, &m) == 1 && !strcmp(m.member, "Notify") && m.flags == 1);
  CHECK(srv_next(&s, &m) == 0);

  uint8_t buf[512];
  size_t n = mk_scheme_reply(buf, 99, 1, 0); /* unknown serial: ignored */
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 0);
  n = mk_scheme_reply(buf, 2, 1, 0);
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 1 && c.last == AER_SCHEME_DARK);
  n = mk_signal(buf, "org.freedesktop.appearance", "color-scheme", 2, NULL);
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 2 && c.last == AER_SCHEME_LIGHT);
  n = mk_signal(buf, "org.freedesktop.appearance", "color-scheme", 1, ":1.7"); /* unicast: ignored */
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 2);
  n = mk_signal(buf, "org.freedesktop.appearance", "other", 1, NULL);
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 2);
  n = mk(buf, AER_DBUS_CALL, 5, 0, "/org/freedesktop/portal/desktop", NULL, "SettingChanged", NULL, NULL, NULL, NULL, 0);
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 2 && aer_dbus_fd(d) >= 0);
  /* a signal split across two writes */
  n = mk_signal(buf, "org.freedesktop.appearance", "color-scheme", 1, NULL);
  srv_send(&s, buf, 20); pump(d);
  CHECK(c.calls == 2);
  srv_send(&s, buf + 20, n - 20); pump(d);
  CHECK(c.calls == 3 && c.last == AER_SCHEME_DARK);

  /* sanitized notification reaches the wire */
  CHECK(aer_dbus_notify(d, "T\x1b[1mitle", "line1\nline2 \xff") == 0);
  CHECK(srv_next(&s, &m) == 1 && !strcmp(m.member, "Notify"));
  CHECK(memmem(m.body, m.body_len, "T[1mitle", 9) != NULL);
  CHECK(memmem(m.body, m.body_len, "line1 line2 \xef\xbf\xbd", 15) != NULL);
  CHECK(memchr(m.body, 0x1b, m.body_len) == NULL && aer_dbus_body_check(&m) == 0);
  aer_dbus_free(d);
  close(s.fd);
}

static void test_fake_error_fallback(void)
{
  srv s;
  cb c = {0, -1};
  aer_dbus *d = connect_fake(&s, &c, 0, 1);
  if (!d) return;
  aer_dbus_msg m;
  CHECK(srv_next(&s, &m) == 1 && !strcmp(m.member, "ReadOne") && m.serial == 2);
  CHECK(srv_next(&s, &m) == 1 && !strcmp(m.member, "AddMatch"));
  uint8_t buf[512];
  tb t = {{0}, 0};
  tstr(&t, "no such method");
  size_t n = mk(buf, AER_DBUS_ERROR, 9, 2, NULL, NULL, NULL, "org.freedesktop.DBus.Error.UnknownMethod", "s", NULL, t.b, t.n);
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 0);
  CHECK(srv_next(&s, &m) == 1 && !strcmp(m.member, "Read") && m.serial == 4);
  n = mk_scheme_reply(buf, 4, 2, 1);
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 1 && c.last == AER_SCHEME_LIGHT);
  /* the legacy Read failing too means "no preference" */
  n = mk(buf, AER_DBUS_ERROR, 9, 4, NULL, NULL, NULL, "x.Y", NULL, NULL, NULL, 0); /* already consumed */
  srv_send(&s, buf, n); pump(d);
  CHECK(c.calls == 1 && aer_dbus_fd(d) >= 0);
  aer_dbus_free(d);
  close(s.fd);
}

static void test_fake_queue_bound(void)
{
  srv s;
  cb c = {0, -1};
  aer_dbus *d = connect_fake(&s, &c, 12, 0);
  if (!d) return;
  aer_dbus_msg m;
  int count = 0;
  char first[16] = "", last[16] = "";
  while (srv_next(&s, &m) == 1) {
    CHECK(!strcmp(m.member, "Notify"));
    /* summary string follows "aer", replaces_id and icon: offset 36 */
    const char *sum = (const char *)m.body + 40;
    if (count == 0) snprintf(first, sizeof first, "%s", sum);
    snprintf(last, sizeof last, "%s", sum);
    count++;
  }
  CHECK(count == 8);
  CHECK(!strcmp(first, "n4") && !strcmp(last, "n11"));
  aer_dbus_free(d);
  close(s.fd);
}

/* Server misbehaviour: the client must close, report, and rate-limit reconnects. */
static void expect_closed(aer_dbus *d, const char *what)
{
  if (aer_dbus_fd(d) != -1) { fprintf(stderr, "still connected: %s\n", what); failures++; }
  CHECK(aer_dbus_last_error(d) != NULL);
  CHECK(aer_dbus_events(d) == 0);
  CHECK(aer_dbus_notify(d, "x", "y") == -1); /* rate limited: no real bus is contacted */
  CHECK(aer_dbus_fd(d) == -1);
  aer_dbus_dispatch(d, EPOLLIN); /* harmless when closed */
}

static void test_fake_misbehaviour(void)
{
  srv s;
  cb c = {0, -1};
  int sv[2];
  static const char *auth_replies[] = {"REJECTED EXTERNAL\r\n", "ERROR\r\n", "garbage\r\n", "OKAY\r\n",
                                       "OK \x01\r\n", "DATA 00\r\n"};
  for (size_t i = 0; i < sizeof auth_replies / sizeof *auth_replies; i++) {
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
    s.fd = sv[1]; s.n = s.consume = 0;
    aer_dbus *d = aer_dbus_new_with_fd(on_scheme, &c, sv[0]);
    CHECK(d != NULL);
    srv_sends(&s, auth_replies[i]);
    pump(d);
    expect_closed(d, auth_replies[i]);
    aer_dbus_free(d);
    close(s.fd);
  }
  { /* overlong line without CRLF */
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
    s.fd = sv[1];
    aer_dbus *d = aer_dbus_new_with_fd(on_scheme, &c, sv[0]);
    char junk[700];
    memset(junk, 'A', sizeof junk);
    srv_send(&s, (uint8_t *)junk, sizeof junk);
    pump(d);
    expect_closed(d, "long auth line");
    aer_dbus_free(d);
    close(s.fd);
  }
  { /* server closes during auth */
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
    aer_dbus *d = aer_dbus_new_with_fd(on_scheme, &c, sv[0]);
    close(sv[1]);
    pump(d);
    expect_closed(d, "close in auth");
    aer_dbus_free(d);
  }
  { /* garbage instead of the Hello reply */
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
    s.fd = sv[1]; s.n = s.consume = 0;
    aer_dbus *d = aer_dbus_new_with_fd(on_scheme, &c, sv[0]);
    srv_sends(&s, "OK 00\r\n");
    pump(d);
    srv_sends(&s, "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX");
    pump(d);
    expect_closed(d, "garbage hello");
    aer_dbus_free(d);
    close(s.fd);
  }
  { /* Hello answered with an error / wrong signature */
    for (int variant = 0; variant < 2; variant++) {
      CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, sv) == 0);
      s.fd = sv[1]; s.n = s.consume = 0;
      aer_dbus *d = aer_dbus_new_with_fd(on_scheme, &c, sv[0]);
      srv_sends(&s, "OK 00\r\n");
      pump(d);
      uint8_t buf[256];
      tb t = {{0}, 0};
      tstr(&t, "x");
      size_t n = variant == 0
        ? mk(buf, AER_DBUS_ERROR, 9, 1, NULL, NULL, NULL, "a.B", "s", NULL, t.b, t.n)
        : mk(buf, AER_DBUS_RETURN, 9, 1, NULL, NULL, NULL, NULL, "u", NULL, (const uint8_t *)"\1\0\0\0", 4);
      srv_send(&s, buf, n);
      pump(d);
      expect_closed(d, "bad hello reply");
      aer_dbus_free(d);
      close(s.fd);
    }
  }
  { /* READY, then an oversized header, then a bad reply body */
    for (int variant = 0; variant < 3; variant++) {
      aer_dbus *d = connect_fake(&s, &c, 0, 1);
      if (!d) continue;
      uint8_t buf[512];
      size_t n;
      if (variant == 0) {
        n = mk_signal(buf, "org.freedesktop.appearance", "color-scheme", 1, NULL);
        buf[6] = 0x20; /* body length 2 MiB */
      } else if (variant == 1) {
        n = mk_scheme_reply(buf, 2, 1, 0);
        buf[n - 1] = 0; buf[0] = 'B';
      } else { /* malformed body on a reply we are waiting for */
        n = mk(buf, AER_DBUS_RETURN, 9, 2, NULL, NULL, NULL, NULL, "v", NULL, (const uint8_t *)"\x05xyzw\0", 6);
      }
      srv_send(&s, buf, n);
      pump(d);
      expect_closed(d, "ready-state garbage");
      aer_dbus_free(d);
      close(s.fd);
    }
  }
}

/* ---------- live bus ---------- */
static int live(void)
{
  cb c = {0, -1};
  aer_dbus *d = aer_dbus_new(on_scheme, &c);
  if (!d) return 1;
  if (aer_dbus_ping(d) < 0 || aer_dbus_fd(d) < 0) {
    printf("no session bus reachable (%s); skipping\n", aer_dbus_last_error(d) ? aer_dbus_last_error(d) : "-");
    aer_dbus_free(d);
    return 77;
  }
  aer_dbus_watch_scheme(d);
  int ep = epoll_create1(EPOLL_CLOEXEC);
  int reg = -1, rc = 1;
  for (int i = 0; i < 60 && rc == 1; i++) {
    int fd = aer_dbus_fd(d);
    if (fd < 0) break;
    struct epoll_event ev = {.events = aer_dbus_events(d), .data.fd = fd};
    if (fd != reg) { epoll_ctl(ep, EPOLL_CTL_ADD, fd, &ev); reg = fd; }
    else epoll_ctl(ep, EPOLL_CTL_MOD, fd, &ev);
    struct epoll_event out;
    int n = epoll_wait(ep, &out, 1, 100);
    if (n > 0) aer_dbus_dispatch(d, out.events);
    if (aer_dbus_ping_done(d) == 1 && c.calls > 0) rc = 0;
    if (aer_dbus_ping_done(d) == 1 && i > 30) rc = 0; /* portal may be absent or slow */
  }
  if (rc) fprintf(stderr, "live: ping_done=%d err=%s\n", aer_dbus_ping_done(d),
                  aer_dbus_last_error(d) ? aer_dbus_last_error(d) : "-");
  else printf("live: GetId ok, scheme callbacks=%d last=%d\n", c.calls, c.last);
  close(ep);
  aer_dbus_free(d);
  return rc;
}

int main(int argc, char **argv)
{
  if (argc > 1 && !strcmp(argv[1], "live")) return live();
  test_hello_bytes();
  test_notify_bytes();
  test_other_builders();
  test_parse_replies();
  test_negative();
  test_address();
  test_sanitize();
  test_fake_happy();
  test_fake_error_fallback();
  test_fake_queue_bound();
  test_fake_misbehaviour();
  if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
  printf("dbus tests passed\n");
  return 0;
}
