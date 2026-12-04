"""Exercise resident ABI 3 platform with a real package and explicit host-only App entries."""
import argparse,json,subprocess
from pathlib import Path
import native_build as native
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out',type=Path,required=True)
p.add_argument('--package',type=Path,required=True);a=p.parse_args()
if not a.out.is_dir():p.error('Precreate output directory')
names=['native_app_platform.cpp','app_boot.cpp','app_binding.cpp','app_files.cpp',
       'app_network.cpp','app_package.cpp','native_sha256.cpp','model_platform.cpp','test_native_app_platform.cpp']
sources=[native.MODULES/n for n in names];host=a.out/'screen-host.o'
subprocess.run(['clang','-std=c11','-g','-fsanitize=address,undefined','-c',str(native.MODULES/'screen_host.c'),'-o',str(host)],check=True)
binary=a.out.resolve()/'test-native-app-platform';report=a.out/'native-app-platform-report.json'
native.write_json(report,{'passed':False})
subprocess.run(['clang++','-std=c++17','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                *map(str,sources),str(host),'-o',str(binary)],check=True)
result=subprocess.check_output([str(binary),str(a.package.resolve())],text=True,timeout=30)
registry_test=a.out.resolve()/'test-screen-host'
subprocess.run(['clang','-std=c11','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
               str(native.MODULES/'test_screen_host.c'),str(host),'-o',str(registry_test)],check=True)
result+=subprocess.check_output([str(registry_test)],text=True,timeout=30)
sources.extend([native.MODULES/'screen_host.c',native.MODULES/'test_screen_host.c'])
io_test=a.out.resolve()/'test-native-io'
subprocess.run(['clang++','-std=c++17','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
               str(native.MODULES/'test_native_io.cpp'),'-o',str(io_test)],check=True)
result+=subprocess.check_output([str(io_test)],text=True,timeout=30)
sources.extend(native.MODULES/n for n in ('test_native_io.cpp','native_io.cpp','native_io.h'))
network_test=a.out.resolve()/'test-network-recovery'
network_sources=[native.MODULES/n for n in ('app_network.cpp','test_network_recovery.cpp')]
subprocess.run(['clang++','-std=c++17','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                '-pthread',*map(str,network_sources),'-o',str(network_test)],check=True)
result+=subprocess.check_output([str(network_test)],text=True,timeout=30)
sources.extend(native.MODULES/n for n in ('test_network_recovery.cpp','app_network.h','native_network_port.h','network_events.h'))
http_test=a.out.resolve()/'test-native-http-workspace'
http_sources=[native.MODULES/n for n in ('test_native_http_workspace.cpp','native_http_transport.cpp')]
subprocess.run(['clang++','-std=c++17','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
               *map(str,http_sources),'-o',str(http_test)],check=True)
result+=subprocess.check_output([str(http_test)],text=True,timeout=30)
sources.extend(http_sources+[native.MODULES/'native_http_transport.h'])
json_test=a.out.resolve()/'test-native-json-reply'
subprocess.run(['clang++','-std=c++17','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
               '-DARDUINOJSON_ENABLE_ARDUINO_STRING=1','-DARDUINOJSON_ENABLE_STD_STRING=0',
               '-DARDUINOJSON_ENABLE_STD_STREAM=0','-I'+str(native.MODULES),
               '-I'+str(native.ROOT/'tooling/vendor/ArduinoJson/src'),
               str(native.MODULES/'test_native_json_reply.cpp'),'-o',str(json_test)],check=True)
result+=subprocess.check_output([str(json_test)],text=True,timeout=30)
sources.extend(native.MODULES/n for n in ('test_native_json_reply.cpp','native_json.h','native_string.h'))
power_test=a.out.resolve()/'test-native-power'
subprocess.run(['clang++','-std=c++17','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
               str(native.MODULES/'native_power.cpp'),str(native.MODULES/'test_native_power.cpp'),
               '-o',str(power_test)],check=True)
result+=subprocess.check_output([str(power_test)],text=True,timeout=30)
sources.extend(native.MODULES/n for n in ('app_power_api.h','native_power.h','native_power.cpp','test_native_power.cpp'))
native.write_json(report,{'passed':True,'checks':result.strip(),'package_sha256':native.sha(a.package),
                          'app_instructions_executed':False,'device_accessed':False,
                          'sources':{s.name:native.sha(s) for s in sources},
                          'substitutes':['App entries','native maintenance listener','ROM I/O/LVGL/threads']})
print(result,end='')
