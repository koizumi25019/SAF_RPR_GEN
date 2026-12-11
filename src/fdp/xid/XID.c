#include "fdp/cnf/normal_scope.h"
#include "fdp/xid/XID.h"

/* 前方宣言 */
static void mark_on_fault_path(NLIST_t* net, XID_VAR_INFO* var_info);

/* -----------------------------------------------------------------------
 * 呼び出しごとの malloc/free を避けるため、一度だけ確保して
 * InlineXID の呼び出し間で使い回す永続スクラッチバッファ。
 * XID アルゴリズムは呼び出しごとに var_info を完全にリセットし、
 * レベルスタック・キューも空になるまで使い切るため、
 * 再確保せずにバッファを使い回して安全。
 * ----------------------------------------------------------------------- */
static XID_VAR_INFO* scratch_var_info        = NULL;
static size_t*       scratch_detect_po_ids   = NULL;
static Queue_t*      scratch_forward_queue   = NULL;  /* 前方含意の待ち行列 */
static Queue_t*      scratch_backward_queue  = NULL;  /* 後方含意の待ち行列 */
static Queue_t*      scratch_justify_queue   = NULL;  /* 未正当化ゲート(J-frontier) */
static bool          scratch_ready           = false;

static void ensure_scratch_buffers(void) {
    if (scratch_ready) return;
    scratch_var_info       = (XID_VAR_INFO*)ALLOC_MEM((size_t)n_net * sizeof(XID_VAR_INFO));
    scratch_detect_po_ids  = (size_t*)ALLOC_CON((size_t)(n_po + n_ppo), sizeof(size_t));
    scratch_forward_queue  = createQueue((size_t)n_net);
    scratch_backward_queue = createQueue((size_t)n_net);
    scratch_justify_queue  = createQueue((size_t)n_net);
    xid_lev_init();   /* レベルは ComputeLevels 後に固定されるため一度だけ初期化する */
    scratch_ready = true;
}

/* -----------------------------------------------------------------------
 * 故障伝搬パスの選択（故障サイトへ向かって、観測点側から入力へ戻る）
 * ----------------------------------------------------------------------- */

/* AND/NAND/OR/NOR ゲートで、故障の影響を運ぶ入力を1本選んでパスに載せ、
   残りの入力には出力値から決まる値を書き込む。
   controlling_value : 制御値（AND/NAND=0, OR/NOR=1）
   output_inverted   : 出力が反転しているか（NAND/NOR=true） */
static void select_path_through_controlling_gate(Queue_t* backward_queue, const NLIST_t* gate,
                                                 XID_VAR_INFO* var_info,
                                                 int controlling_value, bool output_inverted) {
    const int non_controlling_value = controlling_value ^ 1;

    /* 故障の影響(正常値≠故障値)を持つ入力から、パスに載せる入力を選ぶ。
       正常値が既に確定している入力があればそれを優先し、なければ最小レベルの入力を選ぶ。 */
    vsize_t lowest_level_input_index = VSIZE_INVALID;
    vsize_t lowest_level             = VSIZE_INVALID;
    vsize_t fixed_input_index        = VSIZE_INVALID;

    for (size_t i = 0; i < gate->n_in; ++i) {
        const NLIST_t* input = gate->in[i];
        const XID_VAR_INFO* input_info = &var_info[input->n];
        if (input_info->normal_2value == input_info->fault_2value) continue;

        if (input_info->xid_tag & XID_FLAG_NORMAL) {
            fixed_input_index = i;
            break;
        }
        if (lowest_level > (vsize_t)input->level) {
            lowest_level = (vsize_t)input->level;
            lowest_level_input_index = i;
        }
    }
    const size_t selected_index = (fixed_input_index == VSIZE_INVALID) ? lowest_level_input_index
                                                                       : fixed_input_index;

    int output_normal_value = var_info[gate->n].normal_2value;
    if (output_inverted) output_normal_value ^= 1;  /* 反転前の出力値 */

    for (size_t i = 0; i < gate->n_in; ++i) {
        NLIST_t* input = gate->in[i];
        if (i == selected_index) {
            mark_on_fault_path(input, var_info);
            continue;
        }

        /* 選ばれなかった入力: 反転前の出力が制御値なら故障側を、非制御値なら正常側を非制御値にする */
        XID_VAR_INFO* input_info = &var_info[input->n];
        bool updated = false;
        if (output_normal_value == controlling_value) {
            updated = xid_assign_if_unset(input_info, XID_FLAG_FAULT, non_controlling_value);
        } else if (output_normal_value == non_controlling_value) {
            updated = xid_assign_if_unset(input_info, XID_FLAG_NORMAL, non_controlling_value);
        }
        if (updated) { enqueue(backward_queue, input); }
    }
}

/* EXOR/EXNOR ゲート（2入力）。故障の影響を持たない入力はモデルの2値で確定し、
   影響を持つ入力は故障伝搬パスに載せる。 */
static void select_path_through_parity_gate(Queue_t* backward_queue, const NLIST_t* gate,
                                            XID_VAR_INFO* var_info) {
    DEBUG_ASSERT(gate->n_in == 2);
    for (size_t i = 0; i < gate->n_in; ++i) {
        NLIST_t* input = gate->in[i];
        const XID_VAR_INFO* input_info = &var_info[input->n];

        if (input_info->normal_2value == input_info->fault_2value) {
            xid_assign_and_enqueue(backward_queue, input, var_info,
                                   input_info->normal_2value, input_info->fault_2value);
        } else {
            mark_on_fault_path(input, var_info);
        }
    }
}

/* gate の入力側へ、故障伝搬パスを1段広げる。 */
static void extend_fault_path(Queue_t* backward_queue, const NLIST_t* gate, XID_VAR_INFO* var_info) {
    switch (gate->type) {
    case IN_G:
        break;
    case BUF:
    case FOUT:
    case INV:
        mark_on_fault_path(gate->in[0], var_info);
        break;
    case AND:   select_path_through_controlling_gate(backward_queue, gate, var_info, XID_ZERO, false); break;
    case NAND:  select_path_through_controlling_gate(backward_queue, gate, var_info, XID_ZERO, true);  break;
    case OR:    select_path_through_controlling_gate(backward_queue, gate, var_info, XID_ONE,  false); break;
    case NOR:   select_path_through_controlling_gate(backward_queue, gate, var_info, XID_ONE,  true);  break;
    case EXOR:
    case EXNOR:
        select_path_through_parity_gate(backward_queue, gate, var_info);
        break;
    default:
        ERROR_PRINTF("Unsupported gate type in XID fault propagation: %s (type)%" PRId8 "\n", gate->name, gate->type);
        DEBUG_ASSERT(0);
    }
}

/* -----------------------------------------------------------------------
 * mark_on_fault_path: ネットを故障伝搬パス上にあるとしてマークする
 * 正常値・故障値をモデルの2値で確定し、レベルスタックに積む。
 * ----------------------------------------------------------------------- */
static void mark_on_fault_path(NLIST_t* net, XID_VAR_INFO* var_info) {
    XID_VAR_INFO* info = &var_info[net->n];
    if (info->xid_tag == XID_FLAG_BOTH) { return; }

    push_lev_net(net);
    xid_assign_unset_values(info, info->normal_2value, info->fault_2value);
}

/* -----------------------------------------------------------------------
 * fill_dont_cares: 検出POから故障サイトへ向かう3値X埋め
 * 含意（前方・後方）と限定正当化を、優先順位をつけて繰り返し、
 * 検出に必要な信号だけを 0/1 に確定する（確定しなかった外部入力がドントケア）。
 * ----------------------------------------------------------------------- */
static void fill_dont_cares(size_t fault_site_id, XID_VAR_INFO* var_info,
                            size_t detect_po_id, size_t excitation_net_id) {
    NLIST_t* current_net = &nl[detect_po_id];
    mark_on_fault_path(current_net, var_info);

    /* 故障サイトを「故障源」として固定: その故障3値(=注入したstuck効果)を
       その駆動ゲートからの前方含意で上書きさせない。これを怠ると分岐故障で
       故障サイトの fault_3value がステム値に潰れ、D効果が消えて活性化条件が
       後方含意されず、必要PIがXとして出力される(過大評価)。 */
    mark_on_fault_path(&nl[fault_site_id], var_info);

    Queue_t* forward_queue  = scratch_forward_queue;
    Queue_t* backward_queue = scratch_backward_queue;
    Queue_t* justify_queue  = scratch_justify_queue;
    resetQueue(forward_queue);
    resetQueue(backward_queue);
    resetQueue(justify_queue);

    /* TDF: 励起条件（故障サイト1時刻目コピー = 初期値）も正当化対象に加える。
       正常値を要求値としてマークして後方含意に積めば、既存の正当化機構が
       支持コーンの PI を 0/1 に固定する（検出パスと同一 SAT 解に対する
       要求の和集合なので矛盾しない）。励起ネットは1時刻目=故障コーン外
       なので故障側フラグは不要。 */
    if (excitation_net_id != VSIZE_INVALID) {
        XID_VAR_INFO* excitation_info = &var_info[excitation_net_id];
        if (xid_assign_if_unset(excitation_info, XID_FLAG_NORMAL, excitation_info->normal_2value)) {
            enqueue(backward_queue, &nl[excitation_net_id]);
        }
    }

    vsize_t path_level = (vsize_t)current_net->level;
    bool fault_site_reached = false;  /* 故障伝搬パスが故障サイトまで達した */

    while (!isQueueEmpty(forward_queue) || !isQueueEmpty(backward_queue) ||
           (!fault_site_reached && get_total_net_count()) || !isQueueEmpty(justify_queue))
    {
        /* 優先順位: 前方含意 > 後方含意 > 故障伝搬パスの延長 > 限定正当化 */
        if (!isQueueEmpty(forward_queue)) {
            NLIST_t* net = (NLIST_t*)dequeue(forward_queue);
            xid_forward_imp(forward_queue, net, var_info);
        }
        else if (!isQueueEmpty(backward_queue)) {
            NLIST_t* net = (NLIST_t*)dequeue(backward_queue);
            xid_backward_imp(backward_queue, justify_queue, net, var_info, fault_site_id);
            if (net->n_out >= 2) {
                xid_forward_imp(forward_queue, net, var_info);
            }
        }
        else if (!fault_site_reached && get_total_net_count()) {
            path_level  = check_lev_reverse(path_level);
            current_net = pop_lev_net(path_level);

            if (current_net->n_out >= 2) { enqueue(forward_queue, current_net); }

            if ((size_t)current_net->n == fault_site_id) {
                enqueue(backward_queue, current_net);
                fault_site_reached = true;
                while (get_total_net_count()) {  /* 残りの未処理ネットを捨てる */
                    path_level = check_lev_reverse(path_level);
                    (void)pop_lev_net(path_level);
                }
            } else {
                extend_fault_path(backward_queue, current_net, var_info);
            }
        }
        else {
            NLIST_t* unjustified_net = (NLIST_t*)dequeue(justify_queue);
            xid_backward_imp_limited(backward_queue, unjustified_net, var_info, fault_site_id);
        }
    }

    /* キューは永続スクラッチであり、上のループで空になっている */

    /* 補正: 影響コーン外（故障シミュレーションのイベントが届かない）の信号で、
       故障値だけ確定しているものには正常値を設定する */
    for (int i = 0; i < n_net; ++i) {
        if (xid_value_or_x(&var_info[i], XID_FLAG_FAULT) != XID_X &&
            xid_value_or_x(&var_info[i], XID_FLAG_NORMAL) == XID_X &&
            var_info[i].ed_tag == XID_UNTAGGED) {
            xid_assign_if_unset(&var_info[i], XID_FLAG_NORMAL, var_info[i].normal_2value);
        }
    }
}

/* -----------------------------------------------------------------------
 * InlineXID: 外部入力(PI)のドントケア埋め（外部XIDプロセス呼び出しの代替）
 * malloc 済みの char[n_pi+1] を返す：PI ごとに '0'/'1'/'X' + '\0'。
 * ブロッキング節は呼び出し側（AddBlockingClauseFromCube）が追加する。
 * 呼び出し側が返り値の文字列を free() すること。
 * ----------------------------------------------------------------------- */
char* InlineXID(CCaDiCaL* solver, NLIST* fault_net, NLIST* exc_net) {
    ensure_scratch_buffers();

    size_t fault_site_id = (size_t)(fault_net - nl);

    XID_VAR_INFO* var_info = scratch_var_info;
    DETECT_PO detect_po = { 0, scratch_detect_po_ids };

    /* 呼び出しごとの状態をリセット：全信号をXに初期化した後、
       1パスでSATモデルから正常回路の値を上書きする */
    NormalScopeModelValues(solver, var_info);

    /* 2値故障シミュレーション（レベルスタックを空になるまで使い切る） */
    xid_fsim(fault_site_id, var_info, &detect_po);

    /* SATモデルは検出回路の出力=1を満たすので、故障シミュレーションでも必ずどこかの
       観測点で検出される。検出されないのはSATモデルとシミュレーションの不整合であり、
       ここで続けると全PIがXのキューブ（FDP=1）になるため、呼び出し側へ失敗を返す。 */
    if (detect_po.n_det_po == 0) return NULL;

    /* X-filling toward one detecting PO（fsim が最初に見つけた観測点） */
    fill_dont_cares(fault_site_id, var_info, detect_po.po_id[0],
                    exc_net ? (size_t)exc_net->n : VSIZE_INVALID);

    /* 結果文字列を構築する: PIごとに '0'/'1'/'X'（'\0'終端、末尾改行なし） */
    char* cube = (char*)malloc((size_t)n_pi + 1);
    if (!cube) { fprintf(stderr, "InlineXID: malloc failed\n"); exit(1); }

    for (int i = 0; i < n_pi; ++i) {
        size_t pi_net_id = (size_t)pi[i]->n;
        int value = xid_value_or_x(&var_info[pi_net_id], XID_FLAG_NORMAL);
        /* Scope closure proves that these PIs cannot affect detection. */
        cube[i] = !NormalScopeRequiredNet((int)pi_net_id) ? 'X'
                : (value == XID_ZERO) ? '0' : (value == XID_ONE) ? '1' : 'X';
    }
    cube[n_pi] = '\0';

    return cube;
}
