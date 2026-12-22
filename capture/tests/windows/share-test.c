/*
 * What a streaming program does with a captured window: read the windows of
 * the desktop, and hand Direct3D 11 textures from one process to another.
 *
 *   share-test windows             each window a capture list shows, and how
 *                                  much of a BitBlt and a PrintWindow of it
 *                                  is not black
 *   share-test textures            shares textures with a second process, in
 *                                  the ways Windows has, and checks the
 *                                  picture there: the first one, one drawn
 *                                  later, one drawn by a command list
 *   share-test resize              resizes a window's picture the way OBS
 *                                  does, colour space included, and checks
 *                                  that it can still be drawn on
 *
 * Exits 0 when everything asked for worked.
 *
 * Copyright 2026 Raye Linux
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#define COBJMACROS
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE 64
#define FIRST  0xff2040c0u   /* B8G8R8A8 */
#define SECOND 0xff10e030u
#define THIRD  0xffd09010u
#define FRAMES 3
#define WAIT_MS 5000

static const DWORD colors[FRAMES] = { FIRST, SECOND, THIRD };

static const struct { const char *name; UINT misc; BOOL uav; } ways[] =
{
    { "shared",      D3D11_RESOURCE_MISC_SHARED },
    { "keyed-mutex", D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX },
    { "nt-handle",   D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE },
    { "uav",         D3D11_RESOURCE_MISC_SHARED, TRUE },
};

/* --- windows --- */

static int visible_percent( const DWORD *bits, int count )
{
    int i, seen = 0;
    for (i = 0; i < count; i++) if (bits[i] & 0xffffff) seen++;
    return count ? (int)(seen * 100ll / count) : 0;
}

static int read_window( HWND hwnd, int width, int height, BOOL print )
{
    BITMAPINFO info = {{ sizeof(info.bmiHeader), width, -height, 1, 32, BI_RGB }};
    HDC dc = GetDC( hwnd ), mem = CreateCompatibleDC( dc );
    DWORD *bits;
    HBITMAP bitmap = CreateDIBSection( dc, &info, DIB_RGB_COLORS, (void **)&bits, NULL, 0 );
    HGDIOBJ old = SelectObject( mem, bitmap );
    int ret, tries;

    /* a stream's first image takes a moment */
    for (tries = 0; tries < 3; tries++)
    {
        if (print) PrintWindow( hwnd, mem, 2 /* PW_RENDERFULLCONTENT */ );
        else BitBlt( mem, 0, 0, width, height, dc, 0, 0, SRCCOPY );
        GdiFlush();
        if ((ret = visible_percent( bits, width * height ))) break;
        Sleep( 100 );
    }
    SelectObject( mem, old );
    DeleteObject( bitmap );
    DeleteDC( mem );
    ReleaseDC( hwnd, dc );
    return ret;
}

static BOOL CALLBACK print_window( HWND hwnd, LPARAM param )
{
    int *failed = (int *)param, blt, print;
    WCHAR title[128], class_name[64];
    char utf8[400];
    RECT rect;

    if (!IsWindowVisible( hwnd ) || !GetWindowTextW( hwnd, title, 128 )) return TRUE;
    GetClientRect( hwnd, &rect );
    if (rect.right <= 0 || rect.bottom <= 0) return TRUE;
    GetClassNameW( hwnd, class_name, 64 );
    WideCharToMultiByte( CP_UTF8, 0, title, -1, utf8, sizeof(utf8), NULL, NULL );
    blt = read_window( hwnd, rect.right, rect.bottom, FALSE );
    print = read_window( hwnd, rect.right, rect.bottom, TRUE );
    if (!blt || !print) ++*failed;
    printf( "%-24ls %5ldx%-5ld BitBlt %3d%%  PrintWindow %3d%%  icon %s  %s\n", class_name, rect.right, rect.bottom,
            blt, print, SendMessageW( hwnd, WM_GETICON, ICON_BIG, 0 ) || GetClassLongPtrW( hwnd, GCLP_HICON ) ? "yes" : "no ",
            utf8 );
    return TRUE;
}

/* --- textures --- */

static ID3D11Device *create_device( ID3D11DeviceContext **context )
{
    D3D_FEATURE_LEVEL level;
    ID3D11Device *device = NULL;
    HRESULT hr = D3D11CreateDevice( NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, NULL, 0,
                                    D3D11_SDK_VERSION, &device, &level, context );
    if (FAILED(hr)) printf( "no Direct3D 11 device: %#lx\n", hr );
    return device;
}

static HRESULT lock( ID3D11Texture2D *texture, UINT64 key )
{
    IDXGIKeyedMutex *mutex;
    HRESULT hr;

    if (FAILED(ID3D11Texture2D_QueryInterface( texture, &IID_IDXGIKeyedMutex, (void **)&mutex ))) return S_FALSE;
    hr = IDXGIKeyedMutex_AcquireSync( mutex, key, WAIT_MS );
    IDXGIKeyedMutex_Release( mutex );
    return hr == S_OK ? S_OK : FAILED(hr) ? hr : HRESULT_FROM_WIN32( hr );
}

static void unlock( ID3D11Texture2D *texture, UINT64 key )
{
    IDXGIKeyedMutex *mutex;

    if (FAILED(ID3D11Texture2D_QueryInterface( texture, &IID_IDXGIKeyedMutex, (void **)&mutex ))) return;
    IDXGIKeyedMutex_ReleaseSync( mutex, key );
    IDXGIKeyedMutex_Release( mutex );
}

static HRESULT clear( ID3D11Device *device, ID3D11DeviceContext *context, ID3D11Texture2D *texture, DWORD color, BOOL uav )
{
    float rgba[4] = { ((color >> 16) & 0xff) / 255.0f, ((color >> 8) & 0xff) / 255.0f, (color & 0xff) / 255.0f, 1.0f };
    ID3D11UnorderedAccessView *access;
    ID3D11RenderTargetView *view;
    HRESULT hr;

    if (uav)
    {
        if (FAILED(hr = ID3D11Device_CreateUnorderedAccessView( device, (ID3D11Resource *)texture, NULL, &access ))) return hr;
        ID3D11DeviceContext_ClearUnorderedAccessViewFloat( context, access, rgba );
        ID3D11UnorderedAccessView_Release( access );
        return S_OK;
    }
    if (FAILED(hr = ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)texture, NULL, &view ))) return hr;
    ID3D11DeviceContext_ClearRenderTargetView( context, view, rgba );
    ID3D11RenderTargetView_Release( view );
    return S_OK;
}

static HRESULT fill( ID3D11Device *device, ID3D11DeviceContext *context, ID3D11Texture2D *texture, int frame, BOOL uav )
{
    ID3D11DeviceContext *deferred;
    ID3D11CommandList *list;
    HRESULT hr;

    if (frame != FRAMES - 1) hr = clear( device, context, texture, colors[frame], uav );
    else if (SUCCEEDED(hr = ID3D11Device_CreateDeferredContext( device, 0, &deferred )))
    {
        hr = clear( device, deferred, texture, colors[frame], uav );
        if (SUCCEEDED(hr) && SUCCEEDED(hr = ID3D11DeviceContext_FinishCommandList( deferred, FALSE, &list )))
        {
            /* nothing has changed yet: this must not count as the frame */
            ID3D11DeviceContext_Flush( context );
            ID3D11DeviceContext_ExecuteCommandList( context, list, FALSE );
            ID3D11CommandList_Release( list );
        }
        ID3D11DeviceContext_Release( deferred );
    }
    ID3D11DeviceContext_Flush( context );
    return hr;
}

static HRESULT read_pixel( ID3D11Device *device, ID3D11DeviceContext *context, ID3D11Texture2D *texture, DWORD *color )
{
    D3D11_TEXTURE2D_DESC desc;
    D3D11_MAPPED_SUBRESOURCE map;
    ID3D11Texture2D *staging;
    HRESULT hr;

    ID3D11Texture2D_GetDesc( texture, &desc );
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(hr = ID3D11Device_CreateTexture2D( device, &desc, NULL, &staging ))) return hr;
    ID3D11DeviceContext_CopyResource( context, (ID3D11Resource *)staging, (ID3D11Resource *)texture );
    if (SUCCEEDED(hr = ID3D11DeviceContext_Map( context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map )))
    {
        *color = ((DWORD *)((BYTE *)map.pData + (SIZE / 2) * map.RowPitch))[SIZE / 2];
        ID3D11DeviceContext_Unmap( context, (ID3D11Resource *)staging, 0 );
    }
    ID3D11Texture2D_Release( staging );
    return hr;
}

static BOOL same_color( DWORD a, DWORD b )
{
    int i;
    for (i = 0; i < 24; i += 8) if (abs( (int)((a >> i) & 0xff) - (int)((b >> i) & 0xff) ) > 2) return FALSE;
    return TRUE;
}

/* the second process: opens the texture, checks a frame, asks for the next */
static int reader( unsigned int way, HANDLE handle, HANDLE next, HANDLE ready )
{
    ID3D11DeviceContext *context;
    ID3D11Device *device = create_device( &context );
    ID3D11Texture2D *texture = NULL;
    HRESULT hr;
    int i;

    if (!device) return 1;
    if (ways[way].misc & D3D11_RESOURCE_MISC_SHARED_NTHANDLE)
    {
        ID3D11Device1 *device1;
        if (SUCCEEDED(hr = ID3D11Device_QueryInterface( device, &IID_ID3D11Device1, (void **)&device1 )))
            hr = ID3D11Device1_OpenSharedResource1( device1, handle, &IID_ID3D11Texture2D, (void **)&texture );
    }
    else hr = ID3D11Device_OpenSharedResource( device, handle, &IID_ID3D11Texture2D, (void **)&texture );
    if (FAILED(hr))
    {
        printf( "%-12s open in the other process: %#lx\n", ways[way].name, hr );
        return 1;
    }
    for (i = 0; i < FRAMES; i++)
    {
        DWORD color = 0;

        if (FAILED(hr = lock( texture, 1 ))) { printf( "%-12s frame %d: AcquireSync %#lx\n", ways[way].name, i, hr ); return 1; }
        hr = read_pixel( device, context, texture, &color );
        unlock( texture, 0 );
        if (ways[way].uav) color = (color & 0xff00ff00) | (color >> 16 & 0xff) | (color & 0xff) << 16;  /* R8G8B8A8 */
        if (FAILED(hr) || !same_color( color, colors[i] ))
        {
            printf( "%-12s frame %d: hr %#lx, %08lx instead of %08lx\n", ways[way].name, i, hr, color, colors[i] );
            return 1;
        }
        SetEvent( next );
        if (i < FRAMES - 1 && WaitForSingleObject( ready, WAIT_MS )) { printf( "%-12s no frame %d\n", ways[way].name, i + 1 ); return 1; }
    }
    printf( "%-12s ok\n", ways[way].name );
    return 0;
}

static int writer( ID3D11Device *device, ID3D11DeviceContext *context, unsigned int way )
{
    D3D11_TEXTURE2D_DESC desc = { SIZE, SIZE, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT,
                                  D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, ways[way].misc };
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE next = CreateEventW( &sa, FALSE, FALSE, NULL ), ready = CreateEventW( &sa, FALSE, FALSE, NULL ), handle = NULL;
    STARTUPINFOA si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    char path[MAX_PATH], cmd[MAX_PATH + 100];
    IDXGIResource1 *resource;
    ID3D11Texture2D *texture;
    DWORD code = 1;
    static DWORD first[SIZE * SIZE];
    D3D11_SUBRESOURCE_DATA data = { first, SIZE * sizeof(DWORD) };
    IDXGIKeyedMutex *mutex;
    BOOL from_data = ways[way].misc == D3D11_RESOURCE_MISC_SHARED && !ways[way].uav;
    HRESULT hr;
    int i;

    for (i = 0; i < SIZE * SIZE; i++) first[i] = FIRST;
    if (ways[way].uav)
    {
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
    }
    if (FAILED(hr = ID3D11Device_CreateTexture2D( device, &desc, from_data ? &data : NULL, &texture )))
    {
        printf( "%-12s create: %#lx\n", ways[way].name, hr );
        return 1;
    }
    if (SUCCEEDED(ID3D11Texture2D_QueryInterface( texture, &IID_IDXGIKeyedMutex, (void **)&mutex )))
    {
        hr = IDXGIKeyedMutex_ReleaseSync( mutex, 1 );
        IDXGIKeyedMutex_Release( mutex );
        if (SUCCEEDED(hr)) { printf( "%-12s ReleaseSync worked without AcquireSync\n", ways[way].name ); return 1; }
    }
    lock( texture, 0 );
    hr = from_data ? S_OK : fill( device, context, texture, 0, ways[way].uav );
    unlock( texture, 1 );
    if (SUCCEEDED(hr)) hr = ID3D11Texture2D_QueryInterface( texture, &IID_IDXGIResource1, (void **)&resource );
    if (SUCCEEDED(hr))
    {
        hr = ways[way].misc & D3D11_RESOURCE_MISC_SHARED_NTHANDLE
             ? IDXGIResource1_CreateSharedHandle( resource, &sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &handle )
             : IDXGIResource1_GetSharedHandle( resource, &handle );
    }
    if (FAILED(hr) || !handle)
    {
        printf( "%-12s share: %#lx\n", ways[way].name, hr );
        return 1;
    }

    GetModuleFileNameA( NULL, path, MAX_PATH );
    sprintf( cmd, "\"%s\" reader %u %llu %llu %llu", path, way, (UINT64)(ULONG_PTR)handle,
             (UINT64)(ULONG_PTR)next, (UINT64)(ULONG_PTR)ready );
    fflush( stdout );
    if (!CreateProcessA( path, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi )) return 1;
    for (i = 1; i < FRAMES && !WaitForSingleObject( next, WAIT_MS * 3 ) && SUCCEEDED(lock( texture, 0 )); i++)
    {
        fill( device, context, texture, i, ways[way].uav );
        unlock( texture, 1 );
        SetEvent( ready );
    }
    if (WaitForSingleObject( pi.hProcess, WAIT_MS * 3 )) TerminateProcess( pi.hProcess, 1 );
    GetExitCodeProcess( pi.hProcess, &code );
    return code != 0;
}

/* --- resize --- */

static int resize_picture( ID3D11Device *device, ID3D11DeviceContext *context, const char *name, DXGI_SWAP_EFFECT effect )
{
    static const float color[4] = { 0x20 / 255.0f, 0x40 / 255.0f, 0xc0 / 255.0f, 1.0f };
    DXGI_SWAP_CHAIN_DESC1 desc = { SIZE, SIZE, DXGI_FORMAT_B8G8R8A8_UNORM, FALSE, { 1, 0 },
                                   DXGI_USAGE_RENDER_TARGET_OUTPUT, 2, DXGI_SCALING_STRETCH, effect };
    HWND hwnd = CreateWindowW( L"static", L"share-test", WS_OVERLAPPEDWINDOW, 0, 0, 200, 200, NULL, NULL, NULL, NULL );
    ID3D11RenderTargetView *view = NULL;
    IDXGISwapChain1 *swapchain = NULL;
    IDXGISwapChain3 *swapchain3 = NULL;
    ID3D11Texture2D *texture = NULL;
    IDXGIFactory2 *factory = NULL;
    const char *step = "create";
    DWORD pixel = 0;
    UINT support = 0;
    HRESULT hr;

    hr = CreateDXGIFactory1( &IID_IDXGIFactory2, (void **)&factory );
    if (SUCCEEDED(hr)) hr = IDXGIFactory2_CreateSwapChainForHwnd( factory, (IUnknown *)device, hwnd, &desc, NULL, NULL, &swapchain );
    if (SUCCEEDED(hr)) hr = IDXGISwapChain1_QueryInterface( swapchain, &IID_IDXGISwapChain3, (void **)&swapchain3 );
    if (SUCCEEDED(hr))
    {
        step = "resize";
        hr = IDXGISwapChain3_ResizeBuffers( swapchain3, 2, SIZE * 2, SIZE * 2, desc.Format, 0 );
    }
    if (SUCCEEDED(hr))
    {
        step = "check colour space";
        hr = IDXGISwapChain3_CheckColorSpaceSupport( swapchain3, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709, &support );
        if (SUCCEEDED(hr) && !(support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) hr = E_FAIL;
    }
    if (SUCCEEDED(hr))
    {
        step = "set colour space";
        hr = IDXGISwapChain3_SetColorSpace1( swapchain3, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 );
    }
    if (SUCCEEDED(hr))
    {
        step = "draw";
        hr = IDXGISwapChain3_GetBuffer( swapchain3, 0, &IID_ID3D11Texture2D, (void **)&texture );
    }
    if (SUCCEEDED(hr)) hr = ID3D11Device_CreateRenderTargetView( device, (ID3D11Resource *)texture, NULL, &view );
    if (SUCCEEDED(hr))
    {
        ID3D11DeviceContext_ClearRenderTargetView( context, view, color );
        hr = read_pixel( device, context, texture, &pixel );
        if (SUCCEEDED(hr) && !same_color( pixel, FIRST )) hr = E_FAIL;
    }
    if (SUCCEEDED(hr))
    {
        step = "present";
        hr = IDXGISwapChain3_Present( swapchain3, 0, 0 );
    }
    if (FAILED(hr)) printf( "%-12s %s: %#lx\n", name, step, hr );
    else printf( "%-12s ok\n", name );

    if (view) ID3D11RenderTargetView_Release( view );
    if (texture) ID3D11Texture2D_Release( texture );
    if (swapchain3) IDXGISwapChain3_Release( swapchain3 );
    if (swapchain) IDXGISwapChain1_Release( swapchain );
    if (factory) IDXGIFactory2_Release( factory );
    DestroyWindow( hwnd );
    return FAILED(hr);
}

int main( int argc, char **argv )
{
    if (argc == 6 && !strcmp( argv[1], "reader" ))
        return reader( atoi( argv[2] ), (HANDLE)(ULONG_PTR)_strtoui64( argv[3], NULL, 10 ),
                       (HANDLE)(ULONG_PTR)_strtoui64( argv[4], NULL, 10 ), (HANDLE)(ULONG_PTR)_strtoui64( argv[5], NULL, 10 ) );
    if (argc == 2 && !strcmp( argv[1], "windows" ))
    {
        int failed = 0;
        EnumWindows( print_window, (LPARAM)&failed );
        return failed != 0;
    }
    if (argc == 2 && !strcmp( argv[1], "textures" ))
    {
        ID3D11DeviceContext *context;
        ID3D11Device *device = create_device( &context );
        unsigned int i, failed = 0;

        if (!device) return 1;
        for (i = 0; i < ARRAYSIZE(ways); i++) failed += writer( device, context, i );
        return failed != 0;
    }
    if (argc == 2 && !strcmp( argv[1], "resize" ))
    {
        ID3D11DeviceContext *context;
        ID3D11Device *device = create_device( &context );
        int failed;

        if (!device) return 1;
        failed = resize_picture( device, context, "copy", DXGI_SWAP_EFFECT_DISCARD );
        failed += resize_picture( device, context, "flip", DXGI_SWAP_EFFECT_FLIP_DISCARD );
        return failed != 0;
    }
    printf( "usage: share-test windows | textures | resize\n" );
    return 2;
}
