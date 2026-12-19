from pathlib import Path
import os
import re
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
probe = (repo / "package/verify_webkit_runtime.sh").read_text()
installer = (repo / "package/install.sh").read_text()
verifier = (repo / "package/Verify.command").read_text()
policy = (repo / "kexts/NVWebKitFixup/policy.hpp").read_text()
entries = re.findall(r'"/Library/GPUBundles/([^"]+)"', policy)
assert len(entries) == 10
assert installer.index('chmod -R go-w,a+rX') < installer.index('verify_webkit_runtime.sh" installed') < installer.rindex('INSTALLING=0')
assert verifier.index("shasum -a 256") < verifier.index("verify_webkit_runtime.sh") < verifier.index("Package verification passed.")
assert "verify_webkit_runtime.sh" in (repo / "build/package_zink.py").read_text()
assert "verify_webkit_runtime.sh" in (repo / "build/stage_package.py").read_text()
assert "chflags" not in probe

with tempfile.TemporaryDirectory(prefix="WebKit verification ") as tmp:
    base = Path(tmp)
    target = base / "system copy"
    package = base / "Library/GPUBundles"
    for entry in entries:
        assert entry.replace("NVMTLDriver.bundle/Contents/MacOS", "$plugin") in probe
        for root in [target, package]:
            p = root / entry
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(b"test fixture")
    fixture = probe.replace("root=/Library/GPUBundles", 'root="$here/system copy"')
    fixture = fixture.replace("/usr/bin/stat -f '%u %Lp %f' \"$file\"", 'printf "%s" "$TEST_META"')
    fixture = fixture.replace("/usr/sbin/sysctl -n debug.nvwkfixup", 'printf "%s" "$TEST_STATE"')
    fixture = fixture.replace('/usr/bin/codesign --verify --strict --deep "$root/NVMTLDriver.bundle"', 'test "$TEST_SIGNED" = 1')
    script = base / "check.sh"
    script.write_text(fixture)

    def run(ok, metadata="0 755 524288", ready="ready: fixture", mode="loaded", signed="1"):
        result = subprocess.run(["/bin/bash", script, mode], text=True, capture_output=True,
                                env=dict(os.environ, TEST_META=metadata, TEST_STATE=ready, TEST_SIGNED=signed))
        assert (result.returncode == 0) == ok, (result, metadata, ready, mode)

    run(True)
    run(True, "0 644 524320")
    run(False, ready="inactive")
    run(True, ready="", mode="installed")
    run(False, mode="unexpected")
    run(False, signed="0")
    for metadata in ("0 755 0", "0 777 524288", "0 775 524288", "501 755 524288", "", "0 000 0", "0 x 524288"):
        run(False, metadata)
    for entry in entries:
        p = target / entry
        p.unlink()
        run(False)
        p.symlink_to(package / entry)
        run(False)
        p.unlink()
        p.write_bytes(b"different")
        run(False)
        p.write_bytes(b"test fixture")
    run(True)
print("PASS 10 WebKit runtime files, activation, ownership, modes, flags, signatures, missing, links and mismatches")
