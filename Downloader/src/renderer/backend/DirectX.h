#pragma once

struct IDirect3DDevice9;

namespace backend {
void InitDX9Hooks();
void InitDX9ResetHooks(IDirect3DDevice9 *device);
}