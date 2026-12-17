#!/usr/bin/env python3
"""Host-side tests for artifact identity/integrity and locked build inputs."""
import hashlib
import json
from pathlib import Path
import re
import struct
import tempfile
import unittest

import build


class ImageValidationTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / 'test.bin'
        self.data = bytearray(320)
        self.data[0] = 0xe9
        self.data[2:4] = b'\x02\x20'
        struct.pack_into('<H', self.data, 12, 13)
        self.data[23] = 1
        struct.pack_into('<I', self.data, 32, 0xabcd5432)
        self.data[48:55] = b'2.12.11'
        self.data[80:95] = b'network_adapter'

    def write(self):
        self.path.write_bytes(self.data + hashlib.sha256(self.data).digest())

    def test_image_identity(self):
        self.write()
        out = build.check_image(self.path, '2.12.11')
        self.assertEqual(out['chip_id'], 13)
        self.assertEqual(out['project'], 'network_adapter')
        self.assertEqual(out['bytes'], 352)

    def test_wrong_chip(self):
        struct.pack_into('<H', self.data, 12, 18)  # P4 instead of C6
        self.write()
        with self.assertRaisesRegex(ValueError, 'ESP32-C6'):
            build.check_image(self.path, '2.12.11')

    def test_wrong_flash_mode(self):
        self.data[2] = 0  # QIO instead of reviewed DIO
        self.write()
        with self.assertRaisesRegex(ValueError, 'flash header'):
            build.check_image(self.path, '2.12.11')

    def test_wrong_version(self):
        self.data[48:55] = b'2.13.00'
        self.write()
        with self.assertRaisesRegex(ValueError, 'identity'):
            build.check_image(self.path, '2.12.11')

    def test_missing_app_descriptor(self):
        self.data[32] = 0
        self.write()
        with self.assertRaisesRegex(ValueError, 'descriptor'):
            build.check_image(self.path, '2.12.11')

    def test_corrupted_digest(self):
        self.write()
        corrupt = bytearray(self.path.read_bytes())
        corrupt[-1] ^= 1
        self.path.write_bytes(corrupt)
        with self.assertRaisesRegex(ValueError, 'SHA256'):
            build.check_image(self.path, '2.12.11')

    def test_legacy_slot_overflow(self):
        self.path.write_bytes(b'\0' * (build.OLD_230_SLOT_BYTES + 1))
        with self.assertRaisesRegex(ValueError, '1536 KiB'):
            build.check_image(self.path, '2.12.11')

    def test_valid_different_image_not_whitelisted(self):
        self.write()
        manifest = build.check_image(self.path, '2.12.11')
        with self.assertRaisesRegex(ValueError, 'allowlist'):
            build.check_pinned_image(manifest)


class SourceLockTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.source = Path(self.temp.name)
        (self.source / 'slave').mkdir()
        (self.source / 'common').mkdir()
        (self.source / 'slave' / 'source.c').write_text('pinned input\n')
        (self.source / '.component_hash').write_text('componenthash\n')
        self.lock = {'component_hash': 'componenthash', 'source_files': {
            'slave/source.c': build.sha256(self.source / 'slave' / 'source.c')}}

    def test_pinned_sources_accepted(self):
        build.check_sources(self.source, self.lock)

    def test_changed_source_rejected(self):
        (self.source / 'slave' / 'source.c').write_text('modified input\n')
        with self.assertRaisesRegex(ValueError, 'modified'):
            build.check_sources(self.source, self.lock)

    def test_added_source_rejected(self):
        (self.source / 'common' / 'extra.c').write_text('unexpected file\n')
        with self.assertRaisesRegex(ValueError, 'file list'):
            build.check_sources(self.source, self.lock)

    def test_component_upgrade_rejected(self):
        (self.source / '.component_hash').write_text('new version\n')
        with self.assertRaisesRegex(ValueError, 'version/hash'):
            build.check_sources(self.source, self.lock)


class ReviewedManifestTests(unittest.TestCase):
    def test_c_header_matches_reviewed_manifest(self):
        manifest = json.loads((build.HERE / 'image-manifest.json').read_text())
        header = (build.HERE / 'c6_image_manifest.h').read_text()
        version = re.search(r'#define C6_IMAGE_VERSION "([^\"]+)"', header)[1]
        sha = re.search(r'#define C6_IMAGE_SHA256 "([^\"]+)"', header)[1]
        size = int(re.search(r'#define C6_IMAGE_SIZE UINT32_C\((\d+)\)', header)[1])
        digest_bytes = bytes(int(x, 16) for x in re.findall(r'0x([0-9a-f]{2})', header))
        self.assertEqual(version, manifest['version'])
        self.assertEqual(size, manifest['bytes'])
        self.assertEqual(sha, manifest['sha256'])
        self.assertEqual(digest_bytes.hex(), manifest['sha256'])

    def test_bundled_firmware_when_present(self):
        path = build.HERE / 'dist' / 'esp-hosted-c6-2.12.11-ota.bin'
        if not path.exists():
            self.skipTest('Build artifact is intentionally not stored in Git')
        result = build.check_image(path, '2.12.11')
        build.check_pinned_image(result)
        self.assertLessEqual(result['bytes'], 1536 * 1024)


if __name__ == '__main__':
    unittest.main(verbosity=2)
