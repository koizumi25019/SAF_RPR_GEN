#pragma once

#include "fdp/xid/xid_adapter.h"

typedef enum {
    XID_ZERO = 0,
    XID_ONE,
    XID_X
} XID_VALUE;

/* xid_fsim のイベント状態（ed_tag）。 */
typedef enum {
    XID_UNTAGGED = 0,  /* 故障シミュレーションのイベントが届いていない（故障の影響を受けない） */
    XID_STACKED  = 1,  /* レベルスタックに積まれ、評価待ち */
    XID_COMPUTED = 2   /* 故障値を評価済み */
} XID_ED_TAG;

/* xid_tag のビット。そのネットの正常値・故障値の3値要求が決まっていることを表す。 */
typedef enum {
    XID_FLAG_NONE   = 0,
    XID_FLAG_NORMAL = 1,
    XID_FLAG_FAULT  = 2,
    XID_FLAG_BOTH   = 3
} XID_TAG_FLAG;

typedef struct XID_VAR_INFO {
    int    normal_2value;
    int    fault_2value;
    int    normal_3value;
    int    fault_3value;
    size_t ed_tag;
    size_t xid_tag;
} XID_VAR_INFO;

/* ------------------------------------------------------------------
   正常値・故障値の「側」ごとの読み書き。
   側は XID_FLAG_NORMAL（正常値）か XID_FLAG_FAULT（故障値）で指定する。
   3値(xid_tag で確定済みかを見る)と、モデルの2値(常に0/1)を区別して扱う。
   ------------------------------------------------------------------ */

/* 値 value の否定。未確定(XID_X)は否定しても未確定。 */
static inline int xid_invert_value(int value) {
    return value == XID_X ? XID_X : value ^ 1;
}

/* side の3値。まだ確定していなければ XID_X。 */
static inline int xid_value_or_x(const XID_VAR_INFO* info, XID_TAG_FLAG side) {
    if (!(info->xid_tag & (size_t)side)) { return XID_X; }
    return side == XID_FLAG_NORMAL ? info->normal_3value : info->fault_3value;
}

/* side のモデルの2値（確定しているかどうかに関係なく常に0/1）。 */
static inline int xid_model_value(const XID_VAR_INFO* info, XID_TAG_FLAG side) {
    return side == XID_FLAG_NORMAL ? info->normal_2value : info->fault_2value;
}

/* side がまだ未確定で value が 0/1 のときだけ書き込む。書き込んだら true。 */
static inline bool xid_assign_if_unset(XID_VAR_INFO* info, XID_TAG_FLAG side, int value) {
    if (value == XID_X || (info->xid_tag & (size_t)side)) { return false; }
    if (side == XID_FLAG_NORMAL) { info->normal_3value = value; }
    else                         { info->fault_3value  = value; }
    info->xid_tag |= (size_t)side;
    return true;
}

/* 正常値・故障値を、それぞれ未確定の側にだけ書き込む（XID_X の側は書かない）。
   どちらか一方でも書き込んだら true。 */
static inline bool xid_assign_unset_values(XID_VAR_INFO* info, int normal_value, int faulty_value) {
    bool normal_updated = xid_assign_if_unset(info, XID_FLAG_NORMAL, normal_value);
    bool faulty_updated = xid_assign_if_unset(info, XID_FLAG_FAULT,  faulty_value);
    return normal_updated || faulty_updated;
}

/* net に値を書き込み、何か更新されたらキューに積む（含意をさらに伝搬させるため）。 */
static inline void xid_assign_and_enqueue(Queue_t* queue, NLIST_t* net, XID_VAR_INFO* var_info,
                                          int normal_value, int faulty_value) {
    if (xid_assign_unset_values(&var_info[net->n], normal_value, faulty_value)) {
        enqueue(queue, net);
    }
}

typedef struct DETECT_PO {
    size_t  n_det_po;
    size_t* po_id;
} DETECT_PO;

/* 外部入力(PI)のドントケア埋め（外部XIDプロセス呼び出しの代替）。
   malloc 済みの char[n_pi+1] を返す：PI ごとに '0'/'1'/'X' + 終端 '\0'。呼び出し側が free する。
   SATモデルの故障シミュレーションで検出する観測点が無い（SATとの不整合）ときは NULL を返す。
   exc_net: TDFの1時刻目の励起ネット。SAFではNULL。 */
extern char* InlineXID(CCaDiCaL* solver, NLIST* fault_net, NLIST* exc_net);

extern void xid_fsim(size_t fsigID, XID_VAR_INFO* var_info, DETECT_PO* detect_po);

/* fault_site_id: 故障サイトの net id。サイトの故障側3値は「縮退の公理」であって
   駆動側から正当化される値ではないため、サイトを通る故障側の後方含意は
   遮断する（正常側=活性化要求の逆伝搬は正常回路の含意なので正当・維持）。 */
extern void xid_backward_imp(Queue_t* backward_queue, Queue_t* justify_queue, NLIST_t* gate,
                             XID_VAR_INFO* var_info, size_t fault_site_id);
extern void xid_forward_imp(Queue_t* forward_queue, NLIST_t* source_net, XID_VAR_INFO* var_info);
extern void xid_backward_imp_limited(Queue_t* backward_queue, NLIST_t* gate,
                                     XID_VAR_INFO* var_info, size_t fault_site_id);

extern void init_xid_fpath_table(void);
