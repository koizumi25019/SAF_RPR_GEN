#include "fdp/cnf/gate_clauses.h"

#define END_OF_CLAUSE 0

static void AddLiteral(ClauseSink* sink, int literal)
{
	if (sink->solver) ccadical_add(sink->solver, literal);
	else sink->buffer[sink->length++] = literal;
}

static void EndClause(ClauseSink* sink)
{
	AddLiteral(sink, END_OF_CLAUSE);
}

static int VariableOf(const NLIST* net, bool faulty_vars)
{
	return faulty_vars ? net->varsfc : net->varsgc;
}

/* AND/NAND/OR/NOR。出力を z、入力を x1..xn とすると、
 *   AND : (-x1 ∨ ... ∨ -xn ∨ z)   と各入力ごとに (xi ∨ -z)
 *   NAND: (-x1 ∨ ... ∨ -xn ∨ -z)  と各入力ごとに (xi ∨ z)
 *   OR  : (x1 ∨ ... ∨ xn ∨ -z)    と各入力ごとに (-xi ∨ z)
 *   NOR : (x1 ∨ ... ∨ xn ∨ z)     と各入力ごとに (-xi ∨ -z)
 * controlling_value : 制御値（AND/NAND=0, OR/NOR=1）
 * output_inverted   : 出力が反転しているか（NAND/NOR=true）
 * input_sign/output_sign : 長い節の中で入力・出力リテラルに掛ける符号。短い節は逆符号になる。 */
static void EmitControllingGate(ClauseSink* sink, const NLIST* gate, bool faulty_vars,
                                int controlling_value, bool output_inverted)
{
	const int input_sign  = (controlling_value == 0) ? -1 : 1;
	const int output_sign = ((controlling_value == 1) != output_inverted) ? -1 : 1;
	const int output = VariableOf(gate, faulty_vars);

	for (int i = 0; i < gate->n_in; i++)
		AddLiteral(sink, input_sign * VariableOf(gate->in[i], faulty_vars));
	AddLiteral(sink, output_sign * output);
	EndClause(sink);

	for (int i = 0; i < gate->n_in; i++) {
		AddLiteral(sink, -input_sign * VariableOf(gate->in[i], faulty_vars));
		AddLiteral(sink, -output_sign * output);
		EndClause(sink);
	}
}

/* EXOR/EXNOR（2入力 a, b、出力 z）。各節の符号を (a, b, z) の順に並べた表。
 * EXOR : (-a∨-b∨-z), (a∨b∨-z), (a∨-b∨z), (-a∨b∨z)
 * EXNOR: (a∨b∨z), (-a∨-b∨z), (-a∨b∨-z), (a∨-b∨-z) */
static const int PARITY_CLAUSE_SIGNS[2][4][3] = {
	{ {-1, -1, -1}, { 1,  1, -1}, { 1, -1,  1}, {-1,  1,  1} },
	{ { 1,  1,  1}, {-1, -1,  1}, {-1,  1, -1}, { 1, -1, -1} },
};

static void EmitParityGate(ClauseSink* sink, const NLIST* gate, bool faulty_vars, bool output_inverted)
{
	const int a = VariableOf(gate->in[0], faulty_vars);
	const int b = VariableOf(gate->in[1], faulty_vars);
	const int z = VariableOf(gate, faulty_vars);

	for (int c = 0; c < 4; c++) {
		const int* signs = PARITY_CLAUSE_SIGNS[output_inverted][c];
		AddLiteral(sink, signs[0] * a);
		AddLiteral(sink, signs[1] * b);
		AddLiteral(sink, signs[2] * z);
		EndClause(sink);
	}
}

/* BUF/FOUT: (-in ∨ z), (in ∨ -z)。INV: (in ∨ z), (-in ∨ -z)。 */
static void EmitBufferGate(ClauseSink* sink, const NLIST* gate, bool faulty_vars, bool output_inverted)
{
	const int in = VariableOf(gate->in[0], faulty_vars);
	const int z  = VariableOf(gate, faulty_vars);
	const int in_sign = output_inverted ? 1 : -1;  /* 最初の節での入力リテラルの符号 */

	AddLiteral(sink,  in_sign * in); AddLiteral(sink,  z); EndClause(sink);
	AddLiteral(sink, -in_sign * in); AddLiteral(sink, -z); EndClause(sink);
}

bool IsEncodableGate(int gate_type)
{
	switch (gate_type) {
	case AND: case NAND: case OR: case NOR:
	case EXOR: case EXNOR: case BUF: case FOUT: case INV:
		return true;
	default:
		return false;
	}
}

int GateClauseLength(const NLIST* gate)
{
	switch (gate->type) {
	case AND: case NAND: case OR: case NOR:
		return (gate->n_in + 2) + gate->n_in * 3;  /* 長い節 1個 + 各入力の2リテラル節 */
	case EXOR: case EXNOR:
		return 4 * 4;                              /* 3リテラル節が4個 */
	case BUF: case FOUT: case INV:
		return 2 * 3;                              /* 2リテラル節が2個 */
	default:
		return 0;
	}
}

void EmitGateClauses(ClauseSink* sink, const NLIST* gate, bool faulty_vars)
{
	switch (gate->type) {
	case AND:   EmitControllingGate(sink, gate, faulty_vars, 0, false); break;
	case NAND:  EmitControllingGate(sink, gate, faulty_vars, 0, true);  break;
	case OR:    EmitControllingGate(sink, gate, faulty_vars, 1, false); break;
	case NOR:   EmitControllingGate(sink, gate, faulty_vars, 1, true);  break;
	case EXOR:  EmitParityGate(sink, gate, faulty_vars, false); break;
	case EXNOR: EmitParityGate(sink, gate, faulty_vars, true);  break;
	case BUF:
	case FOUT:  EmitBufferGate(sink, gate, faulty_vars, false); break;
	case INV:   EmitBufferGate(sink, gate, faulty_vars, true);  break;
	default:    break;
	}
}
