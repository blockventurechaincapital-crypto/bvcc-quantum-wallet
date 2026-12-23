"""BVCC RNG diagnostic: capture CRC-checked data and descriptive statistics.
Never use the resulting data to create keys. Not an entropy certification.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import time
import zlib
from datetime import datetime, timezone

BAUD = 460800
BLOCK = 32
FRAME = 32
READY = b'BVCC_RNG_BENCH_V2 READY'


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def read_exact(port, n):
    out = bytearray()
    while len(out) < n:
        chunk = port.read(n-len(out))
        require(bool(chunk), f'Timeout: {len(out)}/{n} bytes')
        out.extend(chunk)
    return bytes(out)


def sync(port):
    # Startup messages may have been emitted at ROM baud; discard them.
    time.sleep(2)
    port.reset_input_buffer()
    port.write(b'\nPING\n')
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        if port.readline().strip() == READY:
            return
    raise RuntimeError('No READY: check COM port, baud and uploaded benchmark firmware')


def reboot(port):
    port.write(b'RESET\n')
    require(port.readline().strip()==b'RESETTING','No reset acknowledgement')
    sync(port)


def info(port):
    port.write(b'INFO\n')
    line = port.readline().strip()
    require(line.startswith(b'INFO '), f'Bad INFO: {line!r}')
    return line.decode('ascii')


def select_mode(port, mode):
    port.write(f'MODE {mode}\n'.encode('ascii'))
    require(port.readline().strip() == f'MODE_OK {mode}'.encode(), 'MODE failed')
    status = info(port)
    require(f'mode={mode} ' in status and f'source={int(mode=="ALWAYS")} ' in status, f'Unexpected mode: {status}')
    print(status, flush=True)
    return status


def frame(port, mode, seq, count):
    port.write(f'GET {seq} {count}\n'.encode('ascii'))
    line = port.readline().strip()
    fields = line.split()
    require(len(fields)==8 and fields[0]==b'DATA', f'Bad header: {line!r}')
    require(fields[1]==mode.encode() and int(fields[2])==seq, f'Wrong mode/sequence: {line!r}')
    n = int(fields[3]); require(n==count*BLOCK, f'Wrong payload length: {n}')
    crc = int(fields[4],16); us = int(fields[5]); constant = int(fields[6]); repeated = int(fields[7])
    require(us>=0 and 0<=constant<=count and 0<=repeated<=count, 'Invalid timing/health counters')
    port.write(f'GO {seq}\n'.encode('ascii'))
    payload = read_exact(port,n)
    require(zlib.crc32(payload)==crc, f'CRC mismatch in {mode} frame {seq}; incomplete frame discarded')
    port.write(f'ACK {seq}\n'.encode('ascii'))
    require(port.readline().strip()==f'ACK_OK {seq}'.encode(), 'Missing ACK_OK')
    return payload,us,constant,repeated


def capture(port, mode, blocks, folder):
    final = folder / f'rng_{mode.lower()}.bin'
    partial = final.with_suffix('.partial')
    digest = hashlib.sha256()
    done = frames = gen_us = constant = repeated = 0
    start = time.monotonic()
    last_print = start
    with partial.open('xb') as f:
        while done < blocks:
            count = min(FRAME,blocks-done)
            payload,us,c,r = frame(port, mode, frames, count)
            constant += c; repeated += r
            f.write(payload)
            digest.update(payload)
            done += count
            frames += 1
            gen_us += us
            now = time.monotonic()
            if now-last_print>=2 or done==blocks:
                print(f'{mode}: {done:,}/{blocks:,} blocks ({100*done/blocks:.1f}%)',flush=True)
                last_print=now
    require(partial.stat().st_size==blocks*BLOCK,'Wrong captured file size')
    partial.rename(final)
    return dict(file=final.name, mode=mode, blocks=blocks, bytes=blocks*BLOCK,
                frames_crc_verified=frames, sha256=digest.hexdigest(),
                esp_generation_seconds=gen_us/1e6, mean_generation_us_per_block=gen_us/blocks,
                constant_blocks=constant, consecutive_repeated_blocks=repeated, wall_seconds=time.monotonic()-start)


def bit_runs(bits, previous, carry, longest):
    """Return longest-run length, final bit and carry; handles chunk boundaries."""
    cuts = __import__('numpy').flatnonzero(bits[1:] != bits[:-1])+1
    first = int(bits[0]); last = int(bits[-1]); n=len(bits)
    prefix = int(cuts[0]) if len(cuts) else n
    longest = max(longest, prefix + (carry if previous==first else 0))
    if len(cuts):
        if len(cuts)>1:
            longest=max(longest,int((cuts[1:]-cuts[:-1]).max()))
        carry=n-int(cuts[-1]); longest=max(longest,carry)
    else:
        carry=n+(carry if previous==first else 0)
    return longest,last,carry


def analyze(path):
    import numpy as np
    from scipy.stats import chi2
    size=path.stat().st_size
    require(size>=64 and size%BLOCK==0, f'Invalid file size: {path}')
    a=np.memmap(path,mode='r',dtype=np.uint8)
    counts=np.zeros(256,dtype=np.int64)
    for start in range(0,size,262144):
        counts+=np.bincount(a[start:start+262144],minlength=256)
    p=counts[counts>0]/size
    entropy=float(-np.sum(p*np.log2(p)))
    statistic=float(np.sum((counts-size/256)**2/(size/256)))
    # Marginal distribution only, not a min-entropy estimate.
    ones=longest=carry=transitions=0
    previous=None
    lags=(1,8,32,256)
    bit_equal={lag:0 for lag in lags}
    tail=np.array([],dtype=np.uint8)
    # Accumulate pairwise moments for byte correlations at several lags.
    byte_lags=(1,2,4,8,16,32,64,256)
    moments={lag:np.zeros(5,dtype=np.float64) for lag in byte_lags}
    for start in range(0,size,262144):
        stop=min(start+262144,size)
        bits=np.unpackbits(a[start:stop])
        ones+=int(bits.sum())
        transitions+=int(np.count_nonzero(bits[1:]!=bits[:-1]))
        if previous is not None: transitions+=int(previous!=int(bits[0]))
        longest,previous,carry=bit_runs(bits,previous,carry,longest)
        joined=np.concatenate((tail,bits)); prefix=len(tail)
        for lag in lags:
            left=max(prefix,lag)
            bit_equal[lag]+=int(np.count_nonzero(joined[left:]==joined[left-lag:len(joined)-lag]))
        tail=joined[-max(lags):].copy()
        for lag in byte_lags:
            end=min(stop,size-lag)
            if end<=start: continue
            x=a[start:end].astype(np.float64); y=a[start+lag:end+lag].astype(np.float64)
            moments[lag]+= [x.sum(),y.sum(),(x*x).sum(),(y*y).sum(),(x*y).sum()]
    correlations={}
    for lag,(sx,sy,sxx,syy,sxy) in moments.items():
        if size<=lag: continue
        n=size-lag; denom=max(0.,sxx-sx*sx/n)*max(0.,syy-sy*sy/n)
        correlations[str(lag)]=float((sxy-sx*sy/n)/math.sqrt(denom)) if denom>0 else None
    nbits=size*8
    blocks=np.asarray(a).reshape(-1,BLOCK).view(np.dtype('V32')).reshape(-1)
    unique=len(np.unique(blocks)); repeated=len(blocks)-unique
    with path.open('rb') as f:
        sha=hashlib.file_digest(f,'sha256').hexdigest() if hasattr(hashlib,'file_digest') else hashlib.sha256(f.read()).hexdigest()
    # Normal approximation for fair independent bits; two-sided.
    z=(ones-nbits/2)/math.sqrt(nbits/4)
    return dict(file=path.name,bytes=size,blocks=size//BLOCK,sha256=sha,
        ones=ones,zeros=nbits-ones,ones_pct=100*ones/nbits,
        bit_frequency_z=z,bit_frequency_p=math.erfc(abs(z)/math.sqrt(2)),
        byte_chi_square=statistic,byte_chi_square_p=float(chi2.sf(statistic,255)),
        byte_shannon_bits=entropy,byte_histogram=counts.tolist(),
        duplicate_blocks=int(repeated),unique_blocks=int(unique),
        longest_equal_bit_run=longest,bit_transitions=transitions,
        bit_lag_equal_fraction={str(k):v/(nbits-k) for k,v in bit_equal.items() if nbits>k},
        byte_pearson_lag=correlations)


def show(r):
    print(f"\n--- {r['file']} ---")
    print(f"Blocks: {r['blocks']:,} | Bytes: {r['bytes']:,}")
    print(f"Ones: {r['ones_pct']:.6f}% | p(bit frequency): {r['bit_frequency_p']:.6g}")
    print(f"Chi-square: {r['byte_chi_square']:.3f} | p: {r['byte_chi_square_p']:.6g}")
    print(f"Shannon (byte marginal): {r['byte_shannon_bits']:.8f} / 8")
    print(f"Duplicate 32-byte blocks: {r['duplicate_blocks']:,}")
    print(f"Longest same-bit run: {r['longest_equal_bit_run']}")
    print(f"Bit lag equal fractions: {r['bit_lag_equal_fraction']}")
    print(f"Byte lag correlations: {r['byte_pearson_lag']}")
    print(f"SHA256: {r['sha256']}")


def save_json(path,data):
    path.write_text(json.dumps(data,indent=2,allow_nan=False)+'\n',encoding='utf-8')


def fresh_folder(out):
    stamp=datetime.now(timezone.utc).strftime('%Y%m%d_%H%M%S_%fZ')
    folder=Path(out)/stamp
    folder.mkdir(parents=True,exist_ok=False)
    return folder


def open_port(args):
    import serial
    port=serial.Serial(port=None,baudrate=args.baud,timeout=10,write_timeout=10)
    port.port=args.port; port.dtr=False; port.rts=False; port.open()
    return port


def main():
    p=argparse.ArgumentParser(description=__doc__)
    sub=p.add_subparsers(dest='action',required=True)
    for name in ('capture','restart'):
        q=sub.add_parser(name); q.add_argument('--port',default='COM4'); q.add_argument('--baud',type=int,default=BAUD)
        q.add_argument('--out',default='results'); q.add_argument('--mode',choices=['all','ON','OFF','ALWAYS'],default='all')
        if name=='capture': q.add_argument('--blocks',type=int,default=1000)
        else: q.add_argument('--restarts',type=int,default=20)
    q=sub.add_parser('analyze'); q.add_argument('files',nargs='+',type=Path); q.add_argument('--out',type=Path,default=Path('analysis.json'))
    args=p.parse_args()
    if args.action=='analyze':
        rows=[analyze(f) for f in args.files]
        for r in rows: show(r)
        save_json(args.out,rows); return
    modes=['OFF','ON','ALWAYS'] if args.mode=='all' else [args.mode]
    folder=fresh_folder(args.out)
    print('PUBLIC DIAGNOSTIC DATA ONLY. Folder:',folder.resolve(),flush=True)
    if args.action=='capture':
        require(2<=args.blocks<=1000000,'--blocks must be 2..1000000')
        meta=[]
        with open_port(args) as port:
            sync(port)
            for mode in modes:
                reboot(port)
                status=select_mode(port,mode)
                row=capture(port,mode,args.blocks,folder)
                row['start_info']=status; row['end_info']=info(port)
                meta.append(row)
                print(json.dumps(row,indent=2),flush=True)
                save_json(folder/'capture.json',meta)
        rows=[analyze(folder/r['file']) for r in meta]
        for r,m in zip(rows,meta):
            require(r['sha256']==m['sha256'],'Disk SHA256 mismatch')
            show(r)
        save_json(folder/'analysis.json',rows)
    else:
        require(2<=args.restarts<=1000,'--restarts must be 2..1000')
        meta=[]
        with open_port(args) as port:
            sync(port)
            for mode in modes:
                heads=[]; whole=[]
                for i in range(args.restarts):
                    reboot(port)
                    select_mode(port,mode)
                    payload,_,_,_=frame(port,mode,0,32)
                    heads.append(payload[:32]); whole.append(payload)
                    print(f'{mode} soft reset {i+1}/{args.restarts}',flush=True)
                (folder/f'restart_{mode.lower()}.bin').write_bytes(b''.join(whole))
                row=dict(mode=mode,soft_resets=args.restarts,bytes_per_reset=1024,
                         duplicate_first_requested_blocks=len(heads)-len(set(heads)),
                         duplicate_1024_byte_samples=len(whole)-len(set(whole)),
                         first_block_sha256=[hashlib.sha256(h).hexdigest() for h in heads])
                meta.append(row); save_json(folder/'restart.json',meta)
                print(json.dumps({k:v for k,v in row.items() if k!='first_block_sha256'},indent=2))
    print('\nResults:',folder.resolve())
    print('These statistics do not prove unpredictability or NIST SP 800-90B compliance.')

if __name__=='__main__':
    try: main()
    except (RuntimeError,OSError,ValueError) as e:
        raise SystemExit(f'ERROR: {e}')
