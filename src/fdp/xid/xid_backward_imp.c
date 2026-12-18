#include "fdp/xid/XID.h"

/* 後方含意：ゲートの出力値が決まったとき、入力に課せられる値を求めて伝搬する。
   正常値と故障値は独立に扱うので、側（XID_FLAG_NORMAL / XID_FLAG_FAULT）の配列で処理する。 */

#define SIDE_COUNT 2
static const XID_TAG_FLAG SIDES[SIDE_COUNT] = { XID_FLAG_NORMAL, XID_FLAG_FAULT };

/* ------------------------------------------------------------------
   AND / NAND / OR / NOR
   ------------------------------------------------------------------
   controlling_value : 制御値（AND/NAND=0, OR/NOR=1）
   output_inverted   : 出力が反転しているか（AND/OR=false, NAND/NOR=true）

   出力値によって、入力への要求は次の2通りに分かれる。
   - 強制（force）: 全入力を非制御値にしなければならない（AND の出力が1、など）。
   - 探索（search）: いずれかの入力が制御値でなければならない（AND の出力が0、など）。
                     制御値にできる入力が1つだけなら、その入力に確定する（限定含意）。
                     2つ以上あれば選べないので、J-frontier（未正当化ゲート）として jus_queue に積む。 */

/* 探索（search）の状態。側ごとに持つ。 */
typedef struct {
	bool      satisfied;        /* 既に制御値の入力があり、要求が満たされている（または探索不要） */
	NLIST_t*  candidate;        /* 制御値にできる入力（最後に見つけたもの） */
	size_t    candidate_count;  /* 制御値にできる入力の数 */
} JustifySearch;

static void imply_backward_controlling_gate(Queue_t* backward_queue, Queue_t* justify_queue, NLIST_t* gate,
                                            XID_VAR_INFO* var_info, const int output_value[SIDE_COUNT],
                                            int controlling_value, bool output_inverted) {
	const int non_controlling_value = controlling_value ^ 1;
	const int force_output_value  = output_inverted ? controlling_value : non_controlling_value;
	const int search_output_value = output_inverted ? non_controlling_value : controlling_value;

	JustifySearch search[SIDE_COUNT];
	for (int s = 0; s < SIDE_COUNT; ++s) {
		search[s] = (JustifySearch){ .satisfied = (output_value[s] != search_output_value),
		                             .candidate = NULL, .candidate_count = 0 };
	}

	/* 各入力について、強制の書き込みと、探索の候補集めを行う */
	for (size_t i = 0; i < gate->n_in; ++i) {
		NLIST_t* input = gate->in[i];
		XID_VAR_INFO* input_info = &var_info[input->n];
		bool input_updated = false;

		for (int s = 0; s < SIDE_COUNT; ++s) {
			if (output_value[s] == force_output_value) {
				input_updated |= xid_assign_if_unset(input_info, SIDES[s], non_controlling_value);
			}
			else if (output_value[s] == search_output_value) {
				int input_value = xid_value_or_x(input_info, SIDES[s]);
				if (input_value == controlling_value) {
					search[s].satisfied = true;
				}
				else if (input_value == XID_X && xid_model_value(input_info, SIDES[s]) == controlling_value) {
					/* 未確定だが、モデルの値は制御値 → 制御値にできる候補 */
					search[s].candidate = input;
					search[s].candidate_count++;
				}
			}
		}
		if (input_updated) { enqueue(backward_queue, input); }
	}

	/* 限定含意：制御値にできる入力が1つだけなら、その入力を制御値に確定する */
	NLIST_t* last_enqueued = NULL;
	for (int s = 0; s < SIDE_COUNT; ++s) {
		if (search[s].satisfied || search[s].candidate_count != 1) { continue; }
		search[s].satisfied = true;

		NLIST_t* candidate = search[s].candidate;
		if (xid_assign_if_unset(&var_info[candidate->n], SIDES[s], controlling_value)
		    && candidate != last_enqueued) {  /* 正常側で積んだ入力を故障側で二重に積まない */
			enqueue(backward_queue, candidate);
			last_enqueued = candidate;
		}
	}

	/* 選べない（制御値にできる入力が2つ以上ある）要求が残っていれば J-frontier に登録 */
	if (justify_queue != NULL) {
		for (int s = 0; s < SIDE_COUNT; ++s) {
			if (!search[s].satisfied && search[s].candidate_count >= 2) {
				enqueue(justify_queue, gate);
				break;
			}
		}
	}
}

/* ------------------------------------------------------------------
   EXOR / EXNOR
   出力が決まっても入力は一意に決まらない。全入力をモデルの2値で確定させる（モデル誘導）。
   ------------------------------------------------------------------ */
static void imply_backward_parity_gate(Queue_t* backward_queue, NLIST_t* gate, XID_VAR_INFO* var_info) {
	for (size_t i = 0; i < gate->n_in; ++i) {
		NLIST_t* input = gate->in[i];
		const XID_VAR_INFO* input_info = &var_info[input->n];
		xid_assign_and_enqueue(backward_queue, input, var_info,
		                       input_info->normal_2value, input_info->fault_2value);
	}
}

/* ------------------------------------------------------------------
   エントリ
   ------------------------------------------------------------------ */

/* 入力 <- gate 方向
   gate の正常値・故障値が {0,1} に決まっているとき、入力側の値を更新する。
   fault_site_id: 故障サイトの net id。サイトの故障側3値は「縮退の公理」であって
   駆動側から正当化される値ではないため、サイトを通る故障側の後方含意は遮断する。 */
void xid_backward_imp(Queue_t* backward_queue, Queue_t* justify_queue, NLIST_t* gate,
                      XID_VAR_INFO* var_info, size_t fault_site_id) {
	int output_value[SIDE_COUNT] = {
		xid_value_or_x(&var_info[gate->n], XID_FLAG_NORMAL),
		xid_value_or_x(&var_info[gate->n], XID_FLAG_FAULT),
	};

	/* 故障サイトの故障側3値(=縮退値)は公理であり、駆動ゲートの入力から
	   正当化される値ではない。これを通常の含意として逆伝搬すると、
	   分岐故障でステムに偽の故障値が立ち、その前方含意が他経路の故障側
	   要求を「偽正当化」して必要PIのcareビットを消す（FDP過大評価）。 */
	if ((size_t)gate->n == fault_site_id) { output_value[1] = XID_X; }

	if (output_value[0] == XID_X && output_value[1] == XID_X) { return; }  /* 伝搬するものがない */

	switch (gate->type) {
	case IN_G:
		break;
	case BUF:
	case FOUT:
		xid_assign_and_enqueue(backward_queue, gate->in[0], var_info, output_value[0], output_value[1]);
		break;
	case INV:
		xid_assign_and_enqueue(backward_queue, gate->in[0], var_info,
		                       xid_invert_value(output_value[0]), xid_invert_value(output_value[1]));
		break;
	case AND:   imply_backward_controlling_gate(backward_queue, justify_queue, gate, var_info, output_value, XID_ZERO, false); break;
	case NAND:  imply_backward_controlling_gate(backward_queue, justify_queue, gate, var_info, output_value, XID_ZERO, true);  break;
	case OR:    imply_backward_controlling_gate(backward_queue, justify_queue, gate, var_info, output_value, XID_ONE,  false); break;
	case NOR:   imply_backward_controlling_gate(backward_queue, justify_queue, gate, var_info, output_value, XID_ONE,  true);  break;
	case EXOR:
	case EXNOR:
		imply_backward_parity_gate(backward_queue, gate, var_info);
		break;
	default:
		ERROR_PRINTF("Unsupported gate type in backward implication: (type)%" PRId8 "\n", gate->type);
		DEBUG_ASSERT(0);
	}
}
