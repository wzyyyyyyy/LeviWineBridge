/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef LEVI_WINE_BRIDGE_COMMON_WIN_UTILS_H
#define LEVI_WINE_BRIDGE_COMMON_WIN_UTILS_H

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stddef.h>
#include <wchar.h>

#define LEVI_LDR_DLL_NOTIFICATION_REASON_LOADED 1u

typedef struct LeviUnicodeString {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR Buffer;
} LeviUnicodeString;

typedef struct LeviLdrDllLoadedData {
    ULONG Flags;
    const LeviUnicodeString *FullDllName;
    const LeviUnicodeString *BaseDllName;
    PVOID DllBase;
    ULONG SizeOfImage;
} LeviLdrDllLoadedData;

typedef union LeviLdrDllNotificationData {
    LeviLdrDllLoadedData Loaded;
    LeviLdrDllLoadedData Unloaded;
} LeviLdrDllNotificationData;

typedef VOID (CALLBACK *LeviLdrDllNotificationFn)(
    ULONG reason,
    const LeviLdrDllNotificationData *data,
    PVOID context);

int levi_is_wine(void);
int levi_pin_self(const void *addr);
void levi_log(const char *msg);
void levi_logf(const char *fmt, ...);
size_t levi_get_game_dir(WCHAR *out, size_t cap);
void levi_copy_unicode_string(const LeviUnicodeString *us, wchar_t *out, size_t cap);
int levi_register_dll_notification(LeviLdrDllNotificationFn fn, PVOID context, PVOID *cookie);

/* Sends an authenticated JSON POST over 127.0.0.1 loopback via WinHTTP.
 * Returns 1 if the host responds with HTTP 200 (and response fits resp_cap if provided). */
int levi_http_post_loopback(unsigned short port,
                            const char *request_path,
                            const char *bearer_token,
                            const char *body,
                            char *resp_buf,
                            size_t resp_cap,
                            DWORD connect_timeout_ms,
                            DWORD recv_timeout_ms);

#endif /* defined(_WIN32) && !defined(LEVI_UNIT_TEST) */
#endif /* LEVI_WINE_BRIDGE_COMMON_WIN_UTILS_H */
