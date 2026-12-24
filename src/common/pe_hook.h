/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_COMMON_PE_HOOK_H
#define LEVI_WINE_BRIDGE_COMMON_PE_HOOK_H

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stddef.h>
#include <stdint.h>

typedef struct LeviIatHook {
    const char *symbol;
    PVOID replacement;
    PVOID volatile *original_out;
} LeviIatHook;

/* Patches matching PE64 IAT entries in `mod`.
 * Returns the number of slots newly redirected. If `patched_mask` is non-NULL,
 * bit `i` is set when hooks[i] is patched (or already pointing at replacement). */
int levi_patch_iat(HMODULE mod,
                   const LeviIatHook *hooks,
                   size_t count,
                   int pin_self,
                   uint32_t *patched_mask);

/* Atomically swaps a writable function-pointer slot (e.g., COM vtable or dispatch slot)
 * after pinning our DLL and recording the original target in `saved_orig`. */
int levi_patch_ptr_slot(PVOID volatile *slot,
                        PVOID replacement,
                        PVOID volatile *saved_orig);

#endif /* defined(_WIN32) && !defined(LEVI_UNIT_TEST) */
#endif /* LEVI_WINE_BRIDGE_COMMON_PE_HOOK_H */
