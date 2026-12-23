#!/usr/bin/env python3
"""Give a staged package every file NullMoth's nullmoth-nvidia-3.4.1.tar.gz has, at the same path.

match_release_layout.py <pkgroot> <official pkgroot> <parts dir> <NMXAudio build> <Vulkan loader version>

The files are this checkout's scripts and what build_fork_package.sh compiled into <parts dir>. Two are copied from the
official release because they have no public source: NMTrust.kext and NMTrustList.plist. install.sh activates none of
the kexts added here. Left out on purpose: ai/Hackintosh-cuda-*.zip (prebuilt, no RTX 20 support, refused by
package/check_package.sh; ai_install.sh downloads it on request) and the shader binaries under Resources/sass, which
the base package carries itself. The caller writes SHA256SUMS afterwards.
"""
import json
import shutil
import sys
from pathlib import Path

import package_zink
import stage_package as stage

HERE = Path(__file__).resolve().parents[1]
KEXTS = Path('Library/NullMoth/kexts')
NOT_CARRIED = 'ai/Hackintosh-cuda-'
LOADER = 'Library/GPUBundles/nvmtl/libvulkan.1.'
TRUST_SHA256 = {
    'Library/NullMoth/kexts/NMTrust.kext/Contents/MacOS/NMTrust':
        '2b7f9bd7e72fafbb5b209be0983c29853fd8548e5928c7a48bfa1ea46e694195',
    'Library/NullMoth/kexts/NMTrust.kext/Contents/Info.plist':
        '59fe8e8334cb56b566f3fce0fca6b25c9e31edb9bfdbdc0c79d99ba7ea3cf0a4',
    'Library/NullMoth/NMTrustList.plist':
        '3e60eda960f62c973985b576065e19dea8a44efd0f472b2078f0ac1a63766d6a',
}


def put(source, target, mode=0o644):
    stage.regular(source)
    stage.require(not target.exists() and not target.is_symlink(), 'already in the package: ' + str(target))
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    target.chmod(mode)


def put_kext(source, target):
    stage.bundle(source, target.stem)
    stage.require(not target.exists() and not target.is_symlink(), 'already in the package: ' + str(target))
    shutil.copytree(source, target)
    if not (target / 'Contents/_CodeSignature').exists():
        stage.run('codesign', '--force', '--sign', '-', '--timestamp=none', target)
    stage.run('codesign', '--verify', '--strict', target)


def missing(root, official):
    """Official files with no counterpart here. The Vulkan loader's name carries its own version."""
    return sorted(name for name in (str(p.relative_to(official)) for p in official.rglob('*') if not p.is_dir())
                  if not (root / name).exists() and not name.startswith(NOT_CARRIED)
                  and not (name.startswith(LOADER) and list(root.glob(LOADER + '[0-9]*.dylib'))))


def add(root, official, parts, audio, loader_version):
    stage.verify_manifest(official)
    stage.require((official / 'VERSION').read_text().strip() == '3.4.1', 'the reference is not the 3.4.1 release')
    audio_kext, _ = package_zink.verify_audio_build(audio)
    put_kext(audio_kext, root / 'Library/Extensions/NMXAudio.kext')
    for name in ('NMHDA', 'NMKbdBacklight', 'NMSMN'):
        put_kext(parts / name / (name + '.kext'), root / KEXTS / (name + '.kext'))
    for name in ('NMGopFB', 'NMIntelFB'):
        put_kext(root / 'Optional' / (name + '.kext'), root / KEXTS / (name + '.kext'))
    for name, expected in TRUST_SHA256.items():
        stage.require(stage.digest(official / name) == expected, 'unexpected ' + name)
        put(official / name, root / name, 0o755 if '/MacOS/' in name else 0o644)
    for name in ('boost_daemon.sh', 'fw_fetch.sh', 'safari_gpu_copy.sh'):
        put(HERE / 'package' / name, root / name, 0o755)
    put(root / 'Optional/GPU-Boost/nvmtl-boost', root / 'Library/NullMoth/boost/nvmtl-boost', 0o755)
    put(parts / 'ryzenadj/ryzenadj', root / 'Library/NullMoth/ryzenadj/ryzenadj', 0o755)
    loader = root / 'Library/GPUBundles/nvmtl/libvulkan.1.dylib'
    vulkan = root / 'Library/NullMoth/vulkan'
    put(loader, vulkan / 'libvulkan.1.dylib', 0o755)
    put(HERE / 'licenses/Vulkan-Loader-LICENSE.txt', vulkan / 'LICENSE.txt')
    put(HERE / 'package/vulkan-for-apps.sh', vulkan / 'vulkan-for-apps.sh', 0o755)
    loader.with_name(f'libvulkan.{loader_version}.dylib').symlink_to(loader.name)
    baseline = {
        'package_version': '3.4.1', 'previous_package_version': '3.4', 'runtime_minimum_macos': '15.5',
        'runtime_qualification': 'none: this build has not been booted or tested on a GPU',
        'paired_kexts': {name: {'sha256': stage.digest(root / f'Library/Extensions/{name}.kext/Contents/MacOS/{name}')}
                         for name in ('NVRM', 'NVRMFB', 'NVAccel', 'NVRMAGDC')},
        'scope': "Druboo666 fork of HighDelay's NVK driver with GeekAudio's 3.4.1 features. Not a NullMoth release.",
    }
    (root / 'BASELINE-IDENTITY.json').write_text(json.dumps(baseline, indent=2) + '\n')
    left = missing(root, official)
    stage.require(not left, 'still missing from the package:\n' + '\n'.join(left))


if __name__ == '__main__':
    stage.require(len(sys.argv) == 6, __doc__)
    add(*(Path(a).resolve(strict=True) for a in sys.argv[1:5]), sys.argv[5])
