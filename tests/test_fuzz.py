#!/usr/bin/env python3
"""Nhieu bot choi ngau nhien (server co ASan/UBSan), kiem tra bat bien cua game.

python3 tests/test_fuzz.py [so_seed] [so_buoc]    (mac dinh 5 4000)
Loi in kem seed de chay lai.
"""

import random
import sys
import time
import traceback

from test_spec import Server

HP = 100  # mau it de tran ket thuc nhanh
DEFINES = {"INIT_HP": HP, "CHEST_BRONZE_COIN": 5000, "CHEST_SILVER_COIN": 5000,
           "CHEST_GOLD_COIN": 5000, "CHEST_FIRST_SEC": 0, "CHEST_SPAWN_MIN_SEC": 1,
           "CHEST_SPAWN_MAX_SEC": 1, "REQUEST_TIMEOUT_SEC": 3}
TEAMS = ["T_a", "T_b", "T_c", "T_d"]
USERS = [f"bot{i}" for i in range(10)]
CODES = {400, 401, 403, 404, 409, 410, 412, 420, 421, 430, 431, 432, 433, 434, 435}
PRICE = {"AMMO_30MM": 100, "LASER": 1000, "LASER_POWER": 100, "MISSILE": 2000,
         "ARMOR_BASIC": 1000, "ARMOR_ENHANCED": 2000}
DAM = {"CANNON": 10, "LASER": 100, "MISSILE": 800}
COMMANDS = ["PING", "REGISTER", "LOGOUT", "WHOAMI", "TEAM_CREATE", "TEAM_LIST", "TEAM_MEMBERS",
            "TEAM_DELETE", "TEAM_LEAVE", "TEAM_KICK", "TEAM_JOIN", "TEAM_APPROVE", "TEAM_REJECT",
            "TEAM_INVITE", "INVITE_ACCEPT", "INVITE_DECLINE", "CHALLENGE", "CHALLENGE_ACCEPT",
            "CHALLENGE_DECLINE", "START", "STATUS", "SHIPS", "OPEN_CHEST", "BUY", "REPAIR",
            "ATTACK", "NOPE"]
ARGS = TEAMS + USERS + list(PRICE) + list(DAM) + ["1", "2", "3", "0", "-1", "99999999999", "A",
                                                   "x" * 70, "a:b", "%s%n"]


def check_reply(line, r):
    ok = r.startswith("OK ") or (r.startswith("ERR ") and int(r.split()[1]) in CODES)
    assert ok, f"{line[:60]!r} -> {r!r}"


def noise(rng):
    return " ".join([rng.choice(COMMANDS)] +
                    [rng.choice(ARGS) for _ in range(rng.choice((0, 1, 1, 2, 2, 3)))])


class Bot:
    def __init__(self, srv, user, stats):
        self.srv, self.user, self.stats = srv, user, stats
        self.connect()

    def connect(self):
        self.c = self.srv.client()
        self.c.user = self.user
        self.chests = []
        for _ in range(200):
            r = self.c.cmd(f"LOGIN {self.user} pass123")
            if not r.startswith("ERR 410"):
                break
            time.sleep(0.01)  # server chua kip don ket noi cu
        assert r.startswith("OK"), f"{self.user}: dang nhap lai -> {r}"

    def do(self, line):
        r = self.c.cmd(line)
        check_reply(line, r)
        self.last_events, self.c.events = self.c.events, []
        for e in self.last_events:
            if e.startswith("CHEST "):
                self.chests = (self.chests + [e])[-3:]
            elif e.startswith("MATCH_END"):
                self.stats["ended"].add(e.split()[1])
        return r

    def ships(self):
        r = self.do("SHIPS")
        assert r.startswith("OK"), r
        out = {}
        for item in r.split()[2:]:
            user, team, hp, armor, alive = item.split(":")
            out[user] = (team, int(hp), int(armor), alive == "alive")
        return out

    def status(self):
        r = self.do("STATUS")
        assert r.startswith("OK"), r
        s = dict(kv.split("=") for kv in r.split()[2:])
        s["armor"] = tuple(int(x) for x in s["armor"].split(","))
        s = {k: v if k == "armor" else int(v) for k, v in s.items()}
        assert 0 <= s["hp"] <= HP and s["coin"] >= 0 and s["ammo"] >= 0, s
        assert 0 <= s["lasers"] <= 3 and 0 <= s["missiles"] <= 4 and s["laser_power"] >= 0, s
        assert all(0 <= a <= 1500 for a in s["armor"]), s
        return s


def play_match(rng, bot):
    ships = bot.ships()
    team, _, _, alive = ships[bot.user]
    before = bot.status()
    r = rng.random()
    if r < 0.5:
        enemies = [u for u, s in ships.items() if s[0] != team and s[3]]
        target = rng.choice(enemies) if enemies and rng.random() < 0.9 else rng.choice(USERS)
        weapon = rng.choices(list(DAM), weights=(6, 2, 1))[0]
        reply = bot.do(f"ATTACK {target} {weapon}")
        if reply.startswith("OK"):
            assert alive and target in enemies, f"ban duoc muc tieu sai: {target} {ships}"
            bot.do("PING")  # EVT HIT den sau dong OK
            hit = next(e for e in bot.last_events if e.startswith(f"HIT {bot.user} {target} "))
            left = sum(int(x.split("=")[1]) for x in hit.split()[-2:])
            total = ships[target][1] + ships[target][2]
            assert left == max(0, total - DAM[weapon]), f"{hit}, truoc do {total}"
            return
    elif r < 0.7 and bot.chests:
        _, cid, _, _, rest = rng.choice(bot.chests).split(" ", 4)
        answer = bot.srv.answers[rest.split("|")[0]] if rng.random() < 0.8 else "sai"
        reply = bot.do(f"OPEN_CHEST {cid} {answer}")
        if reply.startswith("OK"):
            assert bot.status()["coin"] == before["coin"] + 5000, reply
            return
    elif r < 0.9:
        item = rng.choice(list(PRICE))
        qty = rng.choice((1, 1, 2)) if item in ("AMMO_30MM", "LASER_POWER", "MISSILE") else 1
        slot = rng.choice(("", " 1", " 2")) if item.startswith("ARMOR") else ""
        reply = bot.do(f"BUY {item}{f' {qty}' if qty > 1 else slot}")
        if reply.startswith("OK"):
            assert bot.status()["coin"] == before["coin"] - PRICE[item] * qty, reply
            return
    else:
        reply = bot.do(f"REPAIR {rng.randrange(1, 200)}")
        if reply.startswith("OK"):
            after = bot.status()
            assert after["hp"] - before["hp"] == before["coin"] - after["coin"], (before, after)
            return
    assert bot.status() == before, f"lenh loi {reply} van lam doi tau"


def act(rng, bot):
    who = bot.do("WHOAMI")
    if who.startswith("ERR 401"):
        bot.do(f"LOGIN {bot.user} pass123")
        return
    if rng.random() < 0.07:
        bot.do(noise(rng))
        return
    state = who.split("state=")[1].split()[0]
    t, u = rng.choice(TEAMS), rng.choice(USERS)
    if state == "IN_MATCH":
        play_match(rng, bot)
    elif state == "LOBBY":
        bot.do(rng.choices([f"TEAM_CREATE {t}", f"TEAM_JOIN {t}", f"INVITE_ACCEPT {t}",
                            f"INVITE_DECLINE {t}", "TEAM_LIST"], weights=(3, 5, 4, 1, 1))[0])
    else:
        r = bot.do(rng.choices(
            [f"TEAM_APPROVE {u}", f"TEAM_INVITE {u}", f"CHALLENGE {t}", f"CHALLENGE_ACCEPT {t}",
             "START", f"CHALLENGE_DECLINE {t}", f"TEAM_REJECT {u}", f"TEAM_KICK {u}",
             "TEAM_LEAVE", "TEAM_DELETE", "LOGOUT"],
            weights=(12, 6, 10, 14, 14, 2, 1, 1, 1, 0.5, 0.5))[0])
        if r.startswith("OK START"):
            bot.stats["started"] += 1


def chaos(rng, bots):
    bot = rng.choice(bots)
    kind = rng.randrange(4)
    if kind == 0:  # rot mang
        bot.c.close()
        bot.connect()
    elif kind == 1:  # rot mang giua chung 1 dong
        bot.c.send(b"ATTACK bo")
        bot.c.close()
        bot.connect()
    elif kind == 2:  # du lieu rac: moi dong van phai co dung 1 phan hoi
        data = bytes(rng.choice((rng.randrange(256), 32, 10, 65))
                     for _ in range(rng.randrange(1, 300))) + b"\n"
        bot.c.send(data)
        for _ in range(data.count(b"\n")):
            check_reply("<rac>", bot.c.reply())
    else:  # tat ca gui don dap cung luc
        batch = [(b, [noise(rng) for _ in range(5)]) for b in bots]
        for b, lines in batch:
            b.c.send("".join(line + "\n" for line in lines).encode())
        for b, lines in batch:
            for line in lines:
                check_reply(line, b.c.reply())


def check_world(bots, watcher):
    owner = {}
    for item in watcher.do("TEAM_LIST").split()[2:]:
        name, size = item.split(":")
        parts = watcher.do(f"TEAM_MEMBERS {name}").split()
        members = parts[4].split("=")[1].split(",")
        assert parts[3] == f"captain={members[0]}", parts
        assert 1 <= len(members) <= 3 and size == f"{len(members)}/3", (item, members)
        for m in members:
            assert m not in owner, f"{m} o 2 doi"
            owner[m] = name
    for bot in bots:
        who = bot.do("WHOAMI")
        if who.startswith("ERR 401"):
            assert bot.user not in owner, f"{bot.user} da dang xuat ma con trong doi"
            continue
        assert who.endswith(f"team={owner.get(bot.user, '-')}"), (who, owner)
        assert ("state=LOBBY" in who) == (bot.user not in owner), who
        if "IN_MATCH" in who:
            ships = bot.ships()
            for user, (team, hp, armor, alive) in ships.items():
                assert owner.get(user) == team, (user, team, owner)
                assert 0 <= hp <= HP and 0 <= armor <= 3000 and alive == (hp > 0), ships
            sides = {s[0] for s in ships.values()}
            assert len(sides) == 2 and sides == {s[0] for s in ships.values() if s[3]}, \
                f"tran dang chay ma 1 doi het tau: {ships}"
            assert bot.status()["hp"] == ships[bot.user][1]


def run(seed, steps):
    rng = random.Random(seed)
    stats = {"started": 0, "ended": set()}
    srv = Server(**DEFINES)
    step = 0
    try:
        admin = srv.client()
        for u in USERS + ["watcher"]:
            admin.ok(f"REGISTER {u} pass123")
        bots = [Bot(srv, u, stats) for u in USERS]
        watcher = Bot(srv, "watcher", stats)
        for step in range(steps):
            if rng.random() < 0.02:
                chaos(rng, bots)
            else:
                act(rng, rng.choice(bots))
            if step % 50 == 0:
                check_world(bots, watcher)
        check_world(bots, watcher)
        srv.stop()
        print(f"[PASS] seed {seed}: {steps} buoc, {stats['started']} tran bat dau, "
              f"{len(stats['ended'])} tran phan thang bai", flush=True)
        return True
    except Exception:
        died = srv.proc.poll()
        print(f"[FAIL] seed {seed} buoc {step}" + (f" (server chet, ma {died})" if died else ""))
        traceback.print_exc()
        print(srv.read("stderr.txt")[:2000], flush=True)
        return False
    finally:
        if srv.proc.poll() is None:
            srv.proc.kill()
            srv.proc.wait()
        srv.close()


if __name__ == "__main__":
    seeds = int(sys.argv[1]) if len(sys.argv) > 1 else 5
    n_steps = int(sys.argv[2]) if len(sys.argv) > 2 else 4000
    results = [run(s, n_steps) for s in range(1, seeds + 1)]
    sys.exit(0 if all(results) else 1)
