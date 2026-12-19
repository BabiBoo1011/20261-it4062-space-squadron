#!/usr/bin/env python3
"""Kiem thu theo de bai va docs/protocol.md. Tu bien dich ban co ASan/UBSan.

Chay tu bat ky dau: python3 tests/test_spec.py [ten_test ...]
"""

import atexit
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = tempfile.mkdtemp(prefix="ss_build_")
atexit.register(shutil.rmtree, BUILD, True)
FLAGS = ["-Wall", "-Wextra", "-Werror", "-std=c99", "-g",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
SERVER_SRC = ["server/main.c", "server/logger.c", "server/auth.c", "server/team.c",
              "server/match.c", "server/chest.c", "common/framing.c"]
CLIENT_SRC = ["client/main.c", "common/framing.c"]
_cache = {}

# Ruong tha nhanh va nhieu coin de thu cua hang / tan cong
RICH = {"CHEST_BRONZE_COIN": 20000, "CHEST_SILVER_COIN": 20000, "CHEST_GOLD_COIN": 20000,
        "CHEST_SPAWN_MIN_SEC": 1, "CHEST_SPAWN_MAX_SEC": 1}


def build(sources=SERVER_SRC, **defines):
    """Bien dich (co the doi hang so trong protocol.h), tra ve duong dan file chay."""
    key = (tuple(sources), tuple(sorted(defines.items())))
    if key not in _cache:
        d = tempfile.mkdtemp(dir=BUILD)
        for sub in ("server", "client", "common"):
            shutil.copytree(os.path.join(ROOT, sub), os.path.join(d, sub))
        path = os.path.join(d, "common/protocol.h")
        with open(path, encoding="utf-8") as f:
            text = f.read()
        for name, value in defines.items():
            text, n = re.subn(rf"(#define\s+{name}\s+)\d+", rf"\g<1>{value}", text)
            assert n == 1, f"protocol.h khong co {name}"
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        subprocess.run(["gcc", *FLAGS, "-Icommon", "-Iserver", *sources, "-o", "bin"],
                       cwd=d, check=True)
        _cache[key] = os.path.join(d, "bin")
    return _cache[key]


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Server:
    def __init__(self, questions=None, **defines):
        self.bin = build(**defines)
        self.tmp = tempfile.TemporaryDirectory(prefix="ss_run_")
        self.dir = self.tmp.name
        os.mkdir(self.path("data"))
        os.mkdir(self.path("logs"))
        if questions is None:
            shutil.copy(os.path.join(ROOT, "data/questions.txt"), self.path("data"))
        else:
            self.write("data/questions.txt", questions)
        self.answers = {}
        for line in self.read("data/questions.txt").splitlines():
            p = line.strip().split("|")
            if len(p) > 2:
                self.answers[p[1]] = p[-1]
        self.port = free_port()
        self.clients = []
        self.proc = None
        self.start()

    def path(self, p):
        return os.path.join(self.dir, p)

    def read(self, p):
        with open(self.path(p), encoding="utf-8", errors="replace") as f:
            return f.read()

    def write(self, p, text):
        with open(self.path(p), "w", encoding="utf-8") as f:
            f.write(text)

    def start(self):
        err = open(self.path("stderr.txt"), "a")
        self.proc = subprocess.Popen([self.bin, str(self.port)], cwd=self.dir,
                                     stdout=subprocess.DEVNULL, stderr=err)
        err.close()
        for _ in range(200):
            try:
                with socket.create_connection(("127.0.0.1", self.port), timeout=1) as s:
                    s.sendall(b"PING\n")
                    assert s.recv(64) == b"OK PONG\n"
                return
            except ConnectionRefusedError:
                time.sleep(0.02)
        raise AssertionError("server khong khoi dong")

    def stop(self):
        """Dung server; bao loi neu server da chet hoac sanitizer keu."""
        died = self.proc.poll()
        self.proc.kill()
        self.proc.wait()
        err = self.read("stderr.txt")
        assert died is None, f"server da chet (ma {died}): {err[:600]}"
        assert "runtime error" not in err and "AddressSanitizer" not in err, err[:600]

    def client(self, user=None):
        c = Client(self.port, user)
        self.clients.append(c)
        return c

    def close(self):
        for c in self.clients:
            c.close()
        self.tmp.cleanup()


class Client:
    def __init__(self, port, user=None):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=8)
        self.buf = b""
        self.events = []
        self.user = user
        if user:
            self.ok(f"REGISTER {user} pass123")
            self.ok(f"LOGIN {user} pass123")

    def readline(self):
        while b"\n" not in self.buf:
            d = self.s.recv(65536)
            if not d:
                return None
            self.buf += d
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode(errors="replace")

    def send(self, data):
        self.s.sendall(data)

    def reply(self):
        """Doc dong OK/ERR ke tiep, gom cac EVT vao self.events."""
        while True:
            r = self.readline()
            assert r is not None, f"{self.user}: server dong ket noi"
            if not r.startswith("EVT "):
                return r
            self.events.append(r[4:])

    def cmd(self, line):
        self.send((line + "\n").encode())
        return self.reply()

    def ok(self, line, expect=None):
        r = self.cmd(line)
        assert r.startswith("OK"), f"{self.user}: {line!r} -> {r}"
        if expect is not None:
            assert r == expect, f"{self.user}: {line!r} -> {r!r}, can {expect!r}"
        return r

    def err(self, code, line):
        r = self.cmd(line)
        assert r.startswith(f"ERR {code} "), f"{self.user}: {line[:60]!r} -> {r}, can ERR {code}"

    def pop(self):
        """Moi EVT da nhan toi luc nay (PING de chac chan khong con dong nao dang cho)."""
        r = self.cmd("PING")
        assert r == "OK PONG", f"{self.user}: du phan hoi {r!r}"
        ev, self.events = self.events, []
        return ev

    def wait(self, prefix, timeout=8):
        """Cho EVT bat dau bang prefix (lay ra khoi danh sach)."""
        end = time.time() + timeout
        while True:
            for i, e in enumerate(self.events):
                if e.startswith(prefix):
                    return self.events.pop(i)
            assert time.time() < end, f"{self.user}: khong thay EVT {prefix}"
            r = self.readline()
            assert r is not None and r.startswith("EVT "), f"{self.user}: dang cho EVT, nhan {r!r}"
            self.events.append(r[4:])

    def close(self):
        self.s.close()


# ---------------------------------------------------------------- dung chung

def team(srv, name, *users):
    """Tao doi, tra ve danh sach client (doi truong dung dau)."""
    cap = srv.client(users[0])
    cap.ok(f"TEAM_CREATE {name}")
    members = [cap]
    for u in users[1:]:
        m = srv.client(u)
        m.ok(f"TEAM_JOIN {name}")
        cap.ok(f"TEAM_APPROVE {u}")
        members.append(m)
    for c in members:
        c.pop()
    return members


def fight(a, b, a_name="Alpha", b_name="Beta"):
    a[0].ok(f"CHALLENGE {b_name}")
    b[0].ok(f"CHALLENGE_ACCEPT {a_name}")
    a[0].ok("START")
    for c in a + b:
        c.pop()


def two_teams(srv, na=2, nb=2):
    a = team(srv, "Alpha", *["aa1", "aa2", "aa3"][:na])
    b = team(srv, "Beta", *["bb1", "bb2", "bb3"][:nb])
    fight(a, b)
    return a, b


def parse_chest(srv, evt):
    """'CHEST <id> <tier> <loai> <cau>|..' -> (id, tier, dap an)"""
    _, cid, tier, _kind, rest = evt.split(" ", 4)
    return cid, tier, srv.answers[rest.split("|")[0]]


def get_coin(srv, client):
    """Mo ruong ke tiep (bo qua ruong cu da nam trong hang doi)."""
    client.pop()
    cid, _, ans = parse_chest(srv, client.wait("CHEST "))
    client.ok(f"OPEN_CHEST {cid} {ans}")


def status(c):
    return dict(kv.split("=") for kv in c.ok("STATUS").split()[2:])


# ---------------------------------------------------------------- truyen dong

def test_framing(srv):
    c = srv.client()
    for b in b"PING\n":
        c.send(bytes([b]))
        time.sleep(0.005)
    assert c.reply() == "OK PONG"
    c.send(b"PING\r\n" * 3 + b"PI")
    assert [c.reply() for _ in range(3)] == ["OK PONG"] * 3
    c.send(b"NG\n")
    assert c.reply() == "OK PONG"
    c.send(b"PING\n" * 2000)
    assert all(c.reply() == "OK PONG" for _ in range(2000))


def test_every_line_gets_one_reply(srv):
    c = srv.client()
    for line in ("", "   ", "\t", "\x00\x01\x02", "ping", "x" * 4095):
        r = c.cmd(line)
        assert r.startswith("ERR "), f"{line[:20]!r} -> {r}"
        assert c.cmd("PING") == "OK PONG"


def test_line_too_long(srv):
    c = srv.client("bob")
    c.err(400, "TEAM_CREATE " + "x" * 5000)
    c.ok("TEAM_LIST", "OK TEAM_LIST")
    other = srv.client()
    c.send(b"y" * 20000)  # khong co '\n': server ngat ket noi nay
    try:
        assert c.readline() is None
    except ConnectionResetError:
        pass
    assert other.cmd("PING") == "OK PONG"


# ---------------------------------------------------------------- cu phap & phan quyen

PROTECTED = ["WHOAMI", "TEAM_CREATE x", "TEAM_LIST", "TEAM_MEMBERS x", "TEAM_DELETE",
             "TEAM_LEAVE", "TEAM_KICK x", "TEAM_JOIN x", "TEAM_APPROVE x", "TEAM_REJECT x",
             "TEAM_INVITE x", "INVITE_ACCEPT x", "INVITE_DECLINE x", "CHALLENGE x",
             "CHALLENGE_ACCEPT x", "CHALLENGE_DECLINE x", "START", "STATUS", "SHIPS",
             "OPEN_CHEST 1 A", "BUY MISSILE", "REPAIR 1", "ATTACK x CANNON"]


def test_requires_login(srv):
    c = srv.client()
    for line in PROTECTED:
        c.err(401, line)
    c.err(401, "LOGOUT")


def test_missing_arguments(srv):
    c = srv.client("bob")
    for cmd in ("TEAM_CREATE", "TEAM_MEMBERS", "TEAM_KICK", "TEAM_JOIN", "TEAM_APPROVE",
                "TEAM_REJECT", "TEAM_INVITE", "INVITE_ACCEPT", "INVITE_DECLINE", "CHALLENGE",
                "CHALLENGE_ACCEPT", "CHALLENGE_DECLINE", "OPEN_CHEST", "OPEN_CHEST 1",
                "OPEN_CHEST 1   ", "OPEN_CHEST abc A", "OPEN_CHEST 1abc A", "BUY", "REPAIR",
                "ATTACK", "ATTACK x", "REGISTER", "REGISTER a", "LOGIN", "LOGIN a", "FOO"):
        c.err(400, cmd)


def test_extra_arguments(srv):
    c = srv.client("bob")
    for line in ("PING x", "WHOAMI x", "LOGOUT x", "TEAM_CREATE Alpha x", "TEAM_LIST x",
                 "TEAM_MEMBERS Alpha x", "TEAM_DELETE x", "TEAM_LEAVE x", "TEAM_KICK a x",
                 "TEAM_JOIN a x", "TEAM_APPROVE a x", "TEAM_REJECT a x", "TEAM_INVITE a x",
                 "INVITE_ACCEPT a x", "INVITE_DECLINE a x", "CHALLENGE a x",
                 "CHALLENGE_ACCEPT a x", "CHALLENGE_DECLINE a x", "START x", "STATUS x",
                 "SHIPS x", "BUY AMMO_30MM 1 x", "REPAIR 1 x", "ATTACK a CANNON x",
                 "REGISTER abc pass x", "LOGIN abc pass x"):
        c.err(400, line)
    c.ok("TEAM_LIST", "OK TEAM_LIST")  # lenh sai cu phap khong co tac dung phu


def test_wrong_state(srv):
    c = srv.client("bob")
    for line in ("TEAM_DELETE", "TEAM_LEAVE", "TEAM_KICK x", "TEAM_APPROVE x", "TEAM_REJECT x",
                 "TEAM_INVITE x", "CHALLENGE x", "CHALLENGE_ACCEPT x", "CHALLENGE_DECLINE x",
                 "START", "STATUS", "SHIPS", "OPEN_CHEST 1 A", "BUY MISSILE", "REPAIR 1",
                 "ATTACK x CANNON"):
        c.err(412, line)
    _, mem = team(srv, "Alpha", "cap", "mem")
    for line in ("TEAM_DELETE", "TEAM_KICK cap", "TEAM_APPROVE x", "TEAM_REJECT x",
                 "TEAM_INVITE bob", "CHALLENGE x", "CHALLENGE_ACCEPT x",
                 "CHALLENGE_DECLINE x", "START"):
        mem.err(403, line)


# ---------------------------------------------------------------- tai khoan & phien

def test_accounts_and_sessions(srv):
    a, b = srv.client(), srv.client()
    for bad in ("ab pass123", "a" * 21 + " pass123", "a-b pass123", "abc 123",
                "abc " + "p" * 33, "abc pa:ss"):
        a.err(400, "REGISTER " + bad)
    a.ok("REGISTER abc pass123", "OK REGISTER")
    a.err(409, "REGISTER abc other")
    a.err(404, "LOGIN nobody pass123")
    a.err(420, "LOGIN abc wrong")
    a.ok("LOGIN abc pass123", "OK LOGIN abc")
    a.err(412, "LOGIN abc pass123")
    a.ok("WHOAMI", "OK WHOAMI user=abc state=LOBBY team=-")
    b.err(410, "LOGIN abc pass123")
    b.err(420, "LOGIN abc wrong")  # khong lo tai khoan dang online khi sai mat khau
    a.ok("LOGOUT", "OK LOGOUT")
    a.err(401, "WHOAMI")
    b.ok("LOGIN abc pass123")
    b.close()
    time.sleep(0.1)
    a.ok("LOGIN abc pass123")  # mat ket noi = dang xuat


def test_accounts_survive_restart(srv):
    srv.client("abc")
    srv.stop()
    srv.start()
    c = srv.client()
    c.err(409, "REGISTER abc pass123")
    c.ok("LOGIN abc pass123")


def test_change_password(srv):
    a = srv.client()
    a.err(401, "PASSWD pass123 newpass1")
    a.ok("REGISTER abc pass123")
    a.ok("LOGIN abc pass123")
    a.err(400, "PASSWD pass123")
    a.err(400, "PASSWD pass123 a b")
    a.err(420, "PASSWD wrongpw newpass1")
    for bad in ("abc", "p" * 33, "new:pass"):
        a.err(400, "PASSWD pass123 " + bad)
    a.ok("PASSWD pass123 newpass1", "OK PASSWD")
    a.ok("LOGOUT")
    a.err(420, "LOGIN abc pass123")
    a.ok("LOGIN abc newpass1", "OK LOGIN abc")
    a.close()
    srv.stop()
    srv.start()
    b = srv.client()
    b.err(420, "LOGIN abc pass123")
    b.ok("LOGIN abc newpass1")  # mat khau moi da luu vao file
    log = srv.read("logs/server.log")
    assert "newpass1" not in log and "wrongpw" not in log
    assert re.search(r"\[abc\] PASSWD \*{6} -> OK PASSWD", log)


def test_server_full(srv):
    time.sleep(0.2)
    conns = []
    for _ in range(64):
        conns.append(srv.client())
        assert conns[-1].cmd("PING") == "OK PONG"
    extra = srv.client()
    assert extra.readline().startswith("ERR 500 ")
    assert extra.readline() is None
    conns[0].close()
    time.sleep(0.2)
    assert srv.client().cmd("PING") == "OK PONG"


# ---------------------------------------------------------------- doi

def test_team_lifecycle(srv):
    cap, m1, m2, out = (srv.client(u) for u in ("cap", "mem1", "mem2", "out"))
    cap.err(400, "TEAM_CREATE ab")
    cap.err(400, "TEAM_CREATE bad-name")
    cap.err(400, "TEAM_CREATE " + "n" * 21)
    cap.ok("TEAM_CREATE Alpha", "OK TEAM_CREATE Alpha")
    m1.err(409, "TEAM_CREATE Alpha")
    cap.err(412, "TEAM_CREATE Other")
    cap.err(412, "TEAM_JOIN Alpha")
    m1.err(404, "TEAM_JOIN Nope")
    m1.err(404, "TEAM_MEMBERS Nope")

    m1.ok("TEAM_JOIN Alpha", "OK TEAM_JOIN Alpha")
    m1.err(409, "TEAM_JOIN Alpha")
    assert cap.pop() == ["JOIN_REQUEST mem1"]
    cap.ok("TEAM_APPROVE mem1", "OK TEAM_APPROVE mem1")
    assert m1.pop() == ["JOIN_ACCEPTED Alpha"]
    assert cap.pop() == ["MEMBER_JOINED mem1"]

    cap.err(404, "TEAM_INVITE ghost")
    cap.err(412, "TEAM_INVITE mem1")
    cap.ok("TEAM_INVITE mem2", "OK TEAM_INVITE mem2")
    cap.err(409, "TEAM_INVITE mem2")
    assert m2.pop() == ["INVITE Alpha cap"]
    out.err(404, "INVITE_ACCEPT Alpha")
    m2.ok("INVITE_ACCEPT Alpha", "OK INVITE_ACCEPT Alpha")
    assert cap.pop() == ["MEMBER_JOINED mem2"]
    assert m1.pop() == ["MEMBER_JOINED mem2"]
    assert m2.pop() == []

    out.ok("TEAM_MEMBERS Alpha", "OK TEAM_MEMBERS Alpha captain=cap members=cap,mem1,mem2")
    out.ok("TEAM_LIST", "OK TEAM_LIST Alpha:3/3")
    out.err(421, "TEAM_JOIN Alpha")
    cap.err(421, "TEAM_INVITE out")

    cap.err(404, "TEAM_KICK cap")
    cap.err(404, "TEAM_KICK out")
    cap.ok("TEAM_KICK mem2", "OK TEAM_KICK mem2")
    assert m2.pop() == ["KICKED Alpha"]
    assert m1.pop() == ["MEMBER_LEFT mem2"]
    assert cap.pop() == ["MEMBER_LEFT mem2"]
    m1.ok("TEAM_LEAVE", "OK TEAM_LEAVE")
    assert cap.pop() == ["MEMBER_LEFT mem1"]

    m2.ok("TEAM_JOIN Alpha")
    cap.ok("TEAM_REJECT mem2", "OK TEAM_REJECT mem2")
    assert m2.pop() == ["JOIN_REJECTED Alpha"]
    cap.err(404, "TEAM_APPROVE mem2")
    cap.err(404, "TEAM_REJECT mem2")
    cap.pop()
    cap.ok("TEAM_INVITE mem2")
    m2.ok("INVITE_DECLINE Alpha", "OK INVITE_DECLINE Alpha")
    assert cap.pop() == ["INVITE_DECLINED mem2"]
    m2.err(404, "INVITE_ACCEPT Alpha")
    m2.err(404, "INVITE_DECLINE Alpha")

    m2.ok("TEAM_JOIN Alpha")
    cap.ok("TEAM_APPROVE mem2")
    m2.pop()
    cap.ok("TEAM_DELETE", "OK TEAM_DELETE")
    assert m2.pop() == ["TEAM_DELETED Alpha"]
    out.ok("TEAM_LIST", "OK TEAM_LIST")


def test_leaving_by_leave_logout_disconnect(srv):
    for how in ("TEAM_LEAVE", "LOGOUT", None):
        users = [f"u{how or 'drop'}{i}"[:20] for i in range(3)]
        cap, m1, m2 = team(srv, "T" + (how or "DROP"), *users)
        for who, expect in ((m1, f"MEMBER_LEFT {users[1]}"),
                            (cap, f"TEAM_DELETED T{how or 'DROP'}")):
            if how:
                who.ok(how)
            else:
                who.close()
                time.sleep(0.1)
            assert m2.pop() == [expect], how
        m2.ok("TEAM_LIST", "OK TEAM_LIST")


def test_creating_team_cancels_own_requests(srv):
    cap, u = srv.client("cap"), srv.client("usr")
    cap.ok("TEAM_CREATE Alpha")
    u.ok("TEAM_JOIN Alpha")
    u.ok("TEAM_CREATE Gamma")
    u.ok("TEAM_DELETE")
    cap.err(404, "TEAM_APPROVE usr")


def test_requests_expire(srv):
    cap, join, inv, cap2 = (srv.client(u) for u in ("cap", "join", "inv", "cap2"))
    cap.ok("TEAM_CREATE Alpha")
    cap2.ok("TEAM_CREATE Beta")
    join.ok("TEAM_JOIN Alpha")
    cap.ok("TEAM_INVITE inv")
    cap.ok("CHALLENGE Beta")
    for c in (cap, inv, cap2):
        c.pop()
    time.sleep(3.5)
    assert sorted(cap.pop()) == ["CHALLENGE_EXPIRED Alpha Beta", "INVITE_EXPIRED Alpha inv",
                                 "JOIN_EXPIRED Alpha join"]
    assert join.pop() == ["JOIN_EXPIRED Alpha join"]
    assert inv.pop() == ["INVITE_EXPIRED Alpha inv"]
    assert cap2.pop() == ["CHALLENGE_EXPIRED Alpha Beta"]
    cap.err(404, "TEAM_APPROVE join")
    inv.err(404, "INVITE_ACCEPT Alpha")
    cap2.err(404, "CHALLENGE_ACCEPT Alpha")


test_requests_expire.server = {"REQUEST_TIMEOUT_SEC": 2}


# ---------------------------------------------------------------- thach dau & tran

def test_challenge_and_start(srv):
    a1, a2 = team(srv, "Alpha", "aa1", "aa2")
    b1, b2 = team(srv, "Beta", "bb1", "bb2")
    (c1,) = team(srv, "Gamma", "cc1")
    a1.err(400, "CHALLENGE Alpha")
    a1.err(404, "CHALLENGE Nope")
    a1.ok("CHALLENGE Beta", "OK CHALLENGE Beta")
    assert b1.pop() == ["CHALLENGE Alpha"] and b2.pop() == []
    a1.err(409, "CHALLENGE Beta")
    b1.err(409, "CHALLENGE Alpha")
    a1.err(412, "START")
    b1.err(404, "CHALLENGE_ACCEPT Gamma")
    a1.err(404, "CHALLENGE_ACCEPT Beta")  # nguoi gui khong tu chap nhan duoc
    b1.ok("CHALLENGE_DECLINE Alpha", "OK CHALLENGE_DECLINE Alpha")
    assert a1.pop() == ["CHALLENGE_DECLINED Beta"]
    assert a2.pop() == ["CHALLENGE_DECLINED Beta"]
    b1.err(404, "CHALLENGE_DECLINE Alpha")
    a1.err(412, "START")

    a1.ok("CHALLENGE Beta")
    b1.ok("CHALLENGE_ACCEPT Alpha", "OK CHALLENGE_ACCEPT Alpha")
    for c in (a2, b2):
        assert c.pop()[-1] == "CHALLENGE_ACCEPTED Alpha Beta"
    assert a1.pop() == ["CHALLENGE_ACCEPTED Alpha Beta"]
    b1.pop()
    b1.err(404, "CHALLENGE_ACCEPT Alpha")
    b1.ok("START", "OK START 1")
    for c in (a1, a2, b1, b2):
        assert c.pop() == ["MATCH_START 1 Alpha Beta"]
    assert c1.pop() == []

    c1.err(412, "CHALLENGE Alpha")  # doi dang trong tran
    out = srv.client("out")
    out.err(412, "TEAM_JOIN Beta")


def test_rules_during_match(srv):
    (a1, a2), (b1, b2) = two_teams(srv)
    start = "hp=1000 armor=0,0 coin=0 ammo=50 lasers=0 laser_power=0 missiles=0"
    a1.ok("STATUS", "OK STATUS " + start)
    a1.ok("SHIPS", "OK SHIPS aa1:Alpha:1000:0:alive aa2:Alpha:1000:0:alive "
                   "bb1:Beta:1000:0:alive bb2:Beta:1000:0:alive")
    a2.ok("WHOAMI", "OK WHOAMI user=aa2 state=IN_MATCH team=Alpha")
    for line in ("TEAM_DELETE", "TEAM_LEAVE", "TEAM_KICK aa2", "TEAM_INVITE x",
                 "TEAM_APPROVE x", "TEAM_REJECT x", "CHALLENGE Beta", "CHALLENGE_ACCEPT Beta",
                 "CHALLENGE_DECLINE Beta", "LOGOUT", "START", "TEAM_CREATE Zeta",
                 "TEAM_JOIN Beta"):
        a1.err(412, line)
    a2.err(412, "LOGOUT")
    a2.close()
    time.sleep(0.1)
    back = srv.client()
    back.ok("LOGIN aa2 pass123")
    back.ok("WHOAMI", "OK WHOAMI user=aa2 state=IN_MATCH team=Alpha")
    back.ok("STATUS", "OK STATUS " + start)


def test_chest(srv):
    (a1, a2), (b1, b2) = two_teams(srv)
    (c1,), (d1,) = team(srv, "Gamma", "cc1"), team(srv, "Delta", "dd1")
    fight([c1], [d1], "Gamma", "Delta")
    evt = a1.wait("CHEST ")
    cid, tier, ans = parse_chest(srv, evt)
    assert a2.wait("CHEST ") == evt and b1.wait("CHEST ") == evt and b2.wait("CHEST ") == evt
    other_id = parse_chest(srv, c1.wait("CHEST "))[0]
    assert other_id != cid
    a1.err(404, f"OPEN_CHEST {other_id} A")  # ruong cua tran khac
    a1.err(404, "OPEN_CHEST 99999 A")
    a1.err(433, f"OPEN_CHEST {cid} zzz")
    coin = {"BRONZE": 100, "SILVER": 500, "GOLD": 2000}[tier]
    a1.ok(f"OPEN_CHEST {cid}   {ans.lower()}   ", f"OK OPEN_CHEST {cid} coin={coin} total={coin}")
    for c in (a1, a2, b1, b2):
        assert f"CHEST_OPENED {cid} aa1 {coin}" in c.pop()
    b1.err(434, f"OPEN_CHEST {cid} {ans}")
    assert status(a1)["coin"] == str(coin)


def test_short_answer_ignores_extra_spaces(srv):
    (a1,), _ = two_teams(srv, 1, 1)
    cid = a1.wait("CHEST ").split()[1]
    a1.err(433, f"OPEN_CHEST {cid} battay ba buoc")
    a1.ok(f"OPEN_CHEST {cid}   BAT   tay \t ba    buoc  ")


test_short_answer_ignores_extra_spaces.server = {
    "questions": "SHORT|Ten day du cua thu tuc ket noi TCP?|bat tay ba buoc\n"}


def test_shop(srv):
    (a1,), _ = two_teams(srv, 1, 1)
    a1.err(430, "BUY AMMO_30MM")
    a1.err(430, "BUY ARMOR_BASIC")
    a1.ok("REPAIR 5", "OK REPAIR hp=1000 coin=0")  # day mau: khong mat tien
    get_coin(srv, a1)
    coin = int(status(a1)["coin"])
    for bad in ("0", "-1", "+1", "1.5", "abc", "9" * 25):
        a1.err(400, "BUY AMMO_30MM " + bad)
        a1.err(400, "REPAIR " + bad)
    a1.err(400, "BUY JUNK")
    a1.err(400, "BUY LASER 1")
    a1.err(400, "BUY ARMOR_BASIC 3")
    a1.err(430, "BUY AMMO_30MM 2000000000")
    a1.err(430, "BUY LASER_POWER 2000000000")
    a1.err(431, "BUY MISSILE 5")

    def buy(line, price, **expect):
        nonlocal coin
        coin -= price
        item = line.split()[1]
        a1.ok(line, f"OK BUY {item} coin={coin}")
        s = status(a1)
        for k, v in expect.items():
            assert s[k] == str(v), f"{line}: {k}={s[k]}, can {v}"

    buy("BUY MISSILE", 2000, missiles=1)
    buy("BUY MISSILE 3", 6000, missiles=4)
    a1.err(431, "BUY MISSILE")
    for n in (1, 2, 3):
        buy("BUY LASER", 1000, lasers=n)
    a1.err(431, "BUY LASER")  # 3 laze + 1 phao 30mm = 4 khau
    buy("BUY LASER_POWER", 100, laser_power=10)
    buy("BUY LASER_POWER 2", 200, laser_power=30)
    buy("BUY AMMO_30MM", 100, ammo=100)
    buy("BUY AMMO_30MM 2", 200, ammo=200)
    buy("BUY ARMOR_BASIC", 1000, armor="500,0")
    buy("BUY ARMOR_ENHANCED", 2000, armor="500,1500")
    a1.err(431, "BUY ARMOR_BASIC")
    buy("BUY ARMOR_ENHANCED 1", 2000, armor="1500,1500")
    buy("BUY ARMOR_BASIC 2", 1000, armor="1500,500")


test_shop.server = RICH


def test_attack_and_result(srv):
    (a1, a2), (b1, b2) = two_teams(srv)
    everyone = (a1, a2, b1, b2)
    get_coin(srv, a1)
    get_coin(srv, b1)
    a1.ok("BUY MISSILE 4")
    a1.ok("BUY LASER")
    a1.ok("BUY LASER_POWER 3")
    b1.ok("BUY ARMOR_BASIC")
    b1.ok("BUY ARMOR_BASIC")

    for line in ("ATTACK aa2 CANNON", "ATTACK aa1 CANNON", "ATTACK ghost CANNON"):
        a1.err(435, line)
    a1.err(400, "ATTACK bb1 KNIFE")
    a2.err(432, "ATTACK bb1 LASER")
    a2.err(432, "ATTACK bb1 MISSILE")
    get_coin(srv, a2)
    a2.ok("BUY LASER")
    a2.err(432, "ATTACK bb1 LASER")  # co khau nhung chua co nguon
    get_coin(srv, b2)
    b2.ok("BUY LASER_POWER")
    b2.err(432, "ATTACK aa1 LASER")  # co nguon nhung chua co khau

    def shoot(target, weapon, dam, hp, armor):
        for c in everyone:
            c.pop()
        a1.ok(f"ATTACK {target} {weapon}", f"OK ATTACK {target} dam={dam}")
        for c in everyone:
            ev = c.pop()
            assert f"HIT aa1 {target} {weapon} {dam} hp={hp} armor={armor}" in ev, ev

    shoot("bb1", "CANNON", 10, 1000, 990)
    assert status(b1)["armor"] == "500,490"  # lop ngoai (2) chiu truoc
    assert status(a1)["ammo"] == "49"
    shoot("bb1", "MISSILE", 800, 1000, 190)
    assert status(b1)["armor"] == "190,0"
    shoot("bb1", "MISSILE", 800, 390, 0)
    b1.ok("REPAIR 100")
    assert status(b1)["hp"] == "490"
    b1.ok("REPAIR 100000")
    assert status(b1)["hp"] == "1000"

    for _ in range(50):
        a2.ok("ATTACK bb1 CANNON")
    a2.err(432, "ATTACK bb1 CANNON")

    shoot("bb2", "MISSILE", 800, 200, 0)
    a1.ok("ATTACK bb2 MISSILE")
    for c in everyone:
        assert "SHIP_DESTROYED bb2" in c.pop()
    a1.err(435, "ATTACK bb2 CANNON")
    for line in ("ATTACK aa1 CANNON", "BUY AMMO_30MM", "REPAIR 1", "OPEN_CHEST 1 A"):
        b2.err(412, line)
    assert "bb2:Beta:0:0:dead" in b2.ok("SHIPS")
    b2.err(412, "TEAM_LEAVE")

    for _ in range(5):  # bb1 con 500 HP (sau 50 vien cua aa2)
        a1.ok("ATTACK bb1 LASER")
    for c in everyone:
        ev = c.pop()
        assert ev.count("SHIP_DESTROYED bb1") == 1 and ev.count("MATCH_END 1 winner=Alpha") == 1, ev
    for c in everyone:
        c.err(412, "STATUS")
        assert "state=IN_TEAM" in c.ok("WHOAMI")
    acc = srv.read("data/accounts.txt").split()
    assert sorted(acc) == ["aa1:pass123:1:0", "aa2:pass123:1:0",
                           "bb1:pass123:0:1", "bb2:pass123:0:1"], acc
    assert not os.path.exists(srv.path("data/accounts.txt.tmp"))

    fight([a1, a2], [b1, b2])  # tran moi: tau reset
    a1.ok("STATUS", "OK STATUS hp=1000 armor=0,0 coin=0 ammo=50 lasers=0 laser_power=0 missiles=0")


test_attack_and_result.server = RICH


# ---------------------------------------------------------------- log

def test_log(srv):
    c = srv.client()
    c.cmd("REGISTER abc s3cretpw")
    c.cmd("LOGIN abc wr0ngpw")
    c.cmd("LOGIN abc s3cretpw")
    c.cmd("TEAM_CREATE Alpha")
    c.cmd("LOGIN onlypassword")
    c.cmd("login abc s3cretpw")
    c.cmd("REGISTER abc s3cretpw extra")
    log = srv.read("logs/server.log")
    for secret in ("s3cretpw", "wr0ngpw", "onlypassword"):
        assert secret not in log, secret
    for want in (r"\[-\] REGISTER abc \*{6} -> OK REGISTER", r"\[-\] LOGIN abc \*{6} -> ERR 420",
                 r"\[-\] LOGIN abc \*{6} -> OK LOGIN abc",
                 r"\[127\.0\.0\.1:\d+\] \[abc\] TEAM_CREATE Alpha -> OK TEAM_CREATE Alpha"):
        assert re.search(r"^\[\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\] .*" + want, log, re.M), want


# ---------------------------------------------------------------- tham so dong lenh & client

def test_bad_arguments_to_programs(srv):
    for port in ("abc", "0", "70000", str(srv.port)):  # cong cuoi dang bi chiem
        p = subprocess.run([srv.bin, port], cwd=srv.dir, capture_output=True, timeout=5)
        assert p.returncode != 0, port
    cli = build(CLIENT_SRC)
    for args in (["127.0.0.1", "abc"], ["999.1.1.1", "9999"], ["127.0.0.1", str(free_port())]):
        p = subprocess.run([cli, *args], capture_output=True, timeout=5, input=b"")
        assert p.returncode != 0, args


def test_client(srv):
    cli = [build(CLIENT_SRC), "127.0.0.1", str(srv.port)]
    p = subprocess.run(cli, input="REGISTER abc pass123\nFOO\n\nHELP\nQUIT\n",
                       capture_output=True, text=True, timeout=5)
    for want in ("[Server] OK REGISTER", "[Loi] 401", "=== DANH SACH LENH ==="):
        assert want in p.stdout, p.stdout
    assert p.returncode == 0 and "Mat ket noi" not in p.stdout and not p.stderr, p

    p = subprocess.Popen(cli, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    time.sleep(0.3)
    srv.stop()
    p.wait(timeout=5)  # stdin van mo: client phai tu thoat
    out = p.stdout.read()
    p.stdin.close()
    assert b"Mat ket noi server." in out, out
    srv.start()


def test_client_shows_chest(srv):
    p = subprocess.Popen([build(CLIENT_SRC), "127.0.0.1", str(srv.port)],
                         stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def type_(line):
        p.stdin.write((line + "\n").encode())
        p.stdin.flush()
        time.sleep(0.2)

    other = srv.client("bbb")
    other.ok("TEAM_CREATE Beta")
    for line in ("REGISTER aaa pass123", "LOGIN aaa pass123", "TEAM_CREATE Alpha",
                 "CHALLENGE Beta"):
        type_(line)
    other.ok("CHALLENGE_ACCEPT Alpha")
    type_("START")
    other.wait("CHEST ")
    time.sleep(0.2)
    type_("QUIT")
    out = p.communicate(timeout=5)[0].decode()
    for want in ("[Su kien] MATCH_START 1 Alpha Beta", "[Ruong 1 - ", "] Chon so?",
                 "    A. mot", "    D. bon", "-> go: OPEN_CHEST 1 <dap_an>"):
        assert want in out, out


test_client_shows_chest.server = {"questions": "MCQ|Chon so?|mot|hai|ba|bon|B\n"}


def run(test):
    srv = None
    try:
        srv = Server(**getattr(test, "server", {}))
        test(srv)
        srv.stop()
        print(f"[PASS] {test.__name__}", flush=True)
        return True
    except Exception as e:
        print(f"[FAIL] {test.__name__}: {type(e).__name__}: {str(e)[:300]}", flush=True)
        return False
    finally:
        if srv:
            if srv.proc.poll() is None:
                srv.proc.kill()
                srv.proc.wait()
            srv.close()


if __name__ == "__main__":
    wanted = sys.argv[1:]
    tests = [t for n, t in list(globals().items())
             if n.startswith("test_") and (not wanted or n in wanted)]
    results = [run(t) for t in tests]
    print(f"\n{sum(results)}/{len(results)} PASSED")
    sys.exit(0 if all(results) else 1)
