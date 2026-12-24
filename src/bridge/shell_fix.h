/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_BRIDGE_SHELL_FIX_H
#define LEVI_WINE_BRIDGE_BRIDGE_SHELL_FIX_H

#include <stddef.h>
#include <wchar.h>

/* Pure helpers (unit-testable on host) */
int levi_shell_is_open_verb(const wchar_t *verb);
int levi_shell_is_explorer_exe(const wchar_t *path);
int levi_shell_parse_explorer_args(const wchar_t *args, wchar_t *out_path, size_t out_cap, int *out_reveal);
int levi_shell_parse_cmdline_explorer(const wchar_t *cmdline, wchar_t *out_path, size_t out_cap, int *out_reveal);
int levi_shell_parse_endpoint(const char *url, unsigned short *port_out, char *path_out, size_t path_cap);
int levi_json_parse_dialog_response(const char *json, int *out_cancelled,
                                    char *path_buf, size_t buf_cap,
                                    size_t *offsets, int max_paths, int *out_count);

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int start_shell_fix(HMODULE module);
#endif

#endif /* LEVI_WINE_BRIDGE_BRIDGE_SHELL_FIX_H */
