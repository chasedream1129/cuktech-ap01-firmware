"""Authenticated, read-only AP01 maintenance diagnostics. Never print file data."""
import argparse
import hashlib
import json
import os
import struct
from pathlib import Path
import urllib.error
import urllib.request
import zlib


def request(host, token, mac, operation, body=None):
    url = f'http://{host}/api/diagnostic/{operation}'
    data = None if body is None else json.dumps(dict(body, device_mac=mac)).encode()
    query = urllib.request.Request(url, data=data, headers={
        'Authorization': 'Bearer '+token, 'Content-Type': 'application/json'})
    with urllib.request.urlopen(query, timeout=15) as response:
        if response.status != 200:
            raise ValueError('unexpected HTTP status')
        value = json.loads(response.read(8192))
    if value.get('device_mac') != mac or value.get('protocol') != 'ap01-diagnostic':
        raise ValueError('device identity or protocol mismatch')
    return value


def chunk(value, offset, length, boot):
    if value.get('boot_id') != boot or value.get('offset') != offset:
        raise ValueError('boot changed or offset mismatch')
    raw = bytes.fromhex(value['data_hex'])
    if len(raw) != value['length'] or len(raw) > length or zlib.crc32(raw) != value['crc32']:
        raise ValueError('chunk length/CRC mismatch')
    return raw


NETWORK_ROW_BYTES = 192
NETWORK_BANK_BYTES = NETWORK_ROW_BYTES * 128
NETWORK_STAGES = ('listen', 'accept', 'poll', 'receive', 'send', 'close_busy',
                  'close', 'occupancy', 'wifi', 'socket', 'configure', 'bind', 'cleanup',
                  'tcp_listen_lock', 'udp_listen_lock')


def decode_network_row(raw):
    words = struct.unpack('<48I', raw)
    if raw[:4] != b'ANL1' or not words[1] or words[-1] != zlib.crc32(raw[:-4]):
        raise ValueError('network log record CRC or format')
    def signed(n):
        return n if n < (1 << 31) else n - (1 << 32)
    row = dict(seq=words[1], boot_id=words[2] | words[3] << 32,
               uptime_ms=words[4] | words[5] << 32, utc_seconds=words[6] or None,
               slot=signed(words[7]), build_id=raw[32:64].decode('ascii'),
               dropped_events=words[16], write_errors=words[40],
               wifi_switch_state=signed(words[37]), wifi_switch_ms=words[38],
               wifi_switch_events=words[39], wifi_link=signed(words[41]),
               wifi_link_ms=words[42], wifi_link_changes=words[43], wifi_last_sample_ms=words[46])
    for name, start, errors in [('app', 17, 44), ('maintenance', 27, 45)]:
        status = words[start:start + 10]
        stage = status[6]
        row[name] = dict(listen=signed(status[0]), accepted=status[1], last_accept_ms=status[2],
                         close_busy=status[3], closed=status[4], errors=status[5],
                         last_error_stage=(NETWORK_STAGES[stage] if stage < len(NETWORK_STAGES) else stage)
                                          if status[5] else None,
                         last_error_ms=status[7], last_error=signed(status[8]),
                         occupancy=signed(status[9]), close_errors=words[errors])
    return row


def read_network_log(host, credential, mac, boot):
    records = {}
    tails = []
    for bank in range(3):
        path = f'/resource/ap01-diag/netlog.{bank}'
        data = bytearray()
        end = None
        while end is None or len(data) < end:
            size = min(960, end - len(data)) if end is not None else 960
            try:
                value = request(host, credential, mac, 'file',
                                dict(path=path, offset=len(data), length=size))
            except urllib.error.HTTPError as error:
                if error.code == 404 and end is None:
                    break
                raise
            raw = chunk(value, len(data), size, boot)
            total = value['total_bytes']
            if end is None:
                if not 0 <= total <= NETWORK_BANK_BYTES:
                    raise ValueError('invalid network bank size')
                end = total
            if total < end or len(raw) != min(size, end - len(data)):
                raise ValueError('network bank changed; repeat export')
            data.extend(raw)
        previous = None
        for at in range(0, len(data), NETWORK_ROW_BYTES):
            raw = data[at:at + NETWORK_ROW_BYTES]
            if len(raw) != NETWORK_ROW_BYTES:
                tails.append(dict(bank=bank, offset=at));break
            try:
                row = decode_network_row(raw)
            except ValueError:
                tails.append(dict(bank=bank, offset=at));break
            seq = row['seq']
            if (previous is not None and previous + 1 != seq) or seq in records:
                raise ValueError('network bank rotated during export; repeat export')
            previous = seq
            records[seq] = row
    if request(host, credential, mac, 'status')['boot_id'] != boot:
        raise ValueError('device rebooted during export')
    seqs = sorted(records)
    return dict(device_mac=mac, reader_boot_id=boot, incomplete_banks=tails,
                first_available_seq=seqs[0] if seqs else None,
                missing_ranges=[[a + 1, b - 1] for a, b in zip(seqs, seqs[1:]) if b != a + 1],
                records=[records[n] for n in seqs])


BOOT_ROW_BYTES = 1024
BOOT_EVENTS = ('ui_state', 'brightness', 'panel_state', 'present', 'draw',
               'mount', 'overlay', 'theme_draw', 'stock_log', 'trial', 'health', 'app_state',
               'knob', 'host_slide', 'stock_key', 'notice')


def decode_boot_event(ms, kind, value):
    name = BOOT_EVENTS[kind - 1] if 1 <= kind <= len(BOOT_EVENTS) else kind
    event = dict(uptime_ms=ms, event=name, value=value)
    if name == 'ui_state':
        page = value & 255
        event.update(page=None if page == 255 else page, visible=bool(value & 256),
                     awake=bool(value & 512), idle=bool(value & 1024),
                     window=bool(value & 2048))
    elif name == 'app_state':
        event.update(phase=value & 255, host_blocked=bool(value & 256),
                     services_busy=bool(value & 512), app_blocked=bool(value & 1024),
                     locked=bool(value & 2048), app_count=value >> 16 & 255)
    elif name == 'knob':
        event.update(page=value & 255, key=(value >> 8) & 255)
    elif name in ('host_slide', 'stock_key'):
        event.update(source=value & 255, target=(value >> 8) & 255)
        event['key' if name == 'stock_key' else 'direction'] = (value >> 16) & 255
    elif name == 'notice':
        event.update(page=value & 255, phase=(value >> 8) & 255,
                     action={1:'show', 2:'dismiss_after_slide', 3:'dismiss_button'}.get(value >> 16))
    elif name == 'brightness':
        event.update(setting=value & 255, pwm_requested=value >> 8 & 255,
                     driver_fd_open=bool(value & (1 << 16)))
    elif name == 'panel_state':
        event.update(awake_flag=value & 255, off_mode=value >> 8 & 255,
                     screensaver=value >> 16 & 255)
    elif name == 'overlay':
        event.update(phase=value & 255, visible=bool(value & 256), covered=bool(value & 512))
    elif name == 'present':
        event['result'] = {1:'presented', -1:'parameters', -2:'cache', -3:'allocation',
                           -4:'image_object', -5:'descriptor'}.get(value, value)
    elif name == 'mount':
        event['result'] = {-1:'parameters', -2:'stock_page_count', -3:'layout'}.get(value, value)
    elif name == 'trial' and 0 <= value <= 5:
        event['state'] = ('unconfigured', 'stable_running', 'armed', 'healthy',
                          'retained_stable', 'unknown')[value]
    elif name == 'health':
        event['healthy'] = None if value < 0 else bool(value)
    elif name == 'stock_log':
        stock_kind = value >> 24 & 255
        event.update(kind=stock_kind, data=value & 0xffffff)
        actions = ('pair_check', 'logo_cleanup_enter', 'logo_cleanup_return',
                   'logo_lookup', 'home_theme_lookup', 'mi_home_theme_lookup')
        if 1 <= stock_kind <= len(actions):
            event['action'] = actions[stock_kind - 1]
        if stock_kind == 1:
            event.update(wifi_state=value & 255, online=bool(value & 256),
                         paired=bool(value & 512), offline_retries=value >> 16 & 255)
        elif 4 <= stock_kind <= 7:
            event.update(found=bool(value & 1), pointer_present=bool(value & 2))
    return event


def decode_boot_row(raw):
    if (len(raw), raw[:4]) not in ((512, b'ABL1'), (BOOT_ROW_BYTES, b'ABL2')):
        raise ValueError('boot snapshot length or format')
    if struct.unpack_from('<I', raw, len(raw) - 4)[0] != zlib.crc32(raw[:-4]):
        raise ValueError('boot snapshot CRC')
    seq, boot, slot, ms, count, dropped, beat, errors = struct.unpack_from('<IQi5I', raw, 4)
    if not seq or not boot or not 0 < count <= (36 if len(raw)==512 else 78):
        raise ValueError('boot snapshot header')
    events = [decode_boot_event(*struct.unpack_from('<IIi', raw, 72 + 12 * i)) for i in range(count)]
    losses = {}
    if raw[:4] == b'ABL2':
        overwritten, contention = struct.unpack_from('<II', raw, len(raw)-12)
        losses = dict(overwritten_events=overwritten, lock_misses=contention)
    return dict(seq=seq, boot_id=boot, slot=slot, uptime_ms=ms, dropped_events=dropped, **losses,
                maintenance_heartbeat_ms=beat, write_errors=errors,
                build_id=raw[40:72].decode('ascii'), events=events)


def read_boot_log(host, credential, mac, boot):
    records = {}
    invalid = []
    for bank in range(3):
        path = f'/resource/ap01-diag/bootlog.{bank}'
        try:
            value = request(host, credential, mac, 'file', dict(path=path, offset=0, length=BOOT_ROW_BYTES))
        except urllib.error.HTTPError as error:
            if error.code == 404:
                continue
            raise
        raw = chunk(value, 0, BOOT_ROW_BYTES, boot)
        if value.get('total_bytes') != len(raw):
            invalid.append(bank)
            continue
        try:
            row = decode_boot_row(raw)
        except ValueError:
            invalid.append(bank)
            continue
        if row['seq'] in records:
            raise ValueError('boot snapshot rotated during export; repeat export')
        records[row['seq']] = row
    if request(host, credential, mac, 'status')['boot_id'] != boot:
        raise ValueError('device rebooted during export')
    return dict(device_mac=mac, reader_boot_id=boot, invalid_banks=invalid,
                records=[records[n] for n in sorted(records)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', required=True, help='IP:port of the maintenance service')
    parser.add_argument('--token-file', type=Path, required=True, help='device credential JSON (device_code for maintenance)')
    parser.add_argument('--mac', default='34F01557210B')
    parser.add_argument('--operation', choices=('status', 'versions', 'file', 'flash', 'network-log', 'boot-log'), default='status')
    parser.add_argument('--path', help='absolute /data or /resource filename, or /dev/ramlog')
    parser.add_argument('--offset', type=lambda s:int(s,0), default=0)
    parser.add_argument('--length', type=lambda s:int(s,0))
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    credential = json.loads(args.token_file.read_text(encoding='utf-8-sig'))
    if credential.get('device_mac') != args.mac:
        parser.error('registered MAC mismatch')
    token = credential.get('device_code') or credential['token']
    status = request(args.host, token, args.mac, 'versions' if args.operation == 'versions' else 'status')
    if args.operation in ('network-log', 'boot-log'):
        if not args.output:
            parser.error('diagnostic log export needs a new output file')
        reader = read_boot_log if args.operation == 'boot-log' else read_network_log
        report = reader(args.host, token, args.mac, status['boot_id'])
        descriptor = os.open(args.output, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(descriptor, 'w', encoding='utf-8') as output:
            json.dump(report, output, indent=2)
        print(json.dumps(dict(records=len(report['records']), output=str(args.output))))
        return
    if args.operation in ('status', 'versions'):
        print(json.dumps(status));return
    if not args.output or args.offset < 0 or (args.length is not None and args.length <= 0):
        parser.error('export needs a new output file and a valid range')
    if args.operation == 'file' and not args.path:
        parser.error('file export requires --path')
    if args.operation == 'flash' and (args.length is None or args.offset > 0x1000000 or args.length > 0x1000000-args.offset):
        parser.error('flash export requires an explicit range within 16 MiB')
    partial = args.output.with_name(args.output.name+'.partial')
    metadata = args.output.with_name(args.output.name+'.json')
    if args.output.exists() or partial.exists() or metadata.exists():
        parser.error('output/partial/metadata already exists; never overwrite evidence')
    start = offset = args.offset
    remaining = args.length
    total = None
    digest = hashlib.sha256()
    descriptor = os.open(partial, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(descriptor, 'wb') as output:
        while remaining is None or remaining:
            size = min(1024,remaining) if remaining is not None else 1024
            body = {'offset':offset,'length':size}
            if args.path:body['path']=args.path
            value = request(args.host,token,args.mac,args.operation,body)
            raw = chunk(value,offset,size,status['boot_id'])
            observed = value.get('total_bytes')
            if total is not None and observed != total:
                raise ValueError('file size changed during export')
            total = observed
            if args.operation == 'flash' and len(raw) != size:
                raise ValueError('short physical read')
            output.write(raw);digest.update(raw);offset+=len(raw)
            if remaining is not None:remaining-=len(raw)
            if observed is None:
                # Nonblocking ramlog is a bounded sample, including an empty sample.
                break
            if value.get('eof'):
                if remaining not in (None,0):raise ValueError('EOF before requested length')
                break
            if not raw:raise ValueError('no progress')
    final = request(args.host,token,args.mac,'status')
    if final['boot_id'] != status['boot_id']:
        raise ValueError('device rebooted during export')
    # Publish without replacing a file created after the initial existence check.
    os.link(partial, args.output)
    partial.unlink()
    result = {'device_mac':args.mac,'boot_id':status['boot_id'],'operation':args.operation,
              'path':args.path,'offset':start,'bytes':offset-start,'total_bytes':total,
              'sha256':digest.hexdigest(),'transport_crc_verified':True,
              'consistency':'per-chunk reads; not an atomic filesystem/Flash snapshot'}
    with metadata.open('x',encoding='utf-8') as output:json.dump(result,output,indent=2)
    print(json.dumps(result))


if __name__ == '__main__':
    try:
        main()
    except (OSError,ValueError,KeyError) as error:
        # HTTP errors can contain private server data; print only the class/status.
        print('Diagnostic stopped:',type(error).__name__,getattr(error,'code',''))
        raise SystemExit(2)
