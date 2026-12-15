#define _XOPEN_SOURCE 700
#include <libgen.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "io/file.h"

bool SamePath(const char* a, const char* b)
{
    if (!a || !b) return false;
    struct stat first, second;
    if (stat(a, &first) == 0 && stat(b, &second) == 0)
        return first.st_dev == second.st_dev && first.st_ino == second.st_ino;

    /* 未作成の出力はファイル名と親ディレクトリの実パスで比較する。 */
    const char* left = strrchr(a, '/');
    const char* right = strrchr(b, '/');
    if (strcmp(left ? left + 1 : a, right ? right + 1 : b) != 0) return false;
    if (strcmp(a, b) == 0) return true;

    char* copy_a = strdup(a);
    char* copy_b = strdup(b);
    char* parent_a = copy_a ? realpath(dirname(copy_a), NULL) : NULL;
    char* parent_b = copy_b ? realpath(dirname(copy_b), NULL) : NULL;
    bool same = parent_a && parent_b && strcmp(parent_a, parent_b) == 0;
    free(parent_a);
    free(parent_b);
    free(copy_a);
    free(copy_b);
    return same;
}

void fileOpen(
    FILE** fileptr,           /**< ファイルポインタ */
    const char* filename,     /**< ファイル名 */
    const char* mode          /**< モード */
)
{
    // 標準関数 fopen を使用し、戻り値をポインタの参照先に代入する
    *fileptr = fopen(filename, mode);

    // fopen は失敗すると NULL を返すので、それでエラー判定を行う
    if (*fileptr == NULL)
    {
        printf("\n  FILE ERROR: file open error. ");
        printf("%c%s%c cannot open.\n", '"', filename, '"');
        exit(EXIT_FAILURE);
    }

    return;
}
