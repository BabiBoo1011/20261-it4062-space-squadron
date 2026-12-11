#!/usr/bin/env python3
"""Kiem thu hoi quy cho cac loi da sua. Chay sau `make`, tu thu muc goc."""

import os
import shutil
import socket
import subprocess
import tempfile
import time

PORT = 19996


class Client:
    def __init__(self, user=None):
        self.s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
        self.f = self.s.makefile("r", encoding="utf-8", newline="\n")
        if user:
            assert self.cmd(f"REGISTER {user} pass123") == "OK REGISTER"
            assert self.cmd(f"LOGIN {user} pass123").startswith("OK")

    def cmd(self, line):
        """Gui 1 lenh, bo qua EVT, tra ve dong OK/ERR."""
        self.s.sendall((line + "\n").encode())
        while True:
            r = self.f.readline().rstrip("\n")
            if not r.startswith("EVT"):
                return r

    def close(self):
        self.f.close()
        self.s.close()


def start_match(a, b, b_name="Beta"):
    assert a.cmd(f"CHALLENGE {b_name}").startswith("OK")
    assert b.cmd("CHALLENGE_ACCEPT Alpha").startswith("OK")
    assert a.cmd("START").startswith("OK")


def test_register_follows_spec(_):
    c = Client()
    for bad in ("a" * 36 + " pass123", "ab pass123", "a,b,c pass123",
                "bob abc", "bob " + "p" * 33, "bob pass word"):
        r = c.cmd("REGISTER " + bad)
        assert r.startswith("ERR 400"), f"REGISTER {bad!r} -> {r}"
    assert c.cmd("REGISTER " + "a" * 20 + " " + "p" * 32) == "OK REGISTER"
    assert c.cmd("LOGIN " + "a" * 20 + " " + "p" * 32).startswith("OK")


def test_unknown_command_has_code(_):
    r = Client("bob").cmd("FOO bar")
    assert r.startswith("ERR 400"), r


def test_start_drops_other_challenges(_):
    a, b, c = Client("aaa"), Client("bbb"), Client("ccc")
    for cli, team in ((a, "Alpha"), (b, "Beta"), (c, "Gamma")):
        assert cli.cmd(f"TEAM_CREATE {team}").startswith("OK")
    for cli, team in ((b, "Beta"), (c, "Gamma")):
        assert a.cmd(f"CHALLENGE {team}").startswith("OK")
        assert cli.cmd("CHALLENGE_ACCEPT Alpha").startswith("OK")
    assert a.cmd("START").startswith("OK")
    r = c.cmd("START")
    assert r == "ERR 412 no accepted challenge", r


def test_offline_player_leaves_team_after_match(_):
    a, b1, b2 = Client("aaa"), Client("bbb"), Client("ccc")
    assert a.cmd("TEAM_CREATE Alpha").startswith("OK")
    assert b1.cmd("TEAM_CREATE Beta").startswith("OK")
    assert b2.cmd("TEAM_JOIN Beta").startswith("OK")
    assert b1.cmd("TEAM_APPROVE ccc").startswith("OK")
    start_match(a, b1)
    a.close()
    for shooter in (b1, b2):
        for _ in range(50):
            assert shooter.cmd("ATTACK aaa CANNON").startswith("OK")
    r = b1.cmd("TEAM_LIST")
    assert "Alpha" not in r and "Beta" in r, r


def test_abandoned_match_is_cancelled(_):
    a, b = Client("aaa"), Client("bbb")
    a.cmd("TEAM_CREATE Alpha")
    b.cmd("TEAM_CREATE Beta")
    start_match(a, b)
    a.close()
    b.close()
    time.sleep(0.3)
    r = Client("ccc").cmd("TEAM_LIST")
    assert r == "OK TEAM_LIST", r


def test_stalled_client_does_not_freeze_server(_):
    slow = socket.socket()
    slow.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
    slow.connect(("127.0.0.1", PORT))
    slow.settimeout(10)
    try:
        slow.sendall(b"x\n" * 600000)  # khong bao gio doc phan hoi
    except OSError:
        pass
    time.sleep(8)  # du lau de buffer gui cua server day
    assert Client().cmd("PING") == "OK PONG"
    slow.close()


def test_log_has_result_and_no_password(d):
    c = Client()
    c.cmd("LOGIN nobody secret99")
    c.cmd("login nobody secret99")
    time.sleep(0.1)
    with open(os.path.join(d, "logs/server.log"), encoding="utf-8") as f:
        log = f.read()
    assert "LOGIN nobody ****** -> ERR 404" in log, log
    assert "secret99" not in log, log


def test_client_handles_many_lines_at_once(d):
    cli = [os.path.abspath("client_bin"), "127.0.0.1", str(PORT)]
    # Dan nhieu dong mot luc, stdin van mo: moi dong phai duoc gui ngay
    p = subprocess.Popen(cli, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
    p.stdin.write(b"PING\nPING\nPING\n")
    p.stdin.flush()
    time.sleep(0.5)
    with open(os.path.join(d, "logs/server.log"), encoding="utf-8") as f:
        sent = sum("PING" in line for line in f)
    p.kill()
    p.wait()
    assert sent == 3, f"server chi nhan {sent}/3 lenh"
    # Dua lenh qua pipe: phai in du phan hoi roi moi thoat
    for tail in ("", "QUIT\n"):
        out = subprocess.run(cli, input="PING\nPING\n" + tail, capture_output=True,
                             text=True, timeout=5).stdout
        assert out.count("OK PONG") == 2, out


def test_chests_keep_spawning(d):
    src, exe = os.path.join(d, "t.c"), os.path.join(d, "t")
    with open(src, "w") as f:
        f.write('#include "chest.h"\nint main(void) { chest_init();\n'
                'for (int i = 0; i < MAX_CHESTS * 3; i++) if (!chest_spawn(1)) return 1;\n'
                'return 0; }\n')
    subprocess.run(["gcc", "-Icommon", "-Iserver", "server/chest.c", src, "-o", exe], check=True)
    assert subprocess.run([exe]).returncode == 0, "het slot ruong thi ngung tha ruong"


def run(test):
    """Moi test chay 1 server rieng trong thu muc tam, khong dung toi du lieu that."""
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "data"))
        os.makedirs(os.path.join(d, "logs"))
        shutil.copy("data/questions.txt", os.path.join(d, "data"))
        srv = subprocess.Popen([os.path.abspath("server_bin"), str(PORT)], cwd=d,
                               stdout=subprocess.DEVNULL)
        time.sleep(0.2)
        try:
            test(d)
            print(f"[PASS] {test.__name__}")
            return True
        except Exception as e:
            print(f"[FAIL] {test.__name__}: {type(e).__name__}: {str(e)[:150]}")
            return False
        finally:
            srv.kill()
            srv.wait()


if __name__ == "__main__":
    results = [run(t) for name, t in list(globals().items()) if name.startswith("test_")]
    print(f"\n{sum(results)}/{len(results)} PASSED")
    raise SystemExit(0 if all(results) else 1)
