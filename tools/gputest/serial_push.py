#!/usr/bin/env python3
"""Copy a file to the emulated phone through its serial console shell
(when adb is not available): base64 in short lines, decoded by toybox.

usage: serial_push.py SOCK LOCAL REMOTE"""
import base64, os, socket, sys, time

sock, local, remote = sys.argv[1:4]
s = socket.socket(socket.AF_UNIX)
s.connect(sock)
s.settimeout(0.05)


def drain(t=0.05):
    end = time.time() + t
    buf = b''
    while time.time() < end:
        try:
            buf += s.recv(65536)
        except socket.timeout:
            pass
    return buf


def run(cmd, wait=0.3):
    s.sendall((cmd + '\n').encode())
    return drain(wait)


data = base64.b64encode(open(local, 'rb').read()).decode()
tmp = remote + '.b64'
run('rm -f %s %s' % (tmp, remote))
for i in range(0, len(data), 200):
    run('echo %s >> %s' % (data[i:i + 200], tmp), 0.08)
out = run('base64 -d %s > %s && chmod 755 %s && rm %s && ls -l %s' %
          (tmp, remote, remote, tmp, remote), 2)
print(out.decode(errors='replace').splitlines()[-2:])
