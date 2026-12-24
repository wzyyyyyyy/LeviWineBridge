/* SPDX-License-Identifier: GPL-3.0-only
 *
 * GPTK 4 (D3DMetal) Ray Tracing (DXR) heap storage-mode fix for Wine.
 */
#ifndef LEVI_WINE_BRIDGE_GRAPHICS_GPTK4_RTX_FIX_H
#define LEVI_WINE_BRIDGE_GRAPHICS_GPTK4_RTX_FIX_H

#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#define LEVI_D3D12_HEAP_TYPE_DEFAULT                                 1u
#define LEVI_D3D12_HEAP_TYPE_UPLOAD                                  2u
#define LEVI_D3D12_HEAP_TYPE_READBACK                                3u
#define LEVI_D3D12_HEAP_TYPE_CUSTOM                                  4u
#define LEVI_D3D12_CPU_PAGE_PROPERTY_UNKNOWN                         0u
#define LEVI_D3D12_CPU_PAGE_PROPERTY_NOT_AVAILABLE                   1u
#define LEVI_D3D12_MEMORY_POOL_UNKNOWN                               0u
#define LEVI_D3D12_HEAP_FLAG_NONE                                    0u
#define LEVI_D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE  0x400000u

typedef struct LeviD3D12HeapProperties {
    uint32_t Type;
    uint32_t CPUPageProperty;
    uint32_t MemoryPoolPreference;
    uint32_t CreationNodeMask;
    uint32_t VisibleNodeMask;
} LeviD3D12HeapProperties;

typedef struct LeviD3D12HeapDesc {
    uint64_t SizeInBytes;
    LeviD3D12HeapProperties Properties;
    uint64_t Alignment;
    uint32_t Flags;
    uint32_t _pad;
} LeviD3D12HeapDesc;

/* Pure helpers (unit-testable on host) */
int levi_rtx_should_activate(const char *override_env,
                             const char *dxr_env,
                             const char *runtime_dir);
int levi_rtx_is_d3d12_dll(const wchar_t *name);
int levi_rtx_normalize_heap_props(const LeviD3D12HeapProperties *in,
                                  LeviD3D12HeapProperties *out);
int levi_rtx_normalize_heap_desc(const LeviD3D12HeapDesc *in,
                                 LeviD3D12HeapDesc *out);
int levi_rtx_needs_placed_as_fallback(uint32_t initial_state,
                                      const LeviD3D12HeapDesc *heap_desc);
int levi_find_d3d12_create_device_slot(const uint8_t *code, size_t max_len,
                                       int32_t *out_disp, size_t *out_next_offset);

#if defined(_WIN32) && !defined(LEVI_UNIT_TEST)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

int start_gptk4_rtx_fix(HMODULE self_module);
#endif

#endif /* LEVI_WINE_BRIDGE_GRAPHICS_GPTK4_RTX_FIX_H */
