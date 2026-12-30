#include "pch.h"
#include "renderer.h"

#include <imgui.h>
#include <backends/imgui_impl_win32.h>
#include <backends/imgui_impl_dx9.h>
#include <backends/imgui_impl_opengl3.h>

#include "backend/DirectX.h"
#include "backend/OpenGL.h"
#include "ui/MainUi.h"
#include <set>
#include <imgui_internal.h>
#include "../ui/BlockingInput.hpp"
#include "misc/Hotkey.hpp"
#include "ui/BeatmapIdSearchUi.h"
#include "ui/SearchResultUi.h"
#include "utils/gui_utils.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace renderer {
static IDirect3DDevice9 *s_dx9Device;

void Update() {
    ImGuiIO &io = ImGui::GetIO();
    io.MouseDrawCursor = ui::InputBlock::IsBlocked();
    ui::main::Update();
    ui::search::result::Update();
    ui::search::beatmapid::Update();
    GuiHelper::RenderToast();
}

ImFont *_currentFont = nullptr;

// taken from https://github.com/veritas501/Osu-Ingame-Downloader/blob/master/OsuIngameDownloader/game_hook.cpp#L166
LRESULT CALLBACK GetMsgProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(g_msgHook, nCode, wParam, lParam);
    }
    MSG *msg = (MSG *)lParam;

    if (wParam == PM_REMOVE) {
        switch (msg->message) {
        case WM_KEYDOWN: {
            misc::Hotkey::AddKeyDown(msg->wParam);
            // switch (msg->wParam) {
            // case VK_HOME:
            //     ui::main::ToggleShow();
            //     break;
            // case VK_END:
            //     ui::search::beatmapid::ToggleShow();
            //     break;
            // }
            break;
        }
        case WM_KEYUP: {
            misc::Hotkey::RemoveKeyDown(msg->wParam);
            break;
        }
        }

        if (ui::InputBlock::IsBlocked())
            ImGui_ImplWin32_WndProcHandler(msg->hwnd, msg->message, msg->wParam, msg->lParam);
    }

    if (ui::InputBlock::IsBlocked()) {
        if (msg->message == WM_CHAR) {
            msg->message = WM_NULL;
            return 1;
        }
        if ((WM_MOUSEFIRST <= msg->message && msg->message <= WM_MOUSELAST) || (msg->message == WM_NCHITTEST) || (msg->message ==
            WM_SETCURSOR)) {
            msg->message = WM_NULL;
            return 1;
        }
    }
    return CallNextHookEx(g_msgHook, nCode, wParam, lParam);
}

LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_ACTIVATE:
        if (wParam == WA_INACTIVE)
            misc::Hotkey::ClearPressedKey();
        break;
    }

    return CallWindowProc(OriginalWndProcHandler, hwnd, msg, wParam, lParam);
}

static void InitInput(HWND window) {
    const DWORD tid = GetWindowThreadProcessId(window, nullptr);
    g_msgHook = SetWindowsHookEx(WH_GETMESSAGE, GetMsgProc, nullptr, tid);
    if (!g_msgHook)
        LOGE("Cannot set message hook!");
    OriginalWndProcHandler = (WNDPROC)SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR)WndProc);
}

static void RenderFrame() {
    ImGui_ImplWin32_NewFrame();
    if (_currentFont != nullptr)
        ImGui::GetIO().FontDefault = _currentFont;

    ImGui::NewFrame();
    __try {
        Update();
    } __except (1) {
        LOGW("Exception on update");
    }
    ImGui::Render();
}

void OnRenderGL(HDC hdc) {
    if (!ImGui::GetCurrentContext())
        return;

    if (!ImGui::GetIO().BackendRendererUserData) {
        HWND window = WindowFromDC(hdc);
        if (!window || !ImGui_ImplOpenGL3_Init())
            return;
        ImGui_ImplWin32_InitForOpenGL(window);
        InitInput(window);
    }

    ImGui_ImplOpenGL3_NewFrame();
    RenderFrame();
    if (ImGui::GetDrawData()->TotalVtxCount > 0)
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void OnResetDX9(IDirect3DDevice9 *device) {
    if (device == s_dx9Device)
        ImGui_ImplDX9_InvalidateDeviceObjects();
}

void OnRenderDX9(HWND window, IDirect3DDevice9 *device) {
    if (!window || !ImGui::GetCurrentContext())
        return;

    if (!ImGui::GetIO().BackendPlatformUserData) {
        if (!ImGui_ImplWin32_Init(window))
            return;
        backend::InitDX9ResetHooks(device);
        InitInput(window);
    }

    if (s_dx9Device != device) {
        if (s_dx9Device)
            ImGui_ImplDX9_Shutdown();
        ImGui_ImplDX9_Init(device);
        s_dx9Device = device;
    }

    ImGui_ImplDX9_NewFrame();
    RenderFrame();
    if (ImGui::GetDrawData()->TotalVtxCount > 0 && SUCCEEDED(device->BeginScene())) {
        ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
        device->EndScene();
    }
}

void Init(GraphicsApiType version) {
    switch (version) {
    case GraphicsApiType::D3D9:
        backend::InitDX9Hooks();
        break;
    case GraphicsApiType::OpenGL3:
        backend::InitGLHooks();
        break;
    default:
        LOGE("Unsupported api version!");
        return;
    }
}

void SetCurrentFont(uint8_t *byte, size_t size, float pixelSize, ImFontConfig *cfg, const ImWchar *glyphRanges) {
    if (byte == nullptr || size == 0) {
        LOGE("Font file doesn't exists!");
        return;
    }

    LOGD("Begin change font");
    ImGuiIO &io = ImGui::GetIO();
    _currentFont = io.Fonts->AddFontFromMemoryTTF(byte, size, pixelSize, cfg, glyphRanges);
    LOGD("Finished change font");
}
}
