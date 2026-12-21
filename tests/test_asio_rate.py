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
                if name.startswith(("0003-", "0009-", "0011-", "0012-")):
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


OPEN_PRELUDE = r"""
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t UINT32;
typedef int jack_client_t;
#define WARN(...) ((void)0)
#define JackNoStartServer 1
static pthread_mutex_t env_lock = PTHREAD_MUTEX_INITIALIZER;
static jack_client_t conn;
static char seen[256];
static jack_client_t *pjack_client_open(const char *n, int o, int *st)
{
    const char *p = getenv("PIPEWIRE_PROPS");
    (void)n; (void)o; *st = 0;
    snprintf(seen, sizeof(seen), "%s", p ? p : "");
    return &conn;
}
"""
OPEN_CASES = r"""
int main(void) {
    unsetenv("PIPEWIRE_PROPS");
    open_jack("a", 44100);
    if (!strstr(seen, "node.force-rate = 44100")) return fprintf(stderr, "no force: '%s'\n", seen), 1;
    if (getenv("PIPEWIRE_PROPS")) return fprintf(stderr, "left behind\n"), 1;
    setenv("PIPEWIRE_PROPS", "{ application.name = x }", 1);
    open_jack("a", 48000);
    if (!strstr(seen, "application.name = x") || !strstr(seen, "node.force-rate = 48000"))
        return fprintf(stderr, "lost: '%s'\n", seen), 1;
    if (strcmp(getenv("PIPEWIRE_PROPS"), "{ application.name = x }")) return fprintf(stderr, "changed\n"), 1;
    open_jack("a", 0);
    if (strstr(seen, "force-rate")) return fprintf(stderr, "forced without a rate\n"), 1;
    return 0;
}
"""
PIN_CASES = r"""
int main(void) {
    struct asio_rate_params p = {0};
    client.jack = &conn;
    p.rate = 48000;     /* the graph's default: still to be held for this client */
    asio_set_rate(&p);
    if (p.result != STATUS_SUCCESS || client.rate != 48000)
        return fprintf(stderr, "48000 not held: result %#x, client asks %u\n", p.result, client.rate), 1;
    return 0;
}
"""


def patched(root):
    for name in (AUDIO / "series").read_text().splitlines():
        if name.startswith(("0003-", "0009-", "0011-", "0012-")):
            subprocess.run(["git", "apply", "--include=dlls/rayeasio/*", str(AUDIO / name)],
                           cwd=root, check=True)
    return root / "dlls/rayeasio"


def function(code, signature):
    start = code.index(signature + "\n{")
    return code[start:code.index("\n}", start) + 2]


class ForcedRateTest(unittest.TestCase):
    """Another stream (Raye Synth, a browser) keeps the graph at its rate:
    PipeWire only switches for a node that forces its own."""

    def build(self, parts):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            src = patched(root)
            (root / "check.c").write_text("\n".join(parts(src)))
            subprocess.run(["cc", "-std=c11", "-D_GNU_SOURCE", "check.c", "-o", "check", "-pthread"],
                           cwd=root, check=True)
            r = subprocess.run([str(root / "check")], capture_output=True, text=True, timeout=5)
            self.assertEqual(r.returncode, 0, r.stderr)

    def test_the_connection_forces_the_rate_the_host_asks_for(self):
        self.build(lambda src: (OPEN_PRELUDE, function(
            (src / "jack.c").read_text(),
            "static jack_client_t *open_jack(const char *name, UINT32 rate)"), OPEN_CASES))

    def test_the_default_rate_is_held_too(self):
        def parts(src):
            header = (src / "unixlib.h").read_text()
            s = header.index("struct asio_rate_params\n{")
            return (PRELUDE, header[s:header.index("};", s) + 2], function(
                (src / "jack.c").read_text(), "static NTSTATUS asio_set_rate(void *args)"), PIN_CASES)
        self.build(parts)


class WindowManagerPlacesMaximized(unittest.TestCase):
    def test_the_patch_is_applied_and_keeps_its_guard(self):
        base = AUDIO.parent / "base"
        self.assertIn("0029-wm-places-maximized-windows.patch",
                      (base / "series").read_text().split())
        patch = (base / "0029-wm-places-maximized-windows.patch").read_text()
        self.assertIn("+    if (data->managed && !data->embedded &&", patch)
        self.assertIn("NET_WM_STATE_MAXIMIZED)))", patch)


if __name__ == "__main__":
    unittest.main()
