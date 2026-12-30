"""Verify profile migrations in temporary directories without starting the game."""
import configparser
from pathlib import Path
import subprocess
import sys
import tempfile


def check(guard, encoding, explicit):
    with tempfile.TemporaryDirectory(prefix='kl2-upgrade-') as tmp:
        path = Path(tmp) / 'vr.ini'
        lines = '[Connection]\nMode=VDXR\n[Launcher]\nRenderer=DXVK\nRecorderEnabled=1\n[VR]\n'
        if explicit:
            lines += 'NativeStereoViews=0\nGPUSharedD3D9=0\nEyeLevelOffsetMm=12\n[Hands]\nPhysicalReload=0\n'
        path.write_text(lines, encoding=encoding)
        for _ in range(2):
            subprocess.run([guard, '--apply-release-profile', tmp], check=True)
            config = configparser.ConfigParser()
            config.read(path, encoding='utf-16')
            for section, key, expected in [
                ('Diagnostics', 'ReleaseMode', '1'), ('Launcher', 'RecorderEnabled', '0'),
                ('Connection', 'Mode', 'VDXR'), ('Launcher', 'Renderer', 'DXVK'),
                ('VR', 'NativeStereoViews', '0' if explicit else '1'),
                ('VR', 'GPUSharedD3D9', '0' if explicit else '1'),
                ('VR', 'GPUSharedD3D9EarlyPoll', '1'),
                ('VR', 'EyeLevelOffsetMm', '12' if explicit else '-30'),
                ('Hands', 'PhysicalReload', '0' if explicit else '1'),
                ('Hands', 'VirtualStock', '1')]:
                if config.get(section, key) != expected:
                    raise RuntimeError(f'Unexpected value for {section}/{key}')


if __name__ == '__main__':
    for encoding in ('utf-8', 'utf-16'):
        for explicit in (True, False):
            check(str(Path(sys.argv[1]).resolve()), encoding, explicit)
    print('Upgrade settings passed for new and existing keys across two successive installs.')
