#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include <signal.h>

#include "auth.h"
#include "chest.h"
#include "framing.h"
#include "logger.h"
#include "protocol.h"
#include "team.h"
#include "match.h"

typedef struct {
    int fd;
    int logged_in;
    char username[32];
    char addr[32];
    LineBuffer lb;
} ClientSlot;

static ClientSlot clients[MAX_CLIENTS];

static int is_user_online(const char *user) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd >= 0 && clients[i].logged_in &&
            strcmp(clients[i].username, user) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ===================== QUAN LY DOI ===================== */

static void send_team_err(int fd, int rc) {
    char resp[128];
    snprintf(resp, sizeof(resp), "ERR %s", team_strerror(rc));
    send_line(fd, resp);
}

/* Gui 1 dong toi nguoi choi dang online (bo qua neu nguoi do offline) */
static void send_to_user(const char *user, const char *msg) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd >= 0 && clients[i].logged_in &&
            strcmp(clients[i].username, user) == 0) {
            send_line(clients[i].fd, msg);
            return;
        }
    }
}

/* Gui 1 dong toi moi thanh vien trong doi, tru nguoi "except" (co the NULL) */
static void notify_team(const Team *t, const char *except, const char *msg) {
    for (int j = 0; j < t->member_count; j++) {
        if (except && strcmp(t->members[j], except) == 0) continue;
        send_to_user(t->members[j], msg);
    }
}

/* Nguoi choi roi doi hien tai (tu roi, dang xuat hoac mat ket noi ).
   Neu la doi truong thi giai tan doi. Tra ve 0 neu nguoi do khong o doi nao. */
static int leave_current_team(const char *user) {
    Team *t = team_find_by_member(user);
    if (!t) return 0;

    char msg[128];
    if (team_is_captain(t, user)) {
        snprintf(msg, sizeof(msg), "EVT TEAM_DELETED %s", t->name);
        notify_team(t, user, msg);
        snprintf(msg, sizeof(msg), "team %s disbanded (captain %s left)", t->name, user);
        log_event("TEAM", msg);
        team_disband(t);
    } else {
        team_remove_member(t, user);
        snprintf(msg, sizeof(msg), "EVT MEMBER_LEFT %s", user);
        notify_team(t, NULL, msg);
        snprintf(msg, sizeof(msg), "%s left team %s", user, t->name);
        log_event("TEAM", msg);
    }
    return 1;
}

/* Dong tran: don ruong, giai phong slot; ai dang offline thi roi doi (nhu khi dang xuat) */
static void close_match(Match *m) {
    Match done = *m;
    chest_clear_match(m->id);
    match_end(m);
    for (int k = 0; k < done.ship_count; k++) {
        if (is_user_online(done.ships[k].user)) continue;
        leave_current_team(done.ships[k].user);
        req_clear_user(done.ships[k].user);
    }
}

/* Mat ket noi = dang xuat. Dang trong tran thi giu doi va tau de dang nhap lai,
   tru khi ca tran khong con ai online (huy tran, khong tinh thang thua). */
static void drop_client(ClientSlot *cli) {
    char user[sizeof(cli->username)];
    memcpy(user, cli->username, sizeof(user));
    int was_logged_in = cli->logged_in;

    close(cli->fd);
    cli->fd = -1;
    cli->logged_in = 0;
    cli->username[0] = '\0';
    log_event("CONN", "Client disconnected");
    if (!was_logged_in) return;

    Match *m = match_find_by_user(user);
    if (!m) {
        leave_current_team(user);
        req_clear_user(user);
        return;
    }
    for (int k = 0; k < m->ship_count; k++) {
        if (is_user_online(m->ships[k].user)) return;
    }
    log_event("MATCH", "match cancelled: all players disconnected");
    close_match(m);
}

/* TEAM_CREATE <team> */
static void cmd_team_create(ClientSlot *cli, int n, const char *team_name) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: TEAM_CREATE <team>");
        return;
    }
    int rc = team_create(team_name, cli->username);
    if (rc != TEAM_OK) {
        send_team_err(cli->fd, rc);
        return;
    }

    req_clear_user(cli->username); /* yeu cau / loi moi cu cua nguoi nay het hieu luc */

    char msg[128];
    snprintf(msg, sizeof(msg), "%s created team %s", cli->username, team_name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK TEAM_CREATE %s", team_name);
    send_line(cli->fd, resp);
}

/* TEAM_LIST */
static void cmd_team_list(ClientSlot *cli) {
    char list[BUF_SIZE - 32];
    team_list(list, sizeof(list));

    char resp[BUF_SIZE];
    snprintf(resp, sizeof(resp), "OK TEAM_LIST%s%s", list[0] ? " " : "", list);
    send_line(cli->fd, resp);
}

/*TEAM_MEMBERS <team> */
static void cmd_team_members(ClientSlot *cli, int n, const char *team_name) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: TEAM_MEMBERS <team>");
        return;
    }
    Team *t = team_find(team_name);
    if (!t) {
        send_line(cli->fd, "ERR 404 team not found");
        return;
    }

    char info[256];
    team_members_str(t, info, sizeof(info));

    char resp[512];
    snprintf(resp, sizeof(resp), "OK TEAM_MEMBERS %s %s", t->name, info);
    send_line(cli->fd, resp);
}

/* TEAM_DELETE (chi doi truong) */
static void cmd_team_delete(ClientSlot *cli) {
    Team *t = team_find_by_member(cli->username);
    if (!t) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(t, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    leave_current_team(cli->username); /* doi truong roi doi = giai tan */
    send_line(cli->fd, "OK TEAM_DELETE");
}

/* TEAM_LEAVE */
static void cmd_team_leave(ClientSlot *cli) {
    if (!leave_current_team(cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    send_line(cli->fd, "OK TEAM_LEAVE");
}

/* TEAM_KICK <user> (chi doi truong) */
static void cmd_team_kick(ClientSlot *cli, int n, const char *target) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: TEAM_KICK <user>");
        return;
    }
    Team *t = team_find_by_member(cli->username);
    if (!t) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(t, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    /* team_remove_member khong xoa duoc members[0], nen doi truong khong tu kick minh */
    if (team_remove_member(t, target) != TEAM_OK) {
        send_line(cli->fd, "ERR 404 member not found");
        return;
    }

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT KICKED %s", t->name);
    send_to_user(target, msg);
    snprintf(msg, sizeof(msg), "EVT MEMBER_LEFT %s", target);
    notify_team(t, NULL, msg);
    snprintf(msg, sizeof(msg), "%s kicked %s from team %s", cli->username, target, t->name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK TEAM_KICK %s", target);
    send_line(cli->fd, resp);
}

/* TEAM_JOIN <team> */
static void cmd_team_join(ClientSlot *cli, int n, const char *team_name) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: TEAM_JOIN <team>");
        return;
    }
    if (team_find_by_member(cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_IN_TEAM);
        return;
    }
    Team *t = team_find(team_name);
    if (!t) {
        send_line(cli->fd, "ERR 404 team not found");
        return;
    }
    if (match_find_by_team(t->name)) {
        send_line(cli->fd, "ERR 412 team is in a match");
        return;
    }
    if (t->member_count >= MAX_TEAM_SIZE) {
        send_team_err(cli->fd, TEAM_ERR_FULL);
        return;
    }
    int rc = req_add(REQ_JOIN, t->name, cli->username);
    if (rc != TEAM_OK) {
        send_team_err(cli->fd, rc);
        return;
    }

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT JOIN_REQUEST %s", cli->username);
    send_to_user(t->members[0], msg);
    snprintf(msg, sizeof(msg), "%s requested to join team %s", cli->username, t->name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK TEAM_JOIN %s", t->name);
    send_line(cli->fd, resp);
}

/* TEAM_APPROVE <user> (chi doi truong) */
static void cmd_team_approve(ClientSlot *cli, int n, const char *target) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: TEAM_APPROVE <user>");
        return;
    }
    Team *t = team_find_by_member(cli->username);
    if (!t) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(t, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    TeamRequest *r = req_find(REQ_JOIN, t->name, target);
    if (!r) {
        send_line(cli->fd, "ERR 404 join request not found");
        return;
    }
    int rc = team_add_member(t, target);
    if (rc != TEAM_OK) {
        if (rc == TEAM_ERR_IN_TEAM) req_remove(r);
        send_team_err(cli->fd, rc);
        return;
    }
    req_clear_user(target);

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT JOIN_ACCEPTED %s", t->name);
    send_to_user(target, msg);
    snprintf(msg, sizeof(msg), "EVT MEMBER_JOINED %s", target);
    notify_team(t, target, msg);
    snprintf(msg, sizeof(msg), "%s approved %s into team %s", cli->username, target, t->name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK TEAM_APPROVE %s", target);
    send_line(cli->fd, resp);
}

/* TEAM_REJECT <user> (chi doi truong) */
static void cmd_team_reject(ClientSlot *cli, int n, const char *target) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: TEAM_REJECT <user>");
        return;
    }
    Team *t = team_find_by_member(cli->username);
    if (!t) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(t, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    TeamRequest *r = req_find(REQ_JOIN, t->name, target);
    if (!r) {
        send_line(cli->fd, "ERR 404 join request not found");
        return;
    }
    req_remove(r);

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT JOIN_REJECTED %s", t->name);
    send_to_user(target, msg);
    snprintf(msg, sizeof(msg), "%s rejected %s from team %s", cli->username, target, t->name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK TEAM_REJECT %s", target);
    send_line(cli->fd, resp);
}

/* TEAM_INVITE <user> (chi doi truong) */
static void cmd_team_invite(ClientSlot *cli, int n, const char *target) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: TEAM_INVITE <user>");
        return;
    }
    Team *t = team_find_by_member(cli->username);
    if (!t) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(t, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    if (t->member_count >= MAX_TEAM_SIZE) {
        send_team_err(cli->fd, TEAM_ERR_FULL);
        return;
    }
    if (!is_user_online(target)) {
        send_line(cli->fd, "ERR 404 user not online");
        return;
    }
    if (team_find_by_member(target)) {
        send_line(cli->fd, "ERR 412 user already in a team");
        return;
    }
    int rc = req_add(REQ_INVITE, t->name, target);
    if (rc != TEAM_OK) {
        send_team_err(cli->fd, rc);
        return;
    }

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT INVITE %s %s", t->name, cli->username);
    send_to_user(target, msg);
    snprintf(msg, sizeof(msg), "%s invited %s to team %s", cli->username, target, t->name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK TEAM_INVITE %s", target);
    send_line(cli->fd, resp);
}

/* INVITE_ACCEPT <team> */
static void cmd_invite_accept(ClientSlot *cli, int n, const char *team_name) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: INVITE_ACCEPT <team>");
        return;
    }
    if (team_find_by_member(cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_IN_TEAM);
        return;
    }
    TeamRequest *r = req_find(REQ_INVITE, team_name, cli->username);
    if (!r) {
        send_line(cli->fd, "ERR 404 invite not found");
        return;
    }
    Team *t = team_find(team_name);
    if (!t) {
        req_remove(r);
        send_line(cli->fd, "ERR 404 team not found");
        return;
    }
    int rc = team_add_member(t, cli->username);
    if (rc != TEAM_OK) {
        send_team_err(cli->fd, rc);
        return;
    }
    req_clear_user(cli->username);

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT MEMBER_JOINED %s", cli->username);
    notify_team(t, cli->username, msg);
    snprintf(msg, sizeof(msg), "%s accepted invite to team %s", cli->username, t->name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK INVITE_ACCEPT %s", t->name);
    send_line(cli->fd, resp);
}

/* INVITE_DECLINE <team> */
static void cmd_invite_decline(ClientSlot *cli, int n, const char *team_name) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: INVITE_DECLINE <team>");
        return;
    }
    TeamRequest *r = req_find(REQ_INVITE, team_name, cli->username);
    if (!r) {
        send_line(cli->fd, "ERR 404 invite not found");
        return;
    }
    req_remove(r);

    Team *t = team_find(team_name);
    if (t) {
        char msg[128];
        snprintf(msg, sizeof(msg), "EVT INVITE_DECLINED %s", cli->username);
        send_to_user(t->members[0], msg);
    }
    char msg[128];
    snprintf(msg, sizeof(msg), "%s declined invite from team %s", cli->username, team_name);
    log_event("TEAM", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK INVITE_DECLINE %s", team_name);
    send_line(cli->fd, resp);
}

/* CHALLENGE <team> (chi doi truong) */
static void cmd_challenge(ClientSlot *cli, int n, const char *target_team) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: CHALLENGE <team>");
        return;
    }
    Team *my_team = team_find_by_member(cli->username);
    if (!my_team) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(my_team, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    Team *enemy = team_find(target_team);
    if (!enemy) {
        send_line(cli->fd, "ERR 404 team not found");
        return;
    }
    if (enemy == my_team) {
        send_line(cli->fd, "ERR 400 cannot challenge own team");
        return;
    }
    if (match_find_by_team(enemy->name)) {
        send_line(cli->fd, "ERR 412 team is in a match");
        return;
    }
    int rc = challenge_add(my_team->name, enemy->name);
    if (rc != TEAM_OK) {
        send_team_err(cli->fd, rc);
        return;
    }

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT CHALLENGE %s", my_team->name);
    send_to_user(enemy->members[0], msg);
    snprintf(msg, sizeof(msg), "%s challenged %s", my_team->name, enemy->name);
    log_event("MATCH", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK CHALLENGE %s", enemy->name);
    send_line(cli->fd, resp);
}

/* CHALLENGE_ACCEPT <team> (chi doi truong) */
static void cmd_challenge_accept(ClientSlot *cli, int n, const char *from_team) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: CHALLENGE_ACCEPT <team>");
        return;
    }
    Team *my_team = team_find_by_member(cli->username);
    if (!my_team) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(my_team, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    Challenge *c = challenge_find(from_team, my_team->name);
    if (!c || c->accepted) {
        send_line(cli->fd, "ERR 404 challenge not found");
        return;
    }
    Team *sender = team_find(from_team);
    if (!sender) {
        challenge_remove(c);
        send_line(cli->fd, "ERR 404 team not found");
        return;
    }
    c->accepted = 1;

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT CHALLENGE_ACCEPTED %s %s", sender->name, my_team->name);
    notify_team(sender, NULL, msg);
    notify_team(my_team, NULL, msg);
    snprintf(msg, sizeof(msg), "%s accepted challenge from %s", my_team->name, sender->name);
    log_event("MATCH", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK CHALLENGE_ACCEPT %s", sender->name);
    send_line(cli->fd, resp);
}

/* CHALLENGE_DECLINE <team> (chi doi truong) */
static void cmd_challenge_decline(ClientSlot *cli, int n, const char *from_team) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: CHALLENGE_DECLINE <team>");
        return;
    }
    Team *my_team = team_find_by_member(cli->username);
    if (!my_team) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(my_team, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    Challenge *c = challenge_find(from_team, my_team->name);
    if (!c || c->accepted) {
        send_line(cli->fd, "ERR 404 challenge not found");
        return;
    }
    challenge_remove(c);

    Team *sender = team_find(from_team);
    if (sender) {
        char msg[128];
        snprintf(msg, sizeof(msg), "EVT CHALLENGE_DECLINED %s", my_team->name);
        notify_team(sender, NULL, msg);
    }
    char msg[128];
    snprintf(msg, sizeof(msg), "%s declined challenge from %s", my_team->name, from_team);
    log_event("MATCH", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK CHALLENGE_DECLINE %s", from_team);
    send_line(cli->fd, resp);
}

/* Kiem tra va huy cac yeu cau / loi moi / thach dau qua han 2 phut */
static void check_expired_requests(void) {
    time_t now = time(NULL);
    for (int i = 0; i < MAX_TEAM_REQUESTS; i++) {
        TeamRequest *r = req_at(i);
        if (!r || now - r->created_at < REQUEST_TIMEOUT_SEC) continue;

        const char *evt = (r->type == REQ_JOIN) ? "JOIN_EXPIRED" : "INVITE_EXPIRED";
        char msg[128];
        snprintf(msg, sizeof(msg), "EVT %s %s %s", evt, r->team, r->user);
        send_to_user(r->user, msg);
        Team *t = team_find(r->team);
        if (t) send_to_user(t->members[0], msg);

        log_event("TEAM", msg);
        req_remove(r);
    }
    for (int i = 0; i < MAX_CHALLENGES; i++) {
        Challenge *c = challenge_at(i);
        if (!c || c->accepted || now - c->created_at < REQUEST_TIMEOUT_SEC) continue;

        char msg[128];
        snprintf(msg, sizeof(msg), "EVT CHALLENGE_EXPIRED %s %s", c->from_team, c->to_team);
        Team *ta = team_find(c->from_team);
        Team *tb = team_find(c->to_team);
        if (ta) send_to_user(ta->members[0], msg);
        if (tb) send_to_user(tb->members[0], msg);

        log_event("MATCH", msg);
        challenge_remove(c);
    }
}

/* ===================== TRAN DAU ===================== */

/* Tim loi thach dau DA DUOC CHAP NHAN ma doi "team" tham gia (gui hoac nhan) */
static Challenge *find_accepted_challenge(const char *team) {
    for (int i = 0; i < MAX_CHALLENGES; i++) {
        Challenge *c = challenge_at(i);
        if (c && c->accepted &&
            (strcmp(c->from_team, team) == 0 || strcmp(c->to_team, team) == 0)) {
            return c;
        }
    }
    return NULL;
}

/* Gui 1 dong toi moi nguoi choi trong tran */
static void notify_match(const Match *m, const char *msg) {
    for (int k = 0; k < m->ship_count; k++) {
        send_to_user(m->ships[k].user, msg);
    }
}

/* START (doi truong, sau khi loi thach dau da duoc chap nhan) */
static void cmd_start(ClientSlot *cli) {
    Team *my_team = team_find_by_member(cli->username);
    if (!my_team) {
        send_team_err(cli->fd, TEAM_ERR_NOT_IN_TEAM);
        return;
    }
    if (!team_is_captain(my_team, cli->username)) {
        send_team_err(cli->fd, TEAM_ERR_NOT_CAPTAIN);
        return;
    }
    if (match_find_by_team(my_team->name)) {
        send_line(cli->fd, "ERR 412 your team is already in a match");
        return;
    }
    Challenge *c = find_accepted_challenge(my_team->name);
    if (!c) {
        send_line(cli->fd, "ERR 412 no accepted challenge");
        return;
    }

    /* Doi A = doi gui thach dau, doi B = doi nhan */
    Team *a = team_find(c->from_team);
    Team *b = team_find(c->to_team);
    if (!a || !b) {
        challenge_remove(c);
        send_line(cli->fd, "ERR 404 opponent team not found");
        return;
    }
    if (match_find_by_team(a->name) || match_find_by_team(b->name)) {
        send_line(cli->fd, "ERR 412 opponent team is already in a match");
        return;
    }

    Match *m = match_create(a, b);
    if (!m) {
        send_line(cli->fd, "ERR 500 server is full");
        return;
    }
    challenge_clear_team(a->name); /* huy moi loi thach dau khac cua 2 doi, ke ca da chap nhan */
    challenge_clear_team(b->name);
    req_clear_team(a->name); /* huy cac yeu cau / loi moi vao doi dang cho */
    req_clear_team(b->name);

    char msg[128];
    snprintf(msg, sizeof(msg), "EVT MATCH_START %d %s %s", m->id, m->team_a, m->team_b);
    notify_match(m, msg);
    snprintf(msg, sizeof(msg), "match %d started: %s vs %s", m->id, m->team_a, m->team_b);
    log_event("MATCH", msg);

    char resp[64];
    snprintf(resp, sizeof(resp), "OK START %d", m->id);
    send_line(cli->fd, resp);
}

/* STATUS: xem tau cua minh */
static void cmd_status(ClientSlot *cli) {
    Match *m = match_find_by_user(cli->username);
    if (!m) {
        send_line(cli->fd, "ERR 412 you are not in a match");
        return;
    }
    Ship *s = match_find_ship(m, cli->username);

    char resp[256];
    snprintf(resp, sizeof(resp),
             "OK STATUS hp=%d armor=%d,%d coin=%d ammo=%d lasers=%d laser_power=%d missiles=%d",
             s->hp, s->armor[0], s->armor[1], s->coin, s->ammo,
             s->lasers, s->laser_power, s->missiles);
    send_line(cli->fd, resp);
}

/* SHIPS: xem moi tau trong tran, dang "<user>:<team>:<hp>:<tong_armor>:<alive|dead>" */
static void cmd_ships(ClientSlot *cli) {
    Match *m = match_find_by_user(cli->username);
    if (!m) {
        send_line(cli->fd, "ERR 412 you are not in a match");
        return;
    }

    char resp[BUF_SIZE];
    int pos = snprintf(resp, sizeof(resp), "OK SHIPS");
    for (int k = 0; k < m->ship_count && pos < (int)sizeof(resp); k++) {
        const Ship *s = &m->ships[k];
        int armor = 0;
        for (int l = 0; l < MAX_ARMOR_LAYERS; l++) armor += s->armor[l];
        pos += snprintf(resp + pos, sizeof(resp) - pos, " %s:%s:%d:%d:%s",
                        s->user, s->team, s->hp, armor, s->alive ? "alive" : "dead");
    }
    send_line(cli->fd, resp);
}

/* Tha ruong ngau nhien cho cac tran dang dien ra */
static void check_chest_spawns(void) {
    time_t now = time(NULL);
    for (int i = 0; i < MAX_MATCHES; i++) {
        Match *m = match_at(i);
        if (!m || now < m->next_chest_at) continue;

        m->next_chest_at = now + CHEST_SPAWN_MIN_SEC +
                           rand() % (CHEST_SPAWN_MAX_SEC - CHEST_SPAWN_MIN_SEC + 1);
        Chest *c = chest_spawn(m->id);
        if (!c) continue;

        char msg[BUF_SIZE];
        if (c->is_mcq) {
            snprintf(msg, sizeof(msg), "EVT CHEST %d %s MCQ %s|%s|%s|%s|%s",
                     c->id, chest_tier_name(c->tier),
                     c->question, c->opt_a, c->opt_b, c->opt_c, c->opt_d);
        } else {
            snprintf(msg, sizeof(msg), "EVT CHEST %d %s SHORT %s",
                     c->id, chest_tier_name(c->tier), c->question);
        }
        notify_match(m, msg);

        char logmsg[128];
        snprintf(logmsg, sizeof(logmsg), "match %d spawned %s chest #%d",
                 m->id, chest_tier_name(c->tier), c->id);
        log_event("CHEST", logmsg);
    }
}

/* OPEN_CHEST <chest_id> <dap_an>* */
static void cmd_open_chest(ClientSlot *cli, const char *raw_line) {
    int chest_id = 0;
    int offset = 0;
    if (sscanf(raw_line, " OPEN_CHEST %d%n", &chest_id, &offset) < 1 ||
        (raw_line[offset] != ' ' && raw_line[offset] != '\t') ||
        raw_line[offset + strspn(raw_line + offset, " \t")] == '\0') {
        send_line(cli->fd, "ERR 400 usage: OPEN_CHEST <chest_id> <answer>");
        return;
    }

    Match *m = match_find_by_user(cli->username);
    if (!m) {
        send_line(cli->fd, "ERR 412 you are not in a match");
        return;
    }
    Ship *s = match_find_ship(m, cli->username);
    if (!s->alive) {
        send_line(cli->fd, "ERR 412 ship is destroyed");
        return;
    }

    Chest *c = chest_find(chest_id, m->id);
    if (!c) {
        send_line(cli->fd, "ERR 404 chest not found");
        return;
    }

    int rc = chest_answer(c, raw_line + offset);
    if (rc == CHEST_ERR_TAKEN) {
        send_line(cli->fd, "ERR 434 chest already opened");
        return;
    }
    if (rc == CHEST_ERR_WRONG) {
        send_line(cli->fd, "ERR 433 wrong answer");
        return;
    }

    s->coin += c->coin;

    char resp[128];
    snprintf(resp, sizeof(resp), "OK OPEN_CHEST %d coin=%d total=%d", c->id, c->coin, s->coin);
    send_line(cli->fd, resp);

    char evt[128];
    snprintf(evt, sizeof(evt), "EVT CHEST_OPENED %d %s %d", c->id, cli->username, c->coin);
    notify_match(m, evt);

    char logmsg[128];
    snprintf(logmsg, sizeof(logmsg), "%s opened chest #%d (+%d coin)", cli->username, c->id, c->coin);
    log_event("CHEST", logmsg);
}

/* Parse chuoi thanh so nguyen duong, chan tran so va ky tu rac */
static int parse_positive_int(const char *s, int *out) {
    if (!s || s[0] == '\0' || s[0] == '-' || s[0] == '+') return 0;
    errno = 0;
    char *end = NULL;
    long val = strtol(s, &end, 10);
    if (errno == ERANGE || end == s || *end != '\0') return 0;
    if (val <= 0 || val > INT_MAX) return 0;
    *out = (int)val;
    return 1;
}

/* BUY <vat_pham> [so_luong_hoac_vi_tri] */
static void cmd_buy(ClientSlot *cli, int n, const char *item, const char *arg2) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: BUY <item> [qty|slot]");
        return;
    }
    Match *m = match_find_by_user(cli->username);
    if (!m) {
        send_line(cli->fd, "ERR 412 you are not in a match");
        return;
    }
    Ship *s = match_find_ship(m, cli->username);
    if (!s->alive) {
        send_line(cli->fd, "ERR 412 ship is destroyed");
        return;
    }

    int param = 1;
    if (n >= 3 && !parse_positive_int(arg2, &param)) {
        send_line(cli->fd, "ERR 400 invalid quantity");
        return;
    }

    if (strcmp(item, "AMMO_30MM") == 0) {
        if (param > s->coin / PRICE_AMMO_30MM) {
            send_line(cli->fd, "ERR 430 not enough coin");
            return;
        }
        if (param > (INT_MAX - s->ammo) / AMMO_CRATE_SIZE) {
            send_line(cli->fd, "ERR 431 ammo limit reached");
            return;
        }
        s->coin -= param * PRICE_AMMO_30MM;
        s->ammo += param * AMMO_CRATE_SIZE;
    } else if (strcmp(item, "LASER") == 0) {
        if (n >= 3) {
            send_line(cli->fd, "ERR 400 usage: BUY LASER");
            return;
        }
        if (1 + s->lasers >= MAX_CANNONS) {
            send_line(cli->fd, "ERR 431 cannon limit reached");
            return;
        }
        if (s->coin < PRICE_LASER) { send_line(cli->fd, "ERR 430 not enough coin"); return; }
        s->coin -= PRICE_LASER;
        s->lasers++;
    } else if (strcmp(item, "LASER_POWER") == 0) {
        if (param > s->coin / PRICE_LASER_POWER) {
            send_line(cli->fd, "ERR 430 not enough coin");
            return;
        }
        if (param > (INT_MAX - s->laser_power) / LASER_POWER_SHOTS) {
            send_line(cli->fd, "ERR 431 laser power limit reached");
            return;
        }
        s->coin -= param * PRICE_LASER_POWER;
        s->laser_power += param * LASER_POWER_SHOTS;
    } else if (strcmp(item, "MISSILE") == 0) {
        if (param > MAX_MISSILES - s->missiles) {
            send_line(cli->fd, "ERR 431 missile limit reached");
            return;
        }
        int cost = param * PRICE_MISSILE;
        if (s->coin < cost) { send_line(cli->fd, "ERR 430 not enough coin"); return; }
        s->coin -= cost;
        s->missiles += param;
    } else if (strcmp(item, "ARMOR_BASIC") == 0 || strcmp(item, "ARMOR_ENHANCED") == 0) {
        int is_enh = (strcmp(item, "ARMOR_ENHANCED") == 0);
        int cost = is_enh ? PRICE_ARMOR_ENHANCED : PRICE_ARMOR_BASIC;
        int val = is_enh ? ARMOR_ENHANCED_VAL : ARMOR_BASIC_VAL;

        int slot = -1;
        if (n >= 3) {
            if (param != 1 && param != 2) {
                send_line(cli->fd, "ERR 400 armor slot must be 1 or 2");
                return;
            }
            slot = param - 1;
        } else {
            if (s->armor[0] == 0) slot = 0;
            else if (s->armor[1] == 0) slot = 1;
            else {
                send_line(cli->fd, "ERR 431 armor slots full, specify slot 1 or 2");
                return;
            }
        }
        if (s->coin < cost) { send_line(cli->fd, "ERR 430 not enough coin"); return; }
        s->coin -= cost;
        s->armor[slot] = val;
    } else {
        send_line(cli->fd, "ERR 400 unknown item");
        return;
    }

    char resp[128];
    snprintf(resp, sizeof(resp), "OK BUY %s coin=%d", item, s->coin);
    send_line(cli->fd, resp);
    log_event("SHOP", resp);
}

/* REPAIR <so_hp> */
static void cmd_repair(ClientSlot *cli, int n, const char *arg1) {
    if (n < 2) {
        send_line(cli->fd, "ERR 400 usage: REPAIR <hp>");
        return;
    }
    Match *m = match_find_by_user(cli->username);
    if (!m) {
        send_line(cli->fd, "ERR 412 you are not in a match");
        return;
    }
    Ship *s = match_find_ship(m, cli->username);
    if (!s->alive) {
        send_line(cli->fd, "ERR 412 ship is destroyed");
        return;
    }

    int amt = 0;
    if (!parse_positive_int(arg1, &amt)) {
        send_line(cli->fd, "ERR 400 invalid hp amount");
        return;
    }
    int missing = INIT_HP - s->hp;
    if (amt > missing) amt = missing;
    int cost = amt * REPAIR_COST_PER_HP;
    if (s->coin < cost) {
        send_line(cli->fd, "ERR 430 not enough coin");
        return;
    }
    s->coin -= cost;
    s->hp += amt;

    char resp[128];
    snprintf(resp, sizeof(resp), "OK REPAIR hp=%d coin=%d", s->hp, s->coin);
    send_line(cli->fd, resp);
    log_event("SHOP", resp);
}

/* ATTACK <target_user> <CANNON|LASER|MISSILE> */
static void cmd_attack(ClientSlot *cli, int n, const char *target_user, const char *weapon) {
    if (n < 3) {
        send_line(cli->fd, "ERR 400 usage: ATTACK <target_user> <CANNON|LASER|MISSILE>");
        return;
    }
    Match *m = match_find_by_user(cli->username);
    if (!m) {
        send_line(cli->fd, "ERR 412 you are not in a match");
        return;
    }
    Ship *att = match_find_ship(m, cli->username);
    if (!att->alive) {
        send_line(cli->fd, "ERR 412 ship is destroyed");
        return;
    }
    Ship *tgt = match_find_ship(m, target_user);
    if (!tgt || strcmp(tgt->team, att->team) == 0 || !tgt->alive) {
        send_line(cli->fd, "ERR 435 invalid target");
        return;
    }

    int dam = 0;
    if (strcmp(weapon, "CANNON") == 0) {
        if (att->ammo < 1) { send_line(cli->fd, "ERR 432 out of ammo"); return; }
        att->ammo--;
        dam = DAM_30MM;
    } else if (strcmp(weapon, "LASER") == 0) {
        if (att->lasers < 1 || att->laser_power < 1) {
            send_line(cli->fd, "ERR 432 no laser or power");
            return;
        }
        att->laser_power--;
        dam = DAM_LASER;
    } else if (strcmp(weapon, "MISSILE") == 0) {
        if (att->missiles < 1) { send_line(cli->fd, "ERR 432 out of missiles"); return; }
        att->missiles--;
        dam = DAM_MISSILE;
    } else {
        send_line(cli->fd, "ERR 400 unknown weapon");
        return;
    }

    int rem = dam;
    for (int l = MAX_ARMOR_LAYERS - 1; l >= 0 && rem > 0; l--) {
        if (tgt->armor[l] > 0) {
            int absorb = (tgt->armor[l] >= rem) ? rem : tgt->armor[l];
            tgt->armor[l] -= absorb;
            rem -= absorb;
        }
    }
    if (rem > 0) {
        tgt->hp -= rem;
        if (tgt->hp <= 0) {
            tgt->hp = 0;
            tgt->alive = 0;
        }
    }

    int total_armor = 0;
    for (int l = 0; l < MAX_ARMOR_LAYERS; l++) total_armor += tgt->armor[l];

    char resp[128];
    snprintf(resp, sizeof(resp), "OK ATTACK %s dam=%d", tgt->user, dam);
    send_line(cli->fd, resp);

    char evt[192];
    snprintf(evt, sizeof(evt), "EVT HIT %s %s %s %d hp=%d armor=%d",
             att->user, tgt->user, weapon, dam, tgt->hp, total_armor);
    notify_match(m, evt);
    log_event("BATTLE", evt);

    if (!tgt->alive) {
        snprintf(evt, sizeof(evt), "EVT SHIP_DESTROYED %s", tgt->user);
        notify_match(m, evt);
        log_event("BATTLE", evt);

        const char *winner = match_check_winner(m);
        if (winner) {
            for (int k = 0; k < m->ship_count; k++) {
                auth_record_result(m->ships[k].user,
                                   strcmp(m->ships[k].team, winner) == 0);
            }
            snprintf(evt, sizeof(evt), "EVT MATCH_END %d winner=%s", m->id, winner);
            notify_match(m, evt);
            log_event("MATCH", evt);
            close_match(m);
        }
    }
}

/* Cac lenh lam thay doi doi / thach dau: khong duoc dung khi dang trong tran */
static int is_blocked_in_match(const char *cmd) {
    static const char *blocked[] = {
        CMD_TEAM_DELETE, CMD_TEAM_LEAVE, CMD_TEAM_KICK,
        CMD_TEAM_INVITE, CMD_TEAM_APPROVE, CMD_TEAM_REJECT,
        CMD_CHALLENGE, CMD_CHALLENGE_ACCEPT, CMD_CHALLENGE_DECLINE,
    };
    for (size_t i = 0; i < sizeof(blocked) / sizeof(blocked[0]); i++) {
        if (strcmp(cmd, blocked[i]) == 0) return 1;
    }
    return 0;
}

/* So tham so toi da cua tung lenh (OPEN_CHEST lay ca phan con lai nen khong xet) */
static int max_args(const char *cmd) {
    static const char *none[] = {
        CMD_PING, CMD_LOGOUT, CMD_WHOAMI, CMD_TEAM_LIST, CMD_TEAM_DELETE,
        CMD_TEAM_LEAVE, CMD_START, CMD_STATUS, CMD_SHIPS,
    };
    if (strcmp(cmd, CMD_REGISTER) == 0 || strcmp(cmd, CMD_LOGIN) == 0 ||
        strcmp(cmd, CMD_PASSWD) == 0 || strcmp(cmd, CMD_BUY) == 0 || strcmp(cmd, CMD_ATTACK) == 0) return 2;
    for (size_t i = 0; i < sizeof(none) / sizeof(none[0]); i++) {
        if (strcmp(cmd, none[i]) == 0) return 0;
    }
    return 1;
}

/* ======================================================= */

static void handle_line(ClientSlot *cli, const char *line) {
    int fd = cli->fd;
    char cmd[32], arg1[64], arg2[64], extra[2];
    int n = sscanf(line, "%31s %63s %63s %1s", cmd, arg1, arg2, extra); /* extra: bat tham so thua */
    if (n <= 0) {
        send_line(fd, "ERR 400 empty command"); /* moi dong deu co dung 1 phan hoi */
        return;
    }
    char who[sizeof(cli->username)]; /* user luc gui yeu cau (LOGIN/LOGOUT se doi) */
    snprintf(who, sizeof(who), "%s", cli->logged_in ? cli->username : "-");
    last_reply[0] = '\0';

    if (strcmp(cmd, CMD_OPEN_CHEST) != 0 && n - 1 > max_args(cmd)) {
        send_line(fd, "ERR 400 too many arguments");
    } else if (strcmp(cmd, CMD_PING) == 0) {
        send_line(fd, "OK PONG");
    } else if (strcmp(cmd, CMD_REGISTER) == 0) {
        if (n != 3) {
            send_line(fd, "ERR 400 usage: REGISTER <user> <pass>");
        } else {
            int rc = auth_register(arg1, arg2);
            if (rc == AUTH_OK) {
                log_event("AUTH", "New account registered");
                send_line(fd, "OK REGISTER");
            } else if (rc == AUTH_ERR_EXISTS) {
                send_line(fd, "ERR 409 username already exists");
            } else if (rc == AUTH_ERR_FULL) {
                send_line(fd, "ERR 500 server is full");
            } else {
                send_line(fd, "ERR 400 invalid username or password");
            }
        }
    } else if (strcmp(cmd, CMD_LOGIN) == 0) {
        if (n != 3) {
            send_line(fd, "ERR 400 usage: LOGIN <user> <pass>");
        } else if (cli->logged_in) {
            send_line(fd, "ERR 412 already logged in");
        } else {
            int rc = auth_login(arg1, arg2);
            if (rc == AUTH_ERR_NO_USER) {
                send_line(fd, "ERR 404 account not found");
            } else if (rc != AUTH_OK) {
                send_line(fd, "ERR 420 wrong password");
            } else if (is_user_online(arg1)) {
                send_line(fd, "ERR 410 account already online");
            } else {
                cli->logged_in = 1;
                snprintf(cli->username, sizeof(cli->username), "%.31s", arg1);
                log_event("AUTH", "User logged in");
                char resp[64];
                snprintf(resp, sizeof(resp), "OK LOGIN %s", cli->username);
                send_line(fd, resp);
            }
        }
    } else if (strcmp(cmd, CMD_LOGOUT) == 0) {
        if (cli->logged_in && match_find_by_user(cli->username)) {
            send_line(fd, "ERR 412 cannot logout during a match");
        } else if (cli->logged_in) {
            leave_current_team(cli->username);
            req_clear_user(cli->username);
            cli->logged_in = 0;
            cli->username[0] = '\0';
            log_event("AUTH", "User logged out");
            send_line(fd, "OK LOGOUT");
        } else {
            send_line(fd, "ERR 401 not logged in");
        }
    } else if (!cli->logged_in) {
        log_event("ACCESS", "Denied unauthenticated command");
        send_line(fd, "ERR 401 login required");
    } else if (strcmp(cmd, CMD_PASSWD) == 0) {
        if (n != 3) {
            send_line(fd, "ERR 400 usage: PASSWD <old_pass> <new_pass>");
        } else {
            int rc = auth_change_password(cli->username, arg1, arg2);
            if (rc == AUTH_OK) {
                log_event("AUTH", "Password changed");
                send_line(fd, "OK PASSWD");
            } else if (rc == AUTH_ERR_WRONG_PW) {
                send_line(fd, "ERR 420 wrong password");
            } else if (rc == AUTH_ERR_INVALID) {
                send_line(fd, "ERR 400 invalid new password");
            } else {
                send_line(fd, "ERR 404 account not found");
            }
        }
    } else if (strcmp(cmd, CMD_WHOAMI) == 0) {
        Team *t = team_find_by_member(cli->username);
        const char *st = match_find_by_user(cli->username) ? "IN_MATCH"
                         : (t ? "IN_TEAM" : "LOBBY");
        char resp[128];
        snprintf(resp, sizeof(resp), "OK WHOAMI user=%s state=%s team=%s",
                 cli->username, st, t ? t->name : "-");
        send_line(fd, resp);
    } else if (is_blocked_in_match(cmd) && match_find_by_user(cli->username)) {
        send_line(fd, "ERR 412 not allowed during a match");
    } else if (strcmp(cmd, CMD_TEAM_CREATE) == 0) {
        cmd_team_create(cli, n, arg1);
    } else if (strcmp(cmd, CMD_TEAM_LIST) == 0) {
        cmd_team_list(cli);
    } else if (strcmp(cmd, CMD_TEAM_MEMBERS) == 0) {
        cmd_team_members(cli, n, arg1);
    } else if (strcmp(cmd, CMD_TEAM_DELETE) == 0) {
        cmd_team_delete(cli);
    } else if (strcmp(cmd, CMD_TEAM_LEAVE) == 0) {
        cmd_team_leave(cli);
    } else if (strcmp(cmd, CMD_TEAM_KICK) == 0) {
        cmd_team_kick(cli, n, arg1);
    } else if (strcmp(cmd, CMD_TEAM_JOIN) == 0) {
        cmd_team_join(cli, n, arg1);
    } else if (strcmp(cmd, CMD_TEAM_APPROVE) == 0) {
        cmd_team_approve(cli, n, arg1);
    } else if (strcmp(cmd, CMD_TEAM_REJECT) == 0) {
        cmd_team_reject(cli, n, arg1);
    } else if (strcmp(cmd, CMD_TEAM_INVITE) == 0) {
        cmd_team_invite(cli, n, arg1);
    } else if (strcmp(cmd, CMD_INVITE_ACCEPT) == 0) {
        cmd_invite_accept(cli, n, arg1);
    } else if (strcmp(cmd, CMD_INVITE_DECLINE) == 0) {
        cmd_invite_decline(cli, n, arg1);
    } else if (strcmp(cmd, CMD_CHALLENGE) == 0) {
        cmd_challenge(cli, n, arg1);
    } else if (strcmp(cmd, CMD_CHALLENGE_ACCEPT) == 0) {
        cmd_challenge_accept(cli, n, arg1);
    } else if (strcmp(cmd, CMD_CHALLENGE_DECLINE) == 0) {
        cmd_challenge_decline(cli, n, arg1);
    } else if (strcmp(cmd, CMD_START) == 0) {
        cmd_start(cli);
    } else if (strcmp(cmd, CMD_STATUS) == 0) {
        cmd_status(cli);
    } else if (strcmp(cmd, CMD_SHIPS) == 0) {
        cmd_ships(cli);
    } else if (strcmp(cmd, CMD_OPEN_CHEST) == 0) {
        cmd_open_chest(cli, line);
    } else if (strcmp(cmd, CMD_BUY) == 0) {
        cmd_buy(cli, n, arg1, arg2);
    } else if (strcmp(cmd, CMD_REPAIR) == 0) {
        cmd_repair(cli, n, arg1);
    } else if (strcmp(cmd, CMD_ATTACK) == 0) {
        cmd_attack(cli, n, arg1, arg2);
    } else {
        send_line(fd, "ERR 400 unknown command");
    }
    log_request(cli->addr, who, line, last_reply);
}

int main(int argc, char *argv[]) {
    signal(SIGPIPE, SIG_IGN);
    int port = (argc > 1) ? atoi(argv[1]) : DEFAULT_PORT;
    if (port < 1 || port > 65535) {
        fprintf(stderr, "Cong khong hop le: %s\n", argv[1]);
        return 1;
    }

    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons((uint16_t)port);

    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(listen_fd);
        return 1;
    }

    if (listen(listen_fd, 16) < 0) {
        perror("listen");
        close(listen_fd);
        return 1;
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        clients[i].fd = -1;
    }

    auth_init();
    team_init();
    match_init();
    chest_init();
    printf("Server listening on port %d...\n", port);
    log_event("SERVER", "Started listening");

    while (1) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(listen_fd, &readfds);
        int max_fd = listen_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd >= 0) {
                FD_SET(clients[i].fd, &readfds);
                if (clients[i].fd > max_fd) max_fd = clients[i].fd;
            }
        }

        struct timeval tv = {1, 0};
        if (select(max_fd + 1, &readfds, NULL, NULL, &tv) < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }
        check_expired_requests();
        check_chest_spawns();

        if (FD_ISSET(listen_fd, &readfds)) {
            struct sockaddr_in caddr;
            socklen_t clen = sizeof(caddr);
            int cfd = accept(listen_fd, (struct sockaddr *)&caddr, &clen);
            if (cfd >= 0) {
                /* Client khong doc phan hoi chi chan server toi da vai giay roi bi ngat.
                   ponytail: neu co nhieu client cham thi doi sang hang doi gui + writefds */
                struct timeval snd_to = {1, 0};
                setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &snd_to, sizeof(snd_to));
                int added = 0;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (clients[i].fd < 0) {
                        clients[i].fd = cfd;
                        clients[i].logged_in = 0;
                        clients[i].username[0] = '\0';
                        snprintf(clients[i].addr, sizeof(clients[i].addr), "%s:%d",
                                 inet_ntoa(caddr.sin_addr), ntohs(caddr.sin_port));
                        lb_init(&clients[i].lb);
                        log_event("CONN", clients[i].addr);
                        added = 1;
                        break;
                    }
                }
                if (!added) {
                    send_line(cfd, "ERR 500 server is full");
                    close(cfd);
                }
            }
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            int cfd = clients[i].fd;
            if (cfd < 0 || !FD_ISSET(cfd, &readfds)) continue;

            char tmp[BUF_SIZE];
            ssize_t n = recv(cfd, tmp, sizeof(tmp), 0);
            if (n <= 0 || lb_append(&clients[i].lb, tmp, (int)n) < 0) {
                drop_client(&clients[i]);
                continue;
            }

            char line[sizeof(clients[i].lb.buf)];
            while (lb_pop_line(&clients[i].lb, line, sizeof(line)) == 1) {
                if (strlen(line) >= BUF_SIZE) send_line(cfd, "ERR 400 line too long");
                else handle_line(&clients[i], line);
            }
        }
    }

    close(listen_fd);
    return 0;
}
