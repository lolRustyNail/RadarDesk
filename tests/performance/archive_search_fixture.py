# SPDX-License-Identifier: MIT
# Creates synthetic replay JSONL only; never accesses a device or an existing capture.
import base64, hashlib, json, os, sys
path, n = sys.argv[1], int(sys.argv[2])
diverse = len(sys.argv)>3 and sys.argv[3]=='diverse'
def line(x): return json.dumps(x,separators=(',',':')).encode()+b'\n'
with open(path, 'xb') as f:
    f.write(line({'type':'radardesk','schema':2,'source':'mock'}))
    h=hashlib.sha256()
    for i in range(n):
        serial = i%31==30
        fd = i%3!=0
        ext = i%13==12
        channel = 'CAN0' if (i//2)%2==0 else 'CAN1'
        idv = (0x18FF0000 if ext else 0x300) + i%32
        if diverse and i%128!=0:
            idv = (0x10000000 | ((i*2654435761)&0xfffffff)) if ext else (i*193)%2048
            while not ext and idv in (0x7FE,0x35E,0x6AA,0x300): idv=(idv+1)%2048
        payload = (i.to_bytes(8,'little')+ bytes([0x80,0x00,0xAB,0xFF])*14)[:64 if fd else 8]
        if i in (n//4+1,n*3//4+1,n-3):
            serial=ext=False; fd=True; channel='CAN0'; idv=0x6AA
            payload=bytes.fromhex('AA12AB34FF')+bytes(59)
        # Keep an exact same numeric ID on right channel but opposite format.
        if i%1024==7: serial=False; channel='CAN0'; idv=0x6AA; ext=True
        # UART labelled CAN0 cannot be interpreted as a CAN frame.
        if serial: channel='CAN0'; payload=b'mock-text'
        stamp=1000000+(i//2)*500000
        row={'type':'event','seq':str(7+3*i),'monoNs':str(stamp),'captureMonoNs':str(stamp),
             'deviceTimestampNs':'-1','sourceKey':'synthetic/archive-perf','sourceSeq':str(i+1),
             'epoch':'1','txOwner':'0','channel':channel,'serial':serial,'tx':(i%17==16),
             'data64':base64.b64encode(payload).decode(),'note':'SYNTHETIC PERF'}
        if not serial: row.update({'id':idv,'fd':fd,'extended':ext,'brs':fd and i%5!=0})
        b=line(row);f.write(b);h.update(b)
    f.write(line({'type':'footer','count':str(n),'dropped':'0','sha256':h.hexdigest()}))
print(path,n,os.stat(path).st_size)
