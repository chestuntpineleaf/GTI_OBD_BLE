#!/usr/bin/env python3
import argparse,pathlib,subprocess,tempfile
root=pathlib.Path(__file__).resolve().parent
p=argparse.ArgumentParser(description='Pure Java protocol tests; optional fixture from prepare_fixture.py')
p.add_argument('--java-home',type=pathlib.Path,required=True)
p.add_argument('--fixture',type=pathlib.Path)
p.add_argument('--deep-fixture',type=pathlib.Path)
a=p.parse_args()
with tempfile.TemporaryDirectory(prefix='obd-test-') as folder:
    subprocess.run([str(a.java_home/'bin/javac'),'--release','8','-encoding','UTF-8','-d',folder,
        *[str(root/('app/src/main/java/cn/obd/recorder/'+n+'.java')) for n in ('CompanionProtocol','Protocol','PidCatalog','SamplingPlan','ReadRecovery','DeepWire','DeepProbe')],str(root/'tests/CompanionTest.java'),str(root/'tests/DeepProbeTest.java'),str(root/'tests/ReadRecoveryTest.java'),str(root/'tests/ProtocolTest.java'),str(root/'app/src/main/java/cn/obd/recorder/RecoveryPolicy.java'),str(root/'tests/RecoveryPolicyTest.java')],check=True)
    cmd=[str(a.java_home/'bin/java'),'-cp',folder,'cn.obd.recorder.ProtocolTest']
    if a.fixture:cmd.append(str(a.fixture))
    subprocess.run(cmd,check=True)
    subprocess.run([str(a.java_home/'bin/java'),'-cp',folder,'cn.obd.recorder.RecoveryPolicyTest'],check=True)
    subprocess.run([str(a.java_home/'bin/java'),'-cp',folder,'cn.obd.recorder.ReadRecoveryTest'],check=True)

    cmd=[str(a.java_home/'bin/java'),'-cp',folder,'cn.obd.recorder.DeepProbeTest']
    if a.deep_fixture:cmd.append(str(a.deep_fixture))
    subprocess.run(cmd,check=True)

    subprocess.run([str(a.java_home/'bin/java'),'-cp',folder,'cn.obd.recorder.CompanionTest'],check=True)

    # Direct 2S field test: pure parsing and verdict classes only (FieldRun needs Android).
    subprocess.run([str(a.java_home/'bin/javac'),'--release','8','-encoding','UTF-8','-d',folder,
        *[str(root/('app/src/main/java/cn/obd/recorder/field/'+n+'.java')) for n in ('ElmText','FieldSummary','FieldVerdict','Devices')],
        str(root/'tests/FieldElmTest.java')],check=True)
    subprocess.run([str(a.java_home/'bin/java'),'-cp',folder,'cn.obd.recorder.field.FieldElmTest'],check=True)
