/* SPDX-License-Identifier: GPL-3.0-only
 *
 * Wine SuspendThread heap & loader lock guard for PreLoader / LeviLamina / mods.
 *
 * Under Wine, hook installers (PreLoader's Detours, LeviLamina's ThreadSuspender,
 * LeviOptimize, arke, etc.) enumerate and call SuspendThread() on every other
 * thread in the process, then allocate memory (e.g. std::vector::push_back in
 * LeviLamina::ThreadSuspender) or query module/memory state while those threads
 * remain suspended. When RTX / D3DMetal / MetalFX / ResourceLoadManager are
 * concurrently active during 97% startup, suspending a thread that holds a Win32
 * heap lock or ntdll's loader lock causes an immediate permanent deadlock.
 *
 * Strictly Wine-only (completely inert on native Windows):
 *   1. Patches the SuspendThread IAT in PreLoader.dll, LeviLamina.dll, and every
 *      mod DLL under the game directory — both already loaded during DllMain and
 *      loaded later via LdrRegisterDllNotification.
 *   2. Before calling the real SuspendThread(), acquires ntdll's loader lock
 *      (try-lock with brief yields to avoid ABBA inversion against already-
 *      suspended threads) and locks all process heaps (GetProcessHeaps +
 *      GetProcessHeap via RtlLockHeap), then releases them immediately after
 *      SuspendThread() returns.
 */
#include "compat/heap_guard.h"
#include "common/str_utils.h"

int levi_heap_guard_is_target_module(const wchar_t *full_path,
                                     const wchar_t *base_name,
                                     const wchar_t *game_dir,
                                     size_t game_dir_len) {
    const wchar_t *name = base_name;
    if ((!name || !name[0]) && full_path && full_path[0]) {
        name = levi_wide_basename(full_path);
    }
    if (name && (levi_wide_ieq(name, L"PreLoader.dll") ||
                 levi_wide_ieq(name, L"LeviLamina.dll"))) {
        return 1;
    }
    if (full_path && game_dir && game_dir_len > 0 &&
        levi_wide_path_iprefix(full_path, game_dir, game_dir_len)) {
        /* Never patch our own DLL or the main Minecraft executable. */
        if (name && (levi_wide_ieq(name, L"LeviWineBridge.dll") ||
                     levi_wide_ieq(name, L"Minecraft.Windows.exe"))) {
            return 0;
        }
        return 1;
    }
    return 0;
}

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)

#include "common/pe_hook.h"
#include "common/win_utils.h"

#include <tlhelp32.h>

typedef DWORD (WINAPI *LeviSuspendThreadFn)(HANDLE);
typedef BOOLEAN (WINAPI *LeviLockHeapFn)(PVOID);
typedef LONG (NTAPI *LeviLdrLockLoaderLockFn)(ULONG flags, ULONG *disposition, ULONG_PTR *cookie);
typedef LONG (NTAPI *LeviLdrUnlockLoaderLockFn)(ULONG flags, ULONG_PTR cookie);

#define LEVI_LDR_LOCK_LOADER_LOCK_FLAG_TRY_ONLY      0x00000002u
#define LEVI_LDR_LOCK_LOADER_LOCK_DISPOSITION_LOCKED 1u
#define LEVI_HEAP_GUARD_MAX_HEAPS                    64u

static LeviSuspendThreadFn volatile g_hg_orig_suspend = NULL;
static LeviLockHeapFn g_hg_lock_heap = NULL;
static LeviLockHeapFn g_hg_unlock_heap = NULL;
static LeviLdrLockLoaderLockFn g_hg_ldr_lock = NULL;
static LeviLdrUnlockLoaderLockFn g_hg_ldr_unlock = NULL;
static HMODULE g_hg_self_module = NULL;
static WCHAR g_hg_game_dir[MAX_PATH];
static size_t g_hg_game_dir_len = 0;
static volatile LONG g_hg_patched_count = 0;
static volatile LONG g_hg_started = 0;
static PVOID g_hg_ldr_cookie = NULL;

/* A frozen Wine thread must not own any process heap lock or ntdll's loader
 * lock needed by PreLoader / LeviLamina / mod hook installers.
 * Lock ordering follows Windows/Wine's global hierarchy:
 *   LdrLockLoaderLock (try-lock with brief yields) -> RtlLockHeap (all heaps) -> SuspendThread. */
static DWORD WINAPI suspend_without_heap_owner(HANDLE thread) {
    LeviSuspendThreadFn orig =
        (LeviSuspendThreadFn)InterlockedCompareExchangePointer(
            (PVOID volatile *)&g_hg_orig_suspend, NULL, NULL);
    if (!orig) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        orig = k32 ? (LeviSuspendThreadFn)(void *)GetProcAddress(k32, "SuspendThread") : NULL;
        if (!orig) {
            SetLastError(ERROR_PROC_NOT_FOUND);
            return (DWORD)-1;
        }
    }

    int ldr_locked = 0;
    ULONG_PTR ldr_cookie = 0;
    if (g_hg_ldr_lock && g_hg_ldr_unlock) {
        for (int attempt = 0; attempt < 8; ++attempt) {
            ULONG disp = 0;
            LONG status = g_hg_ldr_lock(LEVI_LDR_LOCK_LOADER_LOCK_FLAG_TRY_ONLY, &disp, &ldr_cookie);
            if (status == 0 && disp == LEVI_LDR_LOCK_LOADER_LOCK_DISPOSITION_LOCKED) {
                ldr_locked = 1;
                break;
            }
            SwitchToThread();
        }
    }

    HANDLE heaps[LEVI_HEAP_GUARD_MAX_HEAPS];
    BOOLEAN locked[LEVI_HEAP_GUARD_MAX_HEAPS];
    DWORD count = 0;
    HANDLE default_heap = GetProcessHeap();
    if (g_hg_lock_heap && g_hg_unlock_heap) {
        DWORD n = GetProcessHeaps(LEVI_HEAP_GUARD_MAX_HEAPS, heaps);
        if (n > LEVI_HEAP_GUARD_MAX_HEAPS) n = LEVI_HEAP_GUARD_MAX_HEAPS;
        int has_default = 0;
        for (DWORD i = 0; i < n; ++i) {
            if (!heaps[i]) continue;
            if (heaps[i] == default_heap) has_default = 1;
            heaps[count++] = heaps[i];
        }
        if (default_heap && !has_default && count < LEVI_HEAP_GUARD_MAX_HEAPS) {
            heaps[count++] = default_heap;
        }
        for (DWORD i = 0; i < count; ++i) {
            locked[i] = g_hg_lock_heap(heaps[i]);
        }
    }

    DWORD result = orig(thread);
    DWORD error = GetLastError();

    for (DWORD i = count; i > 0; --i) {
        if (locked[i - 1]) g_hg_unlock_heap(heaps[i - 1]);
    }
    if (ldr_locked) {
        (void)g_hg_ldr_unlock(0, ldr_cookie);
    }

    SetLastError(error);
    return result;
}

static int heap_guard_patch_module(HMODULE mod) {
    if (!mod || mod == g_hg_self_module) return 0;
    const LeviIatHook hook = {
        "SuspendThread",
        (PVOID)&suspend_without_heap_owner,
        (PVOID volatile *)&g_hg_orig_suspend
    };
    int patched = levi_patch_iat(mod, &hook, 1, 1, NULL);
    if (patched > 0) {
        InterlockedExchangeAdd(&g_hg_patched_count, patched);
    }
    return patched;
}

static void heap_guard_patch_loaded_modules(void) {
    HMODULE preloader = GetModuleHandleW(L"PreLoader.dll");
    if (preloader) (void)heap_guard_patch_module(preloader);
    HMODULE lam = GetModuleHandleW(L"LeviLamina.dll");
    if (lam) (void)heap_guard_patch_module(lam);

    if (g_hg_game_dir_len == 0) return;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W me;
    me.dwSize = sizeof me;
    if (Module32FirstW(snap, &me)) {
        do {
            if (!me.hModule || me.hModule == g_hg_self_module) continue;
            if (!levi_heap_guard_is_target_module(me.szExePath, me.szModule,
                                                  g_hg_game_dir, g_hg_game_dir_len)) {
                continue;
            }
            (void)heap_guard_patch_module(me.hModule);
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
}

static VOID CALLBACK heap_guard_dll_notification(ULONG reason,
                                                 const LeviLdrDllNotificationData *data,
                                                 PVOID context) {
    (void)context;
    if (reason != LEVI_LDR_DLL_NOTIFICATION_REASON_LOADED || !data || !data->Loaded.DllBase) return;
    wchar_t full_buf[MAX_PATH];
    wchar_t base_buf[MAX_PATH];
    levi_copy_unicode_string(data->Loaded.FullDllName, full_buf, MAX_PATH);
    levi_copy_unicode_string(data->Loaded.BaseDllName, base_buf, MAX_PATH);
    if (!levi_heap_guard_is_target_module(full_buf, base_buf, g_hg_game_dir, g_hg_game_dir_len)) {
        return;
    }
    (void)heap_guard_patch_module((HMODULE)data->Loaded.DllBase);
}

int start_heap_guard(HMODULE self_module) {
    if (InterlockedCompareExchange(&g_hg_started, 1, 0) != 0) return 1;
    /* Strictly Wine-only: completely inert on native Windows. */
    if (!levi_is_wine()) return 0;

    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) return 0;

    g_hg_lock_heap = (LeviLockHeapFn)(void *)GetProcAddress(ntdll, "RtlLockHeap");
    g_hg_unlock_heap = (LeviLockHeapFn)(void *)GetProcAddress(ntdll, "RtlUnlockHeap");
    g_hg_ldr_lock = (LeviLdrLockLoaderLockFn)(void *)GetProcAddress(ntdll, "LdrLockLoaderLock");
    g_hg_ldr_unlock = (LeviLdrUnlockLoaderLockFn)(void *)GetProcAddress(ntdll, "LdrUnlockLoaderLock");
    if (!g_hg_lock_heap || !g_hg_unlock_heap) return 0;

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (k32) {
        PVOID real_suspend = (PVOID)(void *)GetProcAddress(k32, "SuspendThread");
        if (real_suspend) {
            (void)InterlockedCompareExchangePointer((PVOID volatile *)&g_hg_orig_suspend, real_suspend, NULL);
        }
    }

    g_hg_self_module = self_module;
    g_hg_game_dir_len = levi_get_game_dir(g_hg_game_dir, MAX_PATH);

    heap_guard_patch_loaded_modules();
    (void)levi_register_dll_notification(heap_guard_dll_notification, NULL, &g_hg_ldr_cookie);

    levi_logf("[LeviWineBridge] Wine SuspendThread heap/loader guard ready (patched=%ld)\n",
              (long)InterlockedCompareExchange(&g_hg_patched_count, 0, 0));
    return 1;
}

void install_heap_guard(void) {
    heap_guard_patch_loaded_modules();
}

#endif /* defined(_WIN32) && !defined(LEVI_UNIT_TEST) */
