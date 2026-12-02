"""«Спросить» without a password: every keychain carries its own key, written into it at the factory.
   The key is "k1.<id>.<tag>": the id is the keychain's own address, the tag is made from a master secret that only the
   Worker (PIP_MASTER) and this computer know, so the Worker needs no list of keychains (worker/src/ask.js whoseKey).
   The app asks Bib for the key over Bluetooth: nobody types anything.

   python tools/askkey.py new                make a master secret: put it in the Worker (wrangler secret put PIP_MASTER)
                                             and keep a copy in backup/ask-master.txt (that folder is not in the repository)
   python tools/askkey.py key <id>           the key of one keychain (id: its address, 12 hex digits)
   python tools/askkey.py write COM10        read the board's address, make its key, write it, check it came back
   python tools/askkey.py check COM10        what the board carries now

   The master is read from the environment (PIP_ASK_MASTER) or from backup/ask-master.txt. Lose it and every key made
   from it is lost with it; a keychain whose key got out is turned off by PIP_REVOKED in the Worker (its id)."""
import hashlib
import hmac
import os
import re
import secrets
import subprocess
import sys
import time

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
MASTER_FILE = os.path.join(ROOT, "backup", "ask-master.txt")


def master():
    m = os.environ.get("PIP_ASK_MASTER") or (open(MASTER_FILE).read().strip() if os.path.exists(MASTER_FILE) else "")
    if len(m) < 32:
        sys.exit("no master secret: python tools/askkey.py new, then keep it in backup/ask-master.txt")
    return m


def make_key(m, ident):
    if not re.fullmatch(r"[0-9a-f]{12}", ident):
        sys.exit("the id is the keychain's address, 12 hex digits, lower case")
    tag = hmac.new(m.encode(), f"pip-ask:{ident}".encode(), hashlib.sha256).hexdigest()[:32]
    return f"k1.{ident}.{tag}"


def board_id(port):
    out = subprocess.run([sys.executable, "-m", "esptool", "-p", port, "read_mac"], capture_output=True, text=True).stdout
    found = re.search(r"MAC: ([0-9a-f:]{17})", out)
    if not found:
        sys.exit("could not read the board's address (is it plugged in, and no other program on the port?)\n" + out[-300:])
    return found.group(1).replace(":", "")


def talk(port, line):
    """One command to Bib over the cable and the "@A askkey ..." answer. The port is opened with the lines low: a board
    reset by it would start over."""
    import serial
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, 115200, 0.2
    s.dtr = s.rts = False
    s.open()
    try:
        s.reset_input_buffer()
        s.write((line + "\n").encode())
        end = time.time() + 6
        buf = b""
        while time.time() < end:
            buf += s.read(512)
            m = re.search(rb"@A askkey (\S+)", buf)
            if m:
                return m.group(1).decode()
        sys.exit("Bib did not answer: an older firmware (it needs 1.13.0 or newer), or the debug page holds the port")
    finally:
        s.close()


def main():
    args = sys.argv[1:]
    if args[:1] == ["new"]:
        print(secrets.token_urlsafe(48))
    elif args[:1] == ["key"] and len(args) == 2:
        print(make_key(master(), args[1].lower()))
    elif args[:1] == ["write"] and len(args) == 2:
        ident = board_id(args[1])
        key = make_key(master(), ident)
        got = talk(args[1], f"askkey {key}")
        print("board", ident, "carries", got)
        sys.exit(0 if got == key else "it did not keep the key")
    elif args[:1] == ["check"] and len(args) == 2:
        ident = board_id(args[1])
        got = talk(args[1], "askkey")
        print("board", ident, "carries", got, "(right)" if got == make_key(master(), ident) else "(NOT what this master makes)")
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
