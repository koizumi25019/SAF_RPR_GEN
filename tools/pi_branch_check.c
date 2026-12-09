/* pi_branch_check: 拡張XID（構造ベースXIDにおけるテストキューブの部分列挙）が
 * 効きそうかを、回路構造だけから見積もる簡易判定ツール。
 *
 * 拡張XIDが働くのは「分岐しない外部入力(PI)だけを葉にもつ木」の根（みなし外部入力）で、
 * その木に2本以上のPIが合流しているときだけである。各PIを次の4つに分類する。
 *   IMMEDIATE  : PI自体が分岐する（ファンアウト2以上、またはPOでもある）
 *   SINGLE     : 分岐せずに進むが、木に入るPIは自分1本だけ（INV/BUFの列）
 *   INTERNAL   : 分岐しないが、最初の合流相手が内部信号（PIだけの木にならない）
 *   MERGE      : 分岐しない他のPIと合流する木に入る（拡張XIDの対象）
 *
 * 判定はレベル順に1回なぞるだけで決まる（O(信号数)）。
 *   single_fanout(s) = s がちょうど1つのゲートだけを駆動し、外部出力でもない（分岐しない）
 *   pi_only_tree(s)  = s が PI、または s の全入力が single_fanout かつ pi_only_tree
 *                      （入力側をさかのぼると、分岐しないPIだけに行き着く）
 * ネットリストは本体と同じ read_nl() で読む（FOUTは分岐ノードとして現れる）。
 * -mffc を付けると、上の「分岐しない木」ではなく厳密なMFFCで数え直す。
 *   MFFC(r) = r を通らずに外部出力へ届く道がない信号の集合（出力側から見た後支配木で r の部分木）
 *   closed(r) = r の入力側の全信号（PI含む）が MFFC(r) に入る
 *             （＝論文の「葉がすべて他へ分岐しないPI」のMFFC。内部で分かれて合流してもよい）
 * closed な根のうち、外側に closed な根をもたない極大のものを領域とし、
 * PI を2本以上含む領域に入るPIを数える（1本だけの領域は部分キューブが増えない）。
 * 本番バイナリ(main_*)には含めない独立ツール。
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "netlist/netlist.h"

enum { CLASS_IMMEDIATE, CLASS_SINGLE, CLASS_INTERNAL, CLASS_MERGE, CLASS_COUNT };
static const char* const kClassName[CLASS_COUNT] = { "immediate", "single", "internal", "merge" };

typedef struct {
    int* order;       /* トポロジカル順のネットID */
    char* pi_only_tree;   /* 入力側が「分岐しないPIだけの木」になっているか */
    int* tree_pi_count;  /* pi_only_tree のとき、木に含まれるPI数 */
    int* depth;       /* pi_only_tree のとき、木の段数（PI=0） */
    double* c0;       /* pi_only_tree のとき、出力0を出す部分キューブ数（積和の展開で数える） */
    double* c1;       /* 同、出力1 */
    char* is_po;
} Analysis;

static void* xcalloc(size_t n, size_t size)
{
    void* p = calloc(n ? n : 1, size);
    if (!p) { fprintf(stderr, "pi_branch_check: out of memory\n"); exit(2); }
    return p;
}

/* 入力数0の信号から Kahn 法でトポロジカル順を作る。組合せ回路を前提とする。 */
static int TopologicalOrder(int* order)
{
    int* remain = xcalloc((size_t)n_net, sizeof(int));
    int head = 0, tail = 0;
    for (int i = 0; i < n_net; i++) {
        remain[i] = nl[i].n_in;
        if (remain[i] == 0) order[tail++] = i;
    }
    while (head < tail) {
        NLIST* net = &nl[order[head++]];
        for (int k = 0; k < net->n_out; k++) {
            int next = net->out[k]->n;
            if (--remain[next] == 0) order[tail++] = next;
        }
    }
    free(remain);
    return tail == n_net;
}

/* 子の (c0,c1) から自分の (c0,c1) を求める。木の中では入力どうしの台が重ならないので、
 * AND の1 は直積、0 は和になる（OR は双対）。AND/OR/INV/BUF だけの木では素項の数に一致する。
 * EXOR は排他的な組み合わせで数えるので、素項数ではなく被覆の大きさ（上界）になる。 */
static void CombineCounts(const NLIST* net, const Analysis* a, double* out0, double* out1)
{
    int type = net->type;
    double z, o;
    if (type == AND || type == NAND || type == OR || type == NOR) {
        int and_like = (type == AND || type == NAND);
        double prod = 1.0, sum = 0.0;
        for (int i = 0; i < net->n_in; i++) {
            int id = net->in[i]->n;
            prod *= and_like ? a->c1[id] : a->c0[id];
            sum  += and_like ? a->c0[id] : a->c1[id];
        }
        if (and_like) { o = prod; z = sum; } else { o = sum; z = prod; }
        if (type == NAND || type == NOR) { double t = z; z = o; o = t; }
    } else if (type == EXOR || type == EXNOR) {
        z = a->c0[net->in[0]->n];
        o = a->c1[net->in[0]->n];
        for (int i = 1; i < net->n_in; i++) {
            int id = net->in[i]->n;
            double nz = z * a->c0[id] + o * a->c1[id];
            double no = z * a->c1[id] + o * a->c0[id];
            z = nz; o = no;
        }
        if (type == EXNOR) { double t = z; z = o; o = t; }
    } else { /* BUF, FOUT, INV */
        z = a->c0[net->in[0]->n];
        o = a->c1[net->in[0]->n];
        if (type == INV) { double t = z; z = o; o = t; }
    }
    *out0 = z;
    *out1 = o;
}

static int IsTreeGate(int type)
{
    return type == BUF || type == INV || type == FOUT || type == AND || type == NAND ||
           type == OR || type == NOR || type == EXOR || type == EXNOR;
}

/* 分岐しない信号：ちょうど1つのゲートだけを駆動し、POではない */
static int IsSingleFanout(const NLIST* net, const Analysis* a)
{
    return net->n_out == 1 && !a->is_po[net->n];
}

static void ComputePiOnlyTree(Analysis* a)
{
    for (int k = 0; k < n_net; k++) {
        NLIST* net = &nl[a->order[k]];
        int id = net->n;
        if (net->type == IN) {
            a->pi_only_tree[id] = 1; a->tree_pi_count[id] = 1; a->depth[id] = 0; a->c0[id] = 1; a->c1[id] = 1;
            continue;
        }
        int ok = IsTreeGate(net->type) && net->n_in > 0;
        int pi_count = 0, depth = 0;
        for (int i = 0; ok && i < net->n_in; i++) {
            NLIST* in = net->in[i];
            if (!IsSingleFanout(in, a) || !a->pi_only_tree[in->n]) { ok = 0; break; }
            pi_count += a->tree_pi_count[in->n];
            if (a->depth[in->n] + 1 > depth) depth = a->depth[in->n] + 1;
        }
        a->pi_only_tree[id] = (char)ok;
        if (ok) {
            a->tree_pi_count[id] = pi_count;
            a->depth[id] = depth;
            CombineCounts(net, a, &a->c0[id], &a->c1[id]);
        }
    }
}

/* target_pi から、分岐せず pi_only_tree のまま進める最後の信号（そのPIを含む極大の木の根）を返す。 */
static const NLIST* TreeRoot(const NLIST* target_pi, const Analysis* a)
{
    const NLIST* current_signal = target_pi;
    while (IsSingleFanout(current_signal, a)) {
        const NLIST* next_gate = current_signal->out[0];
        if (!a->pi_only_tree[next_gate->n]) break;
        current_signal = next_gate;
    }
    return current_signal;
}

static int Classify(const NLIST* target_pi, const Analysis* a, const NLIST** tree_root)
{
    *tree_root = NULL;
    if (!IsSingleFanout(target_pi, a)) return CLASS_IMMEDIATE;
    const NLIST* root = TreeRoot(target_pi, a);
    *tree_root = root;
    if (root == target_pi) return CLASS_INTERNAL;
    return a->tree_pi_count[root->n] >= 2 ? CLASS_MERGE : CLASS_SINGLE;
}

/* ---- 厳密なMFFC（後支配木）による数え直し ---- */

/* 後支配木での最も近い共通祖先。仮想の出力端 sink（深さ0）を木の根とする。 */
static int PdomIntersect(const int* ipdom, const int* pd_depth, int x, int y)
{
    while (x != y) {
        if (pd_depth[x] > pd_depth[y]) x = ipdom[x];
        else if (pd_depth[y] > pd_depth[x]) y = ipdom[y];
        else { x = ipdom[x]; y = ipdom[y]; }
    }
    return x;
}

/* 出力側から順に ipdom[u]（u から外部出力へ向かう全ての道が必ず通る最初の信号。なければ sink）を求める。 */
static void ComputePostDominators(const Analysis* a, int sink, int* ipdom, int* pd_depth)
{
    ipdom[sink] = sink;
    pd_depth[sink] = 0;
    for (int k = n_net - 1; k >= 0; k--) {
        int u = a->order[k];
        int idom = -1;
        for (int j = 0; j < nl[u].n_out; j++) {
            int v = nl[u].out[j]->n;
            idom = idom < 0 ? v : PdomIntersect(ipdom, pd_depth, idom, v);
        }
        if (a->is_po[u]) idom = idom < 0 ? sink : PdomIntersect(ipdom, pd_depth, idom, sink);
        if (idom < 0) idom = sink; /* どこにも届かない信号 */
        ipdom[u] = idom;
        pd_depth[u] = pd_depth[idom] + 1;
    }
}

/* closed[u] = u の入力側の全信号が u の後支配木の部分木に入る。
 * 入力側の信号集合の後支配木での最小共通祖先が u 自身になることと同値で、入力→出力の順に1回で求まる。 */
static void ComputeClosedRoots(const Analysis* a, const int* ipdom, const int* pd_depth, char* closed)
{
    int* cone_lca = xcalloc((size_t)n_net, sizeof(int));
    for (int k = 0; k < n_net; k++) {
        int u = a->order[k];
        int cur = u;
        for (int i = 0; i < nl[u].n_in; i++) cur = PdomIntersect(ipdom, pd_depth, cur, cone_lca[nl[u].in[i]->n]);
        cone_lca[u] = cur;
        closed[u] = (char)(cur == u);
    }
    free(cone_lca);
}

/* 厳密なMFFCでの数え直し。戻り値は領域に入るPI数が2以上のPIの数。 */
static int ReportMffc(const Analysis* a, const char* name, int tree_merge, int list_roots, int list_pis)
{
    int sink = n_net;
    int* ipdom = xcalloc((size_t)n_net + 1, sizeof(int));
    int* pd_depth = xcalloc((size_t)n_net + 1, sizeof(int));
    char* closed = xcalloc((size_t)n_net, 1);
    int* region_pi = xcalloc((size_t)n_net, sizeof(int));
    int* top_of = xcalloc((size_t)(n_pi ? n_pi : 1), sizeof(int));
    ComputePostDominators(a, sink, ipdom, pd_depth);
    ComputeClosedRoots(a, ipdom, pd_depth, closed);

    for (int i = 0; i < n_pi; i++) {
        int top = pi[i]->n; /* PI自身は常に closed */
        for (int cur = ipdom[top]; cur != sink; cur = ipdom[cur]) {
            if (closed[cur]) top = cur;
        }
        top_of[i] = top;
        region_pi[top]++;
    }
    int merge_pi = 0, regions = 0, max_region = 0;
    for (int i = 0; i < n_pi; i++) {
        int count = region_pi[top_of[i]];
        if (count >= 2) merge_pi++;
        if (list_pis) printf("#pi,%s,%s,%s,%d\n", name, pi[i]->name, nl[top_of[i]].name, count);
    }
    for (int i = 0; i < n_net; i++) {
        if (region_pi[i] < 2) continue;
        regions++;
        if (region_pi[i] > max_region) max_region = region_pi[i];
        if (list_roots) printf("#root,%s,%s,%d\n", name, nl[i].name, region_pi[i]);
    }
    if (merge_pi < tree_merge) fprintf(stderr, "%s: mffc count %d < tree count %d (unexpected)\n", name, merge_pi, tree_merge);
    printf("%s,%d,%d,%d,%.1f,%d,%d\n", name, n_pi, tree_merge, merge_pi,
           n_pi ? 100.0 * merge_pi / n_pi : 0.0, regions, max_region);
    free(ipdom); free(pd_depth); free(closed); free(region_pi); free(top_of);
    return merge_pi;
}

static const char* BaseName(const char* path)
{
    const char* slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static void Usage(const char* prog)
{
    fprintf(stderr,
            "usage: %s [-mffc] [-roots] [-pis] [-header] <netlist.v>...\n"
            "  -mffc    count with exact MFFCs (internal branch/reconvergence allowed)\n"
            "  -roots   list each tree root with >=2 PIs (name, PIs, depth, |C0|, |C1|)\n"
            "  -pis     list each PI with its class and tree root\n"
            "  -header  print the CSV header line before the first circuit\n"
            "Output (one CSV line per circuit):\n"
            "  circuit,pi,immediate,single,internal,merge,merge_pct,roots,max_cube_set\n"
            "Output with -mffc:\n"
            "  circuit,pi,tree_merge,mffc_merge,mffc_merge_pct,regions,max_region_pi\n",
            prog);
}

static int AnalyzeCircuit(char* path, int list_roots, int list_pis, int mffc)
{
    read_nl(path);
    for (int i = 0; i < n_net; i++) {
        if (nl[i].type == DFF || nl[i].type == RDFF || nl[i].type == DFFS || nl[i].type == RDFFS) {
            fprintf(stderr, "%s: contains flip-flops; use the full-scan (_C) netlist\n", path);
            free_netlist();
            return 0;
        }
    }
    Analysis a = {
        .order = xcalloc((size_t)n_net, sizeof(int)),
        .pi_only_tree = xcalloc((size_t)n_net, 1),
        .tree_pi_count = xcalloc((size_t)n_net, sizeof(int)),
        .depth = xcalloc((size_t)n_net, sizeof(int)),
        .c0 = xcalloc((size_t)n_net, sizeof(double)),
        .c1 = xcalloc((size_t)n_net, sizeof(double)),
        .is_po = xcalloc((size_t)n_net, 1),
    };
    int ok = TopologicalOrder(a.order);
    if (!ok) fprintf(stderr, "%s: combinational loop detected\n", path);
    for (int i = 0; ok && i < n_po; i++) {
        /* PO が分岐する場合 read_nl は po[] を FOUT に付け替えるので、元の幹も PO として扱う */
        const NLIST* p = po[i];
        a.is_po[p->n] = 1;
        if (p->type == FOUT) a.is_po[p->in[0]->n] = 1;
    }
    if (ok) {
        ComputePiOnlyTree(&a);
        const char* name = BaseName(path);
        int count[CLASS_COUNT] = { 0 };
        for (int i = 0; i < n_pi; i++) {
            const NLIST* root;
            int c = Classify(pi[i], &a, &root);
            count[c]++;
            if (list_pis && !mffc) {
                printf("#pi,%s,%s,%s,%s\n", name, pi[i]->name, kClassName[c], root ? root->name : "");
            }
        }
        if (mffc) {
            ReportMffc(&a, name, count[CLASS_MERGE], list_roots, list_pis);
            goto done;
        }
        int roots = 0;
        double max_set = 0.0;
        for (int i = 0; i < n_net; i++) {
            const NLIST* net = &nl[i];
            if (!a.pi_only_tree[i] || net->type == IN || a.tree_pi_count[i] < 2) continue;
            if (IsSingleFanout(net, &a) && a.pi_only_tree[net->out[0]->n]) continue; /* 極大でない */
            roots++;
            if (a.c0[i] > max_set) max_set = a.c0[i];
            if (a.c1[i] > max_set) max_set = a.c1[i];
            if (list_roots) {
                printf("#root,%s,%s,%d,%d,%.0f,%.0f\n", name, net->name, a.tree_pi_count[i], a.depth[i], a.c0[i], a.c1[i]);
            }
        }
        printf("%s,%d,%d,%d,%d,%d,%.1f,%d,%.0f\n", name, n_pi,
               count[CLASS_IMMEDIATE], count[CLASS_SINGLE], count[CLASS_INTERNAL], count[CLASS_MERGE],
               n_pi ? 100.0 * count[CLASS_MERGE] / n_pi : 0.0, roots, max_set);
    }
done:
    free(a.order); free(a.pi_only_tree); free(a.tree_pi_count); free(a.depth); free(a.c0); free(a.c1); free(a.is_po);
    free_netlist();
    return ok;
}

int main(int argc, char** argv)
{
    int list_roots = 0, list_pis = 0, header = 0, mffc = 0, files = 0, failed = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-roots") == 0) list_roots = 1;
        else if (strcmp(argv[i], "-pis") == 0) list_pis = 1;
        else if (strcmp(argv[i], "-header") == 0) header = 1;
        else if (strcmp(argv[i], "-mffc") == 0) mffc = 1;
        else if (argv[i][0] == '-') { Usage(argv[0]); return 2; }
    }
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-') continue;
        if (header && files == 0) {
            printf(mffc ? "circuit,pi,tree_merge,mffc_merge,mffc_merge_pct,regions,max_region_pi\n"
                        : "circuit,pi,immediate,single,internal,merge,merge_pct,roots,max_cube_set\n");
        }
        files++;
        /* read_nl() は1プロセスで1回だけ呼ぶ前提の作り（内部の静的領域を再初期化しない）なので、
           回路ごとに子プロセスで読む。出力順は引数順のまま。 */
        fflush(stdout);
        pid_t child = fork();
        if (child < 0) { perror("fork"); return 2; }
        if (child == 0) {
            int ok = AnalyzeCircuit(argv[i], list_roots, list_pis, mffc);
            fflush(stdout);
            _exit(ok ? 0 : 1);
        }
        int status = 0;
        if (waitpid(child, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            fprintf(stderr, "%s: analysis failed\n", argv[i]);
            failed = 1;
        }
    }
    if (files == 0) { Usage(argv[0]); return 2; }
    return failed ? 1 : 0;
}
