#pragma once
/*
 * -isop: 保存済みのテストキューブ集合を、ISOP（素項だけで冗長でない積和形）に書き直したときの
 * 積項数・リテラル数を求める。Minato-Morreale法（CUDDのCudd_zddIsop）を使う。
 *
 * -test_cube で保存したディレクトリを、FDP計算がすべて終わった後に1ファイルずつ読む。
 * FDP計算の内部状態には依存せず、BDDマネージャも故障ごとに専用のものを使う。
 * 結果は -fdp と同じフォルダの <-fdpの名前>_isop.csv に書く。
 */
#include <stdbool.h>

/** 呼び出し側で解放する。 */
char* OutputPath(const char* fdp_path);

/** cube_directory の *_cube.txt からISOPを求め、CSVと標準出力へ書く。n_inputs は回路のPI数。 */
bool RunIsop(const char* cube_directory, const char* fdp_path, int n_inputs);
