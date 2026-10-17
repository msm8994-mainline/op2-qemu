#!/usr/bin/env python3
"""Run a command on the emulated phone's serial console shell (the debug
boot image starts one) and print its output.

usage: sh.py [--sock images/serial.sock] [--timeout S] COMMAND...
"""
import argparse, os, socket, time
ap = argparse.ArgumentParser()
ap.add_argument('--sock', default=os.path.join(os.path.dirname(__file__),
                                               '../images/serial.sock'))
ap.add_argument('--timeout', type=float, default=10)
ap.add_argument('cmd', nargs='+')
a = ap.parse_args()
s = socket.socket(socket.AF_UNIX)
s.connect(a.sock)
s.settimeout(0.3)
mark = 'XDONE%d' % os.getpid()
s.sendall(('\n' + ' '.join(a.cmd) + '; echo ' + mark[:2] + '"' + mark[2:]
           + '"\n').encode())
buf = b''
end = time.time() + a.timeout
while time.time() < end and mark.encode() not in buf:
    try:
        buf += s.recv(65536)
    except socket.timeout:
        pass
out = buf.decode(errors='replace')
i = out.find(' '.join(a.cmd))
out = out[i + len(' '.join(a.cmd)):] if i >= 0 else out
print(out.split(mark)[0].replace('\r', '').strip('\n'))
