#!/usr/bin/env python3
"""Build with JDK 17 + Android SDK platform/build-tools 36; no Maven dependencies."""
import argparse
import hashlib
import pathlib
import re
import shutil
import subprocess
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--java-home', type=pathlib.Path, required=True)
    p.add_argument('--android-jar', type=pathlib.Path, required=True)
    p.add_argument('--build-tools', type=pathlib.Path, required=True)
    p.add_argument('--keystore', type=pathlib.Path, required=True,
                   help='Local development signing key; generated if absent. Keep for updates.')
    p.add_argument('--out', type=pathlib.Path, default=ROOT/'build')
    a = p.parse_args()
    jdk, sdk, bt, out, key = [x.resolve() for x in (a.java_home,a.android_jar,a.build_tools,a.out,a.keystore)]
    out.mkdir(parents=True, exist_ok=True)
    for name in ('generated','classes','dex'):
        folder=out/name
        if folder.exists():shutil.rmtree(folder)
        folder.mkdir()
    def run(args):
        subprocess.run([str(x) for x in args],check=True)
    run([bt/'aapt2','compile','--dir',ROOT/'app/src/main/res','-o',out/'res.zip'])
    run([bt/'aapt2','link','-I',sdk,'--manifest',ROOT/'app/src/main/AndroidManifest.xml',
         '-A',ROOT/'app/src/main/assets','--java',out/'generated','-o',out/'resources.apk',out/'res.zip'])
    sources=sorted((ROOT/'app/src/main/java').rglob('*.java'))+sorted((out/'generated').rglob('*.java'))
    run([jdk/'bin/javac','--release','8','-encoding','UTF-8','-classpath',sdk,'-d',out/'classes',*sources])
    with zipfile.ZipFile(out/'classes.jar','w',zipfile.ZIP_DEFLATED) as z:
        for f in sorted((out/'classes').rglob('*.class')):z.write(f,f.relative_to(out/'classes'))
    run([jdk/'bin/java','-cp',bt/'lib/d8.jar','com.android.tools.r8.D8','--release','--min-api','31',
         '--lib',sdk,'--output',out/'dex',out/'classes.jar'])
    shutil.copyfile(out/'resources.apk',out/'unsigned.apk')
    with zipfile.ZipFile(out/'unsigned.apk','a',zipfile.ZIP_DEFLATED) as z:
        for f in sorted((out/'dex').glob('*.dex')):z.write(f,f.name)
    run([bt/'zipalign','-f','4',out/'unsigned.apk',out/'aligned.apk'])
    if not key.exists():
        key.parent.mkdir(parents=True,exist_ok=True)
        run([jdk/'bin/keytool','-genkeypair','-keystore',key,'-storepass','android','-keypass','android',
             '-alias','obd-local','-keyalg','RSA','-keysize','3072','-validity','3650',
             '-dname','CN=OBD Observer Local Development','-storetype','JKS'])
        key.chmod(0o600)
    version=re.search(r'versionName="([^"]+)"',(ROOT/'app/src/main/AndroidManifest.xml').read_text()).group(1)
    apk=out/f'GTI-Companion-{version}.apk'
    run([jdk/'bin/java','-jar',bt/'lib/apksigner.jar','sign','--ks',key,'--ks-pass','pass:android',
         '--key-pass','pass:android','--ks-key-alias','obd-local','--out',apk,out/'aligned.apk'])
    run([jdk/'bin/java','-jar',bt/'lib/apksigner.jar','verify','--verbose','--print-certs',apk])
    run([bt/'zipalign','-c','4',apk])
    print(f'{hashlib.sha256(apk.read_bytes()).hexdigest()}  {apk.name}')
    print(apk)

if __name__=='__main__':main()
