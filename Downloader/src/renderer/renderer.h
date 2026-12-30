#pragma once

#include <imgui.h>
#include <d3d9.h>

namespace renderer {
inline HHOOK g_msgHook = nullptr;

enum class GraphicsApiType {
    D3D9,
    D3D10,
    D3D11,
    D3D12,
    OpenGL2,
    OpenGL3,
    Vulkan
};

inline static WNDPROC OriginalWndProcHandler = nullptr;

void Init(GraphicsApiType version = GraphicsApiType::OpenGL3);

void SetCurrentFont(uint8_t *byte, size_t size, float pixelSize, ImFontConfig *cfg, const ImWchar *glyphRanges);

void OnRenderDX9(HWND window, IDirect3DDevice9 *device);
void OnResetDX9(IDirect3DDevice9 *device);

void OnRenderGL(HDC hdc);
}
