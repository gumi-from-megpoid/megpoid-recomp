#!/usr/bin/env python3
"""A stand-in for Discord: listens where Discord would in the folder given, and prints what it is told.

    fake_discord.py <folder> <seconds>
"""
import json, os, socket, struct, sys, time

folder, end = sys.argv[1], time.time() + float(sys.argv[2])
path = os.path.join(folder, "discord-ipc-0")
if os.path.exists(path):
    os.unlink(path)
server = socket.socket(socket.AF_UNIX)
server.bind(path)
server.listen(1)
server.settimeout(1)
start = time.time()


def send(to, op, message):
    data = json.dumps(message).encode()
    to.sendall(struct.pack("<II", op, len(data)) + data)


def take(of, n):
    data = b""
    while len(data) < n:
        more = of.recv(n - len(data))
        if not more:
            raise EOFError
        data += more
    return data


while time.time() < end:
    try:
        client = server.accept()[0]
    except socket.timeout:
        continue
    client.settimeout(1)
    pinged = False
    try:
        while time.time() < end:
            try:
                head = take(client, 8)
            except socket.timeout:
                continue
            op, size = struct.unpack("<II", head)
            message = json.loads(take(client, size))
            print("%6.1f" % (time.time() - start), op, json.dumps(message, ensure_ascii=False), flush=True)
            if op == 0:
                send(client, 1, {"cmd": "DISPATCH", "evt": "READY", "data": {"v": 1}})
            elif op == 1:
                send(client, 1, {"cmd": message["cmd"], "nonce": message["nonce"], "evt": None, "data": {}})
                if not pinged:
                    pinged = True
                    send(client, 3, {"are you": "there"})
    except (EOFError, ConnectionError):
        print("%6.1f gone" % (time.time() - start), flush=True)
os.unlink(path)
