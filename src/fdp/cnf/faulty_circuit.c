//-------------------------------------------------------------------------------------------------------------
//	インクルード
//-------------------------------------------------------------------------------------------------------------
#include <stdio.h>
#include <stdlib.h>

#include "ccadical.h"
#include "fdp/cnf/tpg_model.h"
#include "fdp/cnf/cnf.h"
#include "fdp/cnf/gate_clauses.h"
#include "fdp/analysis.h"
#include "fdp/context.h"
#include "fdp/cnf/essential_assignment.h"
#include "fdp/cnf/normal_scope.h"
#include "netlist/traversal.h"
#include "netlist/netlist.h"

//*************************************************************************************************************
//	@name		：	CreateConsFC
//	@function	：	故障回路の制約を作成する
//	@return		：	(bool) 正常, 異常 
//*************************************************************************************************************
bool CreateConsFC(
	CCaDiCaL* solver,
	FNODE* target			  /**< 対象故障 */
)
{
	RESET_CNF;

	/** 伝搬先(TFO)を探索する */
	SearchTFO(target);
	NormalScopeBuild(target);
	if (numtranpo == 0) {
		/* No selected PO/PPO observes this fault. */
		ccadical_add(solver, 0);
		return true;
	}

	/** 故障回路の制約を作成する */
	for (int j = 0; j < n_net; j++)
	{
		if (((nl[j].flag & TFO) == TFO) && ((nl[j].flag & FP) != FP))
		{
			if (!NormalScopeInDetectionCone(j)) continue;
			if (IsEncodableGate(nl[j].type))
			{
				ClauseSink sink = { .solver = solver };
				EmitGateClauses(&sink, &nl[j], true);
			}
			else if (nl[j].type != IN)
			{
				printf("\n	SYSTEM ERROR: test pattern model generation failed. ");
				printf("some gates are not supported. \n\n");
				return false;
			}
		}
	}

	/** 故障伝搬(Dチェーン)制約を作成する */
	CreateConsProp(solver, target);

	/** 検出回路の制約を作成する */
	CreateConsDC(solver, target);

	/** 必須割当ての単位節を追加する */
	EssentialAssignment(solver, target);

	return true;
}

//*************************************************************************************************************
//	@name		：	SearchTFO
//	@function	：	search for transitive-fout
//	@return		：	(void)
//*************************************************************************************************************
void SearchTFO(
	FNODE* target			  /**< 対象故障 */
)
{
	NLIST* netptr = (NLIST*)NULL;

	numtranpo = 0;

	RESET_FLAG;
	RESET_VARSFC;

	target->netptr->flag |= FP;
	stackPUSH(target->netptr);

	while (stack.ptr != 0)
	{
		netptr = stackPOP();

		if ((netptr->flag & TFO) != TFO)
		{
			netptr->flag |= TFO;
			netptr->varsfc  = ++cnf.total.vars;
			netptr->varprop = ++cnf.total.vars;

			if (netptr->n_out != 0)
			{
				for (int i = 0; i < netptr->n_out; i++)
				{
					stackPUSH(netptr->out[i]);
				}
			}
		}
	}

	return;
}

//*************************************************************************************************************
//	@name		：	CreateConsProp
//	@function	：	create fault propagation (D-chain) constraints
//	@return		：	(void)
//*************************************************************************************************************
void CreateConsProp(
	CCaDiCaL* solver,
	FNODE* target
)
{
	// 故障サイトでACT=1を強制（伝搬変数を有効化）
	ccadical_add(solver, (int)target->netptr->varprop);
	ccadical_add(solver, 0);

	for (int i = 0; i < n_net; i++)
	{
		if ((nl[i].flag & TFO) != TFO) continue;
		if (!NormalScopeInDetectionCone(i)) continue;

		// 制約A: ¬ACT(X) ∨ ACT(Y1) ∨ ACT(Y2) ∨ ...
		// ACT(X)=1 なら少なくとも1つの出力にもACT=1が伝わる
		if (nl[i].n_out > 0 && !(nl[i].flag & TPO))
		{
			ccadical_add(solver, -(int)nl[i].varprop);
			for (int j = 0; j < nl[i].n_out; j++)
			{
				if (!NormalScopeInDetectionCone(nl[i].out[j]->n)) continue;
				ccadical_add(solver, (int)nl[i].out[j]->varprop);
			}
			ccadical_add(solver, 0);
		}

		// 制約B: ¬ACT(X) ∨ gc(X) ∨ fc(X)
		// ACT(X)=1 なら少なくとも一方が1
		ccadical_add(solver, -(int)nl[i].varprop);
		ccadical_add(solver, (int)nl[i].varsgc);
		ccadical_add(solver, (int)nl[i].varsfc);
		ccadical_add(solver, 0);

		// 制約C: ¬ACT(X) ∨ ¬gc(X) ∨ ¬fc(X)
		// ACT(X)=1 なら少なくとも一方が0（B+CでD値: gc≠fc を表現）
		ccadical_add(solver, -(int)nl[i].varprop);
		ccadical_add(solver, -(int)nl[i].varsgc);
		ccadical_add(solver, -(int)nl[i].varsfc);
		ccadical_add(solver, 0);
	}
}
