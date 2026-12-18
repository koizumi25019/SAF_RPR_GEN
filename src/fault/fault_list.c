#define _POSIX_C_SOURCE 200809L
//-------------------------------------------------------------------------------------------------------------
//	インクルード
//-------------------------------------------------------------------------------------------------------------
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "fault/fault_list.h"
#include "fault/equivalence.h"
#include "common/memory.h"
#include "io/file.h"
#include "fault/hash.h"
#include "netlist/netlist.h"
#include "cli/options.h"

static bool CreateFaultList(char* buffer);
static bool searchFnode(char* buffer, FNODE* tmp);
static FNODE* CreateFaultNode(char* buffer);

/* 空白文字（CRLFの\rを含む）だけの行は故障を表さないので読み飛ばす。 */
static bool IsBlankLine(const char* line)
{
	for (; *line != '\0'; line++)
	{
		if (!isspace((unsigned char)*line)) return false;
	}
	return true;
}

/* 故障リストファイルから故障を読み込む。 */
static bool ReadFaultFile(void)
{
	FILE* file = (FILE*)NULL;
	bool succeeded = true;

	/** 「故障ファイル」を読み込みモードで開く */
	fileOpen(&file, opt.file.input.fault, "r");

	char* line = (char*)allocMemory(MAXSIZE_BUFFER, sizeof(char));

	/** 故障リストを作成する */
	while (COMP_EOF(fgets(line, MAXSIZE_BUFFER, file)))
	{
		if (!IsBlankLine(line) && CreateFaultList(line) != READ_OKAY)
		{
			succeeded = false;   /* エラー時は進捗表示を出さずに終了する */
			break;
		}
		printf("\r	Reading fault infomation progress  >> %d", readdata.fault.numinit);
	}
	if (succeeded) printf("\n");

	free(line);

	/** 「故障ファイル」を閉じる */
	if (ferror(file))
	{
		fprintf(stderr, "ERROR: cannot read fault list %s\n", opt.file.input.fault);
		succeeded = false;
	}
	fclose(file);
	return succeeded;
}

/* 自動生成する故障1個を「ネット名<TAB>種別」の行にして登録する。 */
static bool AddGeneratedFault(const NLIST* net, int fault_type)
{
	static char line[MAXSIZE_BUFFER];
	snprintf(line, sizeof(line), "%s\t%s\n", net->name, FaultTypeName(fault_type));
	return CreateFaultList(line) == READ_OKAY;
}

/* 故障リストが指定されていないとき、等価関係の解析で代表として残ったYESの故障を全て生成する。
 * TDFの故障サイトは2時刻展開前の全信号線（= peer_1t を持つ2時刻目コピーとPI）。 */
static bool GenerateRepresentativeFaults(void)
{
	readdata.fault.numinit = 0;

	for (int i = 0; i < n_net; i++)
	{
		if (opt.fault_model == FM_TDF && nl[i].peer_1t == (NLIST*)NULL) continue;   // 1時刻目コピーは故障サイトでない

		if (nl[i].test_sa0 == YES && !AddGeneratedFault(&nl[i], SF0)) return false;   // SAF: sa0 / TDF: STR
		if (nl[i].test_sa1 == YES && !AddGeneratedFault(&nl[i], SF1)) return false;   // SAF: sa1 / TDF: STF
	}

	printf("\r	Representative fault generation completed%s. Total faults: %d\n",
	       opt.fault_model == FM_TDF ? " (TDF)" : "", readdata.fault.numinit);
	return true;
}

//*************************************************************************************************************
//	@name		F@ReadFault
//	@function	F	故障を読み込む
//	@return		F	(bool) 正常, 異常
//*************************************************************************************************************
bool ReadFault(
	void
)
{
	if (!InitFaultEquivalence()) return READ_ERROR;

	bool succeeded = (opt.file.input.fault != FILE_NOSET) ? ReadFaultFile()
	                                                      : GenerateRepresentativeFaults();
	if (!succeeded) return READ_ERROR;

	return FinalizeFaultEquivalence() ? READ_OKAY : READ_ERROR;
}

//*************************************************************************************************************
//	@name		CreateFaultList
//	@function	故障リストを作成する
//	@return		(bool) 正常, 異常
//*************************************************************************************************************
static bool CreateFaultList(
	char* buffer			  /**< バッファ */
)
{
	int			hash = 0;
	FNODE* fnodeptr = (FNODE*)NULL;

	/* 空白・タブ区切りを正規化し、同じ故障を重複登録しない。 */
	{
		static char name[MAXSIZE_BUFFER];
		char type[8];
		if (sscanf(buffer, "%499990s %7s", name, type) == 2)
			snprintf(buffer, MAXSIZE_BUFFER, "%s\t%s\n", name, type);
	}

	/** ハッシュ値を計算する */
	hash = calcHash(buffer);

	/** 故障ノードを作成する */
	if (searchFnode(buffer, readdata.fault.list[hash]) == NOT_FOUND)
	{
		if ((fnodeptr = CreateFaultNode(buffer)) != NULL)
		{
			fnodeptr->nextptr = readdata.fault.list[hash];
			readdata.fault.list[hash] = fnodeptr;

			readdata.fault.numinit++;
		}
		else
		{
			return READ_ERROR;
		}
	}

	return READ_OKAY;
}

//*************************************************************************************************************
//	@name		searchFnode
//	@function	故障ノードを探索する
//	@return		(bool) found, not found
//*************************************************************************************************************
static bool searchFnode(
	char* buffer,			  /**< バッファ（キー） */
	FNODE* tmp				  /**< ハッシュ故障リストへのポインタ */
)
{
	while (tmp != NULL)
	{
		if (!strcmp(tmp->string, buffer))
		{
			return	FOUND;
		}
		tmp = tmp->nextptr;
	}

	return NOT_FOUND;
}

//*************************************************************************************************************
//	@name		ParseFaultType
//	@function	故障タイプ（SAF: sa0/sa1、TDF: STR/STF）を解析しtypeに設定する
//	@return		(bool) 正常, 異常
//*************************************************************************************************************
static bool ParseFaultType(
	char** saveptr,			/**< strtok_r saveptr */
	int* type_out			/**< output: SF0 or SF1 */
)
{
	char* token = strtok_r(NULL, " \n\0", saveptr);
	if (token == NULL)
	{
		printf("\n\tFILE ERROR: fault file reading failed. ");
		printf("type of fault error.\n\n");
		return false;
	}
	/* 受け付ける名前は故障モデルで決まる（SAF: sa0/sa1、TDF: STR/STF）。 */
	if      (!strcmp(token, FaultTypeName(SF0))) *type_out = SF0;   /* TDF slow-to-rise: t1=0, t2でsa0挙動 */
	else if (!strcmp(token, FaultTypeName(SF1))) *type_out = SF1;   /* TDF slow-to-fall: t1=1, t2でsa1挙動 */
	else
	{
		printf("\n\tFILE ERROR: fault file reading failed. ");
		printf("%c%s%c unexpected type of fault%s.\n\n", '"', token, '"',
		       opt.fault_model == FM_TDF ? " (-tdf では STR/STF を指定)" : "");
		return false;
	}
	return true;
}

//*************************************************************************************************************
//	@name		net-name hash : name -> NLIST*（初回に一度だけ構築し、FindNetByName を平均 O(1) にする）
//*************************************************************************************************************
typedef struct NetHashEntry { NLIST* net; struct NetHashEntry* next; } NetHashEntry;
static NetHashEntry** net_hash      = (NetHashEntry**)NULL;
static int            net_hash_size = 0;

static unsigned long NetNameHash(const char* s)
{
	unsigned long h = 5381;                       // djb2ハッシュ
	for (; *s; ++s) h = ((h << 5) + h) + (unsigned char)*s;
	return h;
}

static void BuildNetHash(void)
{
	net_hash_size = n_net * 2 + 1;                // 充填率 ~0.5
	net_hash = (NetHashEntry**)calloc((size_t)net_hash_size, sizeof(NetHashEntry*));
	for (int i = 0; i < n_net; i++)
	{
		unsigned long h = NetNameHash(nl[i].name) % (unsigned long)net_hash_size;
		NetHashEntry* e = (NetHashEntry*)malloc(sizeof(NetHashEntry));
		e->net      = &nl[i];
		e->next     = net_hash[h];
		net_hash[h] = e;
	}
}

//*************************************************************************************************************
//	@name		FindNetByName
//	@function	指定した名前に一致するネットをネットリストから探す
//	@return		(NLIST*) 一致するネットへのポインタ、無ければ NULL
//*************************************************************************************************************
static NLIST* FindNetByName(
	const char* name		/**< 探索するネット名 */
)
{
	if (net_hash == (NetHashEntry**)NULL) BuildNetHash();

	unsigned long h = NetNameHash(name) % (unsigned long)net_hash_size;
	for (NetHashEntry* e = net_hash[h]; e != NULL; e = e->next)
	{
		if (!strcmp(e->net->name, name)) return e->net;
	}

	printf("\n\tFILE ERROR: fault file reading failed. ");
	printf("%c%s%c is thought.\n\n", '"', name, '"');
	return (NLIST*)NULL;
}

/* 故障ノードと、その文字列を解放する。 */
static void FreeFaultNode(FNODE* fault)
{
	if (fault == NULL) return;
	free(fault->string);
	free(fault->name);
	free(fault);
}

//*************************************************************************************************************
//	@name		CreateFaultNode
//	@function	故障ノードを作成する
//	@return		(FNODE*) 故障ノードへのポインタ。入力が不正なら NULL
//*************************************************************************************************************
static FNODE* CreateFaultNode(
	char* buffer			  /**< バッファ */
)
{
	char* context = (char*)NULL;
	FNODE* fault = (FNODE*)allocMemory(1, sizeof(FNODE));

	/** 文字列を設定する（重複判定のキー。strtok_r で区切る前に複製する） */
	fault->string = strdup(buffer);

	/** 名前を設定する */
	char* name = strtok_r(buffer, " \t\r\n", &context);
	if (name == NULL)
	{
		printf("\n\tFILE ERROR: fault file reading failed. ");
		printf("fault name is missing.\n\n");
		FreeFaultNode(fault);
		return (FNODE*)NULL;
	}
	fault->name = strdup(name);

	/** タイプを設定する */
	if (!ParseFaultType(&context, &fault->type))
	{
		FreeFaultNode(fault);
		return (FNODE*)NULL;
	}

	/** ネットリストへのポインタを設定する */
	fault->netptr = FindNetByName(fault->name);
	if (fault->netptr == (NLIST*)NULL)
	{
		FreeFaultNode(fault);
		return (FNODE*)NULL;
	}

	/** TDF: 励起条件を課す1時刻目コピー（2時刻展開時に peer_1t が張られている） */
	fault->exc_netptr = (NLIST*)NULL;
	if (opt.fault_model == FM_TDF)
	{
		fault->exc_netptr = fault->netptr->peer_1t;
		if (fault->exc_netptr == (NLIST*)NULL)
		{
			printf("\n\tFILE ERROR: fault file reading failed. ");
			printf("%c%s%c is not a 2nd-frame net (TDF).\n\n", '"', fault->name, '"');
			FreeFaultNode(fault);
			return (FNODE*)NULL;
		}
	}

	/** 次ノードへのポインタを設定する */
	fault->nextptr = (FNODE*)NULL;

	return fault;
}
