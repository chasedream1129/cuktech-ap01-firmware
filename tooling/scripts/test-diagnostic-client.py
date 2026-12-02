"""Offline binary/partial/ramlog checks; synthetic credentials only."""
import importlib.util
import json
from pathlib import Path
import tempfile
from unittest.mock import patch
import zlib

spec=importlib.util.spec_from_file_location('diagnostic',Path(__file__).with_name('diagnostic-client.py'))
client=importlib.util.module_from_spec(spec);spec.loader.exec_module(client)
mac='0200000000A1'


def response(raw, total=3):
    value={'boot_id':7,'offset':0,'length':len(raw),'data_hex':raw.hex(),'crc32':zlib.crc32(raw)}
    if total is not None:value.update(total_bytes=total,eof=len(raw)==total)
    return value


with tempfile.TemporaryDirectory(prefix='ap01-diag-client-') as directory:
    root=Path(directory);token=root/'token.json';token.write_text(json.dumps({'device_mac':mac,'token':'a'*32}))
    with patch('sys.argv',['diagnostic','--host','127.0.0.1:1','--token-file',str(token),'--mac',mac,'--operation','versions']),patch.object(client,'request',return_value={'rom':{'supports_app':False},'apps':[]}) as query,patch('builtins.print') as output:
        client.main()
        query.assert_called_once_with('127.0.0.1:1','a'*32,mac,'versions')
        assert json.loads(output.call_args.args[0])['apps']==[]
    for name,operation,raw,total,length in [('binary','file',b'\x00\xffA',3,None),('empty-log','file',b'',None,1024),('short-flash','flash',b'A',0x1000000,1024)]:
        out=root/name
        args=['diagnostic','--host','127.0.0.1:1','--token-file',str(token),'--mac',mac,
              '--operation',operation,'--output',str(out),'--path','/dev/ramlog' if total is None else '/data/wapi.conf']
        if length is not None:args+=['--length',str(length)]
        def request(host,credential,identity,op,body=None):
            assert credential=='a'*32 and identity==mac
            return {'boot_id':7} if op=='status' else response(raw,total)
        with patch('sys.argv',args),patch.object(client,'request',request),patch('builtins.print'):
            if name=='short-flash':
                try:client.main()
                except ValueError:pass
                else:raise AssertionError('short flash accepted')
                assert not out.exists() and out.with_name(name+'.partial').exists()
            else:
                client.main();assert out.read_bytes()==raw
                assert json.loads(out.with_name(name+'.json').read_text())['bytes']==len(raw)
    invalid=response(b'A');invalid['crc32']^=1
    try:client.chunk(invalid,0,1,7)
    except ValueError:pass
    else:raise AssertionError('corrupt chunk accepted')
print('AP01 diagnostic client: passed')

# Read the same ANL1 format from multiple authenticated file exports.
import struct
import urllib.error

def network_record(seq, boot):
    raw=bytearray(client.NETWORK_ROW_BYTES)
    raw[:4]=b'ANL1'
    struct.pack_into('<5I',raw,4,seq,boot,0,300000,0)
    raw[32:64]=b'a'*32
    struct.pack_into('<I',raw,20*4,64)
    struct.pack_into('<I',raw,44*4,1)
    struct.pack_into('<I',raw,len(raw)-4,zlib.crc32(raw[:-4]))
    return bytes(raw)

files={'/resource/ap01-diag/netlog.0':network_record(1,111)+b'ANL',
       '/resource/ap01-diag/netlog.1':network_record(3,222)}
def network_request(host,key,identity,op,body=None):
    assert identity==mac and key=='01234567'
    if op=='status':return {'boot_id':7}
    if body['path'] not in files:
        raise urllib.error.HTTPError('',404,'absent',None,None)
    raw=files[body['path']]
    out=response(raw[body['offset']:body['offset']+body['length']],len(raw))
    out['offset']=body['offset'];return out

with patch.object(client,'request',network_request):
    result=client.read_network_log('unused','01234567',mac,7)
    assert result['missing_ranges']==[[2,2]]
    assert result['incomplete_banks']==[{'bank':0,'offset':192}]
    assert [r['boot_id'] for r in result['records']]==[111,222]
    assert result['records'][0]['app']['close_busy']==64
    assert result['records'][0]['app']['close_errors']==1
print('AP01 persistent network log export: passed')
with tempfile.TemporaryDirectory(prefix='ap01-netlog-client-') as folder:
    root=Path(folder)
    credential=root/'code.json'
    credential.write_text(json.dumps({'device_mac':mac,'device_code':'01234567'}))
    target=root/'report.json'
    args=['diagnostic','--host','unused','--token-file',str(credential),'--mac',mac,
          '--operation','network-log','--output',str(target)]
    with patch('sys.argv',args),patch.object(client,'request',network_request),patch('builtins.print'):
        client.main()
        assert target.stat().st_mode & 0o777==0o600
        assert json.loads(target.read_text())==result
        try:client.main()
        except FileExistsError:pass
        else:raise AssertionError('existing export replaced')

def boot_record(seq, boot, value):
    raw=bytearray(512 if seq==8 else client.BOOT_ROW_BYTES)
    raw[:4]=b'ABL1' if seq==8 else b'ABL2'
    struct.pack_into('<IQi5I',raw,4,seq,boot,1,250,1,0,120,0)
    raw[40:72]=b'b'*32
    struct.pack_into('<IIi',raw,72,100,1,value)
    struct.pack_into('<I',raw,len(raw)-4,zlib.crc32(raw[:-4]))
    return bytes(raw)

files={'/resource/ap01-diag/bootlog.0':boot_record(9,222,1 | 0xb00),
       '/resource/ap01-diag/bootlog.1':boot_record(8,111,255),
       '/resource/ap01-diag/bootlog.2':b'ABL1'}
with patch.object(client,'request',network_request):
    trace=client.read_boot_log('unused','01234567',mac,7)
    assert trace['invalid_banks']==[2]
    assert [r['boot_id'] for r in trace['records']]==[111,222]
    assert trace['records'][0]['events'][0]['page'] is None
    assert trace['records'][1]['events'][0]['visible'] and trace['records'][1]['events'][0]['awake']
    assert trace['records'][1]['maintenance_heartbeat_ms']==120
with tempfile.TemporaryDirectory(prefix='ap01-bootlog-client-') as folder:
    root=Path(folder)
    credential=root/'code.json'
    credential.write_text(json.dumps({'device_mac':mac,'device_code':'01234567'}))
    target=root/'boot.json'
    args=['diagnostic','--host','unused','--token-file',str(credential),'--mac',mac,
          '--operation','boot-log','--output',str(target)]
    with patch('sys.argv',args),patch.object(client,'request',network_request),patch('builtins.print'):
        client.main()
        assert target.stat().st_mode & 0o777==0o600
        assert json.loads(target.read_text())==trace
brightness=client.decode_boot_event(5,2,18 | (71 << 8) | (1 << 16))
assert brightness['setting']==18 and brightness['pwm_requested']==71 and brightness['driver_fd_open']
print('AP01 persistent boot log export: passed')
