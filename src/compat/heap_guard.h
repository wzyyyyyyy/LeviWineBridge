/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Wine SuspendThread heap & loader lock guard for PreLoader / LeviLamina / mods.
 */
#ifndef LEVI_WINE_BRIDGE_COMPAT_HEAP_GUARD_H
#define LEVI_WINE_BRIDGE_COMPAT_HEAP_GUARD_H

#include <stddef.h>
#include <wchar.h>

/* Pure helper (unit-testable on host) */
int levi_heap_guard_is_target_module(const wchar_t *full_path,
                                     const wchar_t *base_name,
                                     const wchar_t *game_dir,
                                     size_t game_dir_len);

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int start_heap_guard(HMODULE self_module);
void install_heap_guard(void);
#endif

#endif /* LEVI_WINE_BRIDGE_COMPAT_HEAP_GUARD_H */
