"""Build an allowlisted KL2 release payload; never reads local user settings."""
from __future__ import annotations
import argparse
import configparser
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import subprocess
import struct
import zipfile

RUNTIME = (
    'LaunchVR.exe', 'KaneLynch2VR.dll', 'KaneLynch2VRHost.exe', 'KaneLynch2VRSettings.exe',
    'THIRD-PARTY-AUDIO.txt', 'OPENVR-LICENSE',
    'renderer-dxvk-x86/d3d9.dll', 'renderer-dxvk-x86/LICENSE', 'renderer-dxvk-x86/provenance.json',
    'renderer-d3d9on12-x86/d3d9.dll', 'renderer-d3d9on12-x86/NOTICE.txt',
    'renderer-d3d9on12-x86/MINHOOK-LICENSE.txt', 'renderer-d3d9on12-x86/provenance.json',
)
OPENXR = ('KaneLynch2OpenXRHost.exe', 'openxr_loader.dll', 'OPENXR-LICENSE', 'JSONCPP-LICENSE')
DOCS = ('README.md', 'INSTALLATION.md', 'CONTROLS.md', 'KNOWN-ISSUES.md', 'THIRD-PARTY-NOTICES.md')
RECORD = ('Record-KaneLynch2-VR.cmd','tools-read/record-vr.py','RECORDING.md')
SUPPORT = ('Collect-KL2-Diagnostics.ps1', 'Collect-KL2-Diagnostics.cmd')
LICENSES = ('MinHook-LICENSE.txt', 'Oculus-SDK-LICENSE.txt', 'LLVM-LICENSE.txt',
            'libcxx-LICENSE.txt', 'libcxxabi-LICENSE.txt', 'libunwind-LICENSE.txt',
            'compiler-rt-LICENSE.txt', 'MinGW-w64-runtime-LICENSE.txt', 'winpthreads-LICENSE.txt')
PERSONAL = re.compile(r'(?i)[A-Z]:[\\/]+(?:Users[\\/]+[^\\/\x00\r\n]+|SteamLibrary[\\/])')
FORBIDDEN = re.compile(r'(?i)(?:record|performance|\.log$|\.jsonl$|status\.json$|\.mp4$|\.dmp$|^tools-read/|^docs/history/)')

def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()

def checked(root: Path, name: str) -> bytes:
    if not name or '\\' in name or ':' in name or PurePosixPath(name).is_absolute() or any(p in ('', '.', '..') for p in name.split('/')):
        raise ValueError('Unsafe relative release input: ' + name)
    path = root.joinpath(*name.split('/'))
    if not path.is_file():
        raise ValueError('Missing regular release input: ' + name)
    for component in (path, *path.parents):
        if component == root.parent:
            break
        if component.is_symlink() or getattr(component.stat(follow_symlinks=False), 'st_file_attributes', 0) & 0x400:
            raise ValueError('Linked/reparse release input: ' + name)
    if not path.is_file() or not path.resolve().is_relative_to(root.resolve()):
        raise ValueError('Missing regular release input: ' + name)
    data = path.read_bytes()
    if not data:
        raise ValueError('Empty release input: ' + name)
    return data

def private_path(data: bytes) -> bool:
    return any(PERSONAL.search(data.decode(encoding, errors='ignore')) for encoding in ('utf-8', 'utf-16-le'))

def machine(data: bytes) -> int:
    if len(data)<64 or data[:2]!=b'MZ':raise ValueError('Runtime is not a Windows PE image')
    offset=struct.unpack_from('<I',data,60)[0]
    if offset>len(data)-6 or data[offset:offset+4]!=b'PE\0\0':raise ValueError('Invalid runtime PE header')
    return struct.unpack_from('<H',data,offset+4)[0]

def defaults(root: Path) -> bytes:
    name = 'vr-release.ini' if (root/'vr-release.ini').exists() else 'vr.ini'
    raw = checked(root, name)
    text = raw.decode('utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'utf-8-sig')
    config = configparser.ConfigParser(interpolation=None, strict=False)
    config.optionxform = str
    config.read_string(text)
    # Distributed defaults are source-owned, never copied from a played dist.
    for section, key, value in (
        ('Diagnostics', 'ReleaseMode', '1'), ('Diagnostics', 'EnableLogging', '0'), ('Diagnostics', 'PerformanceLogging', '0'),
        ('Diagnostics', 'MarketVisibilityTrace', '0'), ('Diagnostics', 'ShaderProjectionProbe', '0'),
        ('Launcher', 'RecorderEnabled', '0'), ('VR', 'RenderProbe', '0'), ('VR', 'ProfileTiming', '0'),
        ('Logging', 'StatusLogging', '0'),
        ('VR', 'CaptureWithoutHost', '0'), ('VR', 'NativeReticle', '0'), ('VR', 'ForcePanel', '0'),
        ('Hands', 'DebugAimCompare', '0'),
    ):
        if not config.has_section(section): config.add_section(section)
        config.set(section, key, value)
    # Machine-local overrides must never enter the portable package.
    for section, key in [('Launcher','GameExe'), ('Launcher','GamePath'), ('Connection','RuntimeJson')]:
        if config.has_section(section): config.set(section,key,'')
    from io import StringIO
    output=StringIO(); config.write(output, space_around_delimiters=False)
    return b'\xff\xfe'+output.getvalue().replace('\n','\r\n').encode('utf-16-le')

def stage(root: Path, package: Path, output: Path, version: str, guard: Path | None = None, *, allow_meta_only_fixture=False) -> dict:
    root, package, output = (Path(p).absolute() for p in (root, package, output))
    if not re.fullmatch(r'\d+(?:\.\d+){2,3}',version) or any(int(n)>65535 for n in version.split('.')):
        raise ValueError('Invalid numeric version')
    if output.exists() or output.is_symlink():
        raise ValueError('Choose a new release staging directory')
    if output.resolve().is_relative_to(package.resolve()) or package.resolve().is_relative_to(output.resolve()):
        raise ValueError('Release output must be separate from the runtime input')
    ready=json.loads(checked(package,'package-ready.json').decode('utf-8-sig'))
    if ready.get('schema') != 1 or ready.get('graphicsChecked') is not True or ready.get('version') != version:
        raise ValueError('Only the matching fully checked package may be released')
    files={}
    for name in RUNTIME:
        data=checked(package,name)
        if name in ready.get('files',{}) and digest(data) != ready['files'][name]:
            raise ValueError('Runtime differs from ready manifest: '+name)
        files[name]=data
    for name in RUNTIME[:4]:
        if ready.get('files',{}).get(name) != digest(files[name]):
            raise ValueError('Ready manifest lacks a core binary: '+name)
    if not allow_meta_only_fixture:
        dxvk=json.loads(checked(root,'vendor/dxvk-x86/provenance.json').decode('utf-8-sig'))
        on12=json.loads(checked(root,'vendor/d3d9on12-x86/provenance.json').decode('utf-8-sig'))
        for name,expected in [('renderer-dxvk-x86/d3d9.dll',dxvk['files']['d3d9.dll']),('renderer-d3d9on12-x86/d3d9.dll',on12['dllSha256'])]:
            if digest(files[name])!=expected:raise ValueError('Renderer differs from pinned release input: '+name)
    if (version+'-kane-lynch2-vr').encode() not in files['KaneLynch2VR.dll']:
        raise ValueError('Runtime version differs from release version')
    have_xr=(package/OPENXR[0]).is_file()
    if have_xr:
        for name in OPENXR:
            files[name]=checked(package,name)
            if name.lower().endswith(('.exe','.dll')) and ready.get('files',{}).get(name)!=digest(files[name]):
                raise ValueError('OpenXR runtime differs from checked package: '+name)
    elif any((package/name).exists() for name in OPENXR[1:]):
        raise ValueError('Incomplete OpenXR feature payload')
    elif not allow_meta_only_fixture:
        raise ValueError('A public release requires the complete OpenXR runtime payload')
    files['vr.ini']=defaults(root)
    files['launcher.ini']=b'\xff\xfe'+'[Launcher]\r\nGameExe=\r\n'.encode('utf-16-le')
    for name in ('Launch-KaneLynch2-VR.cmd', 'KaneLynch2VRSettings.cmd'):
        files[name] = checked(root, name)
    files['LICENSE']=checked(root,'LICENSE')
    for name in DOCS:
        folder = 'installer/docs/' if name == 'README.md' else 'docs/'
        source = name + '.in' if name == 'README.md' else name
        files[name] = checked(root, folder + source).replace(b'{version}', version.encode('ascii'))
    # Ship only the source-owned export tool, never a previous user's archive.
    for name in SUPPORT+RECORD: files[name]=checked(root,name)
    # Only publish the checked binary receipt, never arbitrary local metadata.
    receipt={'schema':1,'version':version,'graphicsChecked':True,
             'files':{n:digest(files[n]) for n in RUNTIME[:4]+OPENXR[:2] if n in files}}
    files['package-ready.json']=(json.dumps(receipt,indent=2)+'\n').encode('utf-8')
    for name in LICENSES: files['licenses/'+name]=checked(root,'installer/licenses/'+name)
    if guard:
        guard=Path(guard).absolute()
        files['KaneLynch2VRSetupGuard.exe']=checked(guard.parent,guard.name)
        files['KaneLynch2VRSetupCleanup.ps1']=checked(root,'installer/cleanup-previous-install.ps1')
    for name,data in files.items():
        if (name not in RECORD and FORBIDDEN.search(name)) or private_path(data):
            raise ValueError('Private or diagnostic content in release: '+name)
        if name.lower().endswith(('.exe','.dll')):
            expected=0x8664 if name in ('KaneLynch2VRHost.exe','KaneLynch2OpenXRHost.exe','openxr_loader.dll','KaneLynch2VRSetupGuard.exe') else 0x14c
            if machine(data)!=expected:raise ValueError('Wrong release architecture: '+name)
    commit=subprocess.check_output(['git','-C',str(root),'rev-parse','HEAD'],text=True).strip()
    manifest={'schemaVersion':1,'product':'Kane & Lynch 2 VR','version':version,'sourceCommit':commit,
              'license':'MIT','openxrIncluded':have_xr,'releaseMode':True,'recorderIncluded':True,
              'diagnosticsCollectorIncluded':True,
              'fixture':bool(allow_meta_only_fixture),
              'files':[{'file':name,'bytes':len(data),'sha256':digest(data)} for name,data in sorted(files.items())]}
    output.mkdir(parents=True)
    for name,data in files.items():
        target=output/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
    (output/'payload-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf-8')
    verify(output)
    return manifest

def verify(output: Path) -> dict:
    output=Path(output).absolute()
    manifest=json.loads(checked(output,'payload-manifest.json').decode('utf-8-sig'))
    names=set()
    allowed=set(('LICENSE',)+RUNTIME+OPENXR+DOCS+SUPPORT+RECORD+('package-ready.json',)+tuple('licenses/'+n for n in LICENSES)+('vr.ini','launcher.ini','Launch-KaneLynch2-VR.cmd','KaneLynch2VRSettings.cmd','KaneLynch2VRSetupGuard.exe','KaneLynch2VRSetupCleanup.ps1'))
    if manifest.get('product')!='Kane & Lynch 2 VR' or manifest.get('releaseMode') is not True or type(manifest.get('recorderIncluded')) is not bool:
        raise ValueError('Not a KL2 release payload')
    for entry in manifest['files']:
        name=entry['file']
        if name not in allowed or name.casefold() in names or (name not in RECORD and FORBIDDEN.search(name)):raise ValueError('Unapproved release entry: '+name)
        names.add(name.casefold());data=checked(output,name)
        if digest(data)!=entry['sha256'] or len(data)!=entry['bytes'] or private_path(data):raise ValueError('Release integrity/privacy mismatch: '+name)
    # Older published payloads predate the export tool. New staged payloads
    # advertise it explicitly and must contain both source-owned files.
    collector=manifest.get('diagnosticsCollectorIncluded',False)
    if type(collector) is not bool:raise ValueError('Invalid diagnostic collector feature flag')
    required=set(RUNTIME+DOCS+tuple('licenses/'+n for n in LICENSES)+('vr.ini','launcher.ini','Launch-KaneLynch2-VR.cmd','KaneLynch2VRSettings.cmd'))
    # Historical packages predate the MIT source release.
    if 'license' in manifest:
        if manifest['license']!='MIT':raise ValueError('Invalid project license')
        required.add('LICENSE')
    recorder=set(RECORD+('package-ready.json',))
    if manifest['recorderIncluded']:required.update(recorder)
    elif {n.casefold() for n in recorder}&names:raise ValueError('Unadvertised recording tools')
    if collector:required.update(SUPPORT)
    elif {n.casefold() for n in SUPPORT}&names:raise ValueError('Unadvertised diagnostic collector')
    if manifest.get('openxrIncluded'):required.update(OPENXR)
    elif manifest.get('fixture') is not True:raise ValueError('Public payload has no OpenXR support')
    if not {n.casefold() for n in required}.issubset(names):raise ValueError('Missing required release contents')
    actual={p.relative_to(output).as_posix().casefold() for p in output.rglob('*') if p.is_file()}
    if actual != names|{'payload-manifest.json'}:raise ValueError('Unlisted release contents')
    return manifest

def portable(payload: Path, archive: Path):
    manifest=verify(payload);archive=Path(archive)
    if archive.exists():raise ValueError('Portable output already exists')
    archive.parent.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(archive,'x',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for path in sorted(Path(payload).rglob('*')):
            if path.is_file():
                info=zipfile.ZipInfo(path.relative_to(payload).as_posix(),(2026,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED
                z.writestr(info,path.read_bytes())
    return manifest

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--root',type=Path,required=True);p.add_argument('--package',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True);p.add_argument('--version',required=True);p.add_argument('--guard',type=Path);p.add_argument('--portable',type=Path)
    p.add_argument('--allow-meta-only-fixture',action='store_true')
    args=p.parse_args();result=stage(args.root,args.package,args.output,args.version,args.guard,allow_meta_only_fixture=args.allow_meta_only_fixture)
    if args.portable:portable(args.output,args.portable)
    print(json.dumps({'version':result['version'],'files':len(result['files']),'openxrIncluded':result['openxrIncluded'],'recorderIncluded':True}))
