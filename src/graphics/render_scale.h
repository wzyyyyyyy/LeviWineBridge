/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Virtual window/input scaling for Wine D3DMetal + MetalFX spatial upscaling.
 */
#ifndef LEVI_WINE_BRIDGE_GRAPHICS_RENDER_SCALE_H
#define LEVI_WINE_BRIDGE_GRAPHICS_RENDER_SCALE_H

#include <stdint.h>

/* Pure helpers (unit-testable on host) */
double levi_parse_render_scale(const char *value);
int32_t levi_scale_down_dim(int32_t value, double scale);
int32_t levi_scale_down_coord(int32_t value, double scale);
int32_t levi_scale_up_coord(int32_t value, double scale);

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int start_render_scale(HMODULE self_module);
int render_scale_is_active(void);
int render_scale_adjust_message(HWND hwnd, UINT msg, LPARAM *lParam);
void render_scale_on_hwnd_destroy(HWND hwnd);
void render_scale_patch_loaded_mods(void);
#endif

#endif /* LEVI_WINE_BRIDGE_GRAPHICS_RENDER_SCALE_H */
