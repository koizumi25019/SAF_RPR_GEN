//-------------------------------------------------------------------------------------------------------------
//	インクルード
//-------------------------------------------------------------------------------------------------------------
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <math.h>
#include <ctype.h>
#include <limits.h>

#include "cli/options.h"
#include "fault/fault_list.h"
#include "common/memory.h"
#include "io/file.h"
#include "isop/isop.h"

static bool IsPathOption(const char* name)
{
    return strcmp(name, "-seed_model") == 0 || strcmp(name, "-seed_cube") == 0 ||
           strcmp(name, "-net") == 0 || strcmp(name, "-fault") == 0 || strcmp(name, "-equiv") == 0 ||
           strcmp(name, "-log") == 0 || strcmp(name, "-fdp") == 0 ||
           strcmp(name, "-test_cube") == 0 || strcmp(name, "-set") == 0;
}

/* 値を参照する前に確認する。負のlimitは無制限の指定として受け付ける。 */
static bool CheckOptionValue(const char* name, const char* value)
{
    if (value) {
        while (isspace((unsigned char)*value)) value++;
        if (*value && *value != '#' && (!IsPathOption(name) || *value != '-')) return true;
    }
    fprintf(stderr, "COMMAND ERROR: %s requires a value\n", name);
    return false;
}

static bool SetPatternLimit(const char* value)
{
    char* end = NULL;
    errno = 0;
    long limit = value ? strtol(value, &end, 10) : 0;
    if (!value || !*value || end == value || *end || errno || limit < INT_MIN || limit > INT_MAX) {
        fprintf(stderr, "COMMAND ERROR: -limit requires an integer\n");
        return false;
    }
    opt.file.input.limit = (int)limit;
    return true;
}

/* "on"/"1" なら true、"off"/"0" なら false を result に入れる。それ以外は false を返す。 */
static bool ParseOnOff(const char* value, bool* result)
{
    if (value && (strcmp(value, "on") == 0 || strcmp(value, "1") == 0)) {
        *result = true;
        return true;
    }
    if (value && (strcmp(value, "off") == 0 || strcmp(value, "0") == 0)) {
        *result = false;
        return true;
    }
    return false;
}

static bool SetCubeIncludeIncomplete(const char* value)
{
    if (ParseOnOff(value, &opt.cube_include_incomplete)) return true;
    fprintf(stderr, "COMMAND ERROR: -cube_include_incomplete requires on|off\n");
    return false;
}

static bool SetCubeFDPMax(const char* value)
{
    char* end = NULL;
    /* strtodは構文の確認だけに使う。比較値はGMPで読み、小さい値も保持する。 */
    double parsed = value ? strtod(value, &end) : 0;
    if (!value || !*value || end == value || *end || !isfinite(parsed)) {
        fprintf(stderr, "COMMAND ERROR: -cube_fdp_max requires a number in [0, 1]\n");
        return false;
    }
    mpf_t maximum;
    mpf_init2(maximum, 8192);
    const char* number = value[0] == '+' ? value + 1 : value;
    bool valid = mpf_set_str(maximum, number, 10) == 0 &&
                 mpf_sgn(maximum) >= 0 && mpf_cmp_ui(maximum, 1) <= 0;
    if (valid) {
        if (!opt.cube_fdp_max_text) mpf_init2(opt.cube_fdp_max, 8192);
        mpf_set(opt.cube_fdp_max, maximum);
        free(opt.cube_fdp_max_text);
        opt.cube_fdp_max_text = strdup(value);
    } else {
        fprintf(stderr, "COMMAND ERROR: -cube_fdp_max requires a number in [0, 1]\n");
    }
    mpf_clear(maximum);
    return valid;
}

/* .setとコマンドラインで同じ設定処理を使う。 */
static bool IsRuntimeOption(const char* name)
{
    return strcmp(name, "-jobs") == 0 || strcmp(name, "-progress") == 0 ||
           strcmp(name, "-abort_time") == 0 || strcmp(name, "-solver_timeout") == 0;
}

static bool SetRuntimeOption(const char* name, const char* value)
{
    if (strcmp(name, "-jobs") == 0) {
        char* end = NULL;
        errno = 0;
        long jobs = value ? strtol(value, &end, 10) : 0;
        if (value && *value && end != value && !*end && !errno && jobs >= 1 && jobs <= 256) {
            opt.jobs = (int)jobs;
            return true;
        }
        fprintf(stderr, "COMMAND ERROR: -jobs requires an integer 1..256\n");
        return false;
    }
    if (strcmp(name, "-abort_time") == 0) {
        char* end = NULL;
        errno = 0;
        double seconds = value ? strtod(value, &end) : -1.0;
        /* 0は無制限。有効な上限は1秒以上。1秒未満・負値・非数・無限大・数値以外の文字付きは拒否する。 */
        if (value && *value && end != value && !*end && !errno && isfinite(seconds) &&
            (seconds == 0.0 || seconds >= ABORT_TIME_MIN_SECONDS)) {
            opt.abort_time = seconds;
            return true;
        }
        fprintf(stderr, "COMMAND ERROR: -abort_time requires 0 (unlimited) or seconds >= 1\n");
        return false;
    }
    if (strcmp(name, "-solver_timeout") == 0) {
        char* end = NULL;
        errno = 0;
        double seconds = value ? strtod(value, &end) : -1.0;
        /* 0は無制限。0より大きい有限値はCPU秒（小数可）。 */
        if (value && *value && end != value && !*end && !errno && isfinite(seconds) && seconds >= 0.0) {
            opt.solver_timeout = seconds;
            return true;
        }
        fprintf(stderr, "COMMAND ERROR: -solver_timeout requires 0 (unlimited) or CPU seconds > 0\n");
        return false;
    }
    bool progress_enabled;
    if (ParseOnOff(value, &progress_enabled)) {
        opt.progress = progress_enabled ? YES : NO;
        return true;
    }
    fprintf(stderr, "COMMAND ERROR: %s requires on|off\n", name);
    return false;
}

/* 値を1つ取るオプションか。フラグ（-isop, -saf, -tdf）だけが値を取らない。 */
static bool OptionTakesValue(const char* name)
{
    return IsPathOption(name) || strcmp(name, "-limit") == 0 ||
           strcmp(name, "-cube_include_incomplete") == 0 || strcmp(name, "-cube_fdp_max") == 0 ||
           IsRuntimeOption(name) || IsCoverageOption(name);
}

/* 文字列の設定欄を value の複製で置き換える。 */
static void ReplaceString(char** slot, const char* value)
{
    free(*slot);
    *slot = strdup(value);
}

/* オプション1個を適用する。コマンドライン(argv)と設定ファイル(.set)の両方で共通。
 * value は OptionTakesValue(name) のオプションだけ有効（値がなければ NULL）。
 * from_set_file: .set の中の指定。-set（入れ子）はコマンドラインだけで使える。 */
static bool ApplyOption(const char* name, const char* value, bool from_set_file)
{
    if ((IsPathOption(name) || strcmp(name, "-limit") == 0) && !CheckOptionValue(name, value)) {
        return OPT_ERROR;
    }

    if (strcmp(name, "-cube_include_incomplete") == 0) return SetCubeIncludeIncomplete(value);
    if (strcmp(name, "-cube_fdp_max") == 0)            return SetCubeFDPMax(value);
    if (IsRuntimeOption(name))                         return SetRuntimeOption(name, value);
    if (IsCoverageOption(name))                        return SetCoverageOption(&opt.coverage, name, value);
    if (strcmp(name, "-limit") == 0)                   return SetPatternLimit(value);

    if (strcmp(name, "-isop") == 0)  { opt.isop = true; return OPT_OKAY; }
    if (strcmp(name, "-saf") == 0)   { opt.fault_model = FM_SAF; return OPT_OKAY; }
    if (strcmp(name, "-tdf") == 0)   { opt.fault_model = FM_TDF; return OPT_OKAY; }

    if (strcmp(name, "-seed_model") == 0) { ReplaceString(&opt.file.input.seed_model, value); return OPT_OKAY; }
    if (strcmp(name, "-seed_cube") == 0) { ReplaceString(&opt.file.output.seed_csv, value); return OPT_OKAY; }
    if (strcmp(name, "-net") == 0)   { ReplaceString(&opt.file.input.net, value);    return OPT_OKAY; }
    if (strcmp(name, "-fault") == 0) { ReplaceString(&opt.file.input.fault, value);  return OPT_OKAY; }
    if (strcmp(name, "-equiv") == 0) { ReplaceString(&opt.file.input.equiv, value);  return OPT_OKAY; }
    if (strcmp(name, "-log") == 0)   { ReplaceString(&opt.file.output.log, value);   return OPT_OKAY; }
    if (strcmp(name, "-fdp") == 0)   { ReplaceString(&opt.file.output.fdp, value);   return OPT_OKAY; }
    if (strcmp(name, "-test_cube") == 0)  { ReplaceString(&opt.file.output.cube, value);  return OPT_OKAY; }

    if (strcmp(name, "-set") == 0 && !from_set_file) return OPTread((char*)value);

    printf("\n	COMMAND ERROR: option setup is failed. ");
    printf("%c%s%c is not expected.\n\n", '"', name, '"');
    return OPT_ERROR;
}

//*************************************************************************************************************
//	@name		OPT
//	@function	オプションを解析する
//	@return		(bool) 正常, 異常
//*************************************************************************************************************
bool OPT(
	int					  argc,			      /**< コマンド引数の数 */
	char** argv			      /**< コマンド引数 */
)
{
	/** オプションを初期化する */
	OPTinit();

	/** オプションを設定する */
	if (OPTset(argc, argv) != OPT_OKAY)
	{
		return OPT_ERROR;
	}

    if (opt.file.output.seed_csv && !opt.file.input.seed_model) {
        fprintf(stderr, "COMMAND ERROR: -seed_cube requires -seed_model\n");
        return OPT_ERROR;
    }
    if (opt.solver_timeout > 0.0 && !opt.file.input.seed_model) {
        fprintf(stderr, "COMMAND ERROR: -solver_timeout requires -seed_model\n");
        return OPT_ERROR;
    }
    if (opt.file.input.seed_model && (opt.fault_model != FM_SAF || opt.file.output.cube ||
        opt.isop || opt.coverage.enabled || opt.cube_fdp_max_text || opt.cube_include_incomplete)) {
        fprintf(stderr, "COMMAND ERROR: -seed_model supports SAF only, without cube, ISOP or coverage options\n");
        return OPT_ERROR;
    }
    if (opt.isop && !opt.file.output.cube) {
        fprintf(stderr, "COMMAND ERROR: -isop requires -test_cube <directory>\n");
        return OPT_ERROR;
    }
    if (opt.file.input.equiv && opt.fault_model != FM_SAF) {
        fprintf(stderr, "COMMAND ERROR: -equiv supports SAF only; cannot be used with -tdf\n");
        return OPT_ERROR;
    }
	if (OPTcheckFile() != OPT_OKAY) return OPT_ERROR;
    if (!FinalizeCoverageConfig(&opt.coverage, opt.file.output.fdp)) return OPT_ERROR;

    char* isop_path = opt.isop ? OutputPath(opt.file.output.fdp) : NULL;
    if (opt.isop && !isop_path) {
        fprintf(stderr, "COMMAND ERROR: cannot allocate ISOP output path\n");
        return OPT_ERROR;
    }
    const char* inputs[] = {opt.file.input.net, opt.file.input.fault, opt.file.input.equiv,
                            opt.file.input.seed_model};
    const char* outputs[] = {opt.file.output.fdp, opt.file.output.log, opt.file.output.cube,
                             opt.coverage.output, isop_path, opt.file.output.seed_csv};
    for (size_t i = 0; i < sizeof(outputs) / sizeof(outputs[0]); i++) {
        for (size_t j = 0; j < sizeof(inputs) / sizeof(inputs[0]); j++) {
            if (SamePath(outputs[i], inputs[j])) {
                fprintf(stderr, "COMMAND ERROR: output must differ from input: %s\n", outputs[i]);
                free(isop_path);
                return OPT_ERROR;
            }
        }
        for (size_t j = 0; j < i; j++) {
            if (SamePath(outputs[i], outputs[j])) {
                fprintf(stderr, "COMMAND ERROR: output paths must differ: %s\n", outputs[i]);
                free(isop_path);
                return OPT_ERROR;
            }
        }
    }
    free(isop_path);
    return OPT_OKAY;
}

//*************************************************************************************************************
//	@name		OPTinit
//	@function	オプションを初期化する
//	@return		(void)
//*************************************************************************************************************
void OPTinit(
	void
)
{
	/** ファイル名を初期化する */
	OPTinitFile();
    opt.jobs = 1;
    opt.progress = YES;
    opt.abort_time = 0.0;
    opt.solver_timeout = 0.0;
    opt.fault_model = FM_SAF;
    opt.cube_fdp_max_text = NULL;
    opt.cube_include_incomplete = false;
    InitCoverageConfig(&opt.coverage);
    opt.isop = false;

	return;
}

//*************************************************************************************************************
//	@name		OPTinitFile
//	@function	ファイル名を初期化する
//	@return		(void)
//*************************************************************************************************************
void OPTinitFile(
	void
)
{
	opt.file.input.fault		 = FILE_NOSET;
    opt.file.input.seed_model = FILE_NOSET;
    opt.file.output.seed_csv = FILE_NOSET;
    opt.file.input.equiv = FILE_NOSET;
	opt.file.input.net			 = FILE_NOSET;
	opt.file.input.limit          = 0;
	opt.file.output.log			 = FILE_NOSET;
    opt.file.output.fdp = FILE_NOSET;
    opt.file.output.cube = FILE_NOSET;

	return;
}

//*************************************************************************************************************
//	@name		OPTset
//	@function	コマンドライン引数からオプションを設定する
//	@return		(bool) 正常, 異常
//*************************************************************************************************************
bool OPTset(
	int				      argc,				  /**< コマンド引数の数 */
	char** argv				  /**< コマンド引数 */
)
{
	for (int i = 1; i < argc; i++)
	{
        const char* name = argv[i];
        const char* value = NULL;
        if (OptionTakesValue(name) && i + 1 < argc) {
            value = argv[++i];
        }
        if (!ApplyOption(name, value, false)) return OPT_ERROR;
	}

	return OPT_OKAY;
}

//*************************************************************************************************************
//	@name		OPTread
//	@function	設定ファイル(.set)を読み込む。'-' で始まる行だけがオプション。
//	            値は、オプション名の後の最初の空白区切りトークン。
//	@return		(bool) 正常, 異常
//*************************************************************************************************************
bool OPTread(
	char* filename			  /**< ファイル名 */
)
{
	FILE* file = (FILE*)NULL;
	char* line = allocMemory(MAXSIZE_BUFFER, sizeof(char));
	bool succeeded = OPT_OKAY;

	fileOpen(&file, filename, "r");

	while (succeeded && COMP_EOF(fgets(line, MAXSIZE_BUFFER, file)))
	{
		if (line[0] != '-') continue;

		char* rest_of_line = (char*)NULL;
		const char* name = strtok_r(line, " \t\r\n", &rest_of_line);
		const char* value = OptionTakesValue(name) ? strtok_r(NULL, " \t\r\n", &rest_of_line) : NULL;
		succeeded = ApplyOption(name, value, true);
	}

	free(line);
	fclose(file);
	return succeeded;
}

//*************************************************************************************************************
//	@name		OPTcheckFile
//	@function	必須ファイルをチェックする
//	@return		(bool) 正常, 異常
//*************************************************************************************************************
bool OPTcheckFile(
	void
)
{
	if (opt.file.input.net == FILE_NOSET)
	{
		printf("\n	COMMAND ERROR: option setup is failed. ");
		printf("no netlist file.\n\n");

		return OPT_ERROR;
	}

	if (opt.file.output.log == FILE_NOSET)
	{
		printf("\n	COMMAND ERROR: option setup is failed. ");
		printf("no log file.\n\n");

			return OPT_ERROR;
	}

	if (opt.file.output.fdp == FILE_NOSET)
	{
		printf("\n	COMMAND ERROR: option setup is failed. ");
		printf("no fdp result file.\n\n");

			return OPT_ERROR;
	}

	return	OPT_OKAY;
}
