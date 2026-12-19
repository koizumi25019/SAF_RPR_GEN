#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <gmp.h>
#include "fault/fault_list.h"

/** 単一故障の計算結果。density は呼び出し側で初期化・解放する。 */
typedef struct FaultResult
{
    const FNODE* target;
    int cube_cnt;
    bool complete;
    mpf_t density;
    mpz_srcptr seed_count, seed_space;
} FaultResult;

/** 代表故障と等価故障の結果を、代表故障を示す2列を含むCSVで出力する。 */
void WriteFaultResult(FILE* fp, const FaultResult* result);
