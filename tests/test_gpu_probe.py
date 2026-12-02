"""raye-wine-gpu: Direct3D on Vulkan only where DXVK can start.

A Dell Latitude E5450 (Intel HD Graphics 5500, 2026-12-01) reports Vulkan
1.3 but has no descriptor indexing. The probe only looked at the version,
so every Direct3D game ran on DXVK, which found no adapter: Unity's crash
handler at start. The probe now asks the features DXVK requires, through
a made-up Vulkan loader here (tests/samples/fake-vulkan).
"""
import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
TOOL = HERE.parent / "tools" / "raye-wine-gpu.c"
FAKE = HERE / "samples" / "fake-vulkan" / "fake_vulkan.c"
BUILTIN = "RAYE_WINE_OVERRIDES='d3d8,d3d9,d3d10core,d3d11,dxgi,d3d12,d3d12core=b'"


@unittest.skipUnless(shutil.which("cc") and pathlib.Path("/usr/include/vulkan/vulkan.h").exists(),
                     "needs a C compiler and the Vulkan headers")
class GpuProbeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = pathlib.Path(tempfile.mkdtemp())
        subprocess.run(["cc", "-shared", "-fPIC", "-o", str(cls.dir / "libvulkan.so.1"), str(FAKE)], check=True)
        subprocess.run(["cc", "-O2", "-o", str(cls.dir / "raye-wine-gpu"), str(TOOL), "-ldl"], check=True)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir)

    def run_tool(self, *args, **fake):
        runtime = tempfile.mkdtemp(dir=self.dir)
        env = {"PATH": "/usr/bin:/bin", "LD_LIBRARY_PATH": str(self.dir), "XDG_RUNTIME_DIR": runtime}
        env.update(fake)
        return subprocess.run([str(self.dir / "raye-wine-gpu"), *args], env=env, capture_output=True, text=True)

    def test_a_complete_gpu_uses_vulkan(self):
        done = self.run_tool("--env")
        self.assertEqual(done.returncode, 0)
        self.assertEqual(done.stdout.strip(), "RAYE_WINE_OVERRIDES=''")

    def test_no_descriptor_indexing_goes_back_to_builtin(self):
        done = self.run_tool("--env", FAKE_VK_DROP="descriptorIndexing")
        self.assertEqual(done.returncode, 1)
        self.assertEqual(done.stdout.strip(), BUILTIN)
        report = self.run_tool(FAKE_VK_DROP="descriptorIndexing").stdout
        self.assertIn("not used: no descriptorIndexing", report)
        self.assertIn("Direct3D: builtin (OpenGL)", report)

    def test_other_missing_features_count_too(self):
        for name in ("dynamicRendering", "geometryShader"):
            with self.subTest(name):
                self.assertEqual(self.run_tool("--env", FAKE_VK_DROP=name).stdout.strip(), BUILTIN)

    def test_old_vulkan_and_software_rendering_stay_builtin(self):
        self.assertEqual(self.run_tool("--env", FAKE_VK_API="1.2").stdout.strip(), BUILTIN)
        self.assertEqual(self.run_tool("--env", FAKE_VK_CPU="1").stdout.strip(), BUILTIN)
        self.assertEqual(self.run_tool("--env", FAKE_VK_NO_FEATURES2="1").stdout.strip(), BUILTIN)

    def test_a_verdict_of_the_older_probe_is_not_read_back(self):
        runtime = tempfile.mkdtemp(dir=self.dir)
        boot = pathlib.Path("/proc/sys/kernel/random/boot_id").read_text().strip()
        # what the version-only probe wrote on this boot: "Vulkan works"
        pathlib.Path(runtime, "raye-wine-gpu").write_text(f"{boot} 1 0\n")
        env = {"PATH": "/usr/bin:/bin", "LD_LIBRARY_PATH": str(self.dir), "XDG_RUNTIME_DIR": runtime,
               "FAKE_VK_DROP": "descriptorIndexing"}
        done = subprocess.run([str(self.dir / "raye-wine-gpu"), "--env"], env=env, capture_output=True, text=True)
        self.assertEqual(done.stdout.strip(), BUILTIN)


if __name__ == "__main__":
    unittest.main()
