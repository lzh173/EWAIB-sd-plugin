"""Download the fixed SatDump release and extract only build-time SDK files."""
import argparse
import pathlib
import urllib.request
import zipfile

VERSION = '1.2.2'
BASE = f'https://github.com/SatDump/SatDump/releases/download/{VERSION}/'
p = argparse.ArgumentParser()
p.add_argument('platform', choices=['android', 'windows'])
p.add_argument('--output', default='build/ci-sdk')
a = p.parse_args()
root = pathlib.Path(a.output).resolve()
root.mkdir(parents=True, exist_ok=True)
asset = 'SatDump_Android_1.2.2.apk' if a.platform == 'android' else 'SatDump-Windows_x64_Portable.zip'
archive = root / asset
if not archive.exists():
    print('Downloading', BASE + asset, flush=True)
    urllib.request.urlretrieve(BASE + asset, archive)
with zipfile.ZipFile(archive) as z:
    if a.platform == 'android':
        for name in ('libsatdump_core.so', 'libsatdump_interface.so'):
            dst = root / 'arm64-v8a' / name
            dst.parent.mkdir(exist_ok=True)
            dst.write_bytes(z.read('lib/arm64-v8a/' + name))
    else:
        # Portable archives may contain a wrapping directory.
        for item in z.infolist():
            parts = pathlib.PurePosixPath(item.filename).parts
            start = next((i for i, s in enumerate(parts) if s in ('include', 'bin')), None)
            if item.is_dir():
                continue
            if start is None:
                if not item.filename.lower().endswith('.dll'):
                    continue
                rel = pathlib.PurePosixPath('bin', parts[-1])
            else:
                rel = pathlib.PurePosixPath(*parts[start:])
            dst = root / pathlib.Path(*rel.parts)
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(z.read(item))
print('SDK files ready:', root, flush=True)
