/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_BRIDGE_PROTOCOL_H
#define LEVI_WINE_BRIDGE_BRIDGE_PROTOCOL_H

#include <stddef.h>
#include <wchar.h>

/* Only the known XGR device-code prompt is forwarded, never arbitrary dialog text. */
int levi_device_code(const wchar_t *text, char code[9]);

#endif /* LEVI_WINE_BRIDGE_BRIDGE_PROTOCOL_H */
