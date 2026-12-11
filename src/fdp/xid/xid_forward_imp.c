#include "fdp/xid/XID.h"
#include "fdp/cnf/normal_scope.h"

/* 前方含意：入力側の値が決まったとき、ゲートの出力値が決まるかを調べて伝搬する。 */

/* ------------------------------------------------------------------
   入力の走査
   ------------------------------------------------------------------ */
typedef struct {
	bool   has_unknown_input;  /* 値が未確定の入力が1つ以上ある */
	size_t matching_count;     /* 値が target_value に確定している入力の数 */
} InputScan;

/* gate の全入力について、side（正常値/故障値）の確定状況を調べる。 */
static InputScan scan_inputs(const NLIST_t* gate, const XID_VAR_INFO* var_info,
                             XID_TAG_FLAG side, int target_value) {
	InputScan scan = { .has_unknown_input = false, .matching_count = 0 };
	for (size_t i = 0; i < gate->n_in; ++i) {
		int input_value = xid_value_or_x(&var_info[gate->in[i]->n], side);
		if (input_value == XID_X)              { scan.has_unknown_input = true; }
		else if (input_value == target_value)  { scan.matching_count++; }
	}
	return scan;
}

/* ------------------------------------------------------------------
   出力値の決定
   ------------------------------------------------------------------ */

/* AND/NAND/OR/NOR の出力値。決まらなければ XID_X。
   制御値の入力が1つでもあれば出力は決まる。そうでなければ全入力が確定している場合だけ決まる。 */
static int controlling_gate_output(const NLIST_t* gate, const XID_VAR_INFO* var_info, XID_TAG_FLAG side,
                                   int controlling_value, bool output_inverted) {
	InputScan scan = scan_inputs(gate, var_info, side, controlling_value);
	int output;
	if (scan.matching_count > 0)         { output = controlling_value; }
	else if (!scan.has_unknown_input)    { output = controlling_value ^ 1; }
	else                                 { return XID_X; }
	return output_inverted ? output ^ 1 : output;
}

/* EXOR/EXNOR の出力値。全入力が確定しているときだけ決まる（1の個数の偶奇）。 */
static int parity_gate_output(const NLIST_t* gate, const XID_VAR_INFO* var_info, XID_TAG_FLAG side,
                              bool output_inverted) {
	InputScan scan = scan_inputs(gate, var_info, side, XID_ONE);
	if (scan.has_unknown_input) { return XID_X; }
	int output = (scan.matching_count & 1) ? XID_ONE : XID_ZERO;
	return output_inverted ? output ^ 1 : output;
}

/* ------------------------------------------------------------------
   1つのゲートへの含意
   ------------------------------------------------------------------ */

/* AND/NAND/OR/NOR ゲートの出力値を求めて書き込む。 */
static void imply_controlling_gate(Queue_t* forward_queue, NLIST_t* gate, XID_VAR_INFO* var_info,
                                   int controlling_value, bool output_inverted) {
	int normal_value = controlling_gate_output(gate, var_info, XID_FLAG_NORMAL, controlling_value, output_inverted);
	int faulty_value = controlling_gate_output(gate, var_info, XID_FLAG_FAULT,  controlling_value, output_inverted);
	xid_assign_and_enqueue(forward_queue, gate, var_info, normal_value, faulty_value);
}

static void imply_parity_gate(Queue_t* forward_queue, NLIST_t* gate, XID_VAR_INFO* var_info,
                              bool output_inverted) {
	int normal_value = parity_gate_output(gate, var_info, XID_FLAG_NORMAL, output_inverted);
	int faulty_value = parity_gate_output(gate, var_info, XID_FLAG_FAULT,  output_inverted);
	xid_assign_and_enqueue(forward_queue, gate, var_info, normal_value, faulty_value);
}

/* source_net の値（source_normal_value / source_faulty_value）を受けて、
   その出力先 gate の値を更新する。BUF/FOUT/INV は入力が1本なので source の値をそのまま使う。 */
static void imply_gate(Queue_t* forward_queue, NLIST_t* gate, XID_VAR_INFO* var_info,
                       int source_normal_value, int source_faulty_value) {
	switch (gate->type) {
	case BUF:
	case FOUT:
		xid_assign_and_enqueue(forward_queue, gate, var_info, source_normal_value, source_faulty_value);
		break;
	case INV:
		xid_assign_and_enqueue(forward_queue, gate, var_info,
		                       xid_invert_value(source_normal_value), xid_invert_value(source_faulty_value));
		break;
	case AND:   imply_controlling_gate(forward_queue, gate, var_info, XID_ZERO, false); break;
	case NAND:  imply_controlling_gate(forward_queue, gate, var_info, XID_ZERO, true);  break;
	case OR:    imply_controlling_gate(forward_queue, gate, var_info, XID_ONE,  false); break;
	case NOR:   imply_controlling_gate(forward_queue, gate, var_info, XID_ONE,  true);  break;
	case EXOR:  imply_parity_gate(forward_queue, gate, var_info, false); break;
	case EXNOR: imply_parity_gate(forward_queue, gate, var_info, true);  break;
	default:
		ERROR_PRINTF("Unsupported gate type in forward implication: (type)%" PRId8 "\n", gate->type);
		DEBUG_ASSERT(0);
	}
}

/* source_net -> 出力先 方向
   source_net の正常値・故障値が {0,1} に決まっているとき、出力先ゲートの値を更新する。
   含意は正常CNFの範囲（故障の影響が届く観測点のTFIとTDF励起のTFI）内のネットにだけ広げる。範囲は入力側に閉じているので、
   範囲内のネットの正当化（後方含意・限定正当化）は範囲外のネットを参照しない。また範囲外の外部入力は
   キューブで必ずXになる。したがって範囲外へ広げた含意の値はキューブに影響せず、時間だけを使う。 */
void xid_forward_imp(Queue_t* forward_queue, NLIST_t* source_net, XID_VAR_INFO* var_info) {
	int source_normal_value = xid_value_or_x(&var_info[source_net->n], XID_FLAG_NORMAL);
	int source_faulty_value = xid_value_or_x(&var_info[source_net->n], XID_FLAG_FAULT);

	/* 両方とも未確定の場合は伝搬するものがない */
	if (source_normal_value == XID_X && source_faulty_value == XID_X) { return; }

	for (size_t i = 0; i < source_net->n_out; ++i) {
		NLIST_t* gate = source_net->out[i];
		if (!NormalScopeRequiredNet(gate->n)) { continue; }
		if (var_info[gate->n].xid_tag == XID_FLAG_BOTH) { continue; }  /* 既に両方確定済み */

		imply_gate(forward_queue, gate, var_info, source_normal_value, source_faulty_value);
	}
}
