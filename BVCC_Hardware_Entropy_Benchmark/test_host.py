"""Offline host tests; no physical ESP32 required. Run: python test_host.py"""
import io
import os
import tempfile
from pathlib import Path
import zlib
import numpy as np
import benchmark as b

class Mock:
    def __init__(self, mode='ON', corrupt=False, truncated=False, bad_ack=False):
        self.mode=mode; self.corrupt=corrupt; self.truncated=truncated; self.bad_ack=bad_ack
        self.buf=io.BytesIO(); self.seq=0; self.state='IDLE'; self.writes=[]
    def write(self,cmd):
        self.writes.append(cmd)
        parts=cmd.split()
        if parts[0]==b'GET':
            b.require(self.state=='IDLE' and int(parts[1])==self.seq,'GET before ACK')
            self.payload=bytes(range(32))*int(parts[2]); crc=zlib.crc32(self.payload)^int(self.corrupt)
            self.buf=io.BytesIO(f'DATA {self.mode} {self.seq} {len(self.payload)} {crc:08x} 12 0 0\n'.encode()); self.state='GO'
        elif parts[0]==b'GO':
            b.require(self.state=='GO' and int(parts[1])==self.seq,'Unexpected GO')
            self.buf=io.BytesIO(self.payload[:-1] if self.truncated else self.payload); self.state='ACK'
        elif parts[0]==b'ACK':
            b.require(self.state=='ACK' and int(parts[1])==self.seq,'Unexpected ACK')
            self.buf=io.BytesIO(b'ERROR\n' if self.bad_ack else f'ACK_OK {self.seq}\n'.encode()); self.seq+=1; self.state='IDLE'
        else: raise RuntimeError('Unexpected command')
    def readline(self): return self.buf.readline()
    def read(self,n): return self.buf.read(min(n,17))

with tempfile.TemporaryDirectory() as d:
    p=Path(d)/'data.bin'
    p.write_bytes(os.urandom(320000)); r=b.analyze(p)
    b.require(r['duplicate_blocks']==0,'Unexpected duplicate in OS sample')
    p.write_bytes(bytes(320000)); r=b.analyze(p)
    b.require(r['ones']==0 and r['longest_equal_bit_run']==2560000 and r['duplicate_blocks']==9999 and r['byte_pearson_lag']['1'] is None,'Zero sample')
    raw=b'\xaa\x55'*160000; p.write_bytes(raw); r=b.analyze(p)
    bits=np.unpackbits(np.frombuffer(raw,dtype=np.uint8))
    b.require(r['longest_equal_bit_run']==2 and r['bit_transitions']==int((bits[1:]!=bits[:-1]).sum()),'Runs or transitions')
    for k in (1,8,32,256):
        b.require(abs(r['bit_lag_equal_fraction'][str(k)]-float((bits[k:]==bits[:-k]).mean()))<1e-12,'Bit lag')
    b.require(b.frame(Mock(),'ON',0,2)[0]==bytes(range(32))*2,'Frame')
    try:
        b.frame(Mock(corrupt=True),'ON',0,2)
    except RuntimeError as e:
        b.require('CRC mismatch' in str(e),'Unexpected error')
    else:
        raise RuntimeError('CRC accepted')
    for options, message in [({'truncated':True}, 'Timeout'), ({'bad_ack':True}, 'Missing ACK_OK')]:
        m=Mock(**options)
        try: b.frame(m,'ON',0,2)
        except RuntimeError as e: b.require(message in str(e),'Unexpected error')
        else: raise RuntimeError('Bad frame accepted')
        if options.get('truncated'): b.require(not any(x.startswith(b'ACK') for x in m.writes),'ACK on truncated frame')
    for mode in ('ON','OFF','ALWAYS'):
        b.require(b.frame(Mock(mode=mode),mode,0,32)[0]==bytes(range(32))*32,'Mode frame')
    folder=Path(d)/'capture'; folder.mkdir()
    meta=b.capture(Mock(mode='OFF'),'OFF',129,folder)
    b.require(meta['frames_crc_verified']==5 and meta['bytes']==4128,'Capture framing')
print('HOST TESTS PASS')
