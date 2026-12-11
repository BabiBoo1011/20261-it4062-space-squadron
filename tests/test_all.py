#!/usr/bin/env python3
"""Bo kiem thu tu dong toan bo luong game Space Squadron."""

import os
import shutil
import socket
import subprocess
import tempfile
import time

PORT = 19995

def load_answers():
    ans = {}
    with open("data/questions.txt", "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line.startswith("MCQ|"):
                p = line[4:].split("|")
                ans[p[0]] = p[5]
            elif line.startswith("SHORT|"):
                p = line[6:].split("|")
                ans[p[0]] = p[1]
    return ans

def connect():
    s = socket.socket()
    s.connect(("127.0.0.1", PORT))
    s.settimeout(4.0)
    return s

def send_cmd(s, cmd):
    s.sendall((cmd + "\n").encode())
    buf = ""
    while True:
        chunk = s.recv(4096).decode()
        if not chunk:
            break
        buf += chunk
        for line in buf.splitlines():
            if line.startswith("OK") or line.startswith("ERR"):
                return buf.strip()
    return buf.strip()

def main():
    # Chay trong thu muc tam de khong dung toi data/accounts.txt va logs that
    server_bin = os.path.abspath("server_bin")
    tmp = tempfile.TemporaryDirectory()
    shutil.copytree("data", os.path.join(tmp.name, "data"), ignore=shutil.ignore_patterns("accounts.txt"))
    os.mkdir(os.path.join(tmp.name, "logs"))
    os.chdir(tmp.name)

    srv = subprocess.Popen([server_bin, str(PORT)], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    time.sleep(0.3)
    q_ans = load_answers()

    try:
        # 1. Stream framing (split & pipelined)
        s0 = connect()
        s0.sendall(b"PI")
        time.sleep(0.03)
        s0.sendall(b"NG\nPING\n")
        time.sleep(0.05)
        r0 = s0.recv(4096).decode().strip().splitlines()
        assert r0 == ["OK PONG", "OK PONG"], f"Framing failed: {r0}"
        print("[PASS] 1. TCP stream framing (split & pipelined)")

        # 2. Auth, RBAC & Duplicate login
        assert "ERR" in send_cmd(s0, "WHOAMI")
        assert "OK" in send_cmd(s0, "REGISTER pl1 pass123")
        assert "OK" in send_cmd(s0, "LOGIN pl1 pass123")
        assert "state=LOBBY" in send_cmd(s0, "WHOAMI")
        s_dup = connect()
        assert "ERR" in send_cmd(s_dup, "LOGIN pl1 pass123")
        s_dup.close()
        print("[PASS] 2. Auth, RBAC & session check")

        # 3. Team lifecycle
        s1, s2, s3 = connect(), connect(), connect()
        for idx, (sock, u) in enumerate([(s1, "pl2"), (s2, "pl3"), (s3, "pl4")]):
            assert "OK" in send_cmd(sock, f"REGISTER {u} pass123")
            assert "OK" in send_cmd(sock, f"LOGIN {u} pass123")

        assert "OK TEAM_CREATE Alpha" in send_cmd(s0, "TEAM_CREATE Alpha")
        assert "Alpha:1/3" in send_cmd(s1, "TEAM_LIST")
        assert "OK TEAM_JOIN Alpha" in send_cmd(s1, "TEAM_JOIN Alpha")
        s0.recv(4096)
        assert "OK TEAM_APPROVE pl2" in send_cmd(s0, "TEAM_APPROVE pl2")
        s1.recv(4096)
        assert "OK TEAM_INVITE pl3" in send_cmd(s0, "TEAM_INVITE pl3")
        s2.recv(4096)
        assert "OK INVITE_ACCEPT Alpha" in send_cmd(s2, "INVITE_ACCEPT Alpha")
        s0.recv(4096); s1.recv(4096)
        assert "OK TEAM_KICK pl3" in send_cmd(s0, "TEAM_KICK pl3")
        s2.recv(4096); s1.recv(4096)
        assert "OK TEAM_LEAVE" in send_cmd(s1, "TEAM_LEAVE")
        s0.recv(4096)
        assert "OK TEAM_CREATE Beta" in send_cmd(s1, "TEAM_CREATE Beta")
        print("[PASS] 3. Team CRUD, join/approve, invite/accept, kick, leave")

        # 4. Challenge & Start
        assert "OK CHALLENGE Beta" in send_cmd(s0, "CHALLENGE Beta")
        s1.recv(4096)
        assert "OK CHALLENGE_ACCEPT Alpha" in send_cmd(s1, "CHALLENGE_ACCEPT Alpha")
        s0.recv(4096)
        assert "OK START" in send_cmd(s0, "START")
        s1.recv(4096)
        assert "hp=1000" in send_cmd(s0, "STATUS")
        assert "pl1:Alpha:1000:0:alive" in send_cmd(s0, "SHIPS")
        print("[PASS] 4. Challenge & match start")

        # 5. Chest, Shop, Attack, Match End
        time.sleep(3.5)
        evt = s0.recv(4096).decode().strip()
        s1.recv(4096)
        parts = evt.split(" ", 5)
        cid = parts[2]
        q_text = parts[5].split("|")[0]
        assert "ERR 433" in send_cmd(s0, f"OPEN_CHEST {cid} WRONG_ANS")
        assert "OK OPEN_CHEST" in send_cmd(s0, f"OPEN_CHEST {cid} {q_ans[q_text]}")
        s1.recv(4096)
        assert "ERR 434" in send_cmd(s1, f"OPEN_CHEST {cid} {q_ans[q_text]}")
        assert "ERR 430" in send_cmd(s0, "BUY AMMO_30MM 30000000")
        assert "ERR 400" in send_cmd(s0, "BUY AMMO_30MM -5")
        assert "OK BUY AMMO_30MM" in send_cmd(s0, "BUY AMMO_30MM 1")
        print("[PASS] 5. Chest drop/open & shop")

        for _ in range(100):
            s0.sendall(b"ATTACK pl2 CANNON\n")
            time.sleep(0.005)
        tail = ""
        while "EVT MATCH_END" not in tail:
            tail += s0.recv(65536).decode()
        assert "EVT SHIP_DESTROYED pl2" in tail
        assert "EVT MATCH_END 1 winner=Alpha" in tail
        print("[PASS] 6. Attack, damage & match result")

        # 6. Log & win/loss persistence
        with open("logs/server.log", "r", encoding="utf-8") as lf:
            log_txt = lf.read()
        assert "LOGIN pl1 ******" in log_txt
        assert "pass123" not in log_txt
        with open("data/accounts.txt", "r", encoding="utf-8") as af:
            acc_txt = af.read()
        assert "pl1:pass123:1:0" in acc_txt
        assert "pl2:pass123:0:1" in acc_txt
        print("[PASS] 7. Activity log (masked password) & win/loss persistence")

        for sock in (s0, s1, s2, s3):
            sock.close()
        print("\nALL TESTS PASSED!")
    finally:
        srv.terminate()
        srv.wait()

if __name__ == "__main__":
    main()
