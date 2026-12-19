#pragma once
/* UNSAT core によるドントケア判定（-dc_method core、SAFのみ）。
 * Entailing Generalization (SAT 2024) の手順に従い、SATモデルの全PI割当てを仮定として
 * 「検出しない」ことを表すオラクルへ渡し、UNSAT coreに残ったPIだけをケアビットとする。
 * 検出を保証する割当てだけを残すので、結果のキューブの全完全化が故障を検出する。 */
#include <stdbool.h>
#include "ccadical.h"
#include "fault/fault_list.h"

/* 対象故障の「検出しない」オラクルを作る。WriteTPGModel の直後（同じ故障のあと）に呼ぶ。
 * 正常CNF・故障回路・比較回路の定義と「比較出力=0」の単位節だけを持ち、
 * 必須割当て(EA)・Dチェーン・ブロッキング節は入れない（検出を前提にした節は健全性を壊す）。
 * 失敗時はNULL。 */
CCaDiCaL* CoreOracleBuild(FNODE* target);

/* 列挙用ソルバが SAT を返した直後に呼ぶ。minimize が false なら、最初のUNSAT coreをそのまま使う
 * （1入力ずつ外す極小化をしない。solveは1回だけ）。malloc 済みの char[n_pi+1]
 * （PIごとに '0'/'1'/'X' + '\0'）を返す。呼び出し側が free する。
 * 正常CNFの範囲外のPIは常に 'X'。オラクルが検出を示さない（ソルバ間の不整合）ときはNULL。 */
char* CoreGeneralize(CCaDiCaL* enumerator, CCaDiCaL* oracle, bool minimize);
