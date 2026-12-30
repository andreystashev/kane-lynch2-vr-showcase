import configparser
import hashlib
import importlib.util
import json
import struct
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

HERE=Path(__file__).parent
spec=importlib.util.spec_from_file_location('stage_release',HERE/'stage-release.py')
stage=importlib.util.module_from_spec(spec);spec.loader.exec_module(stage)
public_spec=importlib.util.spec_from_file_location('verify_release_assets',HERE/'verify-release-assets.py')
public=importlib.util.module_from_spec(public_spec);public_spec.loader.exec_module(public)

class ReleaseStaging(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory();self.addCleanup(self.temporary.cleanup)
        self.base=Path(self.temporary.name);self.root=self.base/'root';self.package=self.base/'package';self.output=self.base/'release'
        self.root.mkdir();self.package.mkdir();self.version='0.6.24'
        for name in stage.RUNTIME+stage.OPENXR:
            path=self.package/name;path.parent.mkdir(parents=True,exist_ok=True)
            data=bytearray(128);data[:2]=b'MZ';struct.pack_into('<I',data,60,80);data[80:84]=b'PE\0\0'
            architecture=0x8664 if name in ('KaneLynch2VRHost.exe','KaneLynch2OpenXRHost.exe','openxr_loader.dll') else 0x14c
            struct.pack_into('<H',data,84,architecture)
            path.write_bytes(bytes(data)+(name+' '+self.version+'-kane-lynch2-vr').encode())
        (self.root/'LICENSE').write_bytes((HERE.parent/'LICENSE').read_bytes())
        for name in stage.DOCS:
            path=self.root/('installer/docs/README.md.in' if name == 'README.md' else 'docs/'+name)
            path.parent.mkdir(parents=True,exist_ok=True)
            path.write_text('KL2 {version} public guide')
        for name in stage.LICENSES:
            path=self.root/'installer/licenses'/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text('fixture notice')
        for name in stage.RECORD:
            path=self.root/name;path.parent.mkdir(exist_ok=True,parents=True);path.write_text('fixture manual recording')
        for name in ('Launch-KaneLynch2-VR.cmd', 'KaneLynch2VRSettings.cmd'):
            (self.root/name).write_text('fixture launcher')
        for name in stage.SUPPORT:
            (self.root/name).write_text('fixture collector source')
        self.ini='[Diagnostics]\nEnableLogging=1\nPerformanceLogging=1\n[Launcher]\nGamePath=C:\\Users\\private\\game\\kl2.exe\n[VR]\nNativeReticle=1\n'
        (self.root/'vr.ini').write_text(self.ini)
        (self.package/'vr.ini').write_text('[Launcher]\nGamePath=D:\\SteamLibrary\\personal\\kl2.exe\n')
        (self.package/'logs').mkdir();(self.package/'logs/private.jsonl').write_text('private')
        (self.package/'record-vr.py').write_text('private recorder')
        (self.package/'reload-audio').mkdir();(self.package/'reload-audio/insert.wav').write_bytes(b'private extracted game audio')
        self.ready={'schema':1,'graphicsChecked':True,'version':self.version,'files':{name:stage.digest((self.package/name).read_bytes()) for name in stage.RUNTIME[:4]+stage.OPENXR[:2]}}
        for name,data in [('vendor/dxvk-x86/provenance.json',{'files':{'d3d9.dll':stage.digest((self.package/'renderer-dxvk-x86/d3d9.dll').read_bytes())}}),('vendor/d3d9on12-x86/provenance.json',{'dllSha256':stage.digest((self.package/'renderer-d3d9on12-x86/d3d9.dll').read_bytes())})]:
            path=self.root/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text(json.dumps(data))
        self.save_ready()
        self.mock=patch.object(stage.subprocess,'check_output',return_value='a'*40);self.mock.start();self.addCleanup(self.mock.stop)
    def save_ready(self):
        (self.package/'package-ready.json').write_text(json.dumps(self.ready))
    def run_stage(self,**kwargs):
        return stage.stage(self.root,self.package,self.output,self.version,**kwargs)
    def test_allowlist_excludes_developer_and_video_files(self):
        result=self.run_stage();names={f['file'] for f in result['files']}
        self.assertFalse(any(stage.FORBIDDEN.search(n) for n in names if n not in stage.RECORD));self.assertNotIn('PROJECT-STATE-RU.md',names)
        self.assertNotIn('reload-audio/insert.wav',names);self.assertNotIn('record-vr.py',names);self.assertNotIn('logs/private.jsonl',names);self.assertTrue(result['openxrIncluded'])
        self.assertTrue(result['recorderIncluded'])
        self.assertTrue(set(stage.RECORD).issubset(names))
        self.assertTrue(result['diagnosticsCollectorIncluded']);self.assertTrue(set(stage.SUPPORT).issubset(names))
        self.assertEqual(stage.verify(self.output),result)
    def test_project_license_is_copied_and_required(self):
        manifest=self.run_stage()
        self.assertEqual(manifest['license'],'MIT')
        self.assertEqual((self.output/'LICENSE').read_bytes(),(HERE.parent/'LICENSE').read_bytes())
        (self.output/'LICENSE').unlink()
        manifest['files']=[f for f in manifest['files'] if f['file']!='LICENSE']
        path=self.output/'payload-manifest.json'
        path.write_text(json.dumps(manifest))
        with self.assertRaisesRegex(ValueError,'Missing required release contents'):
            stage.verify(self.output)
        del manifest['license']
        path.write_text(json.dumps(manifest))
        self.assertEqual(stage.verify(self.output),manifest)

    def test_openvr_notice_is_required_and_installed_runtime_is_not_bundled(self):
        notice=self.package/'OPENVR-LICENSE';original=notice.read_bytes();notice.unlink()
        with self.assertRaisesRegex(ValueError,'Missing regular release input: OPENVR-LICENSE'):self.run_stage()
        notice.write_bytes(original)
        # SteamVR is a separately installed runtime, including when a developer
        # package happens to contain an external copy of its client DLL.
        (self.package/'openvr_api.dll').write_bytes(b'MZ external SteamVR runtime')
        result=self.run_stage();names={f['file'] for f in result['files']}
        self.assertIn('OPENVR-LICENSE',names);self.assertEqual((self.output/'OPENVR-LICENSE').read_bytes(),original)
        self.assertNotIn('openvr_api.dll',names);self.assertFalse((self.output/'openvr_api.dll').exists())
    def test_manifest_cannot_add_external_steamvr_dll(self):
        self.run_stage();data=b'MZ external SteamVR runtime';(self.output/'openvr_api.dll').write_bytes(data)
        manifest=json.loads((self.output/'payload-manifest.json').read_text())
        manifest['files'].append({'file':'openvr_api.dll','bytes':len(data),'sha256':stage.digest(data)})
        (self.output/'payload-manifest.json').write_text(json.dumps(manifest))
        with self.assertRaisesRegex(ValueError,'Unapproved release entry: openvr_api.dll'):stage.verify(self.output)
    def test_release_defaults_ignore_played_user_package_and_clear_machine_paths(self):
        self.run_stage();config=configparser.ConfigParser();config.read(self.output/'vr.ini',encoding='utf-16')
        self.assertEqual(config['Diagnostics']['ReleaseMode'],'1');self.assertEqual(config['Diagnostics']['PerformanceLogging'],'0')
        self.assertEqual(config['Diagnostics']['EnableLogging'],'0')
        self.assertEqual(config['Launcher']['RecorderEnabled'],'0');self.assertEqual(config['VR']['NativeReticle'],'0')
        self.assertEqual(config['Launcher']['GamePath'],'');self.assertFalse(stage.private_path((self.output/'vr.ini').read_bytes()))
        self.assertEqual(config['VR']['ForcePanel'],'0')
    def test_authoritative_release_ini_precedes_development_defaults(self):
        (self.root/'vr-release.ini').write_text('[VR]\nHandHud=1\n[Hands]\nDebugAimRay=1\n')
        self.run_stage();config=configparser.ConfigParser();config.read(self.output/'vr.ini',encoding='utf-16')
        self.assertEqual(config['VR']['HandHud'],'1');self.assertEqual(config['Hands']['DebugAimRay'],'1')
    def test_collector_is_source_owned_and_never_includes_existing_exports(self):
        (self.package/'Collect-KL2-Diagnostics.ps1').write_text('played package collector is not authoritative')
        (self.package/'diagnostics').mkdir();(self.package/'diagnostics/private.zip').write_bytes(b'private previous report')
        result=self.run_stage();names={f['file'] for f in result['files']}
        self.assertEqual((self.output/'Collect-KL2-Diagnostics.ps1').read_text(),'fixture collector source')
        self.assertFalse(any(n.startswith(('logs/','diagnostics/')) for n in names))
    def test_missing_or_tampered_collector_is_refused(self):
        (self.root/'Collect-KL2-Diagnostics.ps1').unlink()
        with self.assertRaisesRegex(ValueError,'Missing regular release input: Collect-KL2-Diagnostics.ps1'):self.run_stage()
        (self.root/'Collect-KL2-Diagnostics.ps1').write_text('fixture collector source')
        self.run_stage();(self.output/'Collect-KL2-Diagnostics.cmd').write_text('changed command')
        with self.assertRaisesRegex(ValueError,'integrity/privacy mismatch'):stage.verify(self.output)
    def test_legacy_payload_without_collector_still_verifies(self):
        self.run_stage();manifest=json.loads((self.output/'payload-manifest.json').read_text())
        del manifest['diagnosticsCollectorIncluded']
        manifest['files']=[f for f in manifest['files'] if f['file'] not in stage.SUPPORT]
        for name in ('Launch-KaneLynch2-VR.cmd', 'KaneLynch2VRSettings.cmd'):
            (self.root/name).write_text('fixture launcher')
        for name in stage.SUPPORT:(self.output/name).unlink()
        (self.output/'payload-manifest.json').write_text(json.dumps(manifest))
        self.assertEqual(stage.verify(self.output),manifest)
    def test_advertised_collector_requires_both_files(self):
        self.run_stage();manifest=json.loads((self.output/'payload-manifest.json').read_text())
        name=stage.SUPPORT[1];manifest['files']=[f for f in manifest['files'] if f['file']!=name];(self.output/name).unlink()
        (self.output/'payload-manifest.json').write_text(json.dumps(manifest))
        with self.assertRaisesRegex(ValueError,'Missing required release contents'):stage.verify(self.output)
    def test_personal_path_in_pe_utf16_is_refused(self):
        name=stage.RUNTIME[0];p=self.package/name;p.write_bytes(p.read_bytes()+r'C:\Users\builder\secret'.encode('utf-16-le'))
        self.ready['files'][name]=stage.digest(p.read_bytes());self.save_ready()
        with self.assertRaisesRegex(ValueError,'Private'):self.run_stage()
    def test_pending_graphics_package_is_refused(self):
        self.ready['graphicsChecked']=False;self.save_ready()
        with self.assertRaisesRegex(ValueError,'fully checked'):self.run_stage()
    def test_core_hash_change_is_refused(self):
        (self.package/'LaunchVR.exe').write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError,'differs'):self.run_stage()
    def test_missing_core_manifest_entry_is_refused(self):
        del self.ready['files']['KaneLynch2VRSettings.exe'];self.save_ready()
        with self.assertRaisesRegex(ValueError,'lacks'):self.run_stage()
    def test_runtime_version_mismatch_is_refused(self):
        self.ready['version']='0.6.23';self.save_ready()
        with self.assertRaisesRegex(ValueError,'matching'):self.run_stage()
    def test_missing_openxr_is_only_allowed_in_explicit_fixture(self):
        for name in stage.OPENXR:(self.package/name).unlink()
        with self.assertRaisesRegex(ValueError,'OpenXR'):self.run_stage()
        result=self.run_stage(allow_meta_only_fixture=True);self.assertTrue(result['fixture']);self.assertFalse(result['openxrIncluded'])
    def test_partial_openxr_feature_is_refused_even_in_fixture(self):
        (self.package/stage.OPENXR[0]).unlink()
        with self.assertRaisesRegex(ValueError,'Incomplete'):self.run_stage(allow_meta_only_fixture=True)
    def test_openxr_binary_must_match_its_ready_hash(self):
        p=self.package/'openxr_loader.dll';p.write_bytes(p.read_bytes()+b'changed')
        with self.assertRaisesRegex(ValueError,'OpenXR runtime differs'):self.run_stage()
    def test_wrong_host_architecture_is_refused_even_with_new_hash(self):
        p=self.package/'KaneLynch2VRHost.exe';data=bytearray(p.read_bytes());struct.pack_into('<H',data,84,0x14c);p.write_bytes(data)
        self.ready['files'][p.name]=stage.digest(data);self.save_ready()
        with self.assertRaisesRegex(ValueError,'architecture'):self.run_stage()
    def test_unlisted_output_and_manifest_poisoning_are_refused(self):
        self.run_stage();(self.output/'unexpected.log').write_text('not allowed')
        with self.assertRaisesRegex(ValueError,'Unlisted'):stage.verify(self.output)
        (self.output/'unexpected.log').unlink();manifest=json.loads((self.output/'payload-manifest.json').read_text());manifest['files'].pop(0)
        (self.output/'payload-manifest.json').write_text(json.dumps(manifest))
        with self.assertRaises(ValueError):stage.verify(self.output)
    def test_no_existing_output_overwrite_or_path_escape(self):
        self.output.mkdir()
        with self.assertRaisesRegex(ValueError,'new release'):self.run_stage()
        with self.assertRaisesRegex(ValueError,'Unsafe'):stage.checked(self.package,'../outside')
    def test_portable_zip_is_reproducible_and_matches_payload(self):
        self.run_stage();one=self.base/'one.zip';two=self.base/'two.zip';stage.portable(self.output,one);stage.portable(self.output,two)
        self.assertEqual(stage.digest(one.read_bytes()),stage.digest(two.read_bytes()))
        with zipfile.ZipFile(one) as archive:
            self.assertEqual(set(archive.namelist()),{p.relative_to(self.output).as_posix() for p in self.output.rglob('*') if p.is_file()})
            self.assertTrue(all(not stage.private_path(archive.read(n)) for n in archive.namelist()))
    def public_assets(self,preview=False):
        self.run_stage();folder=self.base/'assets';folder.mkdir();prefix='KaneLynch2VR-'+self.version
        archive=prefix+('-Compatibility-Preview.zip' if preview else '-Portable.zip')
        stage.portable(self.output,folder/archive)
        names=[archive]
        if not preview:
            exe=prefix+'-Setup.exe';(folder/exe).write_bytes(b'MZ fixture setup');names.append(exe)
        entries=[]
        for name in names:
            sha=stage.digest((folder/name).read_bytes());entries.append({'file':name,'sha256':sha});(folder/(name+'.sha256')).write_bytes((sha+'  '+name+'\n').encode())
        record={'schemaVersion':1,'product':'Kane & Lynch 2 VR','version':self.version,'fixture':False,'files':entries,'payloadManifestSha256':stage.digest((self.output/'payload-manifest.json').read_bytes())}
        if preview:record['portablePreview']=True
        (folder/'release.json').write_text(json.dumps(record));return folder,record
    def test_public_assets_have_no_builder_paths_or_private_report(self):
        folder,record=self.public_assets();self.assertEqual(public.verify(folder),record)
        (folder/'installer-build.json').write_text(r'C:\Users\builder\private')
        with self.assertRaisesRegex(ValueError,'private/unlisted'):public.verify(folder)
    def test_fixture_assets_cannot_be_published(self):
        folder,record=self.public_assets();record['fixture']=True;(folder/'release.json').write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError,'fixture'):public.verify(folder)
        self.assertTrue(public.verify(folder,allow_fixture=True)['fixture'])
    def test_portable_preview_requires_an_explicit_verification_mode(self):
        folder,record=self.public_assets(preview=True)
        self.assertEqual(public.verify(folder,portable_preview=True),record)
        with self.assertRaisesRegex(ValueError,'preview flag'):public.verify(folder)
        (folder/record['files'][0]['file']).write_bytes(b'invalid replacement')
        with self.assertRaisesRegex(ValueError,'hash/privacy mismatch'):public.verify(folder,portable_preview=True)

if __name__=='__main__':unittest.main(verbosity=2)
