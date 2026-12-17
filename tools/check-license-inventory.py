#!/usr/bin/env python3
"""Verify the frozen license evidence, not the legality of a new release.

This checks notice hashes, dependency lock and available reference binaries.
It does not classify new dependencies or approve changes to source/build flags.
"""
from pathlib import Path
import hashlib
import json
import sys

ROOT = Path(__file__).resolve().parents[1]
INVENTORY = ROOT / 'docs/research/library-inventory-test7.json'


def check(root=ROOT, inventory=INVENTORY):
    data = json.loads(inventory.read_text())
    errors = []
    checks = [(item['file'], item['sha256']) for item in data['license_files']]
    checks.extend([
        ('firmware/dependencies.lock', data['dependencies_lock_sha256']),
        ('docs/THIRD_PARTY_NOTICES.txt', data['notices_sha256']),
    ])
    for name, expected in checks:
        path = root / name
        if not path.is_file():
            errors.append(f'Fehlt: {name}')
        elif hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            errors.append(f'Geändert seit der Lizenzprüfung: {name}')

    available = 0
    for item in data['artifacts']:
        path = root / item['path']
        if not path.exists():
            print(f'SKIP: Referenz-Binärdatei lokal nicht vorhanden: {item["path"]}')
            continue
        available += 1
        if hashlib.sha256(path.read_bytes()).hexdigest() != item['sha256']:
            errors.append(f'Anderer Build; Prüfung aktualisieren: {item["path"]}')

    if errors:
        print('\n'.join(errors), file=sys.stderr)
        return 1
    print(f'OK: {len(checks)} Lizenz-/Bestandsdateien; '
          f'{available} von {len(data["artifacts"])} Referenz-Binärdateien geprüft.')
    print('Gilt nur für den dokumentierten P4-Test7-Build. '
          'Neue Quellen, Komponenten oder Build-Optionen benötigen eigene Prüfung.')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(check())
    except (OSError, ValueError, KeyError) as exc:
        sys.exit(f'Lizenzbestand konnte nicht geprüft werden: {exc}')
