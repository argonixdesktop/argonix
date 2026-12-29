# the names of the compositor's globals that belong to the desktop alone, as this program is offered them
import os,socket,struct
s=socket.socket(socket.AF_UNIX); s.settimeout(3); s.connect(os.path.join(os.environ['XDG_RUNTIME_DIR'],os.environ.get('WAYLAND_DISPLAY','wayland-0')))
s.sendall(struct.pack('=IIIIII',1,12<<16|1,2,1,12<<16|0,3)); b=b''; names=[]
while True:
    b+=s.recv(65536); done=False
    while len(b)>=8:
        o,x=struct.unpack('=II',b[:8]); n=x>>16
        if len(b)<n: break
        if o==2 and x&0xffff==0: l=struct.unpack('=I',b[12:16])[0]; names.append(b[16:16+l-1].decode())
        if o==3: done=True
        b=b[n:]
    if done: break
print(len(names),*sorted(n for n in names if n.startswith(('zwlr','pd_','swc','ext_session'))))
