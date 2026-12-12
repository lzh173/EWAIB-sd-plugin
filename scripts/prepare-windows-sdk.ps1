#Requires -Version 5.1
<#
.SYNOPSIS
Prepare x64 MSVC import libraries from the SatDump portable SDK.
.DESCRIPTION
Run from any directory. Defaults are relative to the repository, not the shell.
Requires Python 3 and MSVC dumpbin.exe/lib.exe (Developer PowerShell, or vswhere).
The portable download/extraction remains owned by prepare-ci-sdk.py windows.
Only build/ci-sdk is populated; SatDump source headers must be supplied by CMake.
FFTW's header is pinned to its upstream 3.3.10 tag. VOLK headers are generated
from a caller-provided gnuradio/volk v3.1.2 checkout (pip install mako==1.3.10).
No native VOLK build, cpu_features submodule, or hand-written shim is needed.
.EXAMPLE
./scripts/prepare-windows-sdk.ps1
.EXAMPLE
./scripts/prepare-windows-sdk.ps1 -SkipDownload -SdkRoot D:/existing/sdk
#>
[CmdletBinding()]
param(
    [string]$SdkRoot = (Join-Path $PSScriptRoot '../build/ci-sdk'),
    [string]$VolkSource = (Join-Path $PSScriptRoot '../build/volk-source'),
    [string]$Python = '',
    [string]$Dumpbin = '',
    [string]$LibExe = '',
    [switch]$SkipDownload
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$SdkRoot = [IO.Path]::GetFullPath($SdkRoot)
$VolkSource = [IO.Path]::GetFullPath($VolkSource)
if (-not (Test-Path -LiteralPath (Join-Path $VolkSource 'gen/volk_tmpl_utils.py'))) {
    throw "VOLK source missing at $VolkSource. Checkout gnuradio/volk tag v3.1.2 there and install mako==1.3.10."
}

if (-not $Python) {
    # Prefer the Python launcher over the Windows Store python.exe alias locally.
    $cmd = Get-Command py.exe -ErrorAction SilentlyContinue
    if (-not $cmd) { $cmd = Get-Command python.exe -ErrorAction Stop }
    $Python = $cmd.Source
}
$pythonArgs = @()
if ([IO.Path]::GetFileNameWithoutExtension($Python) -eq 'py') { $pythonArgs = @('-3') }

# Honor an initialized MSVC environment first; use the latest x64 tools otherwise.
if (-not $Dumpbin) {
    $cmd = Get-Command dumpbin.exe -ErrorAction SilentlyContinue
    if ($cmd) { $Dumpbin = $cmd.Source }
}
if (-not $LibExe) {
    $cmd = Get-Command lib.exe -ErrorAction SilentlyContinue
    if ($cmd) { $LibExe = $cmd.Source }
}
if (-not $Dumpbin -or -not $LibExe) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($LASTEXITCODE -ne 0) { throw 'vswhere failed.' }
        if ($vs) {
            $tools = Get-ChildItem (Join-Path $vs 'VC/Tools/MSVC') -Directory |
                Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
            if ($tools) {
                $toolDir = Join-Path $tools.FullName 'bin/Hostx64/x64'
                if (-not $Dumpbin) { $Dumpbin = Join-Path $toolDir 'dumpbin.exe' }
                if (-not $LibExe) { $LibExe = Join-Path $toolDir 'lib.exe' }
            }
        }
    }
}
foreach ($tool in @($Dumpbin, $LibExe)) {
    if (-not $tool -or -not (Test-Path -LiteralPath $tool -PathType Leaf)) {
        throw 'MSVC tools not found. Use Developer PowerShell or pass -Dumpbin and -LibExe.'
    }
}
if (-not $SkipDownload) {
    & $Python @pythonArgs (Join-Path $PSScriptRoot 'prepare-ci-sdk.py') windows --output $SdkRoot
    if ($LASTEXITCODE -ne 0) { throw 'Portable SDK preparation failed.' }
}

# Fetch with PowerShell on Windows (its TLS/proxy handling is more reliable than
# Python on some corporate runners); the embedded Python validates the content.
$fftwHeader = Join-Path $SdkRoot 'include/fftw3.h'
if (-not (Test-Path -LiteralPath $fftwHeader -PathType Leaf)) {
    New-Item -ItemType Directory -Force -Path (Split-Path $fftwHeader) | Out-Null
    Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/FFTW/fftw3/fftw-3.3.10/api/fftw3.h' -OutFile $fftwHeader
}

# A standard-library PE parser avoids guessing DATA from symbol spelling or from
# dumpbin's human-readable section names. dumpbin reports are retained for audit.
$prepare = @'
import hashlib
import json
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import urllib.request
import zipfile

root = pathlib.Path(sys.argv[1]).resolve()
dumpbin, librarian = sys.argv[2:4]
volk_source = pathlib.Path(sys.argv[4]).resolve()
libdir = root / 'lib'
incdir = root / 'include'
libdir.mkdir(parents=True, exist_ok=True)
incdir.mkdir(parents=True, exist_ok=True)


def locate_dll(name):
    matches = sorted(p for p in root.rglob('*') if p.is_file() and p.name.lower() == name)
    # Older prepare-ci-sdk.py only extracted include/ and bin/; recover root or
    # wrapper DLLs from its cached portable without another download/extraction.
    if not matches:
        archive = root / 'SatDump-Windows_x64_Portable.zip'
        if archive.is_file():
            with zipfile.ZipFile(archive) as z:
                members = [i for i in z.infolist() if not i.is_dir()
                           and pathlib.PurePosixPath(i.filename.replace('\\', '/')).name.lower() == name]
                if len(members) != 1:
                    raise RuntimeError(f'{archive}: expected one {name}, found {len(members)}')
                dest = root / 'bin' / name
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(z.read(members[0]))
                matches = [dest]
    if not matches:
        raise RuntimeError(f'Missing {name} beneath {root}; run without -SkipDownload')
    hashes = {hashlib.sha256(p.read_bytes()).hexdigest() for p in matches}
    if len(hashes) != 1:
        raise RuntimeError(f'Conflicting copies of {name}: {matches}')
    return matches[0]


def run_tool(args, report=None):
    result = subprocess.run([str(a) for a in args], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, check=False)
    if report:
        report.write_bytes(result.stdout)
    if result.returncode:
        raise RuntimeError(f'{args[0]} failed ({result.returncode}): '
                           + result.stdout.decode(errors='replace'))
    return result.stdout.decode(errors='replace')


def read_exports(path):
    image = path.read_bytes()
    def u16(o): return struct.unpack_from('<H', image, o)[0]
    def u32(o): return struct.unpack_from('<I', image, o)[0]
    if image[:2] != b'MZ':
        raise RuntimeError(f'Not a PE image: {path}')
    pe = u32(0x3c)
    if image[pe:pe + 4] != b'PE\0\0' or u16(pe + 4) != 0x8664:
        raise RuntimeError(f'Expected AMD64 PE image: {path}')
    opt = pe + 24
    if u16(opt) != 0x20b or u32(opt + 108) < 1:
        raise RuntimeError(f'Expected PE32+ image with an export directory: {path}')
    export_rva, export_size = u32(opt + 112), u32(opt + 116)
    if not export_rva or not export_size:
        raise RuntimeError(f'No exports: {path}')
    section_offset = opt + u16(pe + 20)
    sections = []
    for i in range(u16(pe + 6)):
        s = section_offset + i * 40
        sections.append((u32(s + 12), u32(s + 8), u32(s + 16), u32(s + 20), u32(s + 36)))
    def offset(rva):
        for va, virtual_size, raw_size, raw_offset, flags in sections:
            if va <= rva < va + max(virtual_size, raw_size):
                delta = rva - va
                if delta >= raw_size:
                    raise RuntimeError(f'RVA {rva:x} has no file contents')
                return raw_offset + delta
        raise RuntimeError(f'Unmapped RVA {rva:x}')
    def cstring(rva):
        start = offset(rva)
        return image[start:image.index(b'\0', start)].decode('ascii')
    e = offset(export_rva)
    base, nfunc, nname = u32(e + 16), u32(e + 20), u32(e + 24)
    functions = offset(u32(e + 28))
    names = {}
    if nname:
        name_table, ord_table = offset(u32(e + 32)), offset(u32(e + 36))
        for i in range(nname):
            index = u16(ord_table + 2 * i)
            if index >= nfunc:
                raise RuntimeError('Invalid export ordinal index')
            names.setdefault(index, []).append(cstring(u32(name_table + 4 * i)))
    exports = []
    for i in range(nfunc):
        rva = u32(functions + 4 * i)
        if not rva:
            continue
        if export_rva <= rva < export_rva + export_size:
            # A forwarder string has no local section from which to infer type.
            raise RuntimeError(f'Forwarded export {names.get(i, [base+i])}: '
                               f'{cstring(rva)}; cannot safely infer DATA')
        section = next((s for s in sections if s[0] <= rva < s[0] + max(s[1], s[2])), None)
        if section is None:
            raise RuntimeError(f'Export RVA {rva:x} has no section')
        is_data = not bool(section[4] & 0x20000000)  # IMAGE_SCN_MEM_EXECUTE
        for name in names.get(i, [None]):
            if name is not None and (not name or any(c.isspace() or c in '\"=;' for c in name)):
                raise RuntimeError(f'Unsupported export name: {name!r}')
            exports.append((name, base + i, rva, is_data))
    return exports


# Generate upstream public headers directly: configure-only would merely register
# custom commands in VOLK 3.1.2. No cpu_features submodule or native build needed.
cmake_text = (volk_source / 'CMakeLists.txt').read_text(encoding='utf-8')
for field, value in (('MAJOR', 3), ('MINOR', 1), ('MAINT', 2)):
    if not re.search(r'set\(VERSION_INFO_' + field + r'_VERSION\s+' + str(value) + r'\)', cmake_text):
        raise RuntimeError('Expected gnuradio/volk v3.1.2 source')
volk_headers = incdir / 'volk'
volk_headers.mkdir(parents=True, exist_ok=True)
for source in (volk_source / 'include' / 'volk').glob('*.h'):
    shutil.copyfile(source, volk_headers / source.name)
for name in ('volk', 'volk_typedefs', 'volk_config_fixed'):
    run_tool([sys.executable, volk_source / 'gen' / 'volk_tmpl_utils.py',
              '--input', volk_source / 'tmpl' / (name + '.tmpl.h'),
              '--output', volk_headers / (name + '.h')])
version_header = (volk_source / 'include' / 'volk' / 'volk_version.h.in').read_text(encoding='utf-8')
for key, value in dict(VERSION_INFO_MAJOR_VERSION=3, VERSION_INFO_MINOR_VERSION=1,
                       VERSION_INFO_MAINT_VERSION=2, VOLK_VERSION_DECIMAL=30102).items():
    version_header = version_header.replace('@' + key + '@', str(value))
if re.search(r'@[A-Z_]+@', version_header):
    raise RuntimeError('Unresolved VOLK version header substitution')
(volk_headers / 'volk_version.h').write_text(version_header, encoding='utf-8')
print(f'VOLK 3.1.2 headers: {volk_headers}', flush=True)

summary = []
for dllname in ('satdump_core.dll', 'fftw3f.dll'):
    dll = locate_dll(dllname)
    stem = dll.stem
    run_tool([dumpbin, '/nologo', '/headers', dll], libdir / (stem + '.headers.txt'))
    export_text = run_tool([dumpbin, '/nologo', '/exports', dll], libdir / (stem + '.exports.txt'))
    exports = read_exports(dll)
    if not exports:
        raise RuntimeError(f'Empty export table: {dll}')
    # Verify ordinal/RVA pairs against dumpbin /exports; do not parse decorated
    # names out of demangled display text or assume all exports are functions.
    observed = {(int(m[1]), int(m[2], 16)) for m in re.finditer(
        r'^\s*(\d+)\s+[0-9A-Fa-f]+\s+([0-9A-Fa-f]{8,16})\s+', export_text, re.M)}
    expected = {(ordinal, rva) for _, ordinal, rva, _ in exports}
    if not expected.issubset(observed):
        raise RuntimeError(f'dumpbin/PE export mismatch for {dll}')
    lines = [f'LIBRARY "{dll.name}"', 'EXPORTS']
    for name, ordinal, rva, is_data in exports:
        entry = f'    {name} @{ordinal}' if name is not None else f'    __ordinal_{ordinal} @{ordinal} NONAME'
        lines.append(entry + (' DATA' if is_data else ''))
    definition = libdir / (stem + '.def')
    definition.write_text('\n'.join(lines) + '\n', encoding='ascii')
    library = libdir / (stem + '.lib')
    run_tool([librarian, '/nologo', '/machine:x64', f'/def:{definition}', f'/out:{library}'])
    if not library.is_file() or library.stat().st_size == 0:
        raise RuntimeError(f'Import library was not created: {library}')
    data_count = sum(item[3] for item in exports)
    result = dict(dll=str(dll), library=str(library), exports=len(exports),
                  functions=len(exports)-data_count, data=data_count,
                  dll_sha256=hashlib.sha256(dll.read_bytes()).hexdigest())
    summary.append(result)
    print(f'{dll.name}: {result["functions"]} functions, {data_count} DATA -> {library}', flush=True)

url = 'https://raw.githubusercontent.com/FFTW/fftw3/fftw-3.3.10/api/fftw3.h'
header_path = incdir / 'fftw3.h'
if header_path.is_file():
    header = header_path.read_bytes()
else:
    with urllib.request.urlopen(url, timeout=60) as response:
        header = response.read()
    header_path.write_bytes(header)
if b'FFTW_DEFINE_API' not in header or b'fftwf' not in header:
    raise RuntimeError('Unexpected FFTW header content')
(root / 'windows-sdk.json').write_text(json.dumps(dict(libraries=summary, fftw_header_url=url,
    fftw_header_sha256=hashlib.sha256(header).hexdigest()), indent=2) + '\n', encoding='utf-8')
print(f'FFTW 3.3.10 header: {incdir / "fftw3.h"}', flush=True)
'@
$prepare | & $Python @pythonArgs - $SdkRoot $Dumpbin $LibExe $VolkSource
if ($LASTEXITCODE -ne 0) { throw 'Windows import library generation failed.' }
Write-Host "Windows SDK ready: $SdkRoot"
