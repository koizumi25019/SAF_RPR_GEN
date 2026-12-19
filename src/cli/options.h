#pragma once
//-------------------------------------------------------------------------------------------------------------
//	インクルード
//-------------------------------------------------------------------------------------------------------------
#include <stdio.h>
#include <stdbool.h>
#include <gmp.h>

#include "coverage/coverage.h"

//-------------------------------------------------------------------------------------------------------------
//	定義
//-------------------------------------------------------------------------------------------------------------
#define	OPT_OKAY				  true		  /**< 戻り値 = 正常 */
#define	OPT_ERROR				  false		  /**< 戻り値 = 異常 */

#define FILE_NOSET			      (char*)NULL /**< ファイル名の初期値 */

#define FM_SAF 0
#define FM_TDF 1  /**< LOC: PI shared between frames; DFF state captured from frame 1 */

/** ドントケア判定の方式（-dc_method） */
#define DC_XID  0  /**< 3値シミュレーションによる XID（既定） */
#define DC_CORE 1  /**< UNSAT core で絞ったあと1入力ずつ外して極小化（SAFのみ） */
#define DC_CORE_RAW 2  /**< UNSAT core をそのまま使う。極小化しない（SAFのみ） */

/** -abort_time に指定できる最小の上限（秒）。0は無制限 */
#define ABORT_TIME_MIN_SECONDS 1.0

#define		YES				1
#define		NO				0

//-------------------------------------------------------------------------------------------------------------
//	構造体
//-------------------------------------------------------------------------------------------------------------
/** 入力ファイル構造体 */
typedef struct Input_File
{
	char* net;				  /**< ネットリストファイル */
	char* fault;			  /**< 故障リストファイル */
    char* equiv;           /**< SAFの追加等価ペア（net/0,net/1） */
	int limit;                // テスト生成の上限 */
}
INPUT;

/** 出力ファイル構造体 */
typedef struct Output_File
{
	char* log;			      /**< ログファイル */
	char* fdp;                /**< fdp結果ファイル */
    char* cube;               /**< 故障別テストキューブの出力ディレクトリ（省略時は保存しない） */
}
OUTPUT;

/** ファイル構造体 */
typedef struct File
{
	INPUT				  input;			  /**< 入力ファイル */
	OUTPUT				  output;			  /**< 出力ファイル */
}
FILES;

/** オプション構造体 */
typedef struct Option
{
	FILES			      file;			      /**< ファイル */
    int jobs;       /**< -jobs 1..256、既定1 */
    int progress;   /**< -progress on|off、既定on */
    double abort_time; /**< -abort_time 秒。故障1個あたりの壁時計時間の上限。0は無制限（既定）、指定は1秒以上 */
    int fault_model; /**< -saf / -tdf、既定SAF */
    char* cube_fdp_max_text; /**< NULLならキューブ保存のFDP上限なし */
    mpf_t cube_fdp_max; /**< 指定時のみ初期化。FDPと同じ精度で比較する */
    bool cube_include_incomplete; /**< 未完了のキューブも保存する（既定false） */
    CoverageConfig coverage; /**< -calc_f* 指定時のみ有効（calc F） */
    int dc_method; /**< -dc_method xid|core|core_raw、既定xid */
    bool isop; /**< -isop: 保存したキューブのISOPを求める（-cube が必要。既定false） */
}
OPTION;


//-------------------------------------------------------------------------------------------------------------
//	グローバル変数
//-------------------------------------------------------------------------------------------------------------
OPTION					   opt;				  /**< オプション */


//-------------------------------------------------------------------------------------------------------------
//	プロトタイプ宣言
//-------------------------------------------------------------------------------------------------------------
/** オプションを設定する */
bool OPT(
	int					  argc,			      /**< コマンド引数の数 */
	char** argv			      /**< 引数 */
);

/** オプションを初期化する */
void OPTinit(
	void
);

/** ファイルを初期化する */
void OPTinitFile(
	void
);

/** オプションを設定する */
bool OPTset(
	int				      argc,				  /**< コマンド引数の数 */
	char** argv				  /**< コマンド引数 */
);

/** 設定ファイルを読み込む */
bool OPTread(
	char* filename			  /**< ファイル名 */
);

/** 必須ファイルをチェックする */
bool OPTcheckFile(
	void
);
