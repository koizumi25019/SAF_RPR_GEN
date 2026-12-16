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
    return strcmp(name, "-net") == 0 || strcmp(name, "-fault") == 0 || strcmp(name, "-equiv") == 0 ||
           strcmp(name, "-log") == 0 || strcmp(name, "-fdp") == 0 ||
           strcmp(name, "-cube") == 0 || strcmp(name, "-set") == 0;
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

static bool SetCubeIncludeIncomplete(const char* value)
{
    if (value && (strcmp(value, "on") == 0 || strcmp(value, "1") == 0)) {
        opt.cube_include_incomplete = true;
        return true;
    }
    if (value && (strcmp(value, "off") == 0 || strcmp(value, "0") == 0)) {
        opt.cube_include_incomplete = false;
        return true;
    }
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
           strcmp(name, "-abort_time") == 0;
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
    if (value && (strcmp(value, "on") == 0 || strcmp(value, "1") == 0)) {
        opt.progress = YES;
        return true;
    }
    if (value && (strcmp(value, "off") == 0 || strcmp(value, "0") == 0)) {
        opt.progress = NO;
        return true;
    }
    fprintf(stderr, "COMMAND ERROR: %s requires on|off\n", name);
    return false;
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

    if (opt.isop && !opt.file.output.cube) {
        fprintf(stderr, "COMMAND ERROR: -isop requires -cube <directory>\n");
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
    const char* inputs[] = {opt.file.input.net, opt.file.input.fault, opt.file.input.equiv};
    const char* outputs[] = {opt.file.output.fdp, opt.file.output.log, opt.file.output.cube,
                             opt.coverage.output, isop_path};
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
    opt.file.input.equiv = FILE_NOSET;
	opt.file.input.net			 = FILE_NOSET;
	opt.file.input.limit          = 0;
	opt.file.output.log			 = FILE_NOSET;
    opt.file.output.fdp = FILE_NOSET;
    opt.file.output.cube = FILE_NOSET;

	return;
}

//*************************************************************************************************************
//	@name		F@OPTset
//	@function	F	オプションを設定する
//	@return		F	(bool) 正常, 異常
//*************************************************************************************************************
bool OPTset(
	int				      argc,				  /**< コマンド引数の数 */
	char** argv				  /**< コマンド引数 */
)
{
	for (int i = 1; i < argc; i++)
	{
        if (IsPathOption(argv[i]) || strcmp(argv[i], "-limit") == 0) {
            const char* value = i + 1 < argc ? argv[i + 1] : NULL;
            if (!CheckOptionValue(argv[i], value)) return OPT_ERROR;
        }
        if (strcmp(argv[i], "-cube_include_incomplete") == 0) {
            const char* value = i + 1 < argc ? argv[++i] : NULL;
            if (!SetCubeIncludeIncomplete(value)) return OPT_ERROR;
        }
        else if (strcmp(argv[i], "-cube_fdp_max") == 0) {
            const char* value = i + 1 < argc ? argv[++i] : NULL;
            if (!SetCubeFDPMax(value)) return OPT_ERROR;
        }
        else if (IsRuntimeOption(argv[i])) {
            const char* name = argv[i];
            const char* value = i + 1 < argc ? argv[++i] : NULL;
            if (!SetRuntimeOption(name, value)) return OPT_ERROR;
        }
        /** calc F（src/coverage/） */
        else if (IsCoverageOption(argv[i])) {
            const char* name = argv[i];
            const char* value = i + 1 < argc ? argv[++i] : NULL;
            if (!SetCoverageOption(&opt.coverage, name, value)) return OPT_ERROR;
        }
		else if (strcmp(argv[i], "-isop") == 0)
			opt.isop = true;
		else if (strcmp(argv[i], "-saf") == 0)
			opt.fault_model = FM_SAF;
		else if (strcmp(argv[i], "-tdf") == 0)
			opt.fault_model = FM_TDF;
		/** ネットリスト */
		else if (strcmp(argv[i], "-net") == 0)
			opt.file.input.net = strdup(argv[++i]);

		/** 故障リスト */
		else if (strcmp(argv[i], "-fault") == 0)
			opt.file.input.fault = strdup(argv[++i]);

        else if (strcmp(argv[i], "-equiv") == 0) {
            free(opt.file.input.equiv);
            opt.file.input.equiv = strdup(argv[++i]);
        }

		/** ログ */
		else if (strcmp(argv[i], "-log") == 0)
			opt.file.output.log = strdup(argv[++i]);

		/** fdp結果  */
		else if (strcmp(argv[i], "-fdp") == 0)
			opt.file.output.fdp = strdup(argv[++i]);

        else if (strcmp(argv[i], "-cube") == 0) {
            opt.file.output.cube = strdup(argv[++i]);
        }

		/** limit（テスト生成上限） */
		else if (strcmp(argv[i], "-limit") == 0)
        {
            if (!SetPatternLimit(argv[++i])) return OPT_ERROR;
        }

		/** set ファイルを読み込む */
		else if (strcmp(argv[i], "-set") == 0)
        {
            if (i + 1 >= argc || !OPTread(argv[++i])) return OPT_ERROR;
        }

		else
		{
			printf("\n	COMMAND ERROR: option setup is failed. ");
			printf("%c%s%c is not expected.\n\n", '"', argv[i], '"');

			return OPT_ERROR;
		}
	}

	return OPT_OKAY;
}


//*************************************************************************************************************
//	@name		OPTreadValue
//	@function	ディレクティブ行から値（先頭の空白を飛ばした最初のトークン）を取り出して複製する
//	@return		(char*) strdup した値。値が無ければ NULL
//	@note		first_delim は最初の取り出しの区切り。"-net" は空白区切り
//	            (" \n\0")、それ以外は行末まで ("\n\0") を渡す。
//*************************************************************************************************************
static char* OPTreadValue(
	char** context,			  /**< strtok_r の saveptr */
	const char* first_delim	  /**< 最初の取り出しに使う区切り文字 */
)
{
	char* token = strtok_r(NULL, first_delim, context);
	if (token == NULL) return (char*)NULL;

	for (int i = 0; token[i] != '\0'; i++)
	{
		if (token[i] != ' ' && token[i] != '\t')
			return strdup(strtok_r(&token[i], " \t\r\n", context));
	}
	return (char*)NULL;
}

//*************************************************************************************************************
//	@name		OPTread
//	@function	設定ファイルを読み込む
//	@return		(bool) 正常, 異常
//*************************************************************************************************************
bool OPTread(
	char* filename			  /**< ファイル名 */
)
{
	FILE* fileptr = (FILE*)NULL;
	char* buffer = (char*)NULL;
	char* context = (char*)NULL;
	char* token1 = (char*)NULL;
	char* token2 = (char*)NULL;

	/** 「設定ファイル」を読み込みモードで開く */
	fileOpen(&fileptr, filename, "r");

	buffer = allocMemory(MAXSIZE_BUFFER, sizeof(char));

	/** オプションを読み込む */
	while (COMP_EOF(fgets(buffer, MAXSIZE_BUFFER, fileptr)))
	{
		if (buffer[0] == '-')
		{
			token1 = strtok_r(buffer, " \t\r\n", &context);

            if ((IsPathOption(token1) || strcmp(token1, "-limit") == 0) &&
                !CheckOptionValue(token1, context)) {
                free(buffer);
                fclose(fileptr);
                return OPT_ERROR;
            }
            if (strcmp(token1, "-cube_include_incomplete") == 0) {
                token2 = strtok_r(NULL, " \t\r\n", &context);
                if (!SetCubeIncludeIncomplete(token2)) {
                    free(buffer);
                    fclose(fileptr);
                    return OPT_ERROR;
                }
            }
            else if (strcmp(token1, "-cube_fdp_max") == 0) {
                token2 = strtok_r(NULL, " \t\r\n", &context);
                if (!SetCubeFDPMax(token2)) {
                    free(buffer);
                    fclose(fileptr);
                    return OPT_ERROR;
                }
            }
            else if (IsRuntimeOption(token1)) {
                token2 = strtok_r(NULL, " \t\r\n", &context);
                if (!SetRuntimeOption(token1, token2)) {
                    free(buffer);
                    fclose(fileptr);
                    return OPT_ERROR;
                }
            }
            /** calc F（src/coverage/） */
            else if (IsCoverageOption(token1)) {
                token2 = strtok_r(NULL, " \t\r\n", &context);
                if (!SetCoverageOption(&opt.coverage, token1, token2)) {
                    free(buffer);
                    fclose(fileptr);
                    return OPT_ERROR;
                }
            }
			else if (strcmp(token1, "-isop") == 0)
				opt.isop = true;
			else if (strcmp(token1, "-saf") == 0)
				opt.fault_model = FM_SAF;
			else if (strcmp(token1, "-tdf") == 0)
				opt.fault_model = FM_TDF;
			/** ネットリスト */
			else if (strcmp(token1, "-net") == 0)
				opt.file.input.net = OPTreadValue(&context, " \n\0");

			/** 故障リスト */
			else if (strcmp(token1, "-fault") == 0)
				opt.file.input.fault = OPTreadValue(&context, "\n\0");

            else if (strcmp(token1, "-equiv") == 0) {
                free(opt.file.input.equiv);
                opt.file.input.equiv = OPTreadValue(&context, "\n\0");
            }

			/** ログ */
			else if (strcmp(token1, "-log") == 0)
				opt.file.output.log = OPTreadValue(&context, "\n\0");

			/** fdp結果 */
			else if (strcmp(token1, "-fdp") == 0)
				opt.file.output.fdp = OPTreadValue(&context, "\n\0");

            else if (strcmp(token1, "-cube") == 0) {
                opt.file.output.cube = OPTreadValue(&context, "\n\0");
                if (!opt.file.output.cube) {
                    fprintf(stderr, "COMMAND ERROR: -cube requires an output directory\n");
                    free(buffer);
                    fclose(fileptr);
                    return OPT_ERROR;
                }
            }

			/** limit 設定 */
			else if (strcmp(token1, "-limit") == 0)
			{
                token2 = strtok_r(NULL, " \t\r\n", &context);
                if (!SetPatternLimit(token2)) {
                    free(buffer);
                    fclose(fileptr);
                    return OPT_ERROR;
                }
			}

			else
			{
				printf("\n	COMMAND ERROR: option setup is failed. ");
				printf("%c%s%c is not expected.\n\n", '"', token1, '"');

				return OPT_ERROR;
			}
		}
	}

	free(buffer);

	fclose(fileptr);

	return OPT_OKAY;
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
