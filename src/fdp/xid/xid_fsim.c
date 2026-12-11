#include "fdp/xid/XID.h"
#include "fault/fault_list.h"
#include "fdp/cnf/normal_scope.h"

/* 2値のイベントドリブン故障シミュレーション。
   故障サイトの値を反転させ、値が変わったゲートの出力側だけをレベル順に再計算する。
   故障値は fault_2value、故障のないときの値は normal_2value に格納する。 */

/* ゲート入力の値。故障シミュレーションで計算済みなら故障値、そうでなければ正常値。 */
static inline int input_value_under_fault(const NLIST_t* input, const XID_VAR_INFO* var_info) {
	const XID_VAR_INFO* info = &var_info[input->n];
	return (info->ed_tag == XID_COMPUTED) ? info->fault_2value : info->normal_2value;
}

/* gate の入力 index 番目の値（故障の影響を受けた入力は故障値）。 */
#define INPUT_VALUE(index) input_value_under_fault(gate->in[(index)], var_info)

/* gate の故障値を、入力の値から求める。 */
static int gate_value_under_fault(const NLIST_t* gate, const XID_VAR_INFO* var_info) {
	const size_t n_in = gate->n_in;
	int value;

	switch (gate->type) {
	case BUF:
	case FOUT:
		return INPUT_VALUE(0);
	case INV:
		return INPUT_VALUE(0) ^ 1;
	case AND:
	case NAND:
		value = INPUT_VALUE(0);
		for (size_t i = 1; i < n_in && value != XID_ZERO; ++i) { value &= INPUT_VALUE(i); }
		return gate->type == NAND ? value ^ 1 : value;
	case OR:
	case NOR:
		value = INPUT_VALUE(0);
		for (size_t i = 1; i < n_in && value != XID_ONE; ++i) { value |= INPUT_VALUE(i); }
		return gate->type == NOR ? value ^ 1 : value;
	case EXOR:
	case EXNOR:
		value = INPUT_VALUE(0);
		for (size_t i = 1; i < n_in; ++i) { value ^= INPUT_VALUE(i); }
		return gate->type == EXNOR ? value ^ 1 : value;
	default:
		/* DFF/RDFF/DFFS/RDFFS/GND/ACC は仕様未対応のため非対応（必要ないため）。
		   入力を持たないゲートもあるので、ここでは入力を読まない。 */
		ERROR_PRINTF("Unsupported gate type in event-driven fault simulation: (type)%" PRId8 "\n", gate->type);
		DEBUG_ASSERT(0);
		return var_info[gate->n].fault_2value;
	}
}

#undef INPUT_VALUE

/* 故障の影響は正常CNFの範囲内にだけ流す。観測点は範囲内にあり、範囲は入力側に閉じているので、
   範囲外への伝搬は検出判定に影響しない。範囲外のネットの作業領域には触れない。
   net の出力先を、まだ積まれていなければ評価待ち(XID_STACKED)にしてレベルスタックへ積む。 */
static void push_fanouts_for_evaluation(NLIST_t* net, XID_VAR_INFO* var_info) {
	for (size_t i = 0; i < net->n_out; ++i) {
		NLIST_t* fanout = net->out[i];
		if (!NormalScopeRequiredNet(fanout->n)) continue;

		XID_VAR_INFO* info = &var_info[fanout->n];
		if (info->ed_tag != XID_COMPUTED && info->ed_tag != XID_STACKED) {
			info->ed_tag = XID_STACKED;
			push_lev_net(fanout);
		}
	}
}

/* fault_site_id の故障を注入して2値シミュレーションを行い、
   故障の影響が届いた観測点(TPO)を detect_po に記録する。 */
void xid_fsim(size_t fault_site_id, XID_VAR_INFO* var_info, DETECT_PO* detect_po) {
	/* 故障値の設定（正常値を反転） */
	var_info[fault_site_id].fault_2value = var_info[fault_site_id].normal_2value ^ 1;
	var_info[fault_site_id].ed_tag = XID_COMPUTED;

	NLIST_t* current_net = &nl[fault_site_id];
	if (current_net->flag & TPO) {
		detect_po->po_id[detect_po->n_det_po++] = current_net->n;
	}
	push_fanouts_for_evaluation(current_net, var_info);

	/* 評価待ちのゲートをレベルの低い順に再計算する */
	vsize_t event_level = current_net->level;
	while (get_total_net_count()) {
		event_level = check_lev(event_level);
		current_net = pop_lev_net(event_level);

		XID_VAR_INFO* info = &var_info[current_net->n];
		info->ed_tag = XID_COMPUTED;
		info->fault_2value = gate_value_under_fault(current_net, var_info);

		/* 値が変わらなければ、これより先へ故障の影響は伝わらない */
		if (info->fault_2value == info->normal_2value) { continue; }

		/* 観測点はSAFのPOまたはTDFのPPO。内部の観測点でも伝搬を続ける。 */
		if (current_net->flag & TPO) {
			detect_po->po_id[detect_po->n_det_po++] = current_net->n;
		}
		if (current_net->n_out > 0) {
			push_fanouts_for_evaluation(current_net, var_info);
		}
	}
}
