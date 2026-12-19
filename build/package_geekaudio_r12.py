from pathlib import Path
import argparse
import gzip
import json
import os
import shutil
import subprocess
import tarfile
import tempfile

import stage_package as stage

ROOT = Path(__file__).resolve().parents[1]
BASE = "4f4d1aebcf86256f383d5718044a2d462f5095aa"
DONOR = "b6ad584efb219b46cc178a9f361fe128fc56f8eb62f9b5eed44dc52bba1222de"
RELEASE = "v3.4.1-geekaudio.12-stable"
ARCHIVE = "nvidia-macos-driver-3.4.1-nvk.tar.gz"
PROGRAM = stage.PLUGIN / "Contents/MacOS/NVMTLDriver"
SCRIPTS = ["install.sh", "Verify.command", "verify_webkit_runtime.sh", "lang/en.sh", "lang/zh.sh", "lang/vi.sh"]


def git(*args):
    return stage.run("git", "-C", ROOT, *args).stdout.strip()


def contents(root):
    return {p.relative_to(root): os.readlink(p) if p.is_symlink() else stage.digest(p)
            for p in root.rglob("*") if p.is_file() or p.is_symlink()}


def record(path, data):
    path.write_text(json.dumps(data, indent=2, sort_keys=True, ensure_ascii=False) + "\n")
    path.chmod(0o644)


def bundle(root, companion, external):
    stage.validate_links(root)
    stage.verify_manifest(root)
    original = contents(root)
    meta = root / "PACKAGE-IDENTITY.json"
    identity = json.loads(meta.read_bytes())
    stage.require(identity["source_commit"] == "52a4b9781299c11667c298ad5833ed7e0827e82b", "r11 source mismatch")
    stage.require(all(original[Path(k)] == h for k, h in identity["components_sha256"].items()), "r11 component mismatch")
    stage.require(not git("diff", "--name-only", BASE, "HEAD", "--", "plugin", "kexts", "nvk", "translator", "video"),
                  "the pinned r11 binary inputs have changed")
    stage.checked_encode_boost(root / PROGRAM, companion)
    stage.replace_file(companion, root / stage.ENCODE_BOOST)
    (root / stage.ENCODE_BOOST).chmod(0o755)
    for key in SCRIPTS:
        stage.replace_file(ROOT / "package" / key, root / key)
        (root / key).chmod(0o644 if key.startswith("lang/") else 0o755)
    stage.replace_file(ROOT / "docs/SAFARI-WEBGL.md", root / "Optional/NVWebKitFixup/README.md")
    stage.replace_file(ROOT / "docs/NVENC-DYNAMIC-BOOST.md", root / "Guides/NVENC-DYNAMIC-BOOST.md")
    guide = root / "READ-ME.md"
    guide.write_text(guide.read_text().replace("## Install\n", """## Install

Use the complete installer and reboot before checking the installed driver.
For WebKit with NVWebKitFixup, see [runtime verification](Optional/NVWebKitFixup/README.md#installed-runtime-checks).
For optional GA102 encoding, see [dynamic boost](Guides/NVENC-DYNAMIC-BOOST.md).
"""))
    stage.run("codesign", "--force", "--sign", "-", "--timestamp=none", root / stage.PLUGIN)
    stage.run("codesign", "--verify", "--deep", "--strict", root / stage.PLUGIN)
    stage.checked_encode_boost(root / PROGRAM, root / stage.ENCODE_BOOST)
    for key in (PROGRAM, stage.ENCODE_BOOST):
        stage.require(b"/Users/" not in (root / key).read_bytes(), "local build path in " + str(key))
    identity.update(source_commit=git("rev-parse", "HEAD"), source_dirty=False, release_tag=RELEASE,
                    base_source_commit=BASE, previous_source_commit=BASE, previous_archive_sha256=DONOR)
    for key in (PROGRAM, stage.ENCODE_BOOST):
        identity["components_sha256"][str(key)] = stage.digest(root / key)
    record(external, dict(base=BASE, archive_sha256=DONOR, release=RELEASE, source_commit=identity["source_commit"],
                          prior_manifest=original[Path("SHA256SUMS")], components=identity["components_sha256"],
                          installer={k:stage.digest(root / k) for k in SCRIPTS}))
    identity["detailed_build_record_sha256"] = stage.digest(external)
    record(meta, identity)
    stage.write_manifest(root)
    updated = contents(root)
    allowed = {Path(f) for f in SCRIPTS} | {PROGRAM, stage.ENCODE_BOOST, stage.PLUGIN / "Contents/_CodeSignature/CodeResources",
        Path("Optional/NVWebKitFixup/README.md"), Path("Guides/NVENC-DYNAMIC-BOOST.md"), Path("READ-ME.md"),
        Path("PACKAGE-IDENTITY.json"), Path("SHA256SUMS")}
    changed = {k for k in set(original) | set(updated) if original.get(k) != updated.get(k)}
    stage.require(changed <= allowed and not set(original) - set(updated), "unexpected package changes")
    for path in [stage.WINE, stage.ACCEL["15"].parent, stage.ACCEL["26"].parent]:
        stage.verify_manifest(root / path)
    stage.validate_modeset_abi(root)
    stage.validate_native_gld(root)
    stage.validate_video_runtime(root, inherited=True)
    print("Verified", len(updated), "files and links,", len(changed), "changed")


def clean(info):
    stage.require(not info.name.endswith("/.DS_Store") and not Path(info.name).name.startswith("._"), "Finder metadata")
    stage.require(info.isfile() or info.isdir() or info.issym(), "special file in package")
    info.uid = info.gid = info.mtime = 0
    info.uname, info.gname = "root", "wheel"
    info.pax_headers = {}
    return info


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("r11", type=Path)
    ap.add_argument("companion", type=Path)
    ap.add_argument("output", type=Path)
    args = ap.parse_args()
    stage.regular(args.r11)
    stage.require(stage.digest(args.r11) == DONOR, "expected the final r11 driver archive")
    stage.require(not git("status", "--porcelain"), "clean source required for a release build")
    git("merge-base", "--is-ancestor", BASE, "HEAD")
    args.output.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=args.output) as folder:
        folder = Path(folder)
        archive = folder / "source.tar.gz"
        shutil.copyfile(args.r11, archive)
        stage.require(stage.digest(archive) == DONOR, "donor changed during copy")
        subprocess.run(["/usr/bin/tar", "-xpf", archive, "-C", folder], check=True)
        target = folder / "pkgroot"
        bundle(target, args.companion, folder / "BUILD.json")
        with (folder / ARCHIVE).open("xb") as raw, gzip.GzipFile(filename="", fileobj=raw, mode="wb", mtime=0, compresslevel=6) as gz:
            with tarfile.open(fileobj=gz, mode="w|") as stream:
                stream.add(target, arcname="pkgroot", filter=clean)
        for name in ("BUILD.json", ARCHIVE):
            (folder / name).rename(args.output / name)
    print(stage.digest(args.output / ARCHIVE), ARCHIVE)


if __name__ == "__main__":
    main()
