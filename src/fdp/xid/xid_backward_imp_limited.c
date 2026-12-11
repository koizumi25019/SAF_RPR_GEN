#include "fdp/xid/XID.h"

/* 限定正当化：未正当化のゲート（J-frontier）を、制御値にできる入力のうち最小レベルの1つに確定する。
   正常値と故障値は独立に扱うので、側（XID_FLAG_NORMAL / XID_FLAG_FAULT）の配列で処理する。 */

#define SIDE_COUNT 2
static const XID_TAG_FLAG SIDES[SIDE_COUNT] = { XID_FLAG_NORMAL, XID_FLAG_FAULT };

/* 側ごとの候補探索の状態 */
typedef struct {
	bool      satisfied;        /* 既に制御値の入力がある、または正当化の要求がない */
	NLIST_t*  candidate;        /* 制御値にできる入力のうち、最小レベルのもの */
	vsize_t   candidate_level;
} LimitedSearch;

/* AND/NAND は制御値0、OR/NOR は制御値1 を持つ入力を1つ選んで確定する。 */
static void justify_controlling_gate(Queue_t* backward_queue, NLIST_t* gate, XID_VAR_INFO* var_info,
                                     const int output_value[SIDE_COUNT],
                                     int controlling_value, bool output_inverted) {
	/* 入力のどれかが制御値であることを要求する出力値 */
	const int search_output_value = output_inverted ? (controlling_value ^ 1) : controlling_value;

	LimitedSearch search[SIDE_COUNT];
	for (int s = 0; s < SIDE_COUNT; ++s) {
		search[s] = (LimitedSearch){ .satisfied = (output_value[s] != search_output_value),
		                             .candidate = NULL, .candidate_level = VSIZE_INVALID };
	}

	/* 候補探索。正常側と故障側は独立に探索する。片側だけ制御値を持つ入力
	   （Dを運ぶ入力など）も、その側の正当化候補としては有効。
	   候補の3値割り当てはモデルの2値に常に一致するため、コミットしても
	   他の要求と矛盾しない（モデル誘導なので健全・完全）。 */
	for (size_t i = 0; i < gate->n_in; ++i) {
		if (search[0].satisfied && search[1].satisfied) { return; }

		NLIST_t* input = gate->in[i];
		const XID_VAR_INFO* input_info = &var_info[input->n];

		for (int s = 0; s < SIDE_COUNT; ++s) {
			if (search[s].satisfied) { continue; }

			int input_value = xid_value_or_x(input_info, SIDES[s]);
			if (input_value == controlling_value) {
				search[s].satisfied = true;
			}
			else if (input_value == XID_X && xid_model_value(input_info, SIDES[s]) == controlling_value
			         && input->level < search[s].candidate_level) {
				search[s].candidate = input;
				search[s].candidate_level = input->level;
			}
		}
	}

	/* 候補が残っていれば必ずコミットする。ここは J-frontier の最終正当化なので、
	   コミットしないと出力の要求が黙って失われ、必須PIがXのまま出力される
	   （過大評価=非健全キューブの原因）。 */
	NLIST_t* last_enqueued = NULL;
	for (int s = 0; s < SIDE_COUNT; ++s) {
		if (search[s].satisfied || search[s].candidate == NULL) { continue; }

		NLIST_t* candidate = search[s].candidate;
		if (xid_assign_if_unset(&var_info[candidate->n], SIDES[s], controlling_value)
		    && candidate != last_enqueued) {  /* 正常側で積んだ入力を故障側で二重に積まない */
			enqueue(backward_queue, candidate);
			last_enqueued = candidate;
		}
	}
}

/* gate の出力値が決まっているとき、限定正当化を行う。 */
void xid_backward_imp_limited(Queue_t* backward_queue, NLIST_t* gate, XID_VAR_INFO* var_info,
                              size_t fault_site_id) {
	int output_value[SIDE_COUNT] = {
		xid_value_or_x(&var_info[gate->n], XID_FLAG_NORMAL),
		xid_value_or_x(&var_info[gate->n], XID_FLAG_FAULT),
	};

	/* 故障サイトの故障側は正当化対象外（xid_backward_imp と同じ理由） */
	if ((size_t)gate->n == fault_site_id) { output_value[1] = XID_X; }

	if (output_value[0] == XID_X && output_value[1] == XID_X) { return; }

	switch (gate->type) {
	case AND:  justify_controlling_gate(backward_queue, gate, var_info, output_value, XID_ZERO, false); break;
	case NAND: justify_controlling_gate(backward_queue, gate, var_info, output_value, XID_ZERO, true);  break;
	case OR:   justify_controlling_gate(backward_queue, gate, var_info, output_value, XID_ONE,  false); break;
	case NOR:  justify_controlling_gate(backward_queue, gate, var_info, output_value, XID_ONE,  true);  break;
	default:
		ERROR_PRINTF("Unsupported gate type in limited backward implication: (type)%" PRId8 "\n", gate->type);
		DEBUG_ASSERT(0);
	}
}
