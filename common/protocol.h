#ifndef PROTOCOL_H
#define PROTOCOL_H

/* Cau hinh mang & buffer */
#define DEFAULT_PORT 9999
#define BUF_SIZE     4096
#define MAX_CLIENTS  64

/* Thong so phi thuyen & doi choi */
#define MAX_TEAM_SIZE    3
#define INIT_HP          1000
#define INIT_ARMOR       0
#define INIT_AMMO_30MM   50

#define MAX_CANNONS      4
#define MAX_MISSILES     4
#define MAX_ARMOR_LAYERS 2

/* Vu khi, giap, ruong & sua chua */
#define DAM_30MM             10
#define PRICE_AMMO_30MM      100
#define AMMO_CRATE_SIZE      50

#define DAM_LASER            100
#define PRICE_LASER          1000
#define PRICE_LASER_POWER    100
#define LASER_POWER_SHOTS    10

#define DAM_MISSILE          800
#define PRICE_MISSILE        2000

#define ARMOR_BASIC_VAL      500
#define PRICE_ARMOR_BASIC    1000
#define ARMOR_ENHANCED_VAL   1500
#define PRICE_ARMOR_ENHANCED 2000

#define CHEST_BRONZE_COIN    100
#define CHEST_SILVER_COIN    500
#define CHEST_GOLD_COIN      2000

#define REPAIR_COST_PER_HP   1

/* Cac lenh co ban */
#define CMD_PING     "PING"
#define CMD_REGISTER "REGISTER"
#define CMD_LOGIN    "LOGIN"
#define CMD_LOGOUT   "LOGOUT"
#define CMD_WHOAMI   "WHOAMI"
#define CMD_PASSWD   "PASSWD"

/* Lenh quan ly doi */
#define CMD_TEAM_CREATE    "TEAM_CREATE"
#define CMD_TEAM_LIST      "TEAM_LIST"
#define CMD_TEAM_MEMBERS   "TEAM_MEMBERS"
#define CMD_TEAM_DELETE    "TEAM_DELETE"
#define CMD_TEAM_LEAVE     "TEAM_LEAVE"
#define CMD_TEAM_KICK      "TEAM_KICK"
#define CMD_TEAM_JOIN      "TEAM_JOIN"
#define CMD_TEAM_APPROVE   "TEAM_APPROVE"
#define CMD_TEAM_REJECT    "TEAM_REJECT"
#define CMD_TEAM_INVITE    "TEAM_INVITE"
#define CMD_INVITE_ACCEPT  "INVITE_ACCEPT"
#define CMD_INVITE_DECLINE "INVITE_DECLINE"

/* Lenh thach dau */
#define CMD_CHALLENGE         "CHALLENGE"
#define CMD_CHALLENGE_ACCEPT  "CHALLENGE_ACCEPT"
#define CMD_CHALLENGE_DECLINE "CHALLENGE_DECLINE"

/* Lenh trong tran */
#define CMD_START      "START"
#define CMD_STATUS     "STATUS"
#define CMD_SHIPS      "SHIPS"
#define CMD_OPEN_CHEST "OPEN_CHEST"
#define CMD_BUY        "BUY"
#define CMD_REPAIR     "REPAIR"
#define CMD_ATTACK     "ATTACK"

#define REQUEST_TIMEOUT_SEC 120
#define CHEST_FIRST_SEC     3  /* ruong dau tien sau khi vao tran */
#define CHEST_SPAWN_MIN_SEC 10 /* cac ruong sau: cach nhau ngau nhien */
#define CHEST_SPAWN_MAX_SEC 20

#endif
