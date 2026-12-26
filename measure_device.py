# A network serial server with Nagle's algorithm on: each 8-byte frame goes out in two parts, 5 ms apart.
import socket,sys,time
port=int(sys.argv[1]);n=int(sys.argv[2]);nagle=sys.argv[3]=='nagle'
l=socket.create_server(('0.0.0.0',port));print('listening',flush=True)
s,_=l.accept();s.setsockopt(socket.IPPROTO_TCP,socket.TCP_NODELAY,0 if nagle else 1)
s.sendall(b'\xff\xfd\x2c\xff\xfb\x2c');time.sleep(1);s.settimeout(2)
out=[];buf=b'';lost=0
for i in range(n):
    f=b'<%06d>'%i
    s.sendall(f[:4]);time.sleep(.005);t=time.monotonic();s.sendall(f[4:])
    try:
        while f not in buf: buf+=s.recv(4096)
        out.append((time.monotonic()-t)*1e3)
    except socket.timeout: lost+=1
    buf=b'';time.sleep(.045)
out.sort();q=lambda p:out[int((len(out)-1)*p)]
print('DEVICE',sys.argv[3],'n=%d p50=%.2f p95=%.2f p99=%.2f max=%.2f over_35ms=%d lost=%d'%(len(out),q(.5),q(.95),q(.99),out[-1],sum(x>35 for x in out),lost),flush=True)
