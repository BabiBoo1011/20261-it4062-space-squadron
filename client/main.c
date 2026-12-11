#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include "framing.h"
#include "protocol.h"

static void print_help(void) {
    printf("=== DANH SACH LENH ===\n"
           "  REGISTER <u> <p> | LOGIN <u> <p> | LOGOUT | WHOAMI\n"
           "  TEAM_CREATE <t> | TEAM_LIST | TEAM_MEMBERS <t> | TEAM_DELETE | TEAM_LEAVE\n"
           "  TEAM_JOIN <t> | TEAM_APPROVE <u> | TEAM_REJECT <u> | TEAM_KICK <u>\n"
           "  TEAM_INVITE <u> | INVITE_ACCEPT <t> | INVITE_DECLINE <t>\n"
           "  CHALLENGE <t> | CHALLENGE_ACCEPT <t> | CHALLENGE_DECLINE <t> | START\n"
           "  STATUS | SHIPS | OPEN_CHEST <id> <dap_an> | REPAIR <hp>\n"
           "  BUY <AMMO_30MM|LASER|LASER_POWER|MISSILE|ARMOR_BASIC|ARMOR_ENHANCED> [so_luong|vi_tri_giap]\n"
           "  ATTACK <user> <CANNON|LASER|MISSILE> | HELP | QUIT\n");
}

int main(int argc, char *argv[]) {
    const char *ip = (argc > 1) ? argv[1] : "127.0.0.1";
    int port = (argc > 2) ? atoi(argv[2]) : DEFAULT_PORT;

    int sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket");
        return 1;
    }

    struct sockaddr_in srv;
    memset(&srv, 0, sizeof(srv));
    srv.sin_family = AF_INET;
    srv.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, ip, &srv.sin_addr) <= 0) {
        fprintf(stderr, "IP khong hop le: %s\n", ip);
        close(sockfd);
        return 1;
    }

    if (connect(sockfd, (struct sockaddr *)&srv, sizeof(srv)) < 0) {
        perror("connect");
        close(sockfd);
        return 1;
    }

    printf("Da ket noi toi %s:%d (go HELP de xem lenh, QUIT de thoat)\n", ip, port);

    LineBuffer lb, in;
    lb_init(&lb);
    lb_init(&in);
    int quitting = 0; /* da QUIT / het stdin: nhan not phan hoi roi thoat */

    while (1) {
        fd_set fds;
        FD_ZERO(&fds);
        if (!quitting) FD_SET(STDIN_FILENO, &fds);
        FD_SET(sockfd, &fds);
        int max_fd = (sockfd > STDIN_FILENO) ? sockfd : STDIN_FILENO;

        if (select(max_fd + 1, &fds, NULL, NULL, NULL) < 0) break;

        if (FD_ISSET(STDIN_FILENO, &fds)) {
            /* read() chu khong fgets(): fgets giu cac dong thua trong buffer stdio, select() khong thay */
            char input[BUF_SIZE];
            ssize_t n = read(STDIN_FILENO, input, sizeof(input));
            int eof = (n <= 0);
            if (eof) { input[0] = '\n'; n = 1; } /* day not dong cuoi thieu '\n' */
            if (lb_append(&in, input, (int)n) < 0) break;
            while (!quitting && lb_pop_line(&in, input, sizeof(input)) == 1) {
                if (strcmp(input, "QUIT") == 0) quitting = 1;
                else if (strcmp(input, "HELP") == 0) print_help();
                else if (input[0] && send_line(sockfd, input) < 0) quitting = 1;
            }
            if (eof) quitting = 1;
            if (quitting) shutdown(sockfd, SHUT_WR);
        }

        if (FD_ISSET(sockfd, &fds)) {
            char tmp[BUF_SIZE];
            ssize_t n = recv(sockfd, tmp, sizeof(tmp), 0);
            if (n <= 0) {
                if (!quitting) printf("Mat ket noi server.\n");
                break;
            }
            if (lb_append(&lb, tmp, (int)n) < 0) break;
            char line[BUF_SIZE];
            while (lb_pop_line(&lb, line, sizeof(line)) == 1) {
                if (strncmp(line, "EVT ", 4) == 0) printf("[Su kien] %s\n", line + 4);
                else if (strncmp(line, "ERR ", 4) == 0) printf("[Loi] %s\n", line + 4);
                else printf("[Server] %s\n", line);
            }
        }
    }

    close(sockfd);
    return 0;
}
