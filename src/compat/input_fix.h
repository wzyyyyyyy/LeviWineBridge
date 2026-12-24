/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_COMPAT_INPUT_FIX_H
#define LEVI_WINE_BRIDGE_COMPAT_INPUT_FIX_H

#include <stdint.h>

#define LEVI_MOUSE_MOVE_ABSOLUTE 0x01u

/* Drop anomalous single-packet mouse jumps right after regaining focus. */
int levi_raw_mouse_is_spike(int32_t dx, int32_t dy, uint16_t flags,
                            uint64_t now_ms, uint64_t guard_until_ms);

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int start_input_fix(void);
void input_try_subclass_hwnd(HWND target);
#endif

#endif /* LEVI_WINE_BRIDGE_COMPAT_INPUT_FIX_H */
