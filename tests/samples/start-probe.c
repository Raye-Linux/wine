/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The smallest program there is, to time how long the layer takes to start
 * one: start-bench.py runs it.
 *   start-probe          ends at once
 *   start-probe window   shows a window and ends after its first drawing
 *   start-probe hold     stays until it is killed, so the space stays awake
 *   start-probe com      also starts COM, as most desktop programs do
 */
#include <windows.h>
#include <objbase.h>
#include <stdio.h>
#include <string.h>

static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT)
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        TextOutA(dc, 10, 10, "Raye", 4);
        EndPaint(hwnd, &ps);
        GdiFlush();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "";
    if (!strcmp(what, "hold"))
    {
        puts("ready");
        fflush(stdout);
        Sleep(INFINITE);
    }
    if (!strcmp(what, "com"))
    {
        if (FAILED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED))) return 3;
        CoUninitialize();
    }
    if (!strcmp(what, "window"))
    {
        WNDCLASSA wc = {0};
        MSG msg;
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleA(NULL);
        wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = "raye-start-probe";
        if (!RegisterClassA(&wc)) return 1;
        if (!CreateWindowA(wc.lpszClassName, "Raye start probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           100, 100, 400, 200, NULL, NULL, wc.hInstance, NULL)) return 2;
        while (GetMessageA(&msg, NULL, 0, 0) > 0) DispatchMessageA(&msg);
    }
    puts("ok");
    return 0;
}
