"""What TikTok LIVE Studio needs from WinLayer, patch by patch: the screen
copy that showed the desktop through its windows (capture 0004), a camera
path that does not read as a virtual camera (0032), the camera's own MJPG
and YUY2 modes at the frame rate asked for (0033), DXVK opening shared
camera textures without dying (base/dxvk 0001), and the desktop's own
windows in its capture lists (capture 0005, libraye-capture's helper and
the profile that alone turns it on). Reads the files only."""
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
PATCHES = ROOT / "patches"
CAPTURE = ROOT / "capture"


def added(text):
    """The files as the patch leaves them: context and added lines."""
    return "\n".join(l[1:] for l in text.splitlines()
                     if l[:1] in (" ", "+") and not l.startswith("+++"))


def removed(text):
    return "\n".join(l[1:] for l in text.splitlines()
                     if l[:1] == "-" and not l.startswith("---"))


def function(source, head):
    start = source.index(head)
    return source[start:source.index("\n}\n", start)]


class Patch(unittest.TestCase):
    folder = name = None

    def setUp(self):
        path = PATCHES / self.folder / self.name
        self.patch = path.read_text()
        self.source = added(self.patch)

    def in_series(self):
        series = PATCHES / self.folder / "series"
        if series.exists():
            self.assertIn(self.name, series.read_text().split())


class ScreenCopy(Patch):
    folder, name = "capture", "0004-win32u-a-screen-to-screen-copy-stays-on-the-screen.patch"

    def test_the_patch_is_in_the_series(self):
        self.in_series()

    def test_a_copy_onto_the_screen_never_takes_the_share(self):
        source = self.source[self.source.index("\nHDC screencap_source( HDC hdc_dst,"):]
        guard = source.index("if (is_screen_dc( hdc_dst )) return 0;")
        self.assertLess(source.index("!is_screen_dc( hdc_src )) return 0;"), guard)
        self.assertIn("screencap_source( hdcDst, hdcSrc,", self.source)


class CameraPath(Patch):
    folder, name = "base", "0032-cameras-get-a-windows-device-path.patch"

    def test_the_patch_is_in_the_series(self):
        self.in_series()

    def test_usb_and_pci_cameras_get_a_windows_path(self):
        path = function(self.source, "static void get_device_path(")
        # TikTok's test is /\\usb#/i or /\\pci#/i
        self.assertIn(r'"\\\\?\\usb#vid_%04x&pid_%04x&mi_%02x#', path)
        self.assertIn(r'"\\\\?\\pci#ven_%04x&dev_%04x#', path)
        self.assertIn("{65e8773d-8f56-11d0-a3b9-00a0c9223196}", path)
        self.assertIn('"idVendor"', path)

    def test_other_cameras_keep_the_old_name(self):
        self.assertIn('L"dummy_video%d"', self.source)
        self.assertIn("if (!get_device_path || !get_device_path(i, device_path,", self.source)
        self.assertIn("@ stdcall -private __wine_capGetDevicePathW(long ptr long)", self.source)


class CameraModes(Patch):
    folder, name = "base", "0033-camera-native-modes-and-frame-rate.patch"

    def test_the_patch_is_in_the_series(self):
        self.in_series()

    def test_rgb24_stays_first_then_the_native_modes(self):
        create = function(self.source, "static NTSTATUS v4l_device_create(")
        rgb = create.index("add_caps(device, fd, V4L2_PIX_FMT_BGR24)")
        mjpg = create.index("is_native_format(fd, V4L2_PIX_FMT_MJPEG)")
        yuyv = create.index("is_native_format(fd, V4L2_PIX_FMT_YUYV)")
        self.assertLess(rgb, mjpg)
        self.assertLess(mjpg, yuyv)
        self.assertIn("V4L2_FMT_FLAG_EMULATED", self.source)

    def test_native_frames_pass_through_with_their_length(self):
        read = function(self.source, "static NTSTATUS v4l_device_read_frame(")
        self.assertIn("memcpy(params->data, device->image_data, size);", read)
        self.assertIn("*params->size = size;", read)
        self.assertIn("IMediaSample_SetActualDataLength(sample, min(size, image_size));",
                      self.source)
        self.assertIn("MEDIASUBTYPE_MJPG", self.source)
        self.assertIn("MEDIASUBTYPE_YUY2", self.source)

    def test_the_frame_rate_is_asked_for(self):
        self.assertIn("VIDIOC_S_PARM", function(self.source, "static void set_frame_interval("))
        # v4l_device_start, after it sets the format again
        self.assertIn("    set_frame_interval(device);\n    device->started = TRUE;", self.source)

    def test_the_32_bit_thunk_carries_the_size(self):
        thunk = function(self.source, "static NTSTATUS wow64_v4l_device_read_frame(")
        self.assertIn("PTR32                  size;", thunk)
        self.assertIn("ULongToPtr(params32->size)", thunk)


class SharedTextures(Patch):
    folder, name = "base/dxvk", "0001-shared-resources-fail-softly.patch"

    def test_fences_are_imported_under_a_catch(self):
        helper = self.source[self.source.index("D3D11Device::TryCreateSharedFence("):]
        helper = helper[:helper.index("\n  }\n")]
        self.assertIn("catch (const DxvkError& e)", helper)
        self.assertIn("return nullptr;", helper)
        gone = removed(self.patch)
        self.assertIn("fence = this->GetDXVKDevice()->createFence(fenceInfo);", gone)
        self.assertIn("fence = m_dxvkDevice->createFence(fenceInfo);", gone)

    def test_no_keyed_mutex_without_its_fence(self):
        self.assertIn("if (open.hKeyedMutex && fence) {", self.source)
        self.assertIn("} else if (!fence) {", self.source)

    def test_an_image_without_memory_is_not_created(self):
        self.assertIn('throw DxvkError("DxvkImage: Failed to allocate image memory");', self.source)
        self.assertIn("m_allocator->unregisterResource(this);\n      throw", self.source)
        self.assertIn("assignStorage(allocateStorage());", removed(self.patch))


class DesktopWindows(Patch):
    folder, name = "capture", "0005-the-desktop-s-own-windows-for-a-capture-list.patch"

    def test_the_patch_is_in_the_series(self):
        self.in_series()

    def test_rayecap_exports_the_list_and_the_stream(self):
        self.assertIn("@ stdcall RayeCaptureListWindows(ptr long ptr)", self.source)
        self.assertIn("@ stdcall RayeCaptureOpenWindow(str ptr)", self.source)

    def test_a_read_of_a_stand_in_comes_from_its_stream(self):
        self.assertIn("if ((memdc = window_source( hdc_src, x_src, y_src, width, height ))) return memdc;",
                      self.source)
        self.assertIn("RayeShareSource", self.source)

    def test_an_unchanged_image_is_not_copied_again(self):
        self.assertIn("window_cache_fresh( uuid, &src, frame.seq )", self.source)

    def test_stand_ins_stay_off_the_screens(self):
        self.assertIn("WS_EX_NOACTIVATE", self.source)
        self.assertIn("4096", self.source)

    def test_the_manager_does_not_outlive_the_prefix(self):
        self.assertIn("programs_running()", self.source)
        self.assertIn("LINGER_MS", self.source)

    def test_wine_services_started_on_demand_are_no_reason_to_stay(self):
        # services.exe starts lsass.exe, msiexec.exe /V, winmgmt.exe... when
        # a program needs them, and they never end: TikTok's sign-in left
        # lsass.exe running, so the manager waited forever and with it the
        # Store's uninstall (wineserver -w), 2026-12-19
        running = function(self.source, "static BOOL programs_running(void)")
        self.assertIn('L"services.exe"', running)
        self.assertIn("entry.th32ParentProcessID != services", running)


class SharedWithoutVulkan(Patch):
    """2026-12-20: on a card DXVK cannot use, the preview stayed black and
    the source was refused. capture/tests/windows/share-test.c proves the
    behaviour in Wine; this keeps its parts in place."""
    folder, name = "base", "0034-shared-textures-without-vulkan.patch"

    def test_the_patch_is_in_the_series(self):
        self.in_series()

    def test_opening_a_shared_texture_is_no_longer_a_stub(self):
        self.assertIn("return d3d_device_open_shared_texture(device, resource, FALSE, iid, out);", self.source)
        self.assertIn("return d3d_device_open_shared_texture(device, handle, TRUE, iid, resource);", self.source)
        self.assertEqual(removed(self.patch).count("return E_NOTIMPL;"), 2)

    def test_the_picture_crosses_when_the_texture_is_handed_over(self):
        release = function(self.source, "static HRESULT STDMETHODCALLTYPE keyed_mutex_ReleaseSync(")
        self.assertLess(release.index("shared_texture_store("), release.index("D3DKMTReleaseKeyedMutex("))
        acquire = function(self.source, "static HRESULT STDMETHODCALLTYPE keyed_mutex_AcquireSync(")
        self.assertLess(acquire.index("D3DKMTAcquireKeyedMutex("), acquire.index("shared_texture_load("))

    def test_sizes_from_the_other_process_are_checked_once_and_kept(self):
        opened = self.source[self.source.index("HRESULT d3d_device_open_shared_texture("):]
        self.assertIn("info.RegionSize < SHARED_DATA_OFFSET + (UINT64)shared->pitch * desc.Height", opened)
        for part in ("shared_texture_store(", "shared_texture_load("):
            self.assertNotIn("header->pitch", function(self.source, "static void " + part))

    def test_a_deferred_context_never_touches_the_immediate_one(self):
        store = function(self.source, "void d3d11_device_context_store_shared_textures(struct "
                         "d3d11_device_context *context)\n{")
        self.assertIn("context->type != D3D11_DEVICE_CONTEXT_IMMEDIATE", store)
        use = function(self.source, "void d3d11_device_context_use_shared_textures(struct "
                       "d3d11_device_context *context, ID3D11Resource *written)\n{")
        self.assertLess(use.index("context->type == D3D11_DEVICE_CONTEXT_IMMEDIATE"),
                        use.index("shared_texture_load("))

    def test_memory_left_from_an_older_texture_is_never_written_to(self):
        share = function(self.source, "void d3d_texture2d_share(struct d3d_device *device, "
                         "struct d3d_texture2d *texture,\n        const D3D11_SUBRESOURCE_DATA *data)\n{")
        self.assertLess(share.index("ERROR_ALREADY_EXISTS"), share.index("MapViewOfFile"))

    def test_only_an_event_query_copies_the_picture(self):
        self.assertIn("if (query->desc.Query == D3D11_QUERY_EVENT)", self.source)


class PictureAfterResize(Patch):
    """2026-12-22: OBS's preview stayed black after the screen slept, as it
    asks for the standard colour space on each resize and was refused.
    "share-test.exe resize" proves the behaviour in Wine."""
    folder, name = "base", "0035-keep-the-picture-after-a-resize.patch"

    def test_the_patch_is_in_the_series(self):
        self.in_series()

    def test_only_the_standard_colour_space_is_accepted(self):
        accept = function(self.source, "static HRESULT STDMETHODCALLTYPE d3d11_swapchain_SetColorSpace1(")
        self.assertLess(accept.index("if (colour_space == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)"),
                        accept.index("return S_OK;"))
        self.assertLess(accept.index("return S_OK;"), accept.index("return E_INVALIDARG;"))
        self.assertEqual(removed(self.patch).count("return E_NOTIMPL;"), 2)


class AppNames(Patch):
    folder, name = "capture", "0006-each-app-lists-its-windows-under-its-own-name.patch"

    def test_the_patch_is_in_the_series(self):
        self.in_series()

    def test_each_app_runs_under_its_own_name(self):
        self.assertIn('L"\\\\%.64s.exe"', self.source)
        self.assertIn("if (app_name[0] && strcmp( windows[j].app_id, app_id )) continue;", self.source)
        self.assertIn("RayeCaptureGetApp(str ptr long ptr long)", self.source)

    def test_the_app_processes_end_with_the_first_and_are_no_reason_to_stay(self):
        self.assertIn("entry.th32ParentProcessID != GetCurrentProcessId()", self.source)
        self.assertIn("standin_count && WaitForSingleObject( parent, 0 )", self.source)

    def test_a_list_that_fails_once_does_not_end_the_sharing(self):
        self.assertNotIn("while (refresh_apps())", self.source)
        self.assertNotIn("while (refresh_standins( instance )", self.source)

    def test_a_window_without_a_picture_says_so(self):
        self.assertIn("if (!frame.seq)", self.source)
        self.assertIn("No picture from this window yet.", self.source)


class WindowHelper(unittest.TestCase):
    def setUp(self):
        self.helper = (CAPTURE / "tools" / "raye-window-share.c").read_text()

    def test_only_a_process_started_with_the_variable_is_answered(self):
        self.assertIn("SO_PEERCRED", self.helper)
        self.assertIn("RAYE_WINDOW_SHARE=1", self.helper)

    def test_hidden_and_private_windows_are_never_listed(self):
        self.assertIn("exclude_from_capture", self.helper)
        self.assertIn("STATE_SKIPTASKBAR | STATE_EXCLUDED", self.helper)

    def test_kwin_grants_the_interfaces_to_the_installed_helper(self):
        desktop = (CAPTURE / "tools" / "raye-window-share.desktop").read_text()
        self.assertIn("Exec=/usr/lib/raye/raye-window-share", desktop)
        self.assertIn("org_kde_plasma_window_management", desktop)
        self.assertIn("zkde_screencast_unstable_v1", desktop)
        self.assertIn('"/usr/lib/raye/raye-window-share"',
                      (CAPTURE / "src" / "windows.c").read_text())

    def test_only_tiktoks_profile_turns_it_on(self):
        profiles = ROOT / "release" / "windows" / "profiles"
        on = [p.name for p in profiles.glob("*.profile")
              if "RAYE_WINDOW_SHARE=1" in p.read_text()]
        self.assertEqual(on, ["tiktok-live-studio.profile"])
        self.assertIn('companion="rayewinshare.exe"',
                      (profiles / "tiktok-live-studio.profile").read_text())


if __name__ == "__main__":
    unittest.main()
