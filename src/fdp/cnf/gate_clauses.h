#pragma once
/* ゲート1個のCNF節を出力する。正常回路(varsgc)と故障回路(varsfc)で共通に使う。
 * 節の並びはソルバの探索に影響するので、順序を変えないこと。 */
#include <stdbool.h>
#include "ccadical.h"
#include "netlist/netlist.h"

/* 節の出力先。solver があれば ccadical_add で直接追加し、なければ buffer へ書き込む。
 * 節は 0 で終わる（CaDiCaL の規約と同じ）。 */
typedef struct {
	CCaDiCaL* solver;
	int*      buffer;
	int       length;  /* buffer へ書き込んだ int の数 */
} ClauseSink;

/* ゲートに対応する節を出力できる種別か（AND/NAND/OR/NOR/EXOR/EXNOR/BUF/FOUT/INV）。 */
bool IsEncodableGate(int gate_type);

/* gate の節を buffer へ書き込むときに必要な int の数（各節の終端 0 を含む）。 */
int GateClauseLength(const NLIST* gate);

/* gate の節を sink へ出力する。faulty_vars が true なら故障回路の変数(varsfc)、
 * false なら正常回路の変数(varsgc)を使う。IsEncodableGate が true の種別だけ渡すこと。 */
void EmitGateClauses(ClauseSink* sink, const NLIST* gate, bool faulty_vars);
