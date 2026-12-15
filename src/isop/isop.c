#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cudd.h"
#include "isop/isop.h"

#define CUBE_FILE_SUFFIX "_cube.txt"
#define CSV_SUFFIX       "_isop"
#define CSV_HEADER       "net_name,f_type,cube_cnt,complete,isop_cnt,cube_lit,isop_lit\n"

/** 1故障の結果。 */
typedef struct {
    long cubes, cube_literals;      /**< 保存されていたキューブの本数・リテラル数 */
    long isop_cubes, isop_literals; /**< ISOPの積項数・リテラル数 */
} IsopCount;

static int IsCubeFile(const struct dirent* entry)
{
    size_t length = strlen(entry->d_name), suffix = strlen(CUBE_FILE_SUFFIX);
    return length > suffix && strcmp(entry->d_name + length - suffix, CUBE_FILE_SUFFIX) == 0;
}

/* 1行読み、末尾の改行を取り除く。 */
static bool ReadLine(FILE* fp, char** line, size_t* capacity)
{
    if (getline(line, capacity, fp) <= 0) return false;
    (*line)[strcspn(*line, "\r\n")] = '\0';
    return true;
}

/* 文字列 "0/1/X" の1本を積項のBDDにする。 */
static DdNode* CubeBdd(DdManager* manager, const char* cube, int n_inputs, long* literals)
{
    DdNode* product = Cudd_ReadOne(manager);
    Cudd_Ref(product);
    for (int i = 0; i < n_inputs; i++) {
        if (cube[i] == 'X') continue;
        if (cube[i] != '0' && cube[i] != '1') {
            Cudd_RecursiveDeref(manager, product);
            return NULL;
        }
        DdNode* variable = Cudd_bddIthVar(manager, i);
        DdNode* next = Cudd_bddAnd(manager, product, cube[i] == '1' ? variable : Cudd_Not(variable));
        if (next) Cudd_Ref(next);
        Cudd_RecursiveDeref(manager, product);
        if (!next) return NULL;
        product = next;
        (*literals)++;
    }
    return product;
}

/* 残りの行（キューブ）をすべてORして検出関数にする。形式が不正ならNULL。 */
static DdNode* ReadFunction(DdManager* manager, FILE* fp, int n_inputs, IsopCount* count)
{
    DdNode* function = Cudd_ReadLogicZero(manager);
    Cudd_Ref(function);
    char* line = NULL;
    size_t capacity = 0;
    while (function && ReadLine(fp, &line, &capacity)) {
        DdNode* cube = (int)strlen(line) == n_inputs
                           ? CubeBdd(manager, line, n_inputs, &count->cube_literals) : NULL;
        DdNode* merged = cube ? Cudd_bddOr(manager, function, cube) : NULL;
        if (merged) Cudd_Ref(merged); /* 元の節点を解放する前に参照を取る */
        if (cube) Cudd_RecursiveDeref(manager, cube);
        Cudd_RecursiveDeref(manager, function);
        function = merged;
        count->cubes++;
    }
    free(line);
    if (function && (ferror(fp) || !feof(fp))) {
        Cudd_RecursiveDeref(manager, function);
        return NULL;
    }
    return function;
}

/* ISOPの積項数・リテラル数を数える。ZDDの1パスが1つの積項で、1枝がリテラルに対応する。 */
static bool CountIsop(DdManager* manager, DdNode* function, int n_inputs, IsopCount* count)
{
    /* Cudd_zddIsop はZDDの変数順がBDDと同じであることを前提にする。 */
    int* order = malloc(2 * (size_t)n_inputs * sizeof(*order));
    if (!order) return false;
    for (int i = 0; i < n_inputs; i++) {
        int level = Cudd_ReadPerm(manager, i);
        order[2 * level] = 2 * i;
        order[2 * level + 1] = 2 * i + 1;
    }
    bool shuffled = Cudd_zddShuffleHeap(manager, order);
    free(order);
    if (!shuffled) return false;

    DdNode* zdd = NULL;
    DdNode* cover = Cudd_zddIsop(manager, function, function, &zdd);
    if (!cover) return false;
    Cudd_Ref(cover);
    Cudd_Ref(zdd);
    bool same_function = cover == function; /* 下限=上限=f のISOPは f そのもの。食い違えば失敗扱い */
    DdGen* gen;
    int* path;
    Cudd_zddForeachPath(manager, zdd, gen, path) {
        count->isop_cubes++;
        for (int k = 0; k < 2 * n_inputs; k++) count->isop_literals += path[k] == 1;
    }
    Cudd_RecursiveDeref(manager, cover);
    Cudd_RecursiveDerefZdd(manager, zdd);
    return same_function;
}

/* 残りの行（キューブ）からISOPを求める。FDP計算とは別の、この故障専用のマネージャを使う。 */
static bool CountFile(FILE* fp, int n_inputs, IsopCount* count)
{
    DdManager* manager = Cudd_Init(n_inputs, 2 * n_inputs, CUDD_UNIQUE_SLOTS, CUDD_CACHE_SLOTS, 0);
    if (!manager) return false;
    Cudd_zddVarsFromBddVars(manager, 2); /* BDD変数iに対し、ZDD変数2i=正リテラル、2i+1=負リテラル */
    Cudd_AutodynEnable(manager, CUDD_REORDER_SIFT); /* 本番のBDD計算と同じく、構築中に並べ替える */
    DdNode* function = ReadFunction(manager, fp, n_inputs, count);
    Cudd_AutodynDisable(manager); /* ISOP計算中にBDDの変数順が動かないようにする */
    bool success = function && CountIsop(manager, function, n_inputs, count);
    if (function) Cudd_RecursiveDeref(manager, function);
    Cudd_Quit(manager);
    return success;
}

/* キューブファイル1個を読み、結果をCSVへ1行書く。
 * 1行目は「信号名<TAB>故障種別」、2行目は complete|incomplete、3行目以降がキューブ。 */
static bool ProcessFile(const char* path, int n_inputs, FILE* csv, IsopCount* total)
{
    FILE* fp = fopen(path, "r");
    if (!fp) return false;
    char* fault = NULL;
    char* status = NULL;
    size_t fault_capacity = 0, status_capacity = 0;
    IsopCount count = {0};
    bool success = ReadLine(fp, &fault, &fault_capacity) && strchr(fault, '\t') &&
                   ReadLine(fp, &status, &status_capacity) && CountFile(fp, n_inputs, &count);
    if (success) {
        *strchr(fault, '\t') = ','; /* "信号名,故障種別" としてそのまま書く */
        success = fprintf(csv, "%s,%ld,%d,%ld,%ld,%ld\n", fault, count.cubes,
                          strcmp(status, "complete") == 0, count.isop_cubes,
                          count.cube_literals, count.isop_literals) >= 0;
    }
    if (success) {
        total->cubes += count.cubes;
        total->isop_cubes += count.isop_cubes;
    }
    free(status);
    free(fault);
    fclose(fp);
    return success;
}

/* "dir/c17a.csv" -> "dir/c17a_isop.csv"（拡張子が無ければ末尾に "_isop.csv"） */
char* OutputPath(const char* fdp_path)
{
    const char* slash = strrchr(fdp_path, '/');
    const char* dot = strrchr(fdp_path, '.');
    if (dot && slash && dot < slash) dot = NULL;
    size_t stem = dot ? (size_t)(dot - fdp_path) : strlen(fdp_path);
    const char* extension = dot ? dot : ".csv";
    size_t size = stem + strlen(CSV_SUFFIX) + strlen(extension) + 1;
    char* path = malloc(size);
    if (path) snprintf(path, size, "%.*s%s%s", (int)stem, fdp_path, CSV_SUFFIX, extension);
    return path;
}

bool RunIsop(const char* cube_directory, const char* fdp_path, int n_inputs)
{
    /* 再現しやすいよう、ファイル名順に処理する。 */
    struct dirent** entries = NULL;
    int count = scandir(cube_directory, &entries, IsCubeFile, alphasort);
    if (count < 0) {
        fprintf(stderr, "ISOP ERROR: cannot read the cube directory %s\n", cube_directory);
        return false;
    }
    char* output = OutputPath(fdp_path);
    FILE* csv = output ? fopen(output, "w") : NULL;
    bool success = csv && fputs(CSV_HEADER, csv) >= 0;
    if (!success) fprintf(stderr, "ISOP ERROR: cannot write %s\n", output ? output : "the result CSV");

    IsopCount total = {0};
    for (int i = 0; success && i < count; i++) {
        size_t size = strlen(cube_directory) + strlen(entries[i]->d_name) + 2;
        char* path = malloc(size);
        if (path) snprintf(path, size, "%s/%s", cube_directory, entries[i]->d_name);
        success = path && ProcessFile(path, n_inputs, csv, &total);
        if (!success) fprintf(stderr, "ISOP ERROR: failed on %s\n", entries[i]->d_name);
        free(path);
    }
    if (csv && fclose(csv) != 0) success = false;
    if (success) {
        printf("ISOP >> %d faults, cubes %ld -> %ld, written to %s\n", count, total.cubes,
               total.isop_cubes, output);
    }
    for (int i = 0; i < count; i++) free(entries[i]);
    free(entries);
    free(output);
    return success;
}
