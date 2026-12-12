"""Download the fixed SatDump release and extract only build-time SDK files."""
import argparse
import pathlib
import urllib.request
import zipfile
import subprocess
import shutil

VERSION = '1.2.2'
BASE = f'https://github.com/SatDump/SatDump/releases/download/{VERSION}/'
p = argparse.ArgumentParser()
p.add_argument('platform', choices=['android', 'windows', 'linux'])
p.add_argument('--output', default='build/ci-sdk')
a = p.parse_args()
root = pathlib.Path(a.output).resolve()
root.mkdir(parents=True, exist_ok=True)
asset = {'android': 'SatDump_Android_1.2.2.apk',
         'windows': 'SatDump-Windows_x64_Portable.zip',
         'linux': 'satdump_1.2.2_ubuntu_24.04_amd64.deb'}[a.platform]
archive = root / asset
if not archive.exists():
    print('Downloading', BASE + asset, flush=True)
    urllib.request.urlretrieve(BASE + asset, archive)
if a.platform == 'linux':
    unpacked = root / 'deb-root'
    subprocess.run(['dpkg-deb', '-x', str(archive), str(unpacked)], check=True)
    libdir = root / 'lib'
    libdir.mkdir(exist_ok=True)
    for stem in ('satdump_core', 'satdump_interface'):
        matches = [p for p in unpacked.rglob('*') if p.is_file()
                   and p.name.startswith('lib' + stem + '.so')]
        if not matches:
            raise RuntimeError(f'Missing Linux library: {stem}')
        source = sorted(matches, key=lambda p: len(p.name))[0]
        shutil.copy2(source, libdir / (stem + '.so'))
    print('Linux SDK files ready:', root, flush=True)
    raise SystemExit(0)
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
