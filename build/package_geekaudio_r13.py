import argparse
import gzip
import json
import plistlib
import shutil
import subprocess
import tarfile
import tempfile
from pathlib import Path

import stage_package as stage
from package_geekaudio_r12 import ARCHIVE, ROOT, clean, contents, git, record

BASE = "f3af5607427dd7727b8a07e4ba3932d89b354f0d"
SOURCE = "0718b8d1ca58ccc0957dd07197f43eb06f6e6b23"
DONOR = "036d4d72589319eb751f793f4fba72b8d2f80a3effc29788271543ad9c66ad5f"
RELEASE = "v3.4.1-geekaudio.13-stable"
KERNEL = {
    "fb": (stage.FRAMEBUFFER, "6749d91dc256262816ba5e06814e22ddac0e19c0cd78b253483792eab7017792"),
    "accel-15-a": (stage.ACCEL["15"], "dc958d77c7a14a146772f12705662b3dd0949ca5eb2ae0fed91bc5be410fd23f"),
    "accel-26-a": (stage.ACCEL["26"], "437718eb6a69b0ccd3fd939120af7565883dde4d4a755dbc793b993b990d35f9"),
}


def install_component(root, source, relative, expected):
    target = root / relative
    executable = Path("Contents/MacOS") / target.stem
    plist = Path("Contents/Info.plist")
    for name in (executable, plist):
        stage.regular(source / name)
    info = plistlib.loads((target / plist).read_bytes())
    if relative == stage.FRAMEBUFFER:
        personalities = info["IOKitPersonalities"]
        personalities["NVRMFBDesktop"] = dict(personalities["NVRMFB"],
                                               IOClass="NVRMAMDCompatFramebuffer", IOProbeScore=1100)
    with tempfile.TemporaryDirectory(dir=root.parent) as scratch:
        bundle = Path(scratch) / target.name
        for name in (executable, plist):
            (bundle / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source / name, bundle / name)
            (bundle / name).chmod(0o755 if name == executable else 0o644)
        stage.require(stage.digest(bundle / executable) == expected, "unrecognized build for " + str(relative))
        stage.preserve_kext_release_metadata(bundle, target)
        stage.require(plistlib.loads((bundle / plist).read_bytes()) == info, "unexpected kext metadata")
        for name in (executable, plist):
            stage.replace_file(bundle / name, target / name)
    stage.run("codesign", "--force", "--sign", "-", "--timestamp=none", target)
    stage.run("codesign", "--verify", "--strict", "--deep", target)
    stage.run("lipo", target / executable, "-verify_arch", "x86_64")
    stage.require(b"/Users/" not in (target / executable).read_bytes(), "local path in binary")
    return relative / executable


def bundle(root, builds, external):
    stage.validate_links(root)
    stage.verify_manifest(root)
    original = contents(root)
    metadata = root / "PACKAGE-IDENTITY.json"
    identity = json.loads(metadata.read_bytes())
    stage.require(identity["source_commit"] == BASE and identity["release_tag"] == "v3.4.1-geekaudio.12-stable",
                  "wrong release input")
    hashes = identity["components_sha256"]
    stage.require(all(original[Path(k)] == v for k, v in hashes.items()), "r12 component mismatch")
    paths = {Path("SHA256SUMS"), Path("PACKAGE-IDENTITY.json"), Path("Guides/HDR10-DESKTOP.md")}
    for key, (relative, expected) in KERNEL.items():
        destinations = [relative, stage.ACTIVE_ACCEL] if relative == stage.ACCEL["26"] else [relative]
        for dest in destinations:
            binary = install_component(root, builds / key / relative.name, dest, expected)
            hashes[str(binary)] = stage.digest(root / binary)
            paths.update((binary, dest / "Contents/Info.plist", dest / "Contents/_CodeSignature/CodeResources"))
    stage.require(contents(root / stage.ACTIVE_ACCEL) == contents(root / stage.ACCEL["26"]), "active NVAccel differs")
    for relative in stage.ACCEL.values():
        stage.write_manifest(root / relative.parent)
        paths.add(relative.parent / "SHA256SUMS")
    stage.replace_file(ROOT / "docs/HDR10-DESKTOP.md", root / "Guides/HDR10-DESKTOP.md")
    identity.update(source_commit=git("rev-parse", "HEAD"), previous_source_commit=BASE, base_source_commit=BASE,
                    release_tag=RELEASE, previous_archive_sha256=DONOR, source_dirty=False)
    record(external, dict(release=RELEASE, base=BASE, source_commit=identity["source_commit"],
                          archive_sha256=DONOR, prior_manifest=original[Path("SHA256SUMS")],
                          components=hashes, kernel_source=SOURCE, highdelay="f0ae3c692a533f4812f0de17064794f46ef5528b",
                          reference="nullmoth/nvidia-macos-driver#799@1f2e0d6feea092f2be0de53f2e817dd17aec96cc",
                          inputs={k: h for k, (_, h) in KERNEL.items()}))
    identity["detailed_build_record_sha256"] = stage.digest(external)
    record(metadata, identity)
    stage.write_manifest(root)
    updated = contents(root)
    changed = {k for k in set(original) | set(updated) if original.get(k) != updated.get(k)}
    stage.require(changed <= paths and not set(original) - set(updated), "unexpected package changes")
    stage.require(all(updated[Path(k)] == v for k, v in hashes.items()), "component mismatch")
    stage.validate_links(root)
    stage.validate_modeset_abi(root)
    stage.validate_native_gld(root)
    stage.validate_video_runtime(root, inherited=True)
    stage.verify_manifest(root / stage.WINE)
    print("Verified", len(updated), "entries,", len(changed), "changes")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("r12", type=Path)
    parser.add_argument("builds", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    stage.regular(args.r12)
    stage.require(not git("status", "--porcelain"), "clean tree required")
    git("merge-base", "--is-ancestor", BASE, SOURCE)
    git("merge-base", "--is-ancestor", SOURCE, "HEAD")
    stage.require(not git("diff", "--name-only", SOURCE, "HEAD", "--", "kexts"), "kernel inputs changed")
    stage.require(not git("diff", "--name-only", BASE, "HEAD", "--", "nvk", "video", "translator", "plugin", "package"),
                  "runtime inputs changed")
    args.output.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=args.output) as scratch:
        work = Path(scratch)
        donor = work / "source.tar.gz"
        shutil.copyfile(args.r12, donor)
        stage.require(stage.digest(donor) == DONOR, "expected verified revision 12")
        subprocess.run(["/usr/bin/tar", "-xpf", donor, "-C", work], check=True)
        bundle(work / "pkgroot", args.builds, work / "BUILD.json")
        with (work / ARCHIVE).open("xb") as raw, gzip.GzipFile(filename="", fileobj=raw, mode="wb", mtime=0, compresslevel=6) as gz:
            with tarfile.open(fileobj=gz, mode="w|") as stream:
                stream.add(work / "pkgroot", arcname="pkgroot", filter=clean)
        for name in ("BUILD.json", ARCHIVE):
            (work / name).rename(args.output / name)
    print(stage.digest(args.output / ARCHIVE), ARCHIVE)


if __name__ == "__main__":
    main()
