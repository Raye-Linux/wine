"""FL Studio's hidden TApplication window (a 0x0 tool window) stays unmapped,
so KWin cannot frame it into a second, never painted FL window. Builds
winex11's get_desired_wm_state as patch 0030 leaves it and runs it on the
windows FL Studio makes. No Wine tree needed."""
import pathlib
import subprocess
import tempfile
import unittest

BASE = pathlib.Path(__file__).resolve().parents[1] / "patches/base"
PATCH = "0030-empty-tool-windows-stay-unmapped.patch"
PRELUDE = r"""
#include <stdio.h>
typedef unsigned int DWORD;
typedef int BOOL;
typedef struct { int left, top, right, bottom; } RECT;
struct window_rects { RECT window, client, visible; };
#define WS_VISIBLE 0x10000000
#define WS_MINIMIZE 0x20000000
#define WS_EX_TOOLWINDOW 0x00000080
#define WithdrawnState 0
#define NormalState 1
#define IconicState 3
static inline BOOL IsRectEmpty(const RECT *r) { return r->left >= r->right || r->top >= r->bottom; }
/* winex11's own: a 0x0 rect on the screen counts as mapped */
static inline BOOL is_window_rect_mapped(const RECT *r)
{
    return r->left < 1920 && r->top < 1080 &&
           (r->right > r->left + 1 ? r->right : r->left + 1) > 0 &&
           (r->bottom > r->top + 1 ? r->bottom : r->top + 1) > 0;
}
"""
CASES = r"""
static int check(const char *what, DWORD style, DWORD ex_style, RECT r, BOOL want)
{
    struct window_rects rects = { r, r, r };
    BOOL got = get_desired_wm_state(style, ex_style, &rects);
    if (got == want) return 0;
    fprintf(stderr, "%s: state %d, wanted %d\n", what, got, want);
    return 1;
}
int main(void)
{
    RECT empty = { 960, 540, 960, 540 }, sized = { 857, 242, 1694, 566 };
    int bad = 0;
    /* FL Studio's TApplication: WS_POPUP|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,
     * WS_EX_TOOLWINDOW, then WS_EX_NOACTIVATE added */
    bad += check("TApplication 0x0", 0x94ca0000, 0x80, empty, WithdrawnState);
    bad += check("TApplication 0x0, no-activate", 0x94ca0000, 0x8000180, empty, WithdrawnState);
    /* what upstream maps stays mapped */
    bad += check("normal 0x0 window", 0x94ca0000, 0, empty, NormalState);
    bad += check("sized tool window", 0x94ca0000, 0x80, sized, NormalState);
    bad += check("minimized 0x0 tool window", 0x94ca0000 | WS_MINIMIZE, 0x80, empty, IconicState);
    bad += check("hidden window", 0x84ca0000, 0, sized, WithdrawnState);
    return bad;
}
"""


def patched_function(patch_text):
    """The function as the patch leaves it: context and added lines of its hunk."""
    lines = []
    for line in patch_text.splitlines():
        if line.startswith(("+++", "---")):
            continue
        if line[:1] in (" ", "+"):
            lines.append(line[1:])
        elif line.startswith("@@"):
            lines.append("")
    text = "\n".join(lines)
    start = text.index("static BOOL get_desired_wm_state(")
    return text[start:text.index("\n}", start) + 2]


class EmptyToolWindowTest(unittest.TestCase):
    def test_the_patch_is_in_the_series(self):
        self.assertIn(PATCH, (BASE / "series").read_text().split())

    def test_fl_studios_tapplication_window_is_never_mapped(self):
        # without the patch Wine mapped it 1x1, KWin's FL rule framed it,
        # and a window of white lines stayed next to FL Studio
        func = patched_function((BASE / PATCH).read_text())
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            (root / "check.c").write_text("\n".join((PRELUDE, func, CASES)))
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "check.c", "-o", "check"],
                           cwd=root, check=True)
            r = subprocess.run([str(root / "check")], capture_output=True, text=True, timeout=5)
            self.assertEqual(r.returncode, 0, r.stderr)


if __name__ == "__main__":
    unittest.main()
