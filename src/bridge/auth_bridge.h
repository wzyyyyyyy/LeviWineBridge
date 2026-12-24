/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_BRIDGE_AUTH_BRIDGE_H
#define LEVI_WINE_BRIDGE_BRIDGE_AUTH_BRIDGE_H

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
int start_auth_bridge(void);
#endif

#endif /* LEVI_WINE_BRIDGE_BRIDGE_AUTH_BRIDGE_H */
