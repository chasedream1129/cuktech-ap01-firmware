"""Fault-inject the AUT3 collection journal; storage durability is a port contract."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--out',type=Path,required=True)
p.add_argument('--tool-prefix')
p.add_argument('--package',type=Path,required=True)
p.add_argument('--manifest',type=Path,required=True)
p.add_argument('--peer',type=Path,required=True)
a=p.parse_args()
if not a.out.is_dir():p.error('Precreate output directory')
m=Path(__file__).resolve().parents[1]/'firmware-modules'
sources=[m/'app_set_journal.cpp',m/'test_app_set_journal.cpp',m/'app_set_selection.cpp',m/'app_set_download.cpp',m/'app_set_commit.cpp',m/'app_set_begin.cpp',m/'app_set_cleanup.cpp',m/'app_set_http.cpp',m/'app_set_service.cpp',m/'app_set_files.cpp',m/'app_manifest.cpp',m/'app_package.cpp',m/'native_sha256.cpp']
sources += [m/name for name in ('native_maintenance.cpp','native_firmware.cpp',
    'native_wifi_profiles.cpp','native_diagnostic.cpp','native_http_transport.cpp')]
json_flags=['-I'+str(m),'-I'+str(m.parent/'vendor/ArduinoJson/src'),'-DARDUINOJSON_ENABLE_STD_STRING=0',
            '-DARDUINOJSON_ENABLE_STD_STREAM=0','-DARDUINOJSON_ENABLE_ARDUINO_STRING=1']
binary=a.out.resolve()/'test-set-journal'
report_path=a.out/'set-journal-report.json'
report_path.write_text(json.dumps({'passed':False,'stage':'building'})+'\n')
ota=m/'native_ota_image.c'
ota_object=a.out.resolve()/'set-http-ota.o'
subprocess.run(['clang','-std=c11','-g','-fsanitize=address,undefined','-c',str(ota),'-o',str(ota_object)],check=True)
subprocess.run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-g',
                '-fsanitize=address,undefined',*json_flags,*map(str,sources),str(ota_object),'-o',str(binary)],check=True)
result=subprocess.check_output([str(binary),str(a.package.resolve()),str(a.manifest.resolve()),str(a.peer.resolve())],text=True,timeout=30)
report={'passed':True,'checks':result.strip(),'device_accessed':False,
        'peer_sha256':hashlib.sha256(a.peer.read_bytes()).hexdigest(),
        'manifest_sha256':hashlib.sha256(a.manifest.read_bytes()).hexdigest(),
        'package_sha256':hashlib.sha256(a.package.read_bytes()).hexdigest(),
        'http_transport_service_integrated':True,'storage_durability_verified':False,'boot_selection_integrated':False,
        'sources':{s.name:hashlib.sha256(s.read_bytes()).hexdigest() for s in sources+[ota,m/'app_set_service.h',m/'app_set_journal.h',m/'app_set_selection.h',m/'app_reboot.h',m/'app_set_download.h',m/'app_set_commit.h',m/'app_set_begin.h',m/'app_set_cleanup.h',m/'app_set_http.h',m/'app_write_gate.h',m/'app_manifest.h',m/'native_vfs_api.h',m/'native_integrity.h']}}
if a.tool_prefix:
    import native_build as native
    obj=a.out.resolve()/'set-journal.rv32.o'
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,'-Wall','-Wextra','-Werror',
                    '-c',str(sources[0]),'-o',str(obj)],check=True)
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,'-Wall','-Wextra','-Werror',
                    '-c',str(m/'app_set_selection.cpp'),'-o',str(a.out/'set-selection.rv32.o')],check=True)
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,'-Wall','-Wextra','-Werror',
                    '-c',str(m/'app_set_download.cpp'),'-o',str(a.out/'set-download.rv32.o')],check=True)
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,'-Wall','-Wextra','-Werror',
                    '-c',str(m/'app_set_commit.cpp'),'-o',str(a.out/'set-commit.rv32.o')],check=True)
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,'-Wall','-Wextra','-Werror',
                    '-c',str(m/'app_set_begin.cpp'),'-o',str(a.out/'set-begin.rv32.o')],check=True)
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,'-Wall','-Wextra','-Werror',
                    '-c',str(m/'app_set_cleanup.cpp'),'-o',str(a.out/'set-cleanup.rv32.o')],check=True)
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,'-Wall','-Wextra','-Werror',
                    '-c',str(m/'app_set_http.cpp'),'-o',str(a.out/'set-http.rv32.o')],check=True)
    subprocess.run([a.tool_prefix+'g++',*native.FLAGS,*json_flags,'-Wall','-Wextra','-Werror',
                    '-c',str(m/'app_set_service.cpp'),'-o',str(a.out/'set-service.rv32.o')],check=True)
    report['rv32_object_sha256']=hashlib.sha256(obj.read_bytes()).hexdigest()
report_path.write_text(json.dumps(report,indent=2)+'\n')
print(result,end='')
