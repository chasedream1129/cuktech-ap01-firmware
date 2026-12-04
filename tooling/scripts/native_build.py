"""Firmware-owned RV32 compilation, auditing and linking for AP01."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
from rom_target import load_target, profile_identity, validate_original

ROOT = Path(__file__).resolve().parents[2]
MODULES = ROOT / 'tooling/firmware-modules'
PLATFORM_SOURCES = (
    'native_io.cpp', 'screen_host.c', 'screen_port.cpp',
    'native_vfs.cpp', 'native_calendar.cpp', 'native_runtime.cpp', 'runtime_libc.cpp',
    'native_sha256.cpp',  'native_device_code.cpp', 'native_wifi_profiles.cpp',
    'app_package.cpp',




     'app_network_native.cpp',
    'native_wifi_profiles_port.cpp', 'native_diagnostic.cpp', 'native_firmware.cpp',
    'native_ota_image.c', 'native_slot.cpp', 'native_wifi_switch.cpp',
    'native_wifi_switch_port.cpp', 'native_maintenance.cpp', 'native_services.cpp',
    'native_http_transport.cpp', 'native_device_code_font.cpp',
    'native_device_code_menu.cpp', 'native_device_code_hooks.cpp', 'stock_boot_probe.cpp')
FLAGS = ['-march=rv32imafc', '-mabi=ilp32f', '-Os', '-std=c++17', '-ffreestanding', '-fno-builtin',
         '-fno-exceptions', '-fno-rtti', '-fno-pic', '-mno-relax', '-msmall-data-limit=0',
         '-ffunction-sections', '-fdata-sections', '-fstack-usage', '-nostdlib',
         '-DARDUINOJSON_ENABLE_STD_STRING=0', '-DARDUINOJSON_ENABLE_STD_STREAM=0',
         '-D_USE_LONG_TIME_T']  # Freeze the existing 0041 32-bit long time ABI on newlib.
FORBIDDEN = ('.data', '.bss', '.sdata', '.sbss', '.got', '.tdata', '.tbss',
             '.init_array', '.fini_array', '.ctors', '.dtors')


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8')


def tool_prefix(value=None):
    if value:
        return value
    compiler = shutil.which('riscv32-esp-elf-g++')
    if compiler:
        return compiler[:-len('g++.exe' if compiler.lower().endswith('.exe') else 'g++')]
    if os.environ.get('USERPROFILE'):
        return str(Path(os.environ['USERPROFILE']) / '.platformio/packages/toolchain-riscv32-esp/bin/riscv32-esp-elf-')
    raise ValueError('Supply --tool-prefix /path/to/riscv32-esp-elf-')


def tools(prefix):
    def executable(name):
        path = prefix + name
        return path + '.exe' if Path(path + '.exe').is_file() else path
    return executable


def app_version(config, override=None):
    value = override if override is not None else config.get('version')
    if not isinstance(value, str) or not re.fullmatch(r'[A-Za-z0-9._+\-]{1,31}', value):
        raise ValueError('Supply an App source configuration version or --version (1-31 ASCII version characters)')
    return value


def read_app_config(path):
    path = path.resolve()
    config = json.loads(path.read_text(encoding='utf-8'))
    if config.get('format') != 1 or set(config) - {'format', 'root', 'version', 'include_dirs', 'defines', 'plain_sources', 'sources'}:
        raise ValueError('Unsupported App source configuration')
    if 'version' in config:
        app_version(config)
    app = (path.parent / config['root']).resolve()
    for key in ('include_dirs', 'plain_sources', 'sources'):
        paths = [(app / p).resolve() for p in config[key]]
        if any(not p.is_relative_to(app) or not p.exists() for p in paths):
            raise ValueError('App paths must exist within its source root: ' + key)
        config[key] = paths
    if any(not isinstance(d, str) or not d or d.startswith('-') for d in config['defines']):
        raise ValueError('App defines must be macro names/values')
    config['path'] = path
    return config


def audit(out, prefix, json_header=None, boot_app=False, rom_target='0055'):
    profile = load_target(rom_target)
    validate_original(profile, (ROOT / profile['original']['path']).read_bytes())
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    executable = tools(prefix)
    json_header = (json_header or ROOT / 'tooling/vendor/ArduinoJson/src').resolve()
    if not (json_header / 'ArduinoJson.h').is_file():
        raise ValueError('ArduinoJson src directory required')
    includes = [MODULES, json_header]
    sources = [MODULES / name for name in PLATFORM_SOURCES]
    sources += [MODULES / ('native_collection_platform.cpp' if boot_app else 'native_platform.cpp')]
    if boot_app:
        sources += [MODULES/name for name in ('native_exec_memory.cpp','app_boot.cpp','app_binding.cpp','app_files.cpp',
                                             'app_network.cpp','native_power.cpp','native_app_platform.cpp',
                                             'app_manifest.cpp','app_set_boot.cpp','native_app_set.cpp',
                                             'app_set_files.cpp','native_app_file_boot.cpp','app_supervision.cpp','app_set_journal.cpp','app_set_selection.cpp',
                                             'app_set_begin.cpp','app_set_download.cpp','app_set_commit.cpp',
                                             'app_set_http.cpp','app_set_service.cpp','app_set_cleanup.cpp')]
    if len({p.stem for p in sources}) != len(sources):
        raise ValueError('Source object names must be unique')
    flags = FLAGS + ['-I' + str(p) for p in includes]
    headers = sorted({p for directory in includes for p in directory.rglob('*')
                      if p.is_file() and p.suffix in ('.h', '.hpp', '.inc')})
    report = {'passed': False, 'scope': 'firmware-owned RV32 audit; execution verified separately',
              'boot_app': boot_app, 'executable_backend_verified': False,
              'runtime': 'platform', 'firmware_target': 'cuktech-ap01-' + rom_target,
              'rom_target': rom_target, 'target_profile_sha256': profile_identity(rom_target),
              'flashable': False, 'hardware_verified': False, 'flags': flags, 'objects': [],
              'compiler': subprocess.check_output([executable('g++'), '--version'], text=True).splitlines()[0],
              'generator_sha256': sha(Path(__file__)),
              'input_headers': [{'path': str(p), 'sha256': sha(p)} for p in headers]}
    versions = dict(re.findall(r'^#define AP01_(BASE|MODIFIED)_ROM_VERSION "([^"]+)"$',
                              (MODULES / 'native_version.h').read_text(), re.M))
    report['rom_versions'] = {'base_version': '1.0.2_' + rom_target, 'modified_version': versions['MODIFIED']}
    write_json(out / 'native-core-audit.json', report)
    write_json(out / 'native-link-report.json', {'linked': False, 'flashable': False})
    for source in sources:
        obj = out / (source.stem + '.o')
        source_flags = flags + ['-DARDUINOJSON_ENABLE_ARDUINO_STRING=1']
        c = source.suffix == '.c'
        if c:
            source_flags = [f.replace('c++17', 'c11') for f in source_flags
                            if f not in ('-fno-exceptions', '-fno-rtti')]
        subprocess.run([executable('gcc' if c else 'g++'), *source_flags, '-c', str(source), '-o', str(obj)], check=True)
        sizes = subprocess.check_output([executable('size'), '-A', str(obj)], text=True)
        sections = []
        for line in sizes.splitlines():
            fields = line.split()
            if len(fields) == 3 and fields[0].startswith('.'):
                name, size = fields[0], int(fields[1])
                sections.append({'name': name, 'bytes': size})
                if size and name.startswith(FORBIDDEN):
                    raise ValueError('XIP writable state or implicit initializer: ' + name)
        report['objects'].append({'file': str(obj), 'source': str(source), 'source_sha256': sha(source),
            'sha256': sha(obj), 'bytes': obj.stat().st_size, 'flags': source_flags, 'sections': sections,
            'undefined_imports': subprocess.check_output([executable('nm'), '-u', str(obj)], text=True).splitlines(),
            'stack': obj.with_suffix('.su').read_text().splitlines()})
    collect_budgets(out, executable, report)
    partial = out / 'ap01-shared-core.o'
    subprocess.run([executable('ld'), '-r', *[r['file'] for r in report['objects']], '-o', str(partial)], check=True)
    report['combined'] = {'path': str(partial), 'sha256': sha(partial), 'bytes': partial.stat().st_size,
        'undefined_imports': subprocess.check_output([executable('nm'), '-u', str(partial)], text=True).splitlines()}
    report['passed'] = True
    write_json(out / 'native-core-audit.json', report)
    return report


def validate_audit(out):
    report = json.loads((out / 'native-core-audit.json').read_text(encoding='utf-8'))
    if not report.get('passed'):
        raise ValueError('Native audit did not pass')
    target = report.get('rom_target')
    if report.get('target_profile_sha256') != profile_identity(target):
        raise ValueError('ROM profile changed: rerun audit')
    for item in report['objects']:
        if sha(Path(item['source'])) != item['source_sha256'] or sha(Path(item['file'])) != item['sha256']:
            raise ValueError('Source/object changed: rerun audit')
    for item in report['input_headers'] + ([report['app_config']] if 'app_config' in report else []):
        if sha(Path(item['path'])) != item['sha256']:
            raise ValueError('Header/App configuration changed: rerun audit')
    return report


def link(out, prefix):
    out = out.resolve()
    write_json(out / 'native-link-report.json', {'linked': False, 'flashable': False})
    report = validate_audit(out)
    executable = tools(prefix)
    elf = out / 'ap01-native.elf'
    script = MODULES / 'native_application.ld'
    command = [executable('g++'), '-march=rv32imafc', '-mabi=ilp32f', '-nostdlib', '-mno-relax',
        '-Wl,--no-relax,--gc-sections', '-Wl,-T,' + str(script), '-Wl,-Map,' + str(out / 'ap01-native.map'),
        *[r['file'] for r in report['objects'] if Path(r['file']).name != 'abi_budget.o'],
        '-Wl,--start-group', '-lm', '-lgcc', '-Wl,--end-group', '-o', str(elf)]
    subprocess.run(command, check=True)
    undefined = subprocess.check_output([executable('nm'), '-u', str(elf)], text=True).strip()
    if undefined:
        raise ValueError('Unresolved imports: ' + undefined)
    module = out / 'ap01-native.module.bin'
    subprocess.run([executable('objcopy'), '-O', 'binary', str(elf), str(module)], check=True)
    linked = {'linked': True, 'flashable': False, 'runtime': report['runtime'],
        'audit_sha256': sha(out / 'native-core-audit.json'), 'module_sha256': sha(module), 'command': command,
        'linker_script': {'path': str(script), 'sha256': sha(script)},
        'elf': {'path': str(elf), 'bytes': elf.stat().st_size, 'sha256': sha(elf)},
        'sections': subprocess.check_output([executable('size'), '-A', str(elf)], text=True), 'undefined_imports': undefined}
    write_json(out / 'native-link-report.json', linked)
    return linked

def collect_budgets(out, executable, report):
    budget_file=out/'abi-budget.bin'
    report['budget']={}
    subprocess.run([executable('objcopy'),'-O','binary','--only-section=.ap01_firmware_budget',
                    str(out/'native_firmware.o'),str(budget_file)],check=True)
    firmware,transaction,body,headers,receipt,scratch=struct.unpack('<6I',budget_file.read_bytes())
    report['budget']['firmware']={'service_bytes':firmware,'transaction_bytes':transaction,
        'max_chunk_heap_bytes':body,'http_header_and_small_body_heap_bytes':headers,
        'http_buffer_limits_not_additional_to_platform_workspace':True,
        'max_persistent_record_bytes':receipt,'max_pending_plus_record_bytes':receipt*2,
        'native_write_scratch_stack_bytes':scratch}
    subprocess.run([executable('objcopy'),'-O','binary','--only-section=.ap01_platform_budget',
                    str(out/'native_services.o'),str(budget_file)],check=True)
    service_state,maintenance,service_handle,wifi_switch,filesystem,http_workspace=struct.unpack('<6I',budget_file.read_bytes())
    report['budget']['platform_services']={'state_bytes':service_state,'maintenance_bytes':maintenance,
        'app_handle_bytes':service_handle,'wifi_switch_bytes':wifi_switch,'filesystem_bytes':filesystem,
        'http_workspace_bytes_in_state':http_workspace,'request_parser_heap_bytes':0,
        'additional_threads':2,'network_log_stack_bytes':4096,'network_log_file_bytes':73728,
        'boot_log_stack_bytes':4096,'boot_log_file_bytes_including_temporary':2048,
        'maintenance_threads':1,'maintenance_stack_bytes':16384,'persistent_format_changes':True,
        'limits':'HTTP response/handler, allocator and ROM allocations still need separate accounting'}
    subprocess.run([executable('objcopy'),'-O','binary','--only-section=.ap01_menu_budget',
                    str(out/'native_device_code_menu.o'),str(budget_file)],check=True)
    menu_context,ssid_row,list_snapshot,max_rows=struct.unpack('<4I',budget_file.read_bytes())
    subprocess.run([executable('objcopy'),'-O','binary','--only-section=.ap01_wifi_switch_budget',
                    str(out/'native_wifi_switch.o'),str(budget_file)],check=True)
    switch_owner,switch_attempt=struct.unpack('<2I',budget_file.read_bytes())
    report['budget']['wifi_menu']={'context_bytes':menu_context,'ssid_row_bytes':ssid_row,
        'rows_empty_single_typical_max_bytes':[0,ssid_row,3*ssid_row,max_rows*ssid_row],
        'temporary_list_snapshot_bytes':list_snapshot,'switch_owner_bytes':switch_owner,
        'switch_attempt_bytes':switch_attempt,'max_rollback_plain_bytes':106,
        'max_encrypted_journal_bytes':112,'max_pending_plus_journal_bytes':224,
        'added_threads':0,'limits':'allocator/widget/font-cache overhead and original ROM call-chain stack require separate accounting'}
