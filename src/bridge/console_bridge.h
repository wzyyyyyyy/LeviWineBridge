/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_BRIDGE_CONSOLE_BRIDGE_H
#define LEVI_WINE_BRIDGE_BRIDGE_CONSOLE_BRIDGE_H

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int start_console_bridge(HMODULE module);
#endif

#endif /* LEVI_WINE_BRIDGE_BRIDGE_CONSOLE_BRIDGE_H */
