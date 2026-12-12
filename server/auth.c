#include "auth.h"
#include "team.h"
#include <stdio.h>
#include <string.h>

#define ACCOUNTS_FILE "data/accounts.txt"

static Account accounts[MAX_ACCOUNTS];
static int account_count = 0;

void auth_init(void) {
    account_count = 0;
    FILE *f = fopen(ACCOUNTS_FILE, "r");
    if (!f) return;

    char line[160];
    while (fgets(line, sizeof(line), f) && account_count < MAX_ACCOUNTS) {
        Account a;
        if (sscanf(line, "%31[^:]:%63[^:]:%d:%d", a.username, a.password, &a.wins, &a.losses) == 4) {
            accounts[account_count++] = a;
        }
    }
    fclose(f);
}

static int find_account(const char *user) {
    for (int i = 0; i < account_count; i++) {
        if (strcmp(accounts[i].username, user) == 0) return i;
    }
    return -1;
}

/* Dac ta 2.3: mat khau 4-32 ky tu, khong chua ':' (dau tach trong file) */
static int valid_password(const char *pass) {
    size_t plen = strlen(pass);
    return plen >= 4 && plen <= 32 && !strchr(pass, ':');
}

/* Ghi lai toan bo tai khoan: ghi file tam roi doi ten,
   server chet giua chung khong lam mat tai khoan */
static void save_accounts(void) {
    FILE *f = fopen(ACCOUNTS_FILE ".tmp", "w");
    if (!f) return;
    for (int i = 0; i < account_count; i++) {
        fprintf(f, "%s:%s:%d:%d\n", accounts[i].username,
                accounts[i].password, accounts[i].wins, accounts[i].losses);
    }
    if (fclose(f) == 0) rename(ACCOUNTS_FILE ".tmp", ACCOUNTS_FILE);
}

int auth_register(const char *user, const char *pass) {
    /* Dac ta 2.3: username cung quy tac voi ten doi */
    if (!team_valid_name(user) || !valid_password(pass)) return AUTH_ERR_INVALID;
    if (find_account(user) >= 0) return AUTH_ERR_EXISTS;
    if (account_count >= MAX_ACCOUNTS) return AUTH_ERR_FULL;

    Account a;
    snprintf(a.username, sizeof(a.username), "%s", user);
    snprintf(a.password, sizeof(a.password), "%s", pass);
    a.wins = 0;
    a.losses = 0;
    accounts[account_count++] = a;

    FILE *f = fopen(ACCOUNTS_FILE, "a");
    if (f) {
        fprintf(f, "%s:%s:%d:%d\n", a.username, a.password, a.wins, a.losses);
        fclose(f);
    }
    return AUTH_OK;
}

int auth_verify(const char *user, const char *pass) {
    int idx = find_account(user);
    if (idx < 0) return 0;
    return strcmp(accounts[idx].password, pass) == 0;
}

/* Kiem tra dang nhap, phan biet "khong co tai khoan" va "sai mat khau" */
int auth_login(const char *user, const char *pass) {
    int idx = find_account(user);
    if (idx < 0) return AUTH_ERR_NO_USER;
    if (strcmp(accounts[idx].password, pass) != 0) return AUTH_ERR_WRONG_PW;
    return AUTH_OK;
}

void auth_record_result(const char *user, int won) {
    int idx = find_account(user);
    if (idx < 0) return;
    if (won) accounts[idx].wins++;
    else accounts[idx].losses++;
    save_accounts();
}

/* Doi mat khau: phai dung mat khau cu, mat khau moi theo quy tac dang ky */
int auth_change_password(const char *user, const char *old_pass, const char *new_pass) {
    int idx = find_account(user);
    if (idx < 0) return AUTH_ERR_NO_USER;
    if (strcmp(accounts[idx].password, old_pass) != 0) return AUTH_ERR_WRONG_PW;
    if (!valid_password(new_pass)) return AUTH_ERR_INVALID;

    snprintf(accounts[idx].password, sizeof(accounts[idx].password), "%s", new_pass);
    save_accounts();
    return AUTH_OK;
}
