"""Verify all required renderer datasets without loading player data or the game."""
import argparse
import hashlib
import json
import re
from pathlib import Path


def verify(package, inventory):
    data = json.loads(inventory.read_text(encoding='utf-8-sig'))
    if data['schemaVersion'] != 1 or len(data['files']) != 56:
        raise ValueError('Incomplete renderer input inventory')
    seen = set()
    for row in data['files']:
        name = row['path']
        if (not re.fullmatch(r'natives/(?:appearance-reference\.bin|(?:face|brow|lash)-runtime-data\.bin|(?:faces|styles)/fg_a_\d{4}\.bin)', name)
                or name in seen or not re.fullmatch('[a-f0-9]{64}', row['sha256'])):
            raise ValueError('Invalid renderer input inventory')
        seen.add(name)
        path = package / name
        if path.stat().st_size != row['size']:
            raise ValueError('Renderer dataset has wrong size: ' + name)
        with path.open('rb') as stream:
            actual = hashlib.file_digest(stream, 'sha256').hexdigest()
        if actual != row['sha256']:
            raise ValueError('Renderer dataset has wrong hash: ' + name)
    if (sum(name.startswith('natives/faces/') for name in seen) != 18 or
            sum(name.startswith('natives/styles/') for name in seen) != 34):
        raise ValueError('Renderer dataset families are incomplete')
    if 'natives/appearance-reference.bin' not in seen:
        raise ValueError('Appearance reference is missing')
    print('PASS: all 56 required renderer inputs match')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('inventory', type=Path)
    args = parser.parse_args()
    verify(args.package, args.inventory)
