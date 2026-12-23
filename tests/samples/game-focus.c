/*
 * game-focus.exe LOGFILE: a full-screen Direct3D 11 window, as a game has.
 * Every key and focus change goes to LOGFILE, and a key changes the colour.
 *   F2   opens a file window over it, and logs "dialog closed" after it
 *   F3   the window is disabled now and enabled again 8 seconds later:
 *        go to another program meanwhile, it must keep the keyboard
 *   F4   leaves and enters full screen
 *   Esc  ends it while a second thread still runs
 */
#define COBJMACROS
#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <stdio.h>

static FILE *out;
static IDXGISwapChain *swap;
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static ID3D11RenderTargetView *rtv;
static int colour;

static void note(const char *what, int value)
{
    fprintf(out, "%8lu %s %d\n", GetTickCount(), what, value);
    fflush(out);
}

static void make_target(void)
{
    ID3D11Texture2D *back;

    if (rtv) ID3D11RenderTargetView_Release(rtv);
    rtv = NULL;
    IDXGISwapChain_ResizeBuffers(swap, 0, 0, 0, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
    if (FAILED(IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back))) return;
    ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, NULL, &rtv);
    ID3D11Texture2D_Release(back);
}

static void file_window(HWND hwnd)
{
    char name[MAX_PATH] = "";
    OPENFILENAMEA ofn = {sizeof(ofn)};

    ofn.hwndOwner = hwnd;
    ofn.lpstrFile = name;
    ofn.nMaxFile = sizeof(name);
    ofn.lpstrFilter = "All\0*.*\0";
    note("dialog closed", GetOpenFileNameA(&ofn));
}

static void switch_mode(void)
{
    BOOL full = FALSE;

    IDXGISwapChain_GetFullscreenState(swap, &full, NULL);
    note("full screen asked", !full);
    if (FAILED(IDXGISwapChain_SetFullscreenState(swap, !full, NULL))) note("refused", 0);
}

static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_SETFOCUS: note("focus", 1); break;
    case WM_KILLFOCUS: note("focus", 0); break;
    case WM_ACTIVATEAPP: note("active", (int)wp); break;
    case WM_SIZE: if (swap && wp != SIZE_MINIMIZED) make_target(); break;
    case WM_KEYDOWN:
        note("key", (int)wp);
        colour = (colour + 1) % 4;
        if (wp == VK_F2) file_window(hwnd);
        if (wp == VK_F3) { SetTimer(hwnd, 1, 8000, NULL); EnableWindow(hwnd, FALSE); note("enabled", 0); }
        if (wp == VK_F4) switch_mode();
        if (wp == VK_ESCAPE) DestroyWindow(hwnd);
        return 0;
    case WM_TIMER: KillTimer(hwnd, 1); EnableWindow(hwnd, TRUE); note("enabled", 1); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static DWORD WINAPI worker(void *arg)
{
    (void)arg;
    for (;;) Sleep(5);
    return 0;
}

int main(int argc, char **argv)
{
    static const float colours[4][4] = {{.2f, .1f, .5f, 1}, {.1f, .5f, .2f, 1}, {.6f, .3f, .1f, 1}, {.1f, .3f, .6f, 1}};
    WNDCLASSA wc = {0};
    DXGI_SWAP_CHAIN_DESC sd = {{0}};
    MSG msg;
    HWND hwnd;
    HRESULT hr;

    if (argc < 2 || !(out = fopen(argv[1], "w"))) return 2;
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "game-focus";
    RegisterClassA(&wc);
    hwnd = CreateWindowA("game-focus", "Game test", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                         GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &sd,
                                       &swap, &dev, NULL, &ctx);
    if (FAILED(hr)) { note("no Direct3D", (int)hr); return 1; }
    make_target();
    switch_mode();
    CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
    for (;;)
    {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                IDXGISwapChain_SetFullscreenState(swap, FALSE, NULL);
                note("end", 0);
                return 0;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (rtv) ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, colours[colour]);
        IDXGISwapChain_Present(swap, 1, 0);
    }
}
