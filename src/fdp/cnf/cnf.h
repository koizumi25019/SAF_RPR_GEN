#pragma once

#include <stdio.h>

#include "netlist/netlist.h"
#include "fault/fault_list.h"
#include "fdp/cnf/tpg_model.h"

//-------------------------------------------------------------------------------------------------------------
//	構造体
//-------------------------------------------------------------------------------------------------------------
/** 問題サイズ */
typedef struct CNFproblemSize
{
	int					  vars;			      /**< 変数数 */
	int					  clauses;				  /**< 節数 */
}
CNFSIZE;

/** cnf */
typedef struct CNFproblem
{
	CNFSIZE				  constant;			  /**< 固定サイズ */
	CNFSIZE				  total;			  /**< 合計サイズ */
}
CNF;

//-------------------------------------------------------------------------------------------------------------
//	グローバル変数
//-------------------------------------------------------------------------------------------------------------
CNF							cnf;				/**< cnf */

//-------------------------------------------------------------------------------------------------------------
//	プロトタイプ宣言
//-------------------------------------------------------------------------------------------------------------
/** 正常回路の制約を作成する */
bool CreateConsGC(
	void
);

/** 正常回路用の変数を割り当てる（BUF/FOUT/INVは入力のリテラルを共有する） */
void AssigneVarsGC(
	void
);

/** 故障回路の制約を作成する */
bool CreateConsFC(
	CCaDiCaL* solver,
	FNODE* target			  /**< 対象故障 */
);

/** 伝搬先(TFO)を探索する */
void SearchTFO(
	FNODE* target			  /**< 対象故障 */
);

/** 故障伝搬 (Dチェーン) 制約を作成する */
void CreateConsProp(
	CCaDiCaL* solver,
	FNODE* target
);

/** 検出回路の制約を作成する */
void CreateConsDC(
	CCaDiCaL* solver,
	FNODE* target		  /**< 対象故障 */
);

/** 伝搬先外部出力を接続する制約を作成する */
void CreateConsDC_XOR(
	CCaDiCaL* solver
);

/** XOR出力を接続する制約を作成する */
void CreateConsDC_OR(
	CCaDiCaL* solver
);

/** 故障励起の制約を作成する */
void CreateConsDC_FE(
	CCaDiCaL* solver,
	FNODE* fnodeptr			  /**< 故障ノードへのポインタ */
);
