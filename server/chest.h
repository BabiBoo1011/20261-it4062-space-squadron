#ifndef CHEST_H
#define CHEST_H

#include "protocol.h"

#define MAX_CHESTS    128
#define MAX_QUESTIONS 64

#define CHEST_TIER_BRONZE 1
#define CHEST_TIER_SILVER 2
#define CHEST_TIER_GOLD   3

#define CHEST_OK         0
#define CHEST_ERR_TAKEN -1
#define CHEST_ERR_WRONG -2
#define CHEST_ERR_NONE  -3

typedef struct {
    int used;
    int id;
    int match_id;
    int tier;      /* BRONZE / SILVER / GOLD */
    int coin;
    int is_mcq;    /* 1 = MCQ, 0 = SHORT */
    char question[256];
    char opt_a[64];
    char opt_b[64];
    char opt_c[64];
    char opt_d[64];
    char answer[64];
    int opened;
} Chest;

void chest_init(void);
Chest *chest_spawn(int match_id);
Chest *chest_find(int chest_id, int match_id);
int chest_answer(Chest *c, const char *ans);
void chest_clear_match(int match_id);
const char *chest_tier_name(int tier);

#endif
