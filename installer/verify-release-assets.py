"""Check distributable artifacts without extracting a ZIP or executing setup."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import zipfile

spec=importlib.util.spec_from_file_location('stage_release',Path(__file__).with_name('stage-release.py'))
stage=importlib.util.module_from_spec(spec);spec.loader.exec_module(stage)

def verify(folder,allow_fixture=False,portable_preview=False):
    folder=Path(folder).absolute();release=json.loads((folder/'release.json').read_text(encoding='utf-8-sig'))
    version=release.get('version','')
    if release.get('schemaVersion')!=1 or release.get('product')!='Kane & Lynch 2 VR' or not re.fullmatch(r'\d+(?:\.\d+){2,3}',version):raise ValueError('Invalid public release metadata')
    if release.get('portablePreview',False) is not portable_preview:raise ValueError('Unexpected portable preview flag')
    if release.get('fixture') is not False and not allow_fixture:raise ValueError('A fixture installer must not be published')
    prefix='KaneLynch2VR-'+version
    expected={prefix+'-Compatibility-Preview.zip'} if portable_preview else {prefix+'-Setup.exe',prefix+'-Portable.zip'}
    entries=release.get('files',[])
    if len(entries)!=len(expected) or {e.get('file') for e in entries}!=expected:raise ValueError('Invalid public artifact list')
    actual={p.name for p in folder.iterdir()}
    if actual!=expected|{n+'.sha256' for n in expected}|{'release.json'}:raise ValueError('Public folder includes private/unlisted files')
    for entry in entries:
        name=entry['file'];data=stage.checked(folder,name)
        if stage.digest(data)!=entry.get('sha256') or stage.private_path(data):raise ValueError('Public artifact hash/privacy mismatch: '+name)
        expected_sidecar=(entry['sha256']+'  '+name+'\n').encode()
        if stage.checked(folder,name+'.sha256')!=expected_sidecar:raise ValueError('Invalid SHA256 sidecar')
        if name.endswith('.exe'):
            if data[:2]!=b'MZ':raise ValueError('Setup is not an executable')
        else:
            with zipfile.ZipFile(folder/name) as archive:
                names=archive.namelist()
                if len(names)>128 or len({n.casefold() for n in names})!=len(names) or sum(n.file_size for n in archive.infolist())>256*1024*1024:raise ValueError('Unsafe portable layout/size')
                manifest_data=archive.read('payload-manifest.json')
                if stage.digest(manifest_data)!=release.get('payloadManifestSha256'):raise ValueError('Portable manifest differs from build metadata')
                payload=json.loads(manifest_data.decode('utf-8-sig'))
                if payload.get('product')!=release['product'] or payload.get('version')!=version or type(payload.get('recorderIncluded')) is not bool or payload.get('releaseMode') is not True:raise ValueError('Invalid portable metadata')
                if payload.get('fixture') is not False and not allow_fixture:raise ValueError('Portable fixture must not be published')
                if set(names)!={e['file'] for e in payload['files']}|{'payload-manifest.json'}:raise ValueError('Unlisted ZIP contents')
                if 'license' in payload and (payload['license']!='MIT' or 'LICENSE' not in names):
                    raise ValueError('Missing or invalid project license')
                if portable_preview and {'KaneLynch2VRSetupGuard.exe','KaneLynch2VRSetupCleanup.ps1'}.intersection(names):raise ValueError('Installer files in portable preview')
                expected=set(stage.RECORD+('package-ready.json',))
                if payload['recorderIncluded'] and not expected.issubset(names):raise ValueError('Incomplete recording tools')
                if not payload['recorderIncluded'] and expected.intersection(names):raise ValueError('Unlisted recording tools')
                for record in payload['files']:
                    n=record['file']
                    if (stage.FORBIDDEN.search(n) and n not in stage.RECORD) or ':' in n or '\\' in n or any(p in ('','.','..') for p in n.split('/')):raise ValueError('Unsafe ZIP entry')
                    b=archive.read(n)
                    if stage.digest(b)!=record['sha256'] or len(b)!=record['bytes'] or stage.private_path(b):raise ValueError('Invalid portable bytes: '+n)
    if stage.private_path((folder/'release.json').read_bytes()):raise ValueError('Private path in public metadata')
    return release

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('directory',type=Path)
    group=p.add_mutually_exclusive_group()
    group.add_argument('--allow-fixture',action='store_true');group.add_argument('--portable-preview',action='store_true')
    a=p.parse_args()
    r=verify(a.directory,a.allow_fixture,a.portable_preview)
    kind='portable preview' if a.portable_preview else 'public release'
    print('PASS '+kind+' artifacts and metadata; '+r['version'])
