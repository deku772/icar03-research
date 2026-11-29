#!/usr/bin/env python3
"""iCAR03 root: busybox telnetd on device :23 -> 127.0.0.1:2323 (adb forward)."""
import socket, sys, time, re
HOST, PORT = "127.0.0.1", 2323
PAT = re.compile(rb"RC(\d{5,10})=(\d+)")

def run(cmd, timeout=300):
    s = socket.create_connection((HOST, PORT), timeout=10)
    s.settimeout(1.0)
    try: s.recv(4096)
    except Exception: pass
    s.sendall((cmd.rstrip("\n") + "\necho RC$RANDOM$RANDOM=$?\n").encode())
    buf = b""; end = time.time() + timeout
    while time.time() < end:
        try:
            d = s.recv(65536)
            if not d: break
            buf += d
            if PAT.search(buf): break
        except socket.timeout:
            if PAT.search(buf): break
    try: s.sendall(b"exit\n"); s.close()
    except Exception: pass
    txt = buf.decode("utf-8", "replace").replace("\r\r\n", "\n").replace("\r\n", "\n")
    m = re.search(r"RC(\d{5,10})=(\d+)", txt)
    rc = m.group(2) if m else "?"
    out = txt[:m.start()] if m else txt
    out = re.sub(r"^\s*:/ # ?", "", out, count=1)
    return rc, out.strip("\n")

if __name__ == "__main__":
    rc, out = run(" ".join(sys.argv[1:]) if len(sys.argv) > 1 else sys.stdin.read())
    sys.stdout.write(out + "\n")
    if rc not in ("0", ""): sys.stderr.write(f"[rc={rc}]\n")
