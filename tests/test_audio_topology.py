"""TikTok LIVE Studio drops every audio endpoint whose bus, adapter name or
topology walk is missing ("No audio found"). Patch 0031 gives endpoints
those properties and a device topology that leads to the adapter. Reads the
patch only; no Wine tree needed."""
import pathlib
import unittest

BASE = pathlib.Path(__file__).resolve().parents[1] / "patches/base"
PATCH = "0031-audio-endpoints-name-their-adapter.patch"


def added(text):
    """The patched file as the patch leaves it: context and added lines."""
    return "\n".join(l[1:] for l in text.splitlines()
                     if l[:1] in (" ", "+") and not l.startswith("+++"))


def function(source, name):
    start = source.index("static HRESULT WINAPI " + name + "(")
    return source[start:source.index("\n}\n", start)]


class AudioTopology(unittest.TestCase):
    def setUp(self):
        self.patch = (BASE / PATCH).read_text()
        self.source = added(self.patch)

    def test_the_patch_is_in_the_series(self):
        self.assertIn(PATCH, (BASE / "series").read_text().split())

    def test_endpoints_get_the_properties_windows_always_sets(self):
        self.assertIn("&DEVPKEY_Device_EnumeratorName, &pv3", self.source)
        self.assertIn("&adaptername_key, &pv", self.source)
        self.assertIn("IsEqualPropertyKey(*key, DEVPKEY_Device_ContainerId)", self.source)

    def test_the_topology_walk_reaches_the_adapter(self):
        connected = function(self.source, "Connector_GetConnectedTo")
        self.assertNotIn("E_NOTIMPL", connected)
        self.assertIn("!This->topology->adapter", connected)
        self.assertIn("IID_IPart", function(self.source, "Connector_QueryInterface"))
        part = function(self.source, "Part_GetTopologyObject")
        self.assertIn("IDeviceTopology_AddRef", part)
        device_id = function(self.source, "DT_GetDeviceId")
        self.assertNotIn("E_NOTIMPL", device_id)
        for name in ("Connector_GetDeviceIdConnectedTo", "Connector_IsConnected",
                     "Connector_GetDataFlow"):
            self.assertNotIn("stub", function(self.source, name), name)

    def test_topologies_hold_what_they_point_at(self):
        self.assertIn("IMMDevice_AddRef(device);", self.source)
        self.assertIn("IMMDevice_Release(&This->device->IMMDevice_iface);", self.source)
        self.assertIn("IDeviceTopology_Release(&This->topology->IDeviceTopology_iface);",
                      self.source)


if __name__ == "__main__":
    unittest.main()
