/* libFuzzer target: untrusted bytes through the message parser, body validators,
 * address parser and text sanitizer. */
#include "dbus.h"

#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  aer_dbus_msg m;
  size_t used = 0;
  if (aer_dbus_msg_parse(data, size, &m, &used) == 1) {
    int s;
    (void)aer_dbus_body_check(&m);
    (void)aer_dbus_parse_scheme_reply(&m, &s);
    (void)aer_dbus_parse_setting_changed(&m, &s);
  }
  char *str = malloc(size + 1);
  if (!str) return 0;
  memcpy(str, data, size);
  str[size] = '\0';
  struct sockaddr_un sa;
  socklen_t sl;
  (void)aer_dbus_parse_address(str, &sa, &sl);
  char out[AER_DBUS_MAX_BODY + 1];
  (void)aer_dbus_sanitize(out, sizeof out, str, AER_DBUS_MAX_BODY);
  free(str);
  return 0;
}
