import sys
import tempfile
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "build"))
import stage_package as stage

with tempfile.TemporaryDirectory() as folder:
    root = Path(folder)
    plugin = root / "NVMTLDriver"
    companion = root / stage.ENCODE_BOOST.name
    plugin.write_bytes(b"old")
    companion.write_bytes(b"library")
    identity = "@rpath/" + companion.name
    required = ["_NVEncDynamicWrapFactory", "_NVEncDynamicWrapHEVCFactory", "_NVMTL_NVENC_DYNAMIC_BOOST_ABI_V1"]
    exports = required.copy()
    calls = []

    def run(cmd, *args):
        calls.append(cmd)
        assert companion in args
        out = ""
        if cmd == "nm":
            out = "\n".join(exports)
        if cmd == "otool":
            out = str(companion) + ":\n" + identity + "\n"
        return SimpleNamespace(stdout=out)

    def refused(lib):
        try:
            stage.checked_encode_boost(plugin, lib)
        except ValueError:
            return
        raise AssertionError("unexpectedly accepted companion")

    with patch.object(stage, "run", run):
        assert stage.checked_encode_boost(plugin, None) is None
        refused(companion)
        plugin.write_bytes(stage.ENCODE_BOOST.name.encode())
        refused(None)
        assert stage.checked_encode_boost(plugin, companion) == companion
        assert calls == ["lipo", "codesign", "otool", "nm"]
        for item in required:
            exports = [x for x in required if x != item]
            refused(companion)
        exports = required
        identity = str(companion)
        refused(companion)
        identity = "@rpath/" + companion.name
        link = root / "alias"
        link.symlink_to(companion)
        refused(link)
        companion.unlink()
        refused(companion)
print("PASS encode companion pairing, identity, ABI, missing files and links")
