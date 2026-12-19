#include "io/fault_csv.h"
#include "fault/equivalence.h"

static void FinishRow(FILE* fp, const FaultResult* result)
{
    if (result->seed_count)
        gmp_fprintf(fp, ",%Zd,%Zd", result->seed_count, result->seed_space);
    fputc('\n', fp);
}

void WriteFaultResult(FILE* fp, const FaultResult* result)
{
    const FNODE* representative = result->target;
    const char* representative_type = FaultTypeName(representative->type);
    /* 同じ数値を全メンバーへ展開するため、GMPからの文字列変換は1回だけ行う。 */
    char density_str[64];
    gmp_snprintf(density_str, sizeof(density_str), "%.10Fe", result->density);

    fprintf(fp, "%s,%s,", representative->name, representative_type);
    if (result->seed_count) gmp_fprintf(fp, "%Zd", result->seed_count);
    else fprintf(fp, "%d", result->cube_cnt);
    fprintf(fp, ",%d,%s,%s,%s", result->complete ? 1 : 0, density_str,
            representative->name, representative_type);
    FinishRow(fp, result);

    for (const EquivalentFault* member = GetEquivalentFaults(representative);
         member; member = member->next) {
        if (member->net == representative->netptr && member->type == representative->type) continue;
        /* cube_cntとcompleteは実際に計算した代表行だけに記録する。
         * 未完了時は代表の下界を共有し、rep列からその完了状態を確認できる。 */
        fprintf(fp, "%s,%s,,,%s,%s,%s", member->net->name, FaultTypeName(member->type),
                density_str, representative->name, representative_type);
        FinishRow(fp, result);
    }
}
