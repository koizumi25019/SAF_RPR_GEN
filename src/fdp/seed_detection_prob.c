#define _POSIX_C_SOURCE 200809L
#include "fdp/seed_model.h"
#include "fdp/cnf/cnf.h"
#include "io/fault_csv.h"
#include "common/memory.h"
#include <stdlib.h>

static void Clause(CCaDiCaL* solver, int a, int b, int c)
{
    ccadical_add(solver, a);
    ccadical_add(solver, b);
    if (c) ccadical_add(solver, c);
    ccadical_add(solver, 0);
}

/* output = XOR(maskで選ばれたシード変数)。最後の段は直接PIに接続する。 */
static void BindInput(CCaDiCaL* solver, int first, mpz_srcptr mask, int output)
{
    mp_bitcnt_t bit = mpz_scan1(mask, 0);
    if (bit == (mp_bitcnt_t)-1) {
        ccadical_add(solver, -output);
        ccadical_add(solver, 0);
        return;
    }
    int a = first + (int)bit;
    bit = mpz_scan1(mask, bit + 1);
    if (bit == (mp_bitcnt_t)-1) {
        Clause(solver, -a, output, 0);
        Clause(solver, a, -output, 0);
        return;
    }
    while (bit != (mp_bitcnt_t)-1) {
        int b = first + (int)bit;
        bit = mpz_scan1(mask, bit + 1);
        int z = bit == (mp_bitcnt_t)-1 ? output : ccadical_declare_one_more_variable(solver);
        Clause(solver, -a, -b, -z);
        Clause(solver, a, b, -z);
        Clause(solver, a, -b, z);
        Clause(solver, -a, b, z);
        a = z;
    }
}

static int AddSeedConstraints(const SeedModel* model, CCaDiCaL* solver)
{
    /* 正常回路の範囲限定により、予約済みでも未出現の変数番号がある。 */
    int missing = cnf.total.vars - ccadical_vars(solver);
    if (missing > 0) ccadical_declare_more_variables(solver, missing);
    int first = ccadical_declare_more_variables(solver, model->width) - model->width + 1;
    for (int i = 0; i < model->width; i++) ccadical_freeze(solver, first + i);
    if (model->exclude_zero) {
        for (int i = 0; i < model->width; i++) ccadical_add(solver, first + i);
        ccadical_add(solver, 0);
    }
    for (int i = 0; i < n_pi; i++) BindInput(solver, first, model->input_masks[i], pi[i]->varsgc);
    return first;
}

static int Expired(void* deadline)
{
    return (double)clock() / CLOCKS_PER_SEC >= *(double*)deadline;
}

static bool WallLimitReached(double start)
{
    if (opt.abort_time <= 0) return false;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec + now.tv_nsec * 1e-9 - start >= opt.abort_time;
}

static void WriteSeedResult(FILE* csv, FNODE* fault, mpz_srcptr count, mpz_srcptr space, bool complete)
{
    FaultResult result = {.target = fault, .complete = complete, .seed_count = count, .seed_space = space};
    mpq_t ratio;
    mpq_init(ratio);
    mpq_set_num(ratio, count);
    mpq_set_den(ratio, space);
    mpq_canonicalize(ratio);
    mpf_init2(result.density, 256);
    mpf_set_q(result.density, ratio);
    WriteFaultResult(csv, &result);
    mpf_clear(result.density);
    mpq_clear(ratio);
}

bool EnumerateSeeds(const SeedModel* model, CCaDiCaL* solver, double fault_start,
                    FNODE* fault, FILE* csv, FILE* seeds, double* solve_time)
{
    int first = AddSeedConstraints(model, solver);
    char* bits = allocMemory(model->width + 1, 1);
    mpz_t count;
    mpz_init(count);
    bool complete = false;
    int limit = opt.file.input.limit;
    double deadline = (double)clock() / CLOCKS_PER_SEC + model->timeout_seconds;
    if (model->timeout_seconds > 0) ccadical_set_terminate(solver, &deadline, Expired);
    while (!model->timeout_seconds || !Expired(&deadline)) {
        clock_t start = clock();
        int status = ccadical_solve(solver);
        *solve_time += (double)(clock() - start) / CLOCKS_PER_SEC;
        /* 上限ちょうどで尽きた場合も、最後のUNSATを確認すれば完了。 */
        if (status != 10) {
            complete = status == 20;
            break;
        }
        if ((limit > 0 && mpz_cmp_ui(count, limit) >= 0) ||
            (mpz_sgn(count) && WallLimitReached(fault_start))) break;

        /* addでモデルが無効になる前に全ビットを読む。補助変数はブロックしない。 */
        for (int i = 0; i < model->width; i++)
            bits[i] = ccadical_val(solver, first + i) > 0 ? '1' : '0';
        if (seeds) fprintf(seeds, "%s,%s,%s\n", fault->name, FaultTypeName(fault->type), bits);
        for (int i = 0; i < model->width; i++)
            ccadical_add(solver, bits[i] == '1' ? -(first + i) : first + i);
        ccadical_add(solver, 0);
        mpz_add_ui(count, count, 1);
    }
    if (model->timeout_seconds > 0) ccadical_set_terminate(solver, NULL, NULL);
    WriteSeedResult(csv, fault, count, model->population, complete);
    mpz_clear(count);
    free(bits);
    return !ferror(csv) && (!seeds || !ferror(seeds));
}
