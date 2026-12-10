#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cudd.h"
#include "isop/isop.h"

#define CUBE_FILE_SUFFIX "_cube.txt"
#define CSV_SUFFIX       "_isop"

/** 1故障の結果。 */
typedef struct {
    long cubes, cube_literals;     /**< 保存されていたキューブの本数・リテラル数 */
    long isop_cubes, isop_literals; /**< ISOPの積項数・リテラル数 */
} IsopCount;

static bool IsCubeFile(const char* name)
{
    size_t length = strlen(name), suffix = strlen(CUBE_FILE_SUFFIX);
    return length > suffix && strcmp(name + length - suffix, CUBE_FILE_SUFFIX) == 0;
}

static int CompareNames(const void* left, const void* right)
{
    return strcmp(*(char* const*)left, *(char* const*)right);
}

static void FreeNames(char** names, size_t count)
{
    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);
}

/* ディレクトリ内のキューブファイル名を、再現しやすいよう名前順で集める。 */
static bool ListCubeFiles(const char* directory, char*** names, size_t* count)
{
    DIR* dir = opendir(directory);
    if (!dir) return false;
    char** list = NULL;
    size_t size = 0, capacity = 0;
    bool success = true;
    for (struct dirent* entry; success && (entry = readdir(dir)); ) {
        if (!IsCubeFile(entry->d_name)) continue;
        if (size == capacity) {
            capacity = capacity ? 2 * capacity : 64;
            char** grown = realloc(list, capacity * sizeof(*list));
            if (!grown) { success = false; break; }
            list = grown;
        }
        list[size] = strdup(entry->d_name);
        if (!list[size]) { success = false; break; }
        size++;
    }
    closedir(dir);
    if (!success) {
        FreeNames(list, size);
        return false;
    }
    qsort(list, size, sizeof(*list), CompareNames);
    *names = list;
    *count = size;
    return true;
}

/* 文字列 "0/1/X" の1本を積項のBDDにする。 */
static DdNode* CubeBdd(DdManager* manager, const char* cube, int n_inputs, long* literals)
{
    DdNode* product = Cudd_ReadOne(manager);
    Cudd_Ref(product);
    for (int i = 0; i < n_inputs; i++) {
        if (cube[i] == 'X') continue;
        DdNode* variable = Cudd_bddIthVar(manager, i);
        DdNode* next = Cudd_bddAnd(manager, product, cube[i] == '1' ? variable : Cudd_Not(variable));
        if (!next) {
            Cudd_RecursiveDeref(manager, product);
            return NULL;
        }
        Cudd_Ref(next);
        Cudd_RecursiveDeref(manager, product);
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
    while (function && getline(&line, &capacity, fp) > 0) {
        line[strcspn(line, "\r\n")] = '\0';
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

/* キューブファイル1個を読み、結果を1行書く。1行目は「信号名<TAB>故障種別」、2行目は complete|incomplete。 */
static bool ProcessFile(const char* path, int n_inputs, FILE* csv, IsopCount* total)
{
    FILE* fp = fopen(path, "r");
    if (!fp) return false;
    char* header = NULL;
    size_t capacity = 0;
    bool success = getline(&header, &capacity, fp) > 0;
    char* type = success ? strchr(header, '\t') : NULL;
    char* status = NULL;
    size_t status_capacity = 0;
    success = type && getline(&status, &status_capacity, fp) > 0;
    if (success) {
        *type++ = '\0';
        type[strcspn(type, "\r\n")] = '\0';
        status[strcspn(status, "\r\n")] = '\0';
    }

    IsopCount count = {0};
    DdManager* manager = success ? Cudd_Init(n_inputs, 2 * n_inputs, CUDD_UNIQUE_SLOTS,
                                             CUDD_CACHE_SLOTS, 0) : NULL;
    DdNode* function = NULL;
    if (manager) {
        Cudd_zddVarsFromBddVars(manager, 2); /* BDD変数iに対し、ZDD変数2i=正リテラル、2i+1=負リテラル */
        Cudd_AutodynEnable(manager, CUDD_REORDER_SIFT); /* 本番のBDD計算と同じく、構築中に並べ替える */
        function = ReadFunction(manager, fp, n_inputs, &count);
    }
    if (function) {
        Cudd_AutodynDisable(manager); /* ISOP計算中にBDDの変数順が動かないようにする */
        success = CountIsop(manager, function, n_inputs, &count);
        Cudd_RecursiveDeref(manager, function);
    } else {
        success = false;
    }
    if (success) {
        fprintf(csv, "%s,%s,%ld,%d,%ld,%ld,%ld\n", header, type, count.cubes,
                strcmp(status, "complete") == 0, count.isop_cubes, count.cube_literals,
                count.isop_literals);
        total->cubes += count.cubes;
        total->isop_cubes += count.isop_cubes;
    }
    if (manager) Cudd_Quit(manager);
    free(status);
    free(header);
    fclose(fp);
    return success;
}

/* "dir/c17a.csv" -> "dir/c17a_isop.csv"（拡張子が無ければ末尾に "_isop.csv"） */
static char* OutputPath(const char* fdp_path)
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
    char** names = NULL;
    size_t count = 0;
    char* output = OutputPath(fdp_path);
    FILE* csv = output ? fopen(output, "w") : NULL;
    bool success = csv && ListCubeFiles(cube_directory, &names, &count);
    if (!success) fprintf(stderr, "ISOP ERROR: cannot read %s or write the result CSV\n", cube_directory);

    if (success) fputs("net_name,f_type,cube_cnt,complete,isop_cnt,cube_lit,isop_lit\n", csv);
    IsopCount total = {0};
    for (size_t i = 0; success && i < count; i++) {
        size_t size = strlen(cube_directory) + strlen(names[i]) + 2;
        char* path = malloc(size);
        success = path != NULL;
        if (success) snprintf(path, size, "%s/%s", cube_directory, names[i]);
        success = success && ProcessFile(path, n_inputs, csv, &total);
        if (!success) fprintf(stderr, "ISOP ERROR: failed on %s\n", names[i]);
        free(path);
    }
    if (csv && fclose(csv) != 0) success = false;
    if (success) {
        printf("ISOP >> %zu faults, cubes %ld -> %ld, written to %s\n", count, total.cubes,
               total.isop_cubes, output);
    }
    FreeNames(names, count);
    free(output);
    return success;
}
