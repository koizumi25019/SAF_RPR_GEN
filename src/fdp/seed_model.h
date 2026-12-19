#pragma once
#include "fault/fault_list.h"
#include "ccadical.h"

typedef struct {
    int width;
    bool exclude_zero;
    double timeout_seconds;
    mpz_t population;
    mpz_t* input_masks;  /* PIごとの初期シードに対するGF(2)係数 */
} SeedModel;

bool SeedModelRead(SeedModel* model, const char* path);
void SeedModelFree(SeedModel* model);
bool EnumerateSeeds(const SeedModel* model, CCaDiCaL* solver, double fault_start,
                    FNODE* fault, FILE* csv, FILE* seeds, double* solve_time);
