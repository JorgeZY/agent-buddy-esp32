#include "utf8.h"
#include <string.h>

size_t agent_utf8_next(const char *text, uint32_t *cp)
{
    const unsigned char *s = (const unsigned char *)text;
    if (!s[0]) { *cp = 0; return 0; }
    if (s[0] < 0x80) { *cp = s[0]; return 1; }
    size_t n = s[0] >= 0xc2 && s[0] <= 0xdf ? 2 :
               s[0] >= 0xe0 && s[0] <= 0xef ? 3 :
               s[0] >= 0xf0 && s[0] <= 0xf4 ? 4 : 0;
    uint32_t value = n ? (s[0] & (0x7fU >> n)) : 0;
    for (size_t i = 1; i < n; ++i) {
        if (!s[i] || (s[i] & 0xc0) != 0x80) { n = 0; break; }
        value = (value << 6) | (s[i] & 0x3f);
    }
    if (!n || (n == 2 && value < 0x80) || (n == 3 && value < 0x800) ||
        (n == 4 && value < 0x10000) || value > 0x10ffff ||
        (value >= 0xd800 && value <= 0xdfff)) {
        *cp = 0xfffd; return 1;
    }
    *cp = value;
    return n;
}

bool agent_utf8_valid(const char *s)
{
    while (*s) {
        uint32_t cp;
        size_t n = agent_utf8_next(s, &cp);
        if (cp == 0xfffd) return false;
        s += n;
    }
    return true;
}

void agent_utf8_copy(char *out, size_t capacity, const char *s)
{
    if (!capacity) return;
    size_t written = 0;
    while (*s) {
        uint32_t cp;
        size_t n = agent_utf8_next(s, &cp);
        size_t bytes = cp == 0xfffd ? 1 : n;
        if (written + bytes >= capacity) break;
        if (cp == 0xfffd) out[written] = '?';
        else memcpy(out + written, s, n);
        written += bytes;
        s += n;
    }
    out[written] = '\0';
}
