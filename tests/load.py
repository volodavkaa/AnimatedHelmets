"""Стенд із ресурсами версій та мінімальними службами SKSE, без Skyrim і MO2."""
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

out = Path(__file__).resolve().parents[1] / 'build'
library = Path(os.environ['AH_LIBRARY']).resolve()
assert __debug__
versions = ['1.5.97','1.6.640','1.6.659','1.6.1130','1.6.1170','1.6.1179','1.7.99','1.7.104']
env = dict(os.environ)
env.pop('SKSE_RUNTIME',None)

def run(*args):
    subprocess.run(args, cwd=folder, env=env, check=True, timeout=30)

with TemporaryDirectory(dir=out) as temp:
    folder = Path(temp)
    plugins = folder / 'Data/SKSE/Plugins'
    plugins.mkdir(parents=True)
    shutil.copyfile(out/'AnimatedHelmets.dll', folder/'AnimatedHelmets.dll')
    for index, version in enumerate(versions):
        a,b,c = map(int,version.split('.'))
        packed = str((a<<24)|(b<<16)|(c<<4))
        (folder/'Host.rc').write_text(f'''1 VERSIONINFO
FILEVERSION {a},{b},{c},0
PRODUCTVERSION {a},{b},{c},0
BEGIN
 BLOCK "StringFileInfo"
 BEGIN
  BLOCK "040904B0"
  BEGIN
   VALUE "ProductVersion", "{version}.0"
  END
 END
END
''',encoding='ascii')
        run('rc.exe','/nologo','Host.rc')
        host = folder / f'HelmetsHost-{version}.exe'
        run('link.exe','/NOLOGO','/OUT:'+str(host),str(out/'LoadHost.obj'),'Host.res','kernel32.lib')
        name = ('version-' if b==5 else 'versionlib-')+version.replace('.','-')+'-0.bin'
        assert not (plugins/name).exists()
        run(host,packed,'no-library')
        shutil.copyfile(library/name,plugins/name)
        run(host,packed,'no-task')
        run(host,packed,'ok')
        if index:
            # Версія 1.5.97 вже є на стенді разом із відповідною бібліотекою.
            run(host,str((1<<24)|(5<<16)|(97<<4)),'mismatch')
        print('PASS',version,'SKSEPlugin_Load + 1 listener, reject missing library/tasks',flush=True)
