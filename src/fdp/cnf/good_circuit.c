//-------------------------------------------------------------------------------------------------------------
//	インクルード
//-------------------------------------------------------------------------------------------------------------
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fdp/cnf/cnf.h"
#include "fdp/cnf/gate_clauses.h"
#include "fdp/cnf/tpg_model.h"
#include "fdp/context.h"
#include "netlist/netlist.h"


/* gate の正常回路用の節を作り、gate->consgc に保存する（解放は netlist 側）。 */
static bool StoreGoodGateClauses(NLIST* gate)
{
	int length = GateClauseLength(gate);
	int* clauses = (int*)malloc((size_t)length * sizeof(int));
	if (clauses == NULL) {
		printf("\n	SYSTEM ERROR: test pattern model generation failed. ");
		printf("memory allocation failed. \n\n");
		return false;
	}

	ClauseSink sink = { .solver = NULL, .buffer = clauses, .length = 0 };
	EmitGateClauses(&sink, gate, false);

	gate->consgc     = clauses;
	gate->consgc_len = sink.length;
	return true;
}

//*************************************************************************************************************
//	@name		F@CreateConsGC
//	@function	F	正常回路の制約を作成する
//	@return	F	(bool) 正常, 異常
//*************************************************************************************************************
bool CreateConsGC(
	void
)
{
	/** 正常回路用の変数を割り当てる */
	AssigneVarsGC();

	/** 正常回路の制約を作成する */
	for (int i = 0; i < n_net; i++)
	{
		switch (nl[i].type)
		{
		case AND:
		case NAND:
		case OR:
		case NOR:
		case EXOR:
		case EXNOR:
			if (!StoreGoodGateClauses(&nl[i])) return false;
			break;

		/* BUF/FOUT/INVは AssigneVarsGC で入力のリテラルを共有するため節を作らない */
		case INV:
		case BUF:
		case FOUT:
		case IN:
			break;

		default:
			printf("\n	SYSTEM ERROR: test pattern model generation failed. ");
			printf("some gates are not supported. \n\n");

			return false;
		}
	}
	return true;
}

/* 正常回路で入力と同値（BUF/FOUT）または反転（INV）になるゲート */
static bool IsGoodAliasGate(const NLIST* netptr)
{
	return netptr->type == BUF || netptr->type == FOUT || netptr->type == INV;
}

/* netptr から BUF/FOUT/INV を入力側へたどり、最初の実ゲート・外部入力（根）の変数を共有する。
 * 経路上の各ネットには、自身から根までのINVの個数の偶奇で符号を付けたリテラルを割り当てる。
 * 正常値は値が一意に決まるので、別変数＋等価節で表すのと解の集合は変わらない。 */
static void AssignAliasLiteral(NLIST* netptr)
{
	NLIST* root = netptr;
	int inversions = 0;
	while (root->varsgc == UNASSIGN && IsGoodAliasGate(root))
	{
		if (root->type == INV) inversions++;
		root = root->in[0];
	}
	if (root->varsgc == UNASSIGN)
		root->varsgc = ++cnf.constant.vars;

	for (NLIST* p = netptr; p != root; p = p->in[0])
	{
		p->varsgc = (inversions % 2) ? -root->varsgc : root->varsgc;
		if (p->type == INV) inversions--;
	}
}

//*************************************************************************************************************
//	@name		F@AssigneVarsGC
//	@function	F	正常回路用の変数を割り当てる
//	@return		F	(void)
//*************************************************************************************************************
void AssigneVarsGC(
	void
)
{
	/** 外部入力用の変数を割り当てる（ブロッキング節・PI値の読み出しは正のリテラルを前提とする） */
	for (int i = 0; i < n_pi; i++) {
		pi[i]->varsgc = ++cnf.constant.vars;
	}
	/** その他の変数を割り当てる。BUF/FOUT/INVは入力のリテラルを共有する */
	for (int i = 0; i < n_net; i++)
	{
		if (nl[i].varsgc == UNASSIGN)
			AssignAliasLiteral(&nl[i]);
	}

	return;
}
