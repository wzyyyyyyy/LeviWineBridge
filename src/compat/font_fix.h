/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_COMPAT_FONT_FIX_H
#define LEVI_WINE_BRIDGE_COMPAT_FONT_FIX_H

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
int start_font_fix(void);
#endif

#endif /* LEVI_WINE_BRIDGE_COMPAT_FONT_FIX_H */
