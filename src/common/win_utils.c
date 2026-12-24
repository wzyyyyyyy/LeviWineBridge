/* SPDX-License-Identifier: GPL-3.0-only */
#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)

#include "common/win_utils.h"

#include <winhttp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef LONG (NTAPI *LeviLdrRegisterDllNotificationFn)(
    ULONG flags,
    LeviLdrDllNotificationFn fn,
    PVOID context,
    PVOID *cookie);

int levi_is_wine(void) {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version") != NULL;
}

int levi_pin_self(const void *addr) {
    HMODULE pinned = NULL;
    return GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        (LPCWSTR)addr, &pinned) != 0;
}

void levi_log(const char *msg) {
    if (!msg) return;
    OutputDebugStringA(msg);
    fputs(msg, stderr);
    fflush(stderr);
}

void levi_logf(const char *fmt, ...) {
    char buf[256];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    if (n > 0) levi_log(buf);
}

size_t levi_get_game_dir(WCHAR *out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = L'\0';
    HMODULE exe = GetModuleHandleW(NULL);
    DWORD len = exe ? GetModuleFileNameW(exe, out, (DWORD)cap) : 0;
    if (len == 0 || len >= cap) {
        out[0] = L'\0';
        return 0;
    }
    WCHAR *slash = wcsrchr(out, L'\\');
    if (!slash) {
        out[0] = L'\0';
        return 0;
    }
    slash[1] = L'\0';
    return (size_t)(slash + 1 - out);
}

void levi_copy_unicode_string(const LeviUnicodeString *us, wchar_t *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = L'\0';
    if (!us || !us->Buffer || us->Length == 0) return;
    size_t chars = us->Length / sizeof(wchar_t);
    if (chars >= cap) chars = cap - 1;
    memcpy(out, us->Buffer, chars * sizeof(wchar_t));
    out[chars] = L'\0';
}

int levi_register_dll_notification(LeviLdrDllNotificationFn fn, PVOID context, PVOID *cookie) {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll || !fn || !cookie) return 0;
    LeviLdrRegisterDllNotificationFn reg_fn =
        (LeviLdrRegisterDllNotificationFn)(void *)GetProcAddress(ntdll, "LdrRegisterDllNotification");
    if (!reg_fn) return 0;
    return reg_fn(0, fn, context, cookie) == 0;
}

int levi_http_post_loopback(unsigned short port,
                            const char *request_path,
                            const char *bearer_token,
                            const char *body,
                            char *resp_buf,
                            size_t resp_cap,
                            DWORD connect_timeout_ms,
                            DWORD recv_timeout_ms) {
    if (port == 0 || !request_path || !bearer_token || !body) return 0;

    WCHAR wpath[256], wtoken[128], headers[256];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, request_path, -1,
                             wpath, (int)(sizeof wpath / sizeof wpath[0]))) {
        return 0;
    }
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bearer_token, -1,
                             wtoken, (int)(sizeof wtoken / sizeof wtoken[0]))) {
        return 0;
    }
    _snwprintf(headers, sizeof headers / sizeof headers[0],
               L"Authorization: Bearer %ls\r\nContent-Type: application/json\r\n", wtoken);
    headers[(sizeof headers / sizeof headers[0]) - 1] = 0;

    HINTERNET session = WinHttpOpen(L"LeviWineBridge", WINHTTP_ACCESS_TYPE_NO_PROXY, NULL, NULL, 0);
    if (!session) return 0;
    WinHttpSetTimeouts(session, (int)connect_timeout_ms, (int)connect_timeout_ms,
                       (int)(connect_timeout_ms * 2), (int)recv_timeout_ms);
    HINTERNET conn = WinHttpConnect(session, L"127.0.0.1", (INTERNET_PORT)port, 0);
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"POST", wpath, NULL, NULL, NULL, 0) : NULL;

    int ok = 0;
    DWORD body_len = (DWORD)strlen(body);
    if (req &&
        WinHttpSendRequest(req, headers, (DWORD)wcslen(headers), (LPVOID)body, body_len, body_len, 0) &&
        WinHttpReceiveResponse(req, NULL)) {
        DWORD status = 0, sz = sizeof status;
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                NULL, &status, &sz, NULL) &&
            status == 200) {
            ok = 1;
            if (resp_buf && resp_cap > 0) {
                size_t total = 0;
                resp_buf[0] = 0;
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
                    if (total + avail >= resp_cap) {
                        ok = 0;
                        break;
                    }
                    DWORD got = 0;
                    if (!WinHttpReadData(req, resp_buf + total, avail, &got) || got == 0) break;
                    total += got;
                    resp_buf[total] = 0;
                }
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);
    return ok;
}

#endif /* defined(_WIN32) && !defined(LEVI_UNIT_TEST) */
