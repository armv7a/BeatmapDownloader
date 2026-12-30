#include "pch.h"
#include "DirectX.h"
#include "renderer/renderer.h"

#include <wrl/client.h>

#pragma comment(lib, "d3d9.lib")

namespace backend {
namespace {
using Microsoft::WRL::ComPtr;

HRESULT WINAPI Reset(IDirect3DDevice9 *device, D3DPRESENT_PARAMETERS *params) {
    renderer::OnResetDX9(device);
    return HookManager::CallOriginal(Reset, device, params);
}

HRESULT WINAPI ResetEx(IDirect3DDevice9Ex *device, D3DPRESENT_PARAMETERS *params, D3DDISPLAYMODEEX *mode) {
    renderer::OnResetDX9(device);
    return HookManager::CallOriginal(ResetEx, device, params, mode);
}

// ANGLE presents the game through an additional swap chain.
HRESULT WINAPI Present(IDirect3DSwapChain9 *chain, const RECT *src, const RECT *dst, HWND window, const RGNDATA *dirty, DWORD flags) {
    D3DPRESENT_PARAMETERS params{};
    ComPtr<IDirect3DDevice9> device;
    if (SUCCEEDED(chain->GetPresentParameters(&params)) && SUCCEEDED(chain->GetDevice(&device)))
        renderer::OnRenderDX9(window ? window : params.hDeviceWindow, device.Get());

    return HookManager::CallOriginal(Present, chain, src, dst, window, dirty, flags);
}

bool InstallPresentHook(HWND window) {
    ComPtr<IDirect3D9Ex> d3d;
    if (FAILED(Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d)))
        return false;

    D3DPRESENT_PARAMETERS params{};
    params.Windowed = TRUE;
    params.SwapEffect = D3DSWAPEFFECT_DISCARD;
    params.hDeviceWindow = window;

    ComPtr<IDirect3DDevice9Ex> device;
    if (FAILED(d3d->CreateDeviceEx(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_SOFTWARE_VERTEXPROCESSING,
                                   &params, nullptr, &device)))
        return false;

    ComPtr<IDirect3DSwapChain9> chain;
    if (FAILED(device->GetSwapChain(0, &chain)))
        return false;

    auto **chainTable = *reinterpret_cast<void ***>(chain.Get());
    HookManager::InstallHook(reinterpret_cast<decltype(&Present)>(chainTable[3]), Present);
    return true;
}
}

// Reset can have a different implementation on the temporary device.
void InitDX9ResetHooks(IDirect3DDevice9 *device) {
    auto **table = *reinterpret_cast<void ***>(device);
    HookManager::InstallHook(reinterpret_cast<decltype(&Reset)>(table[16]), Reset);

    ComPtr<IDirect3DDevice9Ex> deviceEx;
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&deviceEx)))) {
        auto **exTable = *reinterpret_cast<void ***>(deviceEx.Get());
        HookManager::InstallHook(reinterpret_cast<decltype(&ResetEx)>(exTable[132]), ResetEx);
    }
}

void InitDX9Hooks() {
    HWND window = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    if (!window || !InstallPresentHook(window))
        LOGE("Failed to initialize Direct3D 9 hooks.");
    if (window)
        DestroyWindow(window);
}
}
