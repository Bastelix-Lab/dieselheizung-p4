#!/usr/bin/env python3
"""Build the pinned ESP-Hosted C6 app locally; never accesses a serial port."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
OLD_230_SLOT_BYTES = 1536 * 1024


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_sources(source: Path, lock: dict) -> None:
    """Reject silently edited/updated vendor inputs before copying any source."""
    component_hash = (source / '.component_hash').read_text().strip()
    if component_hash != lock['component_hash']:
        raise ValueError('ESP-Hosted component version/hash differs from source-lock.json')
    actual = {
        p.relative_to(source).as_posix()
        for name in ('slave', 'common') for p in (source / name).rglob('*') if p.is_file()
    }
    if actual != set(lock['source_files']):
        raise ValueError('ESP-Hosted source file list differs from source-lock.json')
    for name, digest in lock['source_files'].items():
        if sha256(source / name) != digest:
            raise ValueError(f'ESP-Hosted source was modified: {name}')


def check_image(path: Path, expected_version: str) -> dict:
    data = path.read_bytes()
    if len(data) < 288 or len(data) > OLD_230_SLOT_BYTES:
        raise ValueError('C6 app must fit the original 2.3.0 1536 KiB OTA slot')
    if data[0] != 0xe9 or struct.unpack_from('<H', data, 12)[0] != 13:
        raise ValueError('Not an ESP32-C6 application image')
    if data[2] != 2 or data[3] != 0x20:
        raise ValueError('Unexpected flash header (expected DIO / 80 MHz / 4 MiB)')
    if struct.unpack_from('<I', data, 32)[0] != 0xabcd5432:
        raise ValueError('Missing ESP-IDF application descriptor')
    version = data[48:80].split(b'\0')[0].decode('ascii')
    project = data[80:112].split(b'\0')[0].decode('ascii')
    if version != expected_version or project != 'network_adapter':
        raise ValueError(f'Unexpected application identity: {project} / {version}')
    if not data[23] or hashlib.sha256(data[:-32]).digest() != data[-32:]:
        raise ValueError('C6 application trailing SHA256 does not match image contents')
    return {'chip': 'esp32c6', 'chip_id': 13, 'project': project,
            'version': version, 'bytes': len(data), 'sha256': sha256(path),
            'flash_mode': 'dio', 'flash_frequency_mhz': 80, 'flash_size_mb': 4,
            'legacy_2_3_slot_bytes': OLD_230_SLOT_BYTES,
            'legacy_2_3_slot_free_bytes': OLD_230_SLOT_BYTES - len(data),
            'app_only': True, 'changes_bootloader_or_partition_table': False}


def check_pinned_image(manifest: dict) -> None:
    pinned = json.loads((HERE / 'image-manifest.json').read_text())
    for key in ('chip_id', 'project', 'version', 'bytes', 'sha256'):
        if manifest[key] != pinned[key]:
            raise ValueError(f'Rebuilt C6 app differs from reviewed allowlist: {key}. '
                             'No artifact was accepted. Review inputs and rebuild; '
                             'never silently replace the P4 allowlist.')


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work-dir', type=Path, default=HERE / '.work')
    parser.add_argument('--output-dir', type=Path, default=HERE / 'dist')
    parser.add_argument('--check-only', type=Path, metavar='APP_BIN',
                        help='Validate an existing image; do not build')
    args = parser.parse_args()
    lock = json.loads((HERE / 'source-lock.json').read_text())
    if args.check_only:
        manifest = check_image(args.check_only, lock['version'])
        check_pinned_image(manifest)
        print(json.dumps(manifest, indent=2))
        return
    source = REPO / 'firmware' / 'managed_components' / 'espressif__esp_hosted'
    check_sources(source, lock)
    idf_path = Path(os.environ.get('IDF_PATH', ''))
    if not (idf_path / 'tools' / 'idf.py').is_file():
        raise ValueError('Activate the pinned ESP-IDF 5.5.5 environment first')
    commit = subprocess.check_output(['git', '-C', str(idf_path), 'rev-parse', 'HEAD'], text=True).strip()
    if commit != lock['idf_commit']:
        raise ValueError(f"Expected ESP-IDF commit {lock['idf_commit']}; got {commit}")
    work = args.work_dir.resolve()
    if work == Path('/') or work == REPO or REPO.is_relative_to(work):
        raise ValueError('Work directory must be a dedicated build directory')
    work.mkdir(parents=True, exist_ok=True)
    # Preserve build and managed-dependency caches for offline rebuilds. Never copy
    # build output into the repository's managed component directory.
    for name in ('slave', 'common'):
        shutil.copytree(source / name, work / name, dirs_exist_ok=True)
    slave = work / 'slave'
    shutil.copyfile(HERE / 'sdkconfig.defaults', slave / 'sdkconfig.p4-c6')
    locked_deps = (HERE / 'dependencies.lock').read_text().replace('${IDF_PATH}', str(idf_path))
    (slave / 'dependencies.lock').write_text(locked_deps)
    # A pre-existing sdkconfig overrides defaults. Always regenerate it, retaining
    # the dependency/build caches, to avoid carrying an earlier experimental mode.
    (slave / 'sdkconfig').unlink(missing_ok=True)
    env = os.environ.copy()
    env['IDF_COMPONENT_CHECK_NEW_VERSION'] = '0'
    cmd = [sys.executable, str(idf_path / 'tools' / 'idf.py'), '-C', str(slave),
           '-B', str(work / 'build'), '-DIDF_TARGET=esp32c6',
           '-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.p4-c6', 'build']
    subprocess.run(cmd, env=env, check=True)
    # Query IDF's own image reader in addition to our chip/size/digest checks.
    app = work / 'build' / 'network_adapter.bin'
    subprocess.run([sys.executable, '-m', 'esptool', '--chip', 'esp32c6', 'image_info', str(app)],
                   check=True, env=env)
    manifest = check_image(app, lock['version'])
    check_pinned_image(manifest)
    manifest.update({'esp_hosted_component_hash': lock['component_hash'],
                     'idf_version': lock['idf_version'], 'idf_commit': commit,
                     'transport': 'SDIO 4-bit / 40 MHz / streaming',
                     'bluetooth_controller': True,
                     'app_reproducible_build': True,
                     'source_lock_sha256': sha256(HERE / 'source-lock.json'),
                     'sdkconfig_sha256': sha256(work / 'slave' / 'sdkconfig'),
                     'dependencies_lock_sha256': sha256(HERE / 'dependencies.lock')})
    out = args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    filename = f"esp-hosted-c6-{lock['version']}-ota.bin"
    shutil.copyfile(app, out / filename)
    (out / f'{filename}.sha256').write_text(f"{manifest['sha256']}  {filename}\n")
    (out / 'image-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    shutil.copyfile(work / 'slave' / 'sdkconfig', out / 'sdkconfig')
    print(json.dumps(manifest, indent=2))
    print(f'Prepared local C6 OTA app: {out / filename}')
    print('No device has been contacted. Bootloader/partition table are not update artifacts.')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        raise SystemExit(str(exc)) from exc
