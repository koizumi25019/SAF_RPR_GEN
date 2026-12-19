#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include <cudd.h>
#include <gmp.h>
#include "ccadical.h"
#include "fdp/cnf/tpg_model.h"
#include "fdp/analysis.h"
#include "fdp/seed_model.h"
#include "fdp/context.h"
#include "fault/fault_list.h"
#include "fault/equivalence.h"
#include "fault/target_fault.h"
#include "fdp/cube_set.h"
#include "fdp/cnf/cnf.h"
#include "cli/options.h"
#include "fdp/bdd/probability.h"
#include "io/fault_csv.h"
#include "io/cube_text.h"
#include "io/file.h"
#include "fdp/xid/XID.h"
#include "fdp/cnf/normal_scope.h"
#include "fdp/worker_pool.h"

/* ccadical_solve() の戻り値（CaDiCaL 規約）: 10=SAT, 20=UNSAT, 0=UNKNOWN */
enum { SAT_RESULT_SAT = 10, SAT_RESULT_UNSAT = 20 };
/* FDP（検出確率）を保持する mpf_t の精度ビット数 */
#define FDP_DENSITY_PRECISION_BITS 8192
/* 壁時計時間（秒）。-abort_time の経過判定に使う。 */
static double MonotonicSeconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}

/* clock() で測った開始時刻からのCPU経過秒 */
static double CpuSecondsSince(clock_t start)
{
    return (double)(clock() - start) / CLOCKS_PER_SEC;
}

/* -limit 未指定（無制限）時のキューブ配列の初期容量 */
#define CUBESET_DEFAULT_CAPACITY 30

/* 各プロセス専用。BDDマネージャはfork後に初期化し、担当故障間で再利用する。
 * ソルバとキューブ集合は故障ごとに作成する。XIDのstatic領域もプロセスごとに独立。
 */
typedef struct {
    DdManager* bdd_manager;
    const SeedModel* seed_model;
} FaultAnalysisContext;

static void AddBlockingClauseFromCube(CCaDiCaL* solver, const char* cube)
{
    for (int index = 0; index < n_pi; index++) {
        int literal = 0;
        if (cube[index] == '0') literal = (int)pi[index]->varsgc;
        else if (cube[index] == '1') literal = -(int)pi[index]->varsgc;
        if (literal != 0) ccadical_add(solver, literal);
    }
    ccadical_add(solver, 0);
}

/* 列挙が終わった故障のFDPをBDDで求め、CSV・キューブを出力する。
   キューブ集合は読むだけで、解放は呼び出し側が行う。 */
static bool EmitFaultResult(FaultAnalysisContext* context, FNODE* target,
                            const CubeSet* cubes, bool limit_hit,
                            FILE* result_fp, FILE* cube_fp, FaultStats* stats)
{
    FaultResult result = { .target = target, .cube_cnt = cubes->n, .complete = !limit_hit };
    mpf_init2(result.density, FDP_DENSITY_PRECISION_BITS);
    clock_t start = clock();
    if (!RunBDD(context->bdd_manager, n_pi, cubes, result.density)) {
        mpf_clear(result.density);
        return false;
    }
    WriteFaultResult(result_fp, &result);
    bool ok = WriteFaultCubes(cube_fp, &result, cubes);
    mpf_clear(result.density);
    stats->bdd += CpuSecondsSince(start);
    return ok;
}

/* 直列・並列で共通の1故障処理。SAT→XID→禁止節を繰り返し、BDD・CSVへ進む。
 * baselineのWriteTPGModel、InlineXID、RunBDD、WriteFaultResultをそのまま使う。
 */
static bool AnalyzeOneFault(FNODE* target, FILE* result_fp, FILE* cube_fp,
                            FaultStats* stats, void* opaque)
{
    FaultAnalysisContext* context = opaque;
    if (!context->seed_model && !context->bdd_manager) {
        context->bdd_manager = Cudd_Init(0, 0, CUDD_UNIQUE_SLOTS, CUDD_CACHE_SLOTS, 0);
        if (!context->bdd_manager) return false;
        Cudd_AutodynEnable(context->bdd_manager, CUDD_REORDER_SIFT);
    }
    /* -abort_time の計測は、この故障のソルバ作成時点から始める。 */
    const double fault_start = MonotonicSeconds();
    CCaDiCaL* solver = ccadical_init();
    if (!solver) return false;
    ccadical_set_option(solver, "factor", 0);
    /* lucky phaseは前処理前(luckyearly)だけ試す。前処理後の再試行はほぼ同じ式で空振りするため省く。 */
    ccadical_set_option(solver, "luckylate", 0);
    if (!WriteTPGModel(solver, target)) {
        ccadical_release(solver);
        return false;
    }

    if (context->seed_model) {
        bool ok = EnumerateSeeds(context->seed_model, solver, fault_start, target,
                                 result_fp, cube_fp, &stats->cadical);
        ccadical_release(solver);
        return ok;
    }

    CubeSet cubes;
    cubeset_init(&cubes, opt.file.input.limit > 0 ? opt.file.input.limit : CUBESET_DEFAULT_CAPACITY);

    bool succeeded = true;
    bool unlimited = opt.file.input.limit <= 0;
    for (;;) {
        clock_t start = clock();
        int status = ccadical_solve(solver);
        stats->cadical += CpuSecondsSince(start);

        /* UNKNOWNではモデル参照・禁止節追加・結果出力を行わない。 */
        if (status != SAT_RESULT_SAT && status != SAT_RESULT_UNSAT) {
            fprintf(stderr, "ERROR: SAT solver returned UNKNOWN (status=%d) for %s %s; "
                    "no cube blocked or result written for this fault.\n",
                    status, target->name, FaultTypeName(target->type));
            succeeded = false;
            break;
        }
        /* -abort_time 超過。1回のsolve中は中断せず、solve後に判定する。
           キューブが1つもない故障は、1つ得るまで続ける（UNSATなら下で通常どおり完了）。 */
        bool time_up = opt.abort_time > 0.0 && cubes.n > 0 &&
                       MonotonicSeconds() - fault_start > opt.abort_time;
        if (status == SAT_RESULT_UNSAT || (!unlimited && cubes.n >= opt.file.input.limit) || time_up) {
            bool limit_hit = status != SAT_RESULT_UNSAT &&
                             ((!unlimited && cubes.n >= opt.file.input.limit) || time_up);

            succeeded = EmitFaultResult(context, target, &cubes, limit_hit, result_fp, cube_fp, stats);
            break;
        }
        start = clock();
        char* pattern = InlineXID(solver, target->netptr, target->exc_netptr);
        stats->xid += CpuSecondsSince(start);
        /* SATモデルで検出できない（SATとXIDの不整合）ときは結果を出さずに異常終了する。 */
        if (!pattern) {
            fprintf(stderr, "ERROR: don't-care identification found no detecting output for %s %s; "
                    "no cube blocked or result written for this fault.\n",
                    target->name, FaultTypeName(target->type));
            succeeded = false;
            break;
        }
        AddBlockingClauseFromCube(solver, pattern);
        cubeset_push(&cubes, pattern);
    }
    cubeset_free(&cubes);
    ccadical_release(solver);
    return succeeded && !ferror(result_fp);
}

static void FinishFaultAnalysis(void* opaque)
{
    FaultAnalysisContext* context = opaque;
    if (context->bdd_manager) Cudd_Quit(context->bdd_manager);
    context->bdd_manager = NULL;
    NormalScopeRelease();
}

/* 直列でも1故障ずつテキスト化→保存し、全故障分をメモリに溜めない。 */
static bool AnalyzeSerialFault(FNODE* fault, int number, FILE* csv, CubeOutput* output,
                              FaultStats* stats, FaultAnalysisContext* context)
{
    char* text = NULL;
    size_t size = 0;
    FILE* stream = output ? open_memstream(&text, &size) : NULL;
    if (output && !stream) return false;
    bool success = AnalyzeOneFault(fault, csv, stream, stats, context);
    if (stream && fclose(stream) != 0) success = false;
    if (success && output) success = WriteCubeFile(output, fault, text, size);
    free(text);
    if (success && opt.progress == YES) {
        printf("\rProgress >> %d/%d", number, readdata.fault.numinit);
        fflush(stdout);
    }
    return success;
}

/* 既存InitTargetOrderの整列結果を使う。計算関数と出力順は直列・並列で共通。 */
static bool AnalyzeIndependentFaults(FaultAnalysisContext* context, FILE* result_fp,
                                     CubeOutput* cube_output, FaultStats* stats)
{
    int count;
    FNODE** faults = CopyTargetOrder(&count);
    if (!faults) return false;
    bool succeeded = true;
    if (opt.jobs > 1) {
        succeeded = FaultPoolRun(faults, count, opt.jobs, AnalyzeOneFault,
                                 FinishFaultAnalysis, context, result_fp, cube_output, stats);
    } else {
        for (int index = 0; index < count && succeeded; index++) {
            succeeded = AnalyzeSerialFault(faults[index], index + 1, result_fp, cube_output, stats, context);
        }
    }
    free(faults);
    return succeeded;
}

bool AnalyzeFaultDensity(double* out_time_cadical, double* out_time_bdd,
                         double* out_time_xid, double* out_time_read)
{
    FILE* result_fp = NULL;
    CubeOutput cube_output = {0};
    CubeOutput* cubes = opt.file.output.cube ? &cube_output : NULL;
    SeedModel model = {0};
    FaultAnalysisContext context = {0};
    FaultStats stats = {0};
    bool succeeded = InitGlobalVars() == INIT_OKAY;
    double time_read = 0.0;
    if (succeeded) {
        printf("Reading fault data...\n");
        clock_t start = clock();
        succeeded = ReadFault() == READ_OKAY;
        time_read = CpuSecondsSince(start);
        printf("ReadFault: %.3f sec\n", time_read);
    }
    if (succeeded) succeeded = CreateConsGC();
    if (succeeded) succeeded = InitTargetOrder();
    if (succeeded && opt.file.input.seed_model) {
        succeeded = SeedModelRead(&model, opt.file.input.seed_model);
        if (succeeded) context.seed_model = &model;
    }
    if (succeeded && cubes) succeeded = InitCubeOutput(cubes, opt.file.output.cube);
    if (succeeded) {
        fileOpen(&result_fp, opt.file.output.fdp, "w");
        fprintf(result_fp, "net_name,f_type,cube_cnt,complete,fdp,rep_net_name,rep_f_type%s\n",
                context.seed_model ? ",seed_count,seed_space" : "");
        if (opt.file.output.seed_csv) {
            cubes = &cube_output;
            fileOpen(&cubes->seed_csv, opt.file.output.seed_csv, "w");
            fprintf(cubes->seed_csv, "net_name,f_type,seed\n");
        }
    }

    /* 準備後にforkし、各故障を独立して処理する。 */
    if (succeeded) {
        succeeded = AnalyzeIndependentFaults(&context, result_fp, cubes, &stats);
    }
    if (opt.jobs == 1) FinishFaultAnalysis(&context);
    FreeTargetOrder();
    FreeFaultEquivalence();
    if (context.seed_model) SeedModelFree(&model);
    if (cube_output.seed_csv && fclose(cube_output.seed_csv) != 0) succeeded = false;
    if (result_fp && fclose(result_fp) != 0) succeeded = false;
    FreeCubeOutput(&cube_output);
    if (!succeeded) return AFD_ERROR;

    *out_time_cadical = stats.cadical;
    *out_time_bdd = stats.bdd;
    *out_time_xid = stats.xid;
    *out_time_read = time_read;
    return AFD_OKAY;
}
