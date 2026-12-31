#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Stage Xiaomi 13 (fuxi) CS35L41 speaker Protection firmware and tuning for the Data addon."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil

DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or Path(__file__).resolve().parents[1]).resolve()


def pinned_files() -> dict[str, tuple[int, str]]:
    spec = importlib.util.spec_from_file_location('_fuxi_extract_fw', DEVICE / 'scripts/extract-fuxi-firmware.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return {name: module.PINNED_FILES[f'cs35l41/{name}'] for name in module.AMP_FILES}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--source', type=Path, default=DEVICE / '.cache/firmware/fuxi/cs35l41',
                        help='Directory with the extracted amplifier files')
    args = parser.parse_args()

    header = (DEVICE / 'package/AudioFirmware.h').read_text()
    m = re.search(r'#define FUXI_AUDIO_FIRMWARE_PREFIX "([^"]+)"', header)
    if not m:
        raise SystemExit('Missing FUXI_AUDIO_FIRMWARE_PREFIX in package/AudioFirmware.h')
    prefix = m.group(1)

    source = args.source.expanduser().resolve()
    out = args.output.resolve()
    dest_dir = out / prefix
    dest_dir.mkdir(parents=True, exist_ok=True)
    files = {}
    for name, (size, sha256) in pinned_files().items():
        src = source / name
        if not src.is_file():
            raise SystemExit(f'Missing fuxi amplifier firmware {src} '
                             '(run scripts/download-fuxi-firmware.py && scripts/extract-fuxi-firmware.py)')
        blob = src.read_bytes()
        digest = hashlib.sha256(blob).hexdigest()
        if len(blob) != size or digest != sha256:
            raise SystemExit(f'{name} mismatch: got {len(blob)} B sha256={digest}, want {size} B sha256={sha256}')
        shutil.copy2(src, dest_dir / name)
        (dest_dir / name).chmod(0o644)
        files[name] = {'bytes': size, 'sha256': digest}

    report = {'staged': True, 'firmware_prefix': prefix, 'directory': prefix, 'files': files}
    (out / 'report.json').write_text(json.dumps(report, indent=2) + '\n')
    print(f'Staged fuxi amplifier firmware: {dest_dir} ({len(files)} files)')


if __name__ == '__main__':
    main()
