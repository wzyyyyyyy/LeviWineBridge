/* SPDX-License-Identifier: GPL-3.0-only */
#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "bridge/auth_bridge.h"
#include "bridge/console_bridge.h"
#include "bridge/shell_fix.h"
#include "bridge/social_bridge.h"
#include "compat/font_fix.h"
#include "compat/heap_guard.h"
#include "compat/input_fix.h"
#include "graphics/dlss_quality.h"
#include "graphics/gptk4_rtx_fix.h"
#include "graphics/render_scale.h"

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(module);

    (void)start_heap_guard(module);
    (void)start_console_bridge(module);
    (void)start_render_scale(module);
    (void)start_dlss_quality(module);
    (void)start_gptk4_rtx_fix(module);
    (void)start_input_fix();
    (void)start_font_fix();
    (void)start_shell_fix(module);
    start_social_bridge();
    (void)start_auth_bridge();

    return TRUE;
}

#endif /* defined(_WIN32) && !defined(LEVI_UNIT_TEST) */
