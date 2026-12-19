#ifndef AUTH_H
#define AUTH_H

#define MAX_ACCOUNTS 256

/* Ma ket qua cua auth_register / auth_login / auth_change_password */
#define AUTH_OK            0
#define AUTH_ERR_INVALID  -1 /* ERR 400: ten/mat khau khong hop le */
#define AUTH_ERR_EXISTS   -2 /* ERR 409: ten tai khoan da ton tai */
#define AUTH_ERR_FULL     -3 /* ERR 500: het cho luu tai khoan */
#define AUTH_ERR_NO_USER  -4 /* ERR 404: khong co tai khoan */
#define AUTH_ERR_WRONG_PW -5 /* ERR 420: sai mat khau */

typedef struct {
    char username[32];
    char password[64];
    int wins;
    int losses;
} Account;

void auth_init(void);
int auth_register(const char *user, const char *pass);
int auth_verify(const char *user, const char *pass);
int auth_login(const char *user, const char *pass);
void auth_record_result(const char *user, int won);
int auth_change_password(const char *user, const char *old_pass, const char *new_pass);

#endif
