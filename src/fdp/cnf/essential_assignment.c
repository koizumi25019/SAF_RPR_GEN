//-------------------------------------------------------------------------------------------------------------
//  essential_assignment.c
//  必須割り当てによる単位節の追加
//  参考: assignment_extraction.c (T.Aono, 2025/03/23)
//  CNF文字列生成 → ccadical_add() の単位節に変換
//-------------------------------------------------------------------------------------------------------------
#include <stdio.h>
#include <stdlib.h>

#include "ccadical.h"
#include "fdp/cnf/essential_assignment.h"
#include "fdp/context.h"
#include "common/memory.h"
#include "netlist/traversal.h"
#include "netlist/netlist.h"
#include "fault/fault_list.h"
#include "fdp/cnf/normal_scope.h"

//-------------------------------------------------------------------------------------------------------------
// que2: 一意活性化専用キュー（ローカル管理）
//-------------------------------------------------------------------------------------------------------------
static QUE que2;

static void que2_enq(NLIST* netptr)
{
    que2.que[que2.rear++] = netptr;
    que2.num++;
    if (que2.rear >= que2.maxnum) que2.rear = 0;
    if (que2.num >= que2.maxnum) {
        printf("SYSTEM ERROR: que2 overflow in EssentialAssignment\n");
        exit(EXIT_FAILURE);
    }
}

static NLIST* que2_deq(void)
{
    NLIST* netptr = que2.que[que2.front++];
    que2.num--;
    if (que2.front >= que2.maxnum) que2.front = 0;
    return netptr;
}

// que2 内の [left, right] 範囲をレベル昇順にクイックソート
// ラップアラウンドが発生していない前提（発生時は呼び出し元でスキップ）
static void que2_qsort(int left, int right)
{
    if (left >= right) return;
    int l = left, r = right;
    int pivot = que2.que[(left + right) / 2]->level;

    while (l <= r) {
        while (que2.que[l]->level < pivot) l++;
        while (que2.que[r]->level > pivot) r--;
        if (l <= r) {
            NLIST* tmp  = que2.que[l];
            que2.que[l] = que2.que[r];
            que2.que[r] = tmp;
            l++; r--;
        }
    }
    que2_qsort(left, r);
    que2_qsort(l, right);
}

//-------------------------------------------------------------------------------------------------------------
//  assign_ea_value
//  全回路で含意を続け、対象出力TFI内の割当てだけ単位節として投入する
//-------------------------------------------------------------------------------------------------------------
static void assign_ea_value(CCaDiCaL* solver, NLIST* netptr, int val)
{
    if (netptr->ea_flag != EA_DOWN) return;

    netptr->ea_flag     = EA_UP;
    netptr->logic_value = val;

    if (NormalScopeRequiredNet(netptr->n)) {
        ccadical_add(solver, val ? (int)netptr->varsgc : -(int)netptr->varsgc);
        ccadical_add(solver, 0);
    }

    queENQ(netptr);
}

//-------------------------------------------------------------------------------------------------------------
//  assign_unique_value
//  唯一感化パス上のゲートの側面入力に非制御値を割り当てる
//  AND/NAND: 他入力に 1、OR/NOR: 他入力に 0
//  参考コードの Flag チェックを ea_flag / unique_flag に分離して移植
//-------------------------------------------------------------------------------------------------------------
static void assign_unique_value(CCaDiCaL* solver, NLIST* t_net, int unique_idx)
{
    if (t_net->n_out == 0) return;

    int non_ctrl_val;
    switch (t_net->type) {
    case AND:
    case NAND:  non_ctrl_val = 1; break;
    case OR:
    case NOR:   non_ctrl_val = 0; break;
    default:    return;
    }

    for (int i = 0; i < t_net->n_in; i++) {
        if (i == unique_idx) continue;
        if (t_net->in[i]->unique_flag != UNIQUE_DOWN) continue;
        if (t_net->in[i]->ea_flag     != EA_DOWN)     continue;
        assign_ea_value(solver, t_net->in[i], non_ctrl_val);
    }
}

//-------------------------------------------------------------------------------------------------------------
//  unique_sentization
//  故障サイトから PO 方向へ BFS で TFO を探索し、
//  キューに 1 要素しか残らない（唯一のパス）ときに側面入力を割り当てる
//  参考コードの que2 操作と uni_Qsort の再帰バグを修正して移植
//-------------------------------------------------------------------------------------------------------------
static void unique_sentization(CCaDiCaL* solver)
{
    // 観測点を一度でも通過したかどうか。観測点（SAFのPO、TDFの2時刻目PPO）と
    // 内部で途切れる枝はいずれも n_out == 0 のネットとして現れる。
    // フロンティアは「まだ観測点に達していない経路」しか覆わないため、
    // 観測点通過後に残る単一フロンティアは全検出経路の支配点ではない。
    // そこで側面入力を固定すると、先に終端した観測点経由の検出テストを
    // 排除してしまう（過小評価・偽冗長の原因）。通過後は割り当てを止める。
    bool obs_seen = false;

    NLIST* tmp_net = que2_deq();
    tmp_net->unique_flag = UNIQUE_MIDDLE;
    if (tmp_net->n_out == 0) obs_seen = true;

    for (int i = 0; i < tmp_net->n_out; i++) {
        if (tmp_net->out[i]->unique_flag != UNIQUE_DOWN) continue;
        que2_enq(tmp_net->out[i]);
        tmp_net->out[i]->unique_flag = UNIQUE_UP;
    }
    if (que2.num > 1 && que2.front < que2.rear)
        que2_qsort(que2.front, que2.rear - 1);

    while (que2.num > 0) {
        tmp_net = que2_deq();
        tmp_net->unique_flag = UNIQUE_MIDDLE;

        if (que2.num == 0 && !obs_seen) {
            for (int idx = 0; idx < tmp_net->n_in; idx++) {
                if (tmp_net->in[idx]->unique_flag == UNIQUE_MIDDLE) {
                    assign_unique_value(solver, tmp_net, idx);
                    break;
                }
            }
        }
        if (tmp_net->n_out == 0) obs_seen = true;

        for (int i = 0; i < tmp_net->n_out; i++) {
            if (tmp_net->out[i]->unique_flag != UNIQUE_DOWN) continue;
            que2_enq(tmp_net->out[i]);
            tmp_net->out[i]->unique_flag = UNIQUE_UP;
        }
        if (que2.num > 1 && que2.front < que2.rear)
            que2_qsort(que2.front, que2.rear - 1);
    }
}

//-------------------------------------------------------------------------------------------------------------
//  AND/NAND/OR/NOR の性質
//  controlling_value : 制御値（AND/NAND=0, OR/NOR=1）。1入力でも制御値なら出力が決まる
//  output_inverted   : 出力が反転しているか（NAND/NOR=true）
//  制御値の入力がある → 出力は controlling_output_value
//  全入力が非制御値   → 出力は non_controlling_output_value
//-------------------------------------------------------------------------------------------------------------
typedef struct {
    int controlling_value;
    int non_controlling_value;
    int controlling_output_value;
    int non_controlling_output_value;
} ControllingGateTraits;

static bool GetControllingGateTraits(int gate_type, ControllingGateTraits* traits)
{
    bool output_inverted;
    switch (gate_type) {
    case AND:  traits->controlling_value = 0; output_inverted = false; break;
    case NAND: traits->controlling_value = 0; output_inverted = true;  break;
    case OR:   traits->controlling_value = 1; output_inverted = false; break;
    case NOR:  traits->controlling_value = 1; output_inverted = true;  break;
    default:   return false;
    }
    traits->non_controlling_value = traits->controlling_value ^ 1;
    traits->controlling_output_value     = output_inverted ? traits->non_controlling_value : traits->controlling_value;
    traits->non_controlling_output_value = traits->controlling_output_value ^ 1;
    return true;
}

//-------------------------------------------------------------------------------------------------------------
//  back_implication
//  出力の確定値から入力を推定する（後方含意）
//  参考コードの INV/BUF/FOUT における in[i] → in[0] のバグを修正して移植
//-------------------------------------------------------------------------------------------------------------
static void back_implication(CCaDiCaL* solver, NLIST* t_net)
{
    int val = t_net->logic_value;
    ControllingGateTraits traits;

    if (GetControllingGateTraits(t_net->type, &traits)) {
        /* 出力が「全入力が非制御値」のときの値なら、全入力が非制御値に決まる */
        if (val == traits.non_controlling_output_value)
            for (int i = 0; i < t_net->n_in; i++)
                assign_ea_value(solver, t_net->in[i], traits.non_controlling_value);
        return;
    }

    switch (t_net->type) {
    case INV:
        assign_ea_value(solver, t_net->in[0], val == 1 ? 0 : 1);
        break;
    case BUF:
    case FOUT:
        assign_ea_value(solver, t_net->in[0], val);
        break;
    default:
        break;
    }
}

//-------------------------------------------------------------------------------------------------------------
//  forward_implication
//  入力の確定値から出力を推定する（前方含意）
//-------------------------------------------------------------------------------------------------------------
static void forward_implication_to_gate(CCaDiCaL* solver, NLIST* out)
{
    ControllingGateTraits traits;

    if (GetControllingGateTraits(out->type, &traits)) {
        int non_controlling_input_count = 0;
        for (int j = 0; j < out->n_in; j++) {
            const NLIST* input = out->in[j];
            if (input->ea_flag == EA_DOWN) continue;  /* まだ値が決まっていない入力 */
            if (input->logic_value == traits.controlling_value) {
                assign_ea_value(solver, out, traits.controlling_output_value);
                return;
            }
            if (input->logic_value == traits.non_controlling_value)
                non_controlling_input_count++;
        }
        if (non_controlling_input_count == out->n_in)
            assign_ea_value(solver, out, traits.non_controlling_output_value);
        return;
    }

    switch (out->type) {
    case INV:
        if (out->in[0]->ea_flag != EA_DOWN)
            assign_ea_value(solver, out, out->in[0]->logic_value == 0 ? 1 : 0);
        break;
    case BUF:
    case FOUT:
        if (out->in[0]->ea_flag != EA_DOWN)
            assign_ea_value(solver, out, out->in[0]->logic_value);
        break;
    default:
        break;
    }
}

static void forward_implication(CCaDiCaL* solver, NLIST* t_net)
{
    for (int i = 0; i < t_net->n_out; i++) {
        NLIST* out = t_net->out[i];
        if (out->ea_flag != EA_DOWN) continue;
        forward_implication_to_gate(solver, out);
    }
}

//-------------------------------------------------------------------------------------------------------------
//  EssentialAssignment
//  必須割り当てのエントリポイント
//  1. 唯一感化で側面入力に非制御値を割り当て
//  2. 故障サイトの正常回路値を設定（SA0: gc=1, SA1: gc=0）
//  3. 後方・前方含意ループで伝播
//-------------------------------------------------------------------------------------------------------------
void EssentialAssignment(CCaDiCaL* solver, FNODE* target)
{
    for (int i = 0; i < n_net; i++) {
        nl[i].logic_value = EA_UNKNOWN;
        nl[i].ea_flag     = EA_DOWN;
        nl[i].unique_flag = UNIQUE_DOWN;
    }

    que.front = 0;
    que.num   = 0;
    que.rear  = 0;

    que2.maxnum = n_net + 10;
    que2.front  = 0;
    que2.num    = 0;
    que2.rear   = 0;
    que2.que    = (NLIST**)allocMemory(que2.maxnum, sizeof(NLIST*));

    que2_enq(target->netptr);
    target->netptr->unique_flag = UNIQUE_UP;
    unique_sentization(solver);

    int fault_val = (target->type == SF0) ? 1 : 0;
    assign_ea_value(solver, target->netptr, fault_val);

    while (que.num > 0) {
        NLIST* t_net = queDEQ();
        back_implication(solver, t_net);
        forward_implication(solver, t_net);
    }

    free(que2.que);
    que2.que = NULL;
}
