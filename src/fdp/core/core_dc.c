#include <stdio.h>
#include <stdlib.h>

#include "fdp/core/core_dc.h"
#include "fdp/cnf/cnf.h"
#include "fdp/cnf/gate_clauses.h"
#include "fdp/cnf/normal_scope.h"
#include "fdp/cnf/tpg_model.h"
#include "fdp/analysis.h"
#include "netlist/netlist.h"

/* ccadical_solve() の戻り値（CaDiCaL 規約）: 10=SAT, 20=UNSAT */
enum { SAT_RESULT_SAT = 10, SAT_RESULT_UNSAT = 20 };

CCaDiCaL* CoreOracleBuild(FNODE* target)
{
    CCaDiCaL* oracle = ccadical_init();
    if (!oracle) return NULL;
    ccadical_set_option(oracle, "factor", 0);
    ccadical_set_option(oracle, "luckylate", 0);

    /* 正常回路は列挙用と同じ範囲（観測点のTFI）だけを入れる。範囲外のPIは検出に影響しない。 */
    LoadNormalDefinition(oracle);

    /* 故障回路。TFOのうち故障サイトを除き、検出に関わるゲートだけを入れる（CreateConsFCと同じ範囲）。 */
    for (int j = 0; j < n_net; j++) {
        if ((nl[j].flag & TFO) != TFO || (nl[j].flag & FP) == FP) continue;
        if (!NormalScopeInDetectionCone(j) || !IsEncodableGate(nl[j].type)) continue;
        ClauseSink sink = { .solver = oracle };
        EmitGateClauses(&sink, &nl[j], true);
    }

    /* 故障サイトの故障値を固定する（SF0なら0、SF1なら1）。 */
    int faulty = (int)target->netptr->varsfc;
    ccadical_add(oracle, target->type == SF0 ? -faulty : faulty);
    ccadical_add(oracle, 0);

    /* 観測点ごとの不一致XORとそのOR。変数番号はオラクル内で完結するので、
       列挙用ソルバの採番を壊さないよう cnf.total.vars を元に戻す。 */
    int saved_vars = cnf.total.vars;
    CreateConsDC_XOR(oracle);
    CreateConsDC_OR(oracle);
    int detected = cnf.total.vars;
    cnf.total.vars = saved_vars;

    /* 検出しない（不一致が1つも無い）。SAFでは励起は不一致から従うので別に要らない。 */
    ccadical_add(oracle, -detected);
    ccadical_add(oracle, 0);
    return oracle;
}

/* lits のうち 0 でないものを仮定してオラクルを解く。 */
static int SolveWith(CCaDiCaL* oracle, const int* lits)
{
    for (int i = 0; i < n_pi; i++)
        if (lits[i]) ccadical_assume(oracle, lits[i]);
    return ccadical_solve(oracle);
}

/* UNSATの直後に呼ぶ。coreに入らなかった仮定を外す。 */
static void KeepFailedOnly(CCaDiCaL* oracle, int* lits)
{
    for (int i = 0; i < n_pi; i++)
        if (lits[i] && !ccadical_failed(oracle, lits[i])) lits[i] = 0;
}

char* CoreGeneralize(CCaDiCaL* enumerator, CCaDiCaL* oracle, bool minimize)
{
    const size_t input_count = n_pi > 0 ? (size_t)n_pi : 0;
    char* cube = (char*)malloc(input_count + 1);
    int* lits = (int*)malloc((input_count ? input_count : 1) * sizeof(int));
    if (!cube || !lits) { fprintf(stderr, "CoreGeneralize: malloc failed\n"); exit(1); }

    /* SATモデルの全PI割当てを仮定にする。範囲外のPIは仮定にせず、最初からXとする。 */
    for (int i = 0; i < n_pi; i++) {
        int var = (int)pi[i]->varsgc;
        if (!NormalScopeRequiredNet(pi[i]->n)) { cube[i] = 'X'; lits[i] = 0; continue; }
        bool one = ccadical_val(enumerator, var) > 0;
        cube[i] = one ? '1' : '0';
        lits[i] = one ? var : -var;
    }
    cube[input_count] = '\0';

    /* モデルは検出するので、オラクルはUNSATになるはず。SATなら両ソルバが食い違っている。 */
    if (SolveWith(oracle, lits) != SAT_RESULT_UNSAT) goto fail;
    KeepFailedOnly(oracle, lits);

    /* 1つずつ外してみる。外してもUNSATなら不要で、そのときのcoreでさらに絞る。
       SATなら必要。必要と判った仮定は、より小さい仮定集合でも必要なので以後のcoreに必ず残る。 */
    for (int i = 0; minimize && i < n_pi; i++) {
        if (!lits[i]) continue;
        int saved = lits[i];
        lits[i] = 0;
        int status = SolveWith(oracle, lits);
        if (status == SAT_RESULT_UNSAT) KeepFailedOnly(oracle, lits);
        else if (status == SAT_RESULT_SAT) lits[i] = saved;
        else goto fail;
    }

    for (int i = 0; i < n_pi; i++)
        if (!lits[i]) cube[i] = 'X';
    free(lits);
    return cube;

fail:
    free(lits);
    free(cube);
    return NULL;
}
