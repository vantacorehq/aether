#include "aether.h"

#include <stdio.h>
#include <string.h>

static int add_overflow_i64(int64_t left, int64_t right, int64_t *out);
static int constraint_holds(const AetherConstraint *c,
                            const int64_t *trial_balances);

static int world_shape_valid(const AetherWorld *w) {
    if (!w || w->n_accounts > AETHER_MAX_ACCOUNTS ||
        w->n_constraints > AETHER_MAX_CONSTRAINTS ||
        w->n_journal > AETHER_MAX_JOURNAL) {
        return 0;
    }
    for (size_t i = 0; i < w->n_accounts; i++) {
        const char *terminator = memchr(w->accounts[i].name, '\0', AETHER_NAME_LEN);
        if (!terminator || terminator == w->accounts[i].name) return 0;
        for (size_t j = 0; j < i; j++) {
            if (strcmp(w->accounts[i].name, w->accounts[j].name) == 0) return 0;
        }
    }
    int64_t journal_balances[AETHER_MAX_ACCOUNTS] = {0};
    for (size_t i = 0; i < w->n_journal; i++) {
        const AetherJournalEntry *entry = &w->journal[i];
        if (entry->n > w->n_accounts || entry->n > AETHER_MAX_ACCOUNTS) {
            return 0;
        }
        for (size_t j = 0; j < entry->n; j++) {
            int64_t next_balance;
            if (add_overflow_i64(journal_balances[j], entry->deltas[j], &next_balance)) {
                return 0;
            }
            journal_balances[j] = next_balance;
        }
    }
    for (size_t i = 0; i < w->n_accounts; i++) {
        if (journal_balances[i] != w->accounts[i].balance) return 0;
    }

    int64_t balances[AETHER_MAX_ACCOUNTS] = {0};
    for (size_t i = 0; i < w->n_accounts; i++) {
        balances[i] = w->accounts[i].balance;
    }
    for (size_t i = 0; i < w->n_constraints; i++) {
        const AetherConstraint *constraint = &w->constraints[i];
        if (constraint->n_coeffs == 0 ||
            constraint->n_coeffs > w->n_accounts ||
            (constraint->op != AETHER_EQ &&
             constraint->op != AETHER_GE &&
             constraint->op != AETHER_LE) ||
            !constraint_holds(constraint, balances)) {
            return 0;
        }
    }
    return 1;
}

void aether_init(AetherWorld *w) {
    if (!w) return;
    memset(w, 0, sizeof(*w));
}

AetherResult aether_add_account(AetherWorld *w, const char *name) {
    if (!name || !world_shape_valid(w)) return AETHER_BAD_ARG;
    if (w->n_accounts == AETHER_MAX_ACCOUNTS) return AETHER_FULL;

    size_t name_len = 0;
    while (name_len < AETHER_NAME_LEN && name[name_len] != '\0') {
        name_len++;
    }
    if (name_len == 0 || name_len == AETHER_NAME_LEN) return AETHER_BAD_ARG;
    for (size_t i = 0; i < w->n_accounts; i++) {
        if (strcmp(name, w->accounts[i].name) == 0) return AETHER_BAD_ARG;
    }

    AetherAccount *a = &w->accounts[w->n_accounts];
    memcpy(a->name, name, name_len + 1);
    a->balance = 0;
    w->n_accounts++;
    return AETHER_OK;
}

AetherResult aether_add_constraint(AetherWorld *w,
                                   const int32_t *coeffs, size_t n,
                                   AetherOp op, int64_t rhs) {
    if (!coeffs || !world_shape_valid(w)) return AETHER_BAD_ARG;
    if (n == 0 || n > w->n_accounts || n > AETHER_MAX_ACCOUNTS) return AETHER_BAD_ARG;
    if (w->n_constraints >= AETHER_MAX_CONSTRAINTS) return AETHER_FULL;
    if (op != AETHER_EQ && op != AETHER_GE && op != AETHER_LE) return AETHER_BAD_ARG;

    AetherConstraint candidate;
    memset(&candidate, 0, sizeof(candidate));
    for (size_t i = 0; i < n; i++) {
        candidate.coeffs[i] = coeffs[i];
    }
    candidate.n_coeffs = n;
    candidate.op = op;
    candidate.rhs = rhs;

    int64_t balances[AETHER_MAX_ACCOUNTS] = {0};
    for (size_t i = 0; i < w->n_accounts; i++) {
        balances[i] = w->accounts[i].balance;
    }
    if (!constraint_holds(&candidate, balances)) return AETHER_REJECTED;

    w->constraints[w->n_constraints] = candidate;
    w->n_constraints++;
    return AETHER_OK;
}

static int add_overflow_i64(int64_t left, int64_t right, int64_t *out) {
    if ((right > 0 && left > INT64_MAX - right) ||
        (right < 0 && left < INT64_MIN - right)) {
        return 1;
    }
    *out = left + right;
    return 0;
}

static int multiply_overflow_i64(int64_t left, int64_t right, int64_t *out) {
    if (left == 0 || right == 0) {
        *out = 0;
        return 0;
    }
    if ((left == -1 && right == INT64_MIN) ||
        (right == -1 && left == INT64_MIN)) {
        return 1;
    }
    if (left > 0) {
        if ((right > 0 && left > INT64_MAX / right) ||
            (right < 0 && right < INT64_MIN / left)) {
            return 1;
        }
    } else {
        if ((right > 0 && left < INT64_MIN / right) ||
            (right < 0 && right < INT64_MAX / left)) {
            return 1;
        }
    }
    *out = left * right;
    return 0;
}

static int constraint_holds(const AetherConstraint *c,
                            const int64_t *trial_balances) {
    int64_t sum = 0;
    for (size_t i = 0; i < c->n_coeffs; i++) {
        int64_t term;
        if (multiply_overflow_i64((int64_t)c->coeffs[i], trial_balances[i], &term) ||
            add_overflow_i64(sum, term, &sum)) {
            return 0;
        }
    }

    switch (c->op) {
        case AETHER_EQ: return sum == c->rhs;
        case AETHER_GE: return sum >= c->rhs;
        case AETHER_LE: return sum <= c->rhs;
        default:        return 0;
    }
}

AetherResult aether_apply(AetherWorld *w, const int64_t *deltas, size_t n) {
    if (!deltas || !world_shape_valid(w)) return AETHER_BAD_ARG;
    if (n != w->n_accounts || n > AETHER_MAX_ACCOUNTS) return AETHER_BAD_ARG;
    if (w->n_journal >= AETHER_MAX_JOURNAL) return AETHER_FULL;

    /* Build trial balances */
    int64_t trial[AETHER_MAX_ACCOUNTS];
    for (size_t i = 0; i < w->n_accounts; i++) {
        if (add_overflow_i64(w->accounts[i].balance, deltas[i], &trial[i])) {
            return AETHER_REJECTED;
        }
    }

    /* Every constraint must still hold */
    for (size_t i = 0; i < w->n_constraints; i++) {
        if (!constraint_holds(&w->constraints[i], trial)) {
            return AETHER_REJECTED;
        }
    }

    /* Accept */
    for (size_t i = 0; i < w->n_accounts; i++) {
        w->accounts[i].balance = trial[i];
    }

    AetherJournalEntry *e = &w->journal[w->n_journal];
    memset(e, 0, sizeof(*e));
    for (size_t i = 0; i < n; i++) {
        e->deltas[i] = deltas[i];
    }
    e->n = n;
    w->n_journal++;

    return AETHER_OK;
}

int64_t aether_balance(const AetherWorld *w, size_t idx) {
    if (!world_shape_valid(w) || idx >= w->n_accounts) return 0;
    return w->accounts[idx].balance;
}

void aether_print(const AetherWorld *w) {
    if (!world_shape_valid(w)) {
        printf("=== AETHER world: invalid state\n");
        return;
    }

    printf("=== AETHER world ===\n");
    printf("Accounts (%zu):\n", w->n_accounts);
    for (size_t i = 0; i < w->n_accounts; i++) {
        printf("  [%zu] %-16s  %lld\n",
               i, w->accounts[i].name, (long long)w->accounts[i].balance);
    }

    printf("Constraints (%zu):\n", w->n_constraints);
    for (size_t i = 0; i < w->n_constraints; i++) {
        const AetherConstraint *c = &w->constraints[i];
        printf("  #%zu  ", i);
        for (size_t j = 0; j < c->n_coeffs; j++) {
            if (c->coeffs[j] == 0) continue;
            printf("%+d*%s ", c->coeffs[j], w->accounts[j].name);
        }
        const char *op =
            c->op == AETHER_EQ ? "==" :
            c->op == AETHER_GE ? ">=" : "<=";
        printf("%s %lld\n", op, (long long)c->rhs);
    }

    printf("Journal entries: %zu\n", w->n_journal);
}
