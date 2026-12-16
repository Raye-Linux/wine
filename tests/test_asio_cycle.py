"""Exercise the patched asio_cycle with controlled JACK timing. No audio device needed."""
import pathlib
import subprocess
import tempfile
import unittest

AUDIO = pathlib.Path(__file__).resolve().parents[1] / "patches/audio"

PRELUDE = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef int NTSTATUS;
#define STATUS_SUCCESS 0
struct asio_client {
    int running, ready_seq, served_seq, done_seq;
    UINT32 flags, index, xruns;
    UINT64 position;
    UINT32 *jack;
};
static struct asio_client client;
static struct asio_client *get_client(UINT64 h) { (void)h; return &client; }
static UINT32 pjack_get_sample_rate(UINT32 *jack) { return *jack; }
#define futex_wait(...) abort()
#define futex_wake(...) ((void)0)
"""

CASES = r"""
int main(void) {
    UINT32 rate = 44100;
    struct asio_cycle_params out = {0};
    int failed = 0;
    client.running = 1;
    client.jack = &rate;
    for (int step = 0; step < 5; step++) {
        rate = step % 2 ? 48000 : 44100;
        int ready = step == 1 || step == 4;
        client.flags = ASIO_CYCLE_RATE;
        if (step == 3) client.flags |= ASIO_CYCLE_LATENCY;
        client.ready_seq += ready;
        asio_cycle(&out);
        if (out.sample_rate != rate || out.flags != (unsigned)(ASIO_CYCLE_RATE |
            (ready ? ASIO_CYCLE_READY : 0) | (step == 3 ? ASIO_CYCLE_LATENCY : 0))) {
            fprintf(stderr, "step %d ready=%d expected %u Hz, got %u Hz flags=%u\n",
                    step, ready, rate, out.sample_rate, out.flags);
            failed++;
        }
    }
    client.running = 0;
    asio_cycle(&out);
    return failed || !(out.flags & ASIO_CYCLE_STOP);
}
"""


class CycleTest(unittest.TestCase):
    def test_rate_with_and_without_ready_buffer(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            for name in (AUDIO / "series").read_text().splitlines():
                if name.startswith(("0003-", "0009-")):
                    subprocess.run(["git", "apply", "--include=dlls/rayeasio/*", str(AUDIO / name)],
                                   cwd=root, check=True)
            src = root / "dlls/rayeasio"
            header = (src / "unixlib.h").read_text()
            code = (src / "jack.c").read_text()
            flags = header[header.index("#define ASIO_CYCLE_STOP"):header.index("};", header.index("struct asio_cycle_params\n{")) + 2]
            start = code.index("static NTSTATUS asio_cycle(void *args)\n{")
            cycle = code[start:code.index("\n}", start) + 2]
            (root / "check.c").write_text("\n".join((PRELUDE, flags, cycle, CASES)))
            subprocess.run(["cc", "-std=c11", "check.c", "-o", "check"], cwd=root, check=True)
            subprocess.run([str(root / "check")], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()
