/* Compile the good circuit once into compact topological instructions.
 * SAT supplies required PI values. Only gates inside the fault's normal-CNF scope
 * are simulated: the scope is closed under fan-in, XID never reads outside it,
 * and outside PIs become X in the cube. The scope-local gate/net lists are rebuilt
 * once per fault (when NormalScopeBuild runs), not once per cube.
 *
 * 正常回路を一度だけレベル順の命令列にコンパイルし、SATが返したPI値から論理シミュレーションで
 * 正常値(2値)を復元してXIDへ渡す。シミュレーションするのは正常CNFの範囲内のゲートだけ。
 */
#include "fdp/cnf/normal_scope.h"
#include "fdp/xid/XID.h"

/* コンパイル済みのゲート。入力ネット番号は gate_input_ids[input_offset ...] に並ぶ。 */
typedef struct {
    int type;
    int output_net;
    int input_offset;
    int input_count;
} CompiledGate;

static CompiledGate* compiled_gates;      /* レベル順 */
static int compiled_gate_count;
static int* gate_input_ids;               /* 全ゲートの入力ネット番号を連結した配列 */
static unsigned char* net_values;         /* ネット番号 -> 正常値(0/1) */

/* 現在の故障の範囲内だけを抜き出した一覧。故障が変わるたびに作り直す。 */
static int* scope_gate_indices;           /* compiled_gates の添字（レベル順） */
static int scope_gate_count;
static int* scope_net_ids;                /* 範囲内のネット（外部入力を含む） */
static int scope_net_count;
static unsigned long long scope_generation;  /* 一覧を作った時点の NormalScopeGeneration */

static void ExitWithPerror(const char* message)
{
    perror(message);
    exit(1);
}

/* レベルの低い順、同レベルではネット番号の小さい順。 */
static int CompareByLevel(const void* first, const void* second)
{
    const NLIST* a = *(NLIST* const*)first;
    const NLIST* b = *(NLIST* const*)second;
    if (a->level != b->level) return a->level < b->level ? -1 : 1;
    return a->n < b->n ? -1 : a->n > b->n;
}

static void CompileGoodCircuit(void)
{
    NLIST** gate_order = malloc((size_t)n_net * sizeof(*gate_order));
    compiled_gates = malloc((size_t)n_net * sizeof(*compiled_gates));
    net_values = calloc((size_t)n_net, 1);
    if (!gate_order || !compiled_gates || !net_values) ExitWithPerror("simulation allocation");

    size_t total_inputs = 0;
    for (int i = 0; i < n_net; i++) {
        if (nl[i].type == IN) continue;
        gate_order[compiled_gate_count++] = &nl[i];
        total_inputs += nl[i].n_in;
    }
    gate_input_ids = malloc((total_inputs ? total_inputs : 1) * sizeof(*gate_input_ids));
    if (!gate_input_ids) ExitWithPerror("simulation inputs");
    qsort(gate_order, compiled_gate_count, sizeof(*gate_order), CompareByLevel);

    int input_offset = 0;
    for (int i = 0; i < compiled_gate_count; i++) {
        const NLIST* gate = gate_order[i];
        compiled_gates[i] = (CompiledGate){ gate->type, gate->n, input_offset, gate->n_in };
        for (int j = 0; j < gate->n_in; j++) {
            if (gate->in[j]->level >= gate->level) {
                fprintf(stderr, "Invalid topological levels\n");
                exit(1);
            }
            gate_input_ids[input_offset++] = gate->in[j]->n;
        }
    }
    free(gate_order);
}

/* XIDの作業領域を、全ネットをXに初期化する。 */
static void ResetXidInfo(XID_VAR_INFO* var_info, int net_id)
{
    var_info[net_id].ed_tag = var_info[net_id].xid_tag = 0;
    var_info[net_id].normal_3value = var_info[net_id].fault_3value = XID_X;
}

/* 故障が変わったら範囲内のゲート・ネットの一覧を作り直し、作業領域を全体で一度だけ初期化する。
 * 以降のキューブでは範囲外のネットに誰も触れない（XIDの前方含意・故障シミュレーションも範囲内に限定）。 */
static void PrepareScope(XID_VAR_INFO* var_info)
{
    if (!scope_gate_indices) {
        scope_gate_indices = malloc((size_t)(compiled_gate_count ? compiled_gate_count : 1) * sizeof(*scope_gate_indices));
        scope_net_ids = malloc((size_t)n_net * sizeof(*scope_net_ids));
        if (!scope_gate_indices || !scope_net_ids) ExitWithPerror("simulation scope");
    }
    scope_gate_count = scope_net_count = 0;
    for (int i = 0; i < compiled_gate_count; i++) {
        if (NormalScopeRequiredNet(compiled_gates[i].output_net)) scope_gate_indices[scope_gate_count++] = i;
    }
    for (int net_id = 0; net_id < n_net; net_id++) {
        if (NormalScopeRequiredNet(net_id)) scope_net_ids[scope_net_count++] = net_id;
        ResetXidInfo(var_info, net_id);
        var_info[net_id].normal_2value = var_info[net_id].fault_2value = 0;
    }
    scope_generation = NormalScopeGeneration();
}

/* ゲート1個の出力値を、入力ネットの正常値から求める。 */
static int SimulateGate(const CompiledGate* gate)
{
    const int* input_ids = gate_input_ids + gate->input_offset;
    int value = 0;
    switch (gate->type) {
    case AND:
    case NAND:
        value = 1;
        for (int j = 0; j < gate->input_count; j++) value &= net_values[input_ids[j]];
        return gate->type == NAND ? !value : value;
    case OR:
    case NOR:
        for (int j = 0; j < gate->input_count; j++) value |= net_values[input_ids[j]];
        return gate->type == NOR ? !value : value;
    case BUF:
    case FOUT:
        return net_values[input_ids[0]];
    case INV:
        return !net_values[input_ids[0]];
    case EXOR:
    case EXNOR:
        value = net_values[input_ids[0]] ^ net_values[input_ids[1]];
        return gate->type == EXNOR ? !value : value;
    default:
        fprintf(stderr, "Unsupported simulated gate %d\n", gate->type);
        exit(1);
    }
}

/* SATの解から正常値を復元し、XIDの作業領域 var_info の正常値(2値)に設定する。 */
void NormalScopeModelValues(CCaDiCaL* solver, XID_VAR_INFO* var_info)
{
    if (!compiled_gates) CompileGoodCircuit();
    if (scope_generation != NormalScopeGeneration()) PrepareScope(var_info);

    /* 範囲内のPIはSATの値を使う。範囲外のPIはどのゲートからも参照されない。 */
    for (int i = 0; i < n_pi; i++) {
        if (NormalScopeRequiredNet(pi[i]->n)) net_values[pi[i]->n] = ccadical_val(solver, pi[i]->varsgc) > 0;
    }
    for (int k = 0; k < scope_gate_count; k++) {
        const CompiledGate* gate = &compiled_gates[scope_gate_indices[k]];
        net_values[gate->output_net] = SimulateGate(gate);
    }
    for (int k = 0; k < scope_net_count; k++) {
        int net_id = scope_net_ids[k];
        ResetXidInfo(var_info, net_id);
        var_info[net_id].normal_2value = var_info[net_id].fault_2value = net_values[net_id];
    }

    /* 検証用: SATモデルとシミュレーションの値が一致するか照合する。 */
    if (getenv("FDP_NORMAL_SCOPE_VALIDATE")) {
        for (int k = 0; k < scope_net_count; k++) {
            int net_id = scope_net_ids[k];
            int literal = nl[net_id].varsgc;   /* BUF/FOUT/INVは共有リテラル（INVは負）。真ならval()はliteralを返す */
            int sat_value = ccadical_val(solver, literal);
            if (sat_value && (sat_value == literal) != var_info[net_id].normal_2value) {
                fprintf(stderr, "SAT/simulation mismatch %s\n", nl[net_id].name);
                exit(1);
            }
        }
    }
}

void NormalScopeModelRelease(void)
{
    free(compiled_gates);
    free(gate_input_ids);
    free(net_values);
    free(scope_gate_indices);
    free(scope_net_ids);
    compiled_gates = NULL;
    gate_input_ids = NULL;
    net_values = NULL;
    compiled_gate_count = 0;
    scope_gate_indices = scope_net_ids = NULL;
    scope_gate_count = scope_net_count = 0;
    scope_generation = 0;
}
