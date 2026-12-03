#include "aether.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\\n", __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static int test_atomic_rejection(void) {
    static AetherWorld world;
    aether_init(&world);
    CHECK(aether_add_account(&world, "cash") == AETHER_OK);
    CHECK(aether_add_account(&world, "cash") == AETHER_BAD_ARG);
    CHECK(aether_add_account(&world, "equity") == AETHER_OK);

    const int32_t coefficients[] = {1, -1};
    CHECK(aether_add_constraint(&world, coefficients, 2, AETHER_EQ, 0) == AETHER_OK);

    const int64_t valid[] = {100, 100};
    CHECK(aether_apply(&world, valid, 2) == AETHER_OK);
    CHECK(aether_balance(&world, 0) == 100);
    CHECK(aether_balance(&world, 1) == 100);

    const int64_t invalid[] = {1, 0};
    CHECK(aether_apply(&world, invalid, 2) == AETHER_REJECTED);
    CHECK(aether_balance(&world, 0) == 100);
    CHECK(aether_balance(&world, 1) == 100);
    CHECK(world.n_journal == 1);
    return 0;
}

static int test_arithmetic_overflow_is_rejected(void) {
    static AetherWorld world;
    aether_init(&world);
    CHECK(aether_add_account(&world, "cash") == AETHER_OK);

    const int64_t maximum[] = {INT64_MAX};
    CHECK(aether_apply(&world, maximum, 1) == AETHER_OK);
    const int64_t overflow[] = {1};
    CHECK(aether_apply(&world, overflow, 1) == AETHER_REJECTED);
    CHECK(aether_balance(&world, 0) == INT64_MAX);
    CHECK(world.n_journal == 1);

    const int32_t coefficient[] = {2};
    CHECK(aether_add_constraint(&world, coefficient, 1, AETHER_EQ, 0) == AETHER_REJECTED);
    CHECK(world.n_constraints == 0);

    static AetherWorld constrained;
    aether_init(&constrained);
    CHECK(aether_add_account(&constrained, "cash") == AETHER_OK);
    CHECK(aether_add_constraint(&constrained, coefficient, 1, AETHER_EQ, 0) == AETHER_OK);
    const int64_t overflow_term[] = {INT64_MAX};
    CHECK(aether_apply(&constrained, overflow_term, 1) == AETHER_REJECTED);
    CHECK(aether_balance(&constrained, 0) == 0);
    CHECK(constrained.n_journal == 0);
    return 0;
}

static int test_argument_and_shape_validation(void) {
    static AetherWorld world;
    aether_init(&world);
    CHECK(aether_add_account(&world, "one") == AETHER_OK);
    CHECK(aether_add_account(&world, "two") == AETHER_OK);

    const int32_t coefficient[] = {1};
    const int64_t wrong_deltas[] = {0, 0};
    CHECK(aether_add_constraint(&world, coefficient, 0, AETHER_EQ, 0) == AETHER_BAD_ARG);
    CHECK(aether_add_constraint(&world, coefficient, 3, AETHER_EQ, 0) == AETHER_BAD_ARG);
    CHECK(aether_add_constraint(&world, coefficient, 1, (AetherOp)99, 0) == AETHER_BAD_ARG);
    CHECK(aether_add_constraint(&world, NULL, 1, AETHER_EQ, 0) == AETHER_BAD_ARG);
    CHECK(aether_apply(&world, NULL, 2) == AETHER_BAD_ARG);
    CHECK(aether_apply(&world, wrong_deltas, 1) == AETHER_BAD_ARG);
    CHECK(aether_add_account(NULL, "x") == AETHER_BAD_ARG);
    CHECK(aether_add_account(&world, NULL) == AETHER_BAD_ARG);
    CHECK(aether_add_account(&world, "") == AETHER_BAD_ARG);
    char long_name[AETHER_NAME_LEN + 1];
    memset(long_name, 'x', AETHER_NAME_LEN);
    long_name[AETHER_NAME_LEN] = '\0';
    CHECK(aether_add_account(&world, long_name) == AETHER_BAD_ARG);
    char max_name[AETHER_NAME_LEN];
    memset(max_name, 'y', AETHER_NAME_LEN - 1);
    max_name[AETHER_NAME_LEN - 1] = '\0';
    CHECK(aether_add_account(&world, max_name) == AETHER_OK);
    static AetherWorld corrupt;
    aether_init(&corrupt);
    CHECK(aether_add_account(&corrupt, "safe") == AETHER_OK);
    memset(corrupt.accounts[0].name, 'z', AETHER_NAME_LEN);
    CHECK(aether_add_account(&corrupt, "other") == AETHER_BAD_ARG);

    world.n_accounts = AETHER_MAX_ACCOUNTS + 1u;
    CHECK(aether_apply(&world, wrong_deltas, 2) == AETHER_BAD_ARG);
    CHECK(aether_balance(&world, 0) == 0);
    return 0;
}

static int test_constraint_must_hold_when_added(void) {
    static AetherWorld world;
    aether_init(&world);
    CHECK(aether_add_account(&world, "cash") == AETHER_OK);

    const int32_t cash_only[] = {1};
    CHECK(aether_add_constraint(&world, cash_only, 1, AETHER_GE, 1) == AETHER_REJECTED);
    CHECK(world.n_constraints == 0);
    CHECK(aether_add_constraint(&world, cash_only, 1, AETHER_GE, 0) == AETHER_OK);

    const int64_t debit[] = {-1};
    CHECK(aether_apply(&world, debit, 1) == AETHER_REJECTED);
    CHECK(aether_balance(&world, 0) == 0);
    return 0;
}

static int test_journal_integrity_and_late_accounts(void) {
    static AetherWorld world;
    aether_init(&world);
    CHECK(aether_add_account(&world, "cash") == AETHER_OK);

    const int64_t first[] = {10};
    CHECK(aether_apply(&world, first, 1) == AETHER_OK);

    CHECK(aether_add_account(&world, "fees") == AETHER_OK);
    const int64_t second[] = {0, 5};
    CHECK(aether_apply(&world, second, 2) == AETHER_OK);
    CHECK(aether_balance(&world, 0) == 10);
    CHECK(aether_balance(&world, 1) == 5);

    world.journal[0].deltas[0] = 9;
    const int64_t unchanged[] = {0, 0};
    CHECK(aether_apply(&world, unchanged, 2) == AETHER_BAD_ARG);
    return 0;
}

static int test_fixed_capacity_limits(void) {
    static AetherWorld world;
    aether_init(&world);
    for (size_t i = 0; i < AETHER_MAX_ACCOUNTS; i++) {
        char name[AETHER_NAME_LEN];
        snprintf(name, sizeof(name), "account-%zu", i);
        CHECK(aether_add_account(&world, name) == AETHER_OK);
    }
    CHECK(aether_add_account(&world, "overflow") == AETHER_FULL);

    const int32_t coefficient[] = {0};
    for (size_t i = 0; i < AETHER_MAX_CONSTRAINTS; i++) {
        CHECK(aether_add_constraint(&world, coefficient, 1, AETHER_EQ, 0) == AETHER_OK);
    }
    CHECK(aether_add_constraint(&world, coefficient, 1, AETHER_EQ, 0) == AETHER_FULL);

    const int64_t zero[AETHER_MAX_ACCOUNTS] = {0};
    for (size_t i = 0; i < AETHER_MAX_JOURNAL; i++) {
        CHECK(aether_apply(&world, zero, AETHER_MAX_ACCOUNTS) == AETHER_OK);
    }
    CHECK(aether_apply(&world, zero, AETHER_MAX_ACCOUNTS) == AETHER_FULL);
    return 0;
}

int main(void) {
    CHECK(test_atomic_rejection() == 0);
    CHECK(test_arithmetic_overflow_is_rejected() == 0);
    CHECK(test_argument_and_shape_validation() == 0);
    CHECK(test_constraint_must_hold_when_added() == 0);
    CHECK(test_journal_integrity_and_late_accounts() == 0);
    CHECK(test_fixed_capacity_limits() == 0);
    puts("AETHER tests: OK");
    return 0;
}
