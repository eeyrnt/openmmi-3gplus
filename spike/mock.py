import re,struct,sys
def m(t,d): return struct.pack('<IIII',0x55aa55aa,len(d),t,t^0xffffffff)+d
es=open(sys.argv[1],'rb').read()
aus=[a for a in re.split(rb'(?=\x00\x00\x00\x01\x09)',es) if a]      # split on access-unit delimiters
out=b'' if len(sys.argv)<4 else b'\x13garbage'               # optional corrupt lead-in
for i,a in enumerate(aus):
    out+=m(6,struct.pack('<5I',800,480,0,len(a),0)+a)
    if i%2==0: out+=m(7,struct.pack('<IfI',4,0,1)+bytes(1920))
open(sys.argv[2],'wb').write(out); print('access units',len(aus),'bytes',len(out))
