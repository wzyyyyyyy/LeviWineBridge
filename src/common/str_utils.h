/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_COMMON_STR_UTILS_H
#define LEVI_WINE_BRIDGE_COMMON_STR_UTILS_H

#include <stddef.h>
#include <wchar.h>

wchar_t levi_wascii_tolower(wchar_t c);
int levi_ascii_ieq(const char *a, const char *b);
int levi_wide_ieq(const wchar_t *a, const wchar_t *b);
int levi_wide_iprefix(const wchar_t *s, const wchar_t *prefix);
int levi_wide_path_iprefix(const wchar_t *str, const wchar_t *prefix, size_t prefix_len);
const wchar_t *levi_wide_basename(const wchar_t *path);

#endif /* LEVI_WINE_BRIDGE_COMMON_STR_UTILS_H */
