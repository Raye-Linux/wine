"""Exercise the patched asio_set_rate the way PipeWire's JACK library answers:
the graph's rate while the client is active, the configured clock.rate once it
is not. No audio device needed."""
import pathlib
import subprocess
import tempfile
import unittest

AUDIO = pathlib.Path(__file__).resolve().parents[1] / "patches/audio"
PRELUDE = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef int NTSTATUS, BOOL;
#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_UNSUCCESSFUL 0xc0000001
#define WARN(...) ((void)0)
typedef int jack_client_t;
struct asio_client { jack_client_t *jack; UINT32 rate; BOOL active; };
static struct asio_client client;
static jack_client_t conn;
static int graph = 48000, active;
static struct asio_client *get_client(UINT64 h) { (void)h; return &client; }
/* PipeWire: an active client asking for 1/44100 gets the graph to 44100;
 * an inactive one reads the configured clock.rate, 48000 */
static UINT32 pjack_get_sample_rate(jack_client_t *j) { (void)j; return active ? graph : 48000; }
static int pjack_activate(jack_client_t *j) { (void)j; active = 1; if (client.rate) graph = client.rate; return 0; }
static int pjack_deactivate(jack_client_t *j) { (void)j; active = 0; return 0; }
static BOOL reconnect(struct asio_client *c, UINT32 rate) { c->rate = rate; return TRUE; }
static int usleep(unsigned u) { (void)u; return 0; }
"""
CASES = r"""
int main(void) {
    struct asio_rate_params p = {0};
    client.jack = &conn;
    p.rate = 44100;
    asio_set_rate(&p);
    if (p.result != STATUS_SUCCESS || p.sample_rate != 44100) {
        fprintf(stderr, "asked 44100: result %#x, reported %u Hz (graph at %d)\n", p.result, p.sample_rate, graph);
        return 1;
    }
    return 0;
}
"""


class RateTest(unittest.TestCase):
    def test_the_rate_reached_is_the_rate_reported(self):
        # FL Studio at 44.1 kHz showed "Open at 48000Hz" in red while the
        # graph ran at 44100: the driver read the rate after deactivating
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            for name in (AUDIO / "series").read_text().splitlines():
                if name.startswith(("0003-", "0009-", "0011-")):
                    subprocess.run(["git", "apply", "--include=dlls/rayeasio/*", str(AUDIO / name)],
                                   cwd=root, check=True)
            src = root / "dlls/rayeasio"
            header = (src / "unixlib.h").read_text()
            code = (src / "jack.c").read_text()
            s = header.index("struct asio_rate_params\n{")
            params = header[s:header.index("};", s) + 2]
            start = code.index("static NTSTATUS asio_set_rate(void *args)\n{")
            func = code[start:code.index("\n}", start) + 2]
            (root / "check.c").write_text("\n".join((PRELUDE, params, func, CASES)))
            subprocess.run(["cc", "-std=c11", "check.c", "-o", "check"], cwd=root, check=True)
            r = subprocess.run([str(root / "check")], capture_output=True, text=True, timeout=5)
            self.assertEqual(r.returncode, 0, r.stderr)


if __name__ == "__main__":
    unittest.main()


class WindowManagerPlacesMaximized(unittest.TestCase):
    def test_the_patch_is_applied_and_keeps_its_guard(self):
        base = AUDIO.parent / "base"
        self.assertIn("0029-wm-places-maximized-windows.patch",
                      (base / "series").read_text().split())
        patch = (base / "0029-wm-places-maximized-windows.patch").read_text()
        self.assertIn("+    if (data->managed && !data->embedded &&", patch)
        self.assertIn("NET_WM_STATE_MAXIMIZED)))", patch)
