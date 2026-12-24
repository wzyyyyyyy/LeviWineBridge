/* SPDX-License-Identifier: GPL-3.0-only */
#include "common/str_utils.h"

wchar_t levi_wascii_tolower(wchar_t c) {
    return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + (L'a' - L'A')) : c;
}

int levi_ascii_ieq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}

int levi_wide_ieq(const wchar_t *a, const wchar_t *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (levi_wascii_tolower(*a) != levi_wascii_tolower(*b)) return 0;
        ++a;
        ++b;
    }
    return *a == L'\0' && *b == L'\0';
}

int levi_wide_iprefix(const wchar_t *s, const wchar_t *prefix) {
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (levi_wascii_tolower(*s) != levi_wascii_tolower(*prefix)) return 0;
        ++s;
        ++prefix;
    }
    return 1;
}

int levi_wide_path_iprefix(const wchar_t *str, const wchar_t *prefix, size_t prefix_len) {
    if (!str || !prefix || prefix_len == 0) return 0;
    for (size_t i = 0; i < prefix_len; ++i) {
        if (!str[i]) return 0;
        wchar_t ca = levi_wascii_tolower(str[i]);
        wchar_t cb = levi_wascii_tolower(prefix[i]);
        if (ca == L'/') ca = L'\\';
        if (cb == L'/') cb = L'\\';
        if (ca != cb) return 0;
    }
    return 1;
}

const wchar_t *levi_wide_basename(const wchar_t *path) {
    if (!path) return NULL;
    const wchar_t *base = path;
    for (const wchar_t *p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') base = p + 1;
    }
    return base;
}
