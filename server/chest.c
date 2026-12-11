#include "chest.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define QUESTIONS_FILE "data/questions.txt"

typedef struct {
    int is_mcq;
    char question[256];
    char opt_a[64];
    char opt_b[64];
    char opt_c[64];
    char opt_d[64];
    char answer[64];
} Question;

static Question qbank[MAX_QUESTIONS];
static int qcount = 0;
static Chest chests[MAX_CHESTS];
static int next_chest_id = 1;

/* Bo khoang trang dau/cuoi, gop nhieu khoang trang lien tiep thanh mot */
static void squeeze_spaces(char *s) {
    char *w = s;
    for (const char *r = s; *r; r++) {
        if (!isspace((unsigned char)*r)) *w++ = *r;
        else if (w > s && w[-1] != ' ') *w++ = ' ';
    }
    if (w > s && w[-1] == ' ') w--;
    *w = '\0';
}

static int eq_nocase(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

void chest_init(void) {
    memset(chests, 0, sizeof(chests));
    qcount = 0;
    next_chest_id = 1;
    srand((unsigned int)time(NULL));

    FILE *f = fopen(QUESTIONS_FILE, "r");
    if (!f) {
        fprintf(stderr, "Canh bao: khong mo duoc %s (hay chay server tu thu muc goc)\n", QUESTIONS_FILE);
        return;
    }

    char line[512];
    while (fgets(line, sizeof(line), f) && qcount < MAX_QUESTIONS) {
        squeeze_spaces(line);
        if (line[0] == '\0') continue;

        Question q;
        memset(&q, 0, sizeof(q));
        if (strncmp(line, "MCQ|", 4) == 0) {
            q.is_mcq = 1;
            if (sscanf(line + 4, "%255[^|]|%63[^|]|%63[^|]|%63[^|]|%63[^|]|%63[^\n]",
                       q.question, q.opt_a, q.opt_b, q.opt_c, q.opt_d, q.answer) == 6) {
                squeeze_spaces(q.answer);
                qbank[qcount++] = q;
            }
        } else if (strncmp(line, "SHORT|", 6) == 0) {
            q.is_mcq = 0;
            if (sscanf(line + 6, "%255[^|]|%63[^\n]", q.question, q.answer) == 2) {
                squeeze_spaces(q.answer);
                qbank[qcount++] = q;
            }
        }
    }
    fclose(f);
}

const char *chest_tier_name(int tier) {
    switch (tier) {
    case CHEST_TIER_GOLD:   return "GOLD";
    case CHEST_TIER_SILVER: return "SILVER";
    default:                return "BRONZE";
    }
}

Chest *chest_spawn(int match_id) {
    if (qcount == 0) return NULL;
    int slot = -1;
    for (int i = 0; i < MAX_CHESTS; i++) {
        if (!chests[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        /* Day: thay ruong da mo cu nhat, neu khong co thi ruong cu nhat */
        slot = 0;
        for (int i = 1; i < MAX_CHESTS; i++) {
            if (chests[i].opened > chests[slot].opened ||
                (chests[i].opened == chests[slot].opened && chests[i].id < chests[slot].id)) {
                slot = i;
            }
        }
    }
    Chest *c = &chests[slot];
    memset(c, 0, sizeof(Chest));
    c->used = 1;
    c->id = next_chest_id++;
    c->match_id = match_id;
    int r = rand() % 100;
    if (r < 15) {
        c->tier = CHEST_TIER_GOLD;
        c->coin = CHEST_GOLD_COIN;
    } else if (r < 45) {
        c->tier = CHEST_TIER_SILVER;
        c->coin = CHEST_SILVER_COIN;
    } else {
        c->tier = CHEST_TIER_BRONZE;
        c->coin = CHEST_BRONZE_COIN;
    }
    const Question *q = &qbank[rand() % qcount];
    c->is_mcq = q->is_mcq;
    snprintf(c->question, sizeof(c->question), "%s", q->question);
    snprintf(c->opt_a, sizeof(c->opt_a), "%s", q->opt_a);
    snprintf(c->opt_b, sizeof(c->opt_b), "%s", q->opt_b);
    snprintf(c->opt_c, sizeof(c->opt_c), "%s", q->opt_c);
    snprintf(c->opt_d, sizeof(c->opt_d), "%s", q->opt_d);
    snprintf(c->answer, sizeof(c->answer), "%s", q->answer);
    return c;
}

Chest *chest_find(int chest_id, int match_id) {
    for (int i = 0; i < MAX_CHESTS; i++) {
        if (chests[i].used && chests[i].id == chest_id && chests[i].match_id == match_id) {
            return &chests[i];
        }
    }
    return NULL;
}

int chest_answer(Chest *c, const char *ans) {
    if (!c) return CHEST_ERR_NONE;
    if (c->opened) return CHEST_ERR_TAKEN;

    char clean[BUF_SIZE];
    snprintf(clean, sizeof(clean), "%s", ans);
    squeeze_spaces(clean);

    if (!eq_nocase(clean, c->answer)) return CHEST_ERR_WRONG;
    c->opened = 1;
    return CHEST_OK;
}

void chest_clear_match(int match_id) {
    for (int i = 0; i < MAX_CHESTS; i++) {
        if (chests[i].used && chests[i].match_id == match_id) {
            memset(&chests[i], 0, sizeof(Chest));
        }
    }
}
