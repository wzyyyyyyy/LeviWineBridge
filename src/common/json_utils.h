/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_COMMON_JSON_UTILS_H
#define LEVI_WINE_BRIDGE_COMMON_JSON_UTILS_H

#include <stddef.h>
#include <stdint.h>

int levi_json_append_raw(char *dst, size_t cap, size_t *pos, const char *s);
int levi_json_append_escaped(char *dst, size_t cap, size_t *pos, const char *src);
int levi_utf8_encode(uint32_t cp, char *dst, size_t cap, size_t *pos);
const char *levi_json_skip_ws(const char *p);
const char *levi_json_read_string(const char *p, char *out, size_t cap);

#endif /* LEVI_WINE_BRIDGE_COMMON_JSON_UTILS_H */
