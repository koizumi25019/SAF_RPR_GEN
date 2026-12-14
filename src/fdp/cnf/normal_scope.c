/* Eggersgluss et al., DDECS 2012, Section II-B / Fig. 2:
 * retain the TFI of observed outputs reached by the fault's TFO.
 * Build the scope BEFORE fault clauses and EA, so EA cannot enlarge it.
 * Baseline uses direct ccadical_add calls and always enables EA.
 * Omitted gates extend uniquely from a full PI assignment; FDP still counts
 * over ALL PIs. After fork, each persistent worker owns its mutable scope state.
 *
 * 正常CNFの範囲限定: 故障のTFO(伝搬先)に届く観測点を選び、その入力側コーン(TFI)だけを
 * 正常回路のCNFとしてソルバへ渡す。範囲外のゲートは、全PIの割当てから一意に決まる。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fdp/cnf/normal_scope.h"
#include "fdp/analysis.h"
#include "cli/options.h"

/* 故障ごとに作り直す範囲（ネット番号で引く）。 */
static unsigned char* in_normal_scope;     /* 正常CNFに必要なネット（観測点のTFI＋TDF励起のTFI） */
static unsigned char* in_detection_cone;   /* 検出に関わるネット（観測点のTFIのみ。励起のTFIは含まない） */
static NLIST** pending_nets;               /* TFIをたどる作業用スタック */
static int pending_count;

/* ログ用の統計。NormalScopeRelease で出力する。 */
static unsigned long long fault_count;         /* 範囲を作った故障の数 */
static unsigned long long total_gate_count;    /* 正常CNFを持つゲートの延べ数 */
static unsigned long long kept_gate_count;     /* そのうち範囲内に残ったゲートの延べ数 */
static unsigned long long outside_pi_count;    /* 範囲外になったPIの延べ数 */

static void ExitWithError(const char* message)
{
    fprintf(stderr, "[NORMAL_SCOPE] %s\n", message);
    exit(1);
}

/* net を範囲に加え、まだ入力側をたどっていないものとしてスタックに積む。 */
static void AddToScope(NLIST* net)
{
    if (in_normal_scope[net->n]) return;
    in_normal_scope[net->n] = 1;
    pending_nets[pending_count++] = net;
}

/* スタックのネットから入力側へたどり、TFI全体を範囲に加える。 */
static void AddFaninCones(void)
{
    while (pending_count > 0) {
        NLIST* net = pending_nets[--pending_count];
        if (net->type == IN) continue;
        for (int i = 0; i < net->n_in; i++) AddToScope(net->in[i]);
    }
}

void NormalScopeBuild(FNODE* target)
{
    if (!in_normal_scope) {
        in_normal_scope   = calloc((size_t)n_net, 1);
        in_detection_cone = calloc((size_t)n_net, 1);
        pending_nets      = malloc((size_t)n_net * sizeof(*pending_nets));
        if (!in_normal_scope || !in_detection_cone || !pending_nets) ExitWithError("allocation failed");
    }
    memset(in_normal_scope, 0, (size_t)n_net);
    pending_count = 0;

    /* Select SAF POs or capture-time TDF PPOs, not internally dangling ends.
     * TPO is also used by the comparator and XID to identify observations.
     * 観測点はSAFならPO、TDFなら2時刻目のPPO。内部で途切れる枝は選ばない。 */
    for (int i = 0; i < n_net; i++) nl[i].flag &= ~TPO;
    numtranpo = 0;
    NLIST** observation_points = opt.fault_model == FM_TDF ? ppo : po;
    int observation_count = opt.fault_model == FM_TDF ? n_ppo : n_po;
    for (int i = 0; i < observation_count; i++) {
        NLIST* output = observation_points[i];
        if ((output->flag & TFO) != TFO || (output->flag & TPO)) continue;  /* 故障が届かない、または選択済み */
        output->flag |= TPO;
        numtranpo++;
        AddToScope(output);
    }
    AddFaninCones();
    memcpy(in_detection_cone, in_normal_scope, (size_t)n_net);

    /* Keep the frame-1 excitation support without extending fault propagation.
     * TDFの1時刻目の励起に必要なTFIは範囲に残すが、故障伝搬(検出)の範囲には含めない。 */
    if (target->exc_netptr) {
        AddToScope(target->exc_netptr);
        AddFaninCones();
    }

    for (int i = 0; i < n_net; i++) {
        if (nl[i].consgc == NULL) continue;
        total_gate_count++;
        if (in_normal_scope[i]) kept_gate_count++;
    }
    for (int i = 0; i < n_pi; i++) {
        if (!in_normal_scope[pi[i]->n]) outside_pi_count++;
    }
    fault_count++;
}

/* NormalScopeBuild を呼んだ回数。範囲が作り直されたことを検出するのに使う。 */
unsigned long long NormalScopeGeneration(void)
{
    return fault_count;
}

/* 範囲が未作成のときは、全ネットが範囲内として扱う。 */
int NormalScopeRequiredNet(int index)
{
    return !in_normal_scope || in_normal_scope[index];
}

int NormalScopeInDetectionCone(int index)
{
    return !in_detection_cone || in_detection_cone[index];
}

void NormalScopeRelease(void)
{
    if (fault_count) fprintf(stderr,
        "[NORMAL_SCOPE] faults=%llu normal_gates=%llu/%llu outside_pi=%llu\n",
        fault_count, kept_gate_count, total_gate_count, outside_pi_count);
    free(pending_nets);
    free(in_normal_scope);
    free(in_detection_cone);
    pending_nets = NULL;
    in_normal_scope = in_detection_cone = NULL;
    pending_count = 0;
    fault_count = total_gate_count = kept_gate_count = outside_pi_count = 0;
    NormalScopeModelRelease();
}
