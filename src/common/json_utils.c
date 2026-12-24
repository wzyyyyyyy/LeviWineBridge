/* SPDX-License-Identifier: GPL-3.0-only */
#include "common/json_utils.h"

#include <stdio.h>
#include <string.h>

static int levi_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int levi_json_append_raw(char *dst, size_t cap, size_t *pos, const char *s) {
    size_t len = strlen(s);
    if (*pos + len >= cap) return 0;
    memcpy(dst + *pos, s, len);
    *pos += len;
    dst[*pos] = 0;
    return 1;
}

int levi_json_append_escaped(char *dst, size_t cap, size_t *pos, const char *src) {
    if (!src) return 1;
    for (const unsigned char *p = (const unsigned char *)src; *p; ++p) {
        unsigned char c = *p;
        const char *esc = NULL;
        char ubuf[7];
        if (c == '"') esc = "\\\"";
        else if (c == '\\') esc = "\\\\";
        else if (c == '\b') esc = "\\b";
        else if (c == '\f') esc = "\\f";
        else if (c == '\n') esc = "\\n";
        else if (c == '\r') esc = "\\r";
        else if (c == '\t') esc = "\\t";
        else if (c < 0x20) {
            snprintf(ubuf, sizeof ubuf, "\\u%04x", (unsigned)c);
            esc = ubuf;
        }
        if (esc) {
            if (!levi_json_append_raw(dst, cap, pos, esc)) return 0;
        } else {
            if (*pos + 1 >= cap) return 0;
            dst[(*pos)++] = (char)c;
            dst[*pos] = 0;
        }
    }
    return 1;
}

int levi_utf8_encode(uint32_t cp, char *dst, size_t cap, size_t *pos) {
    if (cp <= 0x7F) {
        if (*pos + 1 >= cap) return 0;
        dst[(*pos)++] = (char)cp;
    } else if (cp <= 0x7FF) {
        if (*pos + 2 >= cap) return 0;
        dst[(*pos)++] = (char)(0xC0 | (cp >> 6));
        dst[(*pos)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        if (*pos + 3 >= cap) return 0;
        dst[(*pos)++] = (char)(0xE0 | (cp >> 12));
        dst[(*pos)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        dst[(*pos)++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        if (*pos + 4 >= cap) return 0;
        dst[(*pos)++] = (char)(0xF0 | (cp >> 18));
        dst[(*pos)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        dst[(*pos)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        dst[(*pos)++] = (char)(0x80 | (cp & 0x3F));
    } else {
        return 0;
    }
    dst[*pos] = 0;
    return 1;
}

const char *levi_json_skip_ws(const char *p) {
    while (p && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    return p;
}

const char *levi_json_read_string(const char *p, char *out, size_t cap) {
    p = levi_json_skip_ws(p);
    if (!p || *p != '"') return NULL;
    ++p;
    size_t pos = 0;
    if (cap == 0) return NULL;
    out[0] = 0;
    while (*p && *p != '"') {
        if (*p == '\\') {
            ++p;
            if (!*p) return NULL;
            char ch = 0;
            switch (*p) {
            case '"': ch = '"'; break;
            case '\\': ch = '\\'; break;
            case '/': ch = '/'; break;
            case 'b': ch = '\b'; break;
            case 'f': ch = '\f'; break;
            case 'n': ch = '\n'; break;
            case 'r': ch = '\r'; break;
            case 't': ch = '\t'; break;
            case 'u': {
                int h0 = levi_hex_digit(p[1]), h1 = levi_hex_digit(p[2]),
                    h2 = levi_hex_digit(p[3]), h3 = levi_hex_digit(p[4]);
                if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) return NULL;
                uint32_t cp = (uint32_t)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                p += 5;
                if (cp >= 0xD800 && cp <= 0xDBFF && p[0] == '\\' && p[1] == 'u') {
                    int l0 = levi_hex_digit(p[2]), l1 = levi_hex_digit(p[3]),
                        l2 = levi_hex_digit(p[4]), l3 = levi_hex_digit(p[5]);
                    if (l0 >= 0 && l1 >= 0 && l2 >= 0 && l3 >= 0) {
                        uint32_t lo = (uint32_t)((l0 << 12) | (l1 << 8) | (l2 << 4) | l3);
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                            p += 6;
                        }
                    }
                }
                if (!levi_utf8_encode(cp, out, cap, &pos)) return NULL;
                continue;
            }
            default:
                return NULL;
            }
            if (pos + 1 >= cap) return NULL;
            out[pos++] = ch;
            out[pos] = 0;
            ++p;
        } else {
            if (pos + 1 >= cap) return NULL;
            out[pos++] = *p++;
            out[pos] = 0;
        }
    }
    if (*p != '"') return NULL;
    return p + 1;
}
