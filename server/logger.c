#include "logger.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define LOG_FILE "logs/server.log"

void log_event(const char *tag, const char *msg) {
    FILE *f = fopen(LOG_FILE, "a");
    if (!f) return;

    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", t);

    fprintf(f, "[%s] [%s] %s\n", ts, tag, msg);
    fclose(f);
}

void log_request(const char *addr, const char *user, const char *line, const char *reply) {
    FILE *f = fopen(LOG_FILE, "a");
    if (!f) return;

    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char ts[32];
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", t);

    char safe[256];
    char cmd[32], u[64], rest[2];
    int n = sscanf(line, "%31s %63s %1s", cmd, u, rest);
    if (n >= 2 && strcasecmp(cmd, "PASSWD") == 0) {
        /* ca 2 tham so deu la mat khau */
        snprintf(safe, sizeof(safe), "%s ******", cmd);
    } else if (n >= 2 && (strcasecmp(cmd, "LOGIN") == 0 || strcasecmp(cmd, "REGISTER") == 0)) {
        /* chi co 1 tham so thi do co the la mat khau: che luon */
        snprintf(safe, sizeof(safe), "%s %s%s******", cmd, n == 3 ? u : "", n == 3 ? " " : "");
    } else {
        snprintf(safe, sizeof(safe), "%.255s", line);
    }

    fprintf(f, "[%s] [%s] [%s] %s -> %s\n", ts, addr && addr[0] ? addr : "-",
            user && user[0] ? user : "-", safe, reply);
    fclose(f);
}
