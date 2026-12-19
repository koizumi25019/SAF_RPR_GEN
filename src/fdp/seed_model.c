#define _POSIX_C_SOURCE 200809L
#include "fdp/seed_model.h"
#include "common/memory.h"
#include "io/file.h"
#include <stdlib.h>
#include <string.h>

#define SPACES " \t\r\n"
enum { BITS, FEEDBACK, TAPS, SCAN, ZERO, KEY_COUNT };
static const char* keys[] = {"bits", "feedback", "taps", "scan", "zero"};

static char* Trim(char* text)
{
    text += strspn(text, SPACES);
    size_t n = strlen(text);
    while (n && strchr(SPACES, text[n - 1])) text[--n] = 0;
    return text;
}

static char* NextLine(FILE* fp, char** buffer, size_t* capacity)
{
    while (getline(buffer, capacity, fp) >= 0) {
        (*buffer)[strcspn(*buffer, "#")] = 0;
        char* line = Trim(*buffer);
        if (*line) return line;
    }
    return NULL;
}

/* scanは空行も1行（全セル空欄）として返す。#から始まる行だけを読み飛ばす。 */
static char* NextScanLine(FILE* fp, char** buffer, size_t* capacity)
{
    while (getline(buffer, capacity, fp) >= 0) {
        if (*Trim(*buffer) == '#') continue;
        (*buffer)[strcspn(*buffer, "#")] = 0;
        return Trim(*buffer);
    }
    return NULL;
}

static bool ReadKeys(const char* path, char** values)
{
    FILE* fp = fopen(path, "r");
    if (!fp) return false;
    char *buffer = NULL, *line;
    size_t capacity = 0;
    while ((line = NextLine(fp, &buffer, &capacity))) {
        char* value = line + strcspn(line, SPACES);
        if (!*value) break;
        *value++ = 0;
        int key = 0;
        while (key < KEY_COUNT && strcmp(keys[key], line)) key++;
        if (key == KEY_COUNT || values[key]) break;
        values[key] = strdup(Trim(value));
        if (!values[key]) break;
    }
    bool ok = !line && feof(fp) && values[BITS] && values[FEEDBACK] && values[TAPS] && values[SCAN];
    free(buffer);
    fclose(fp);
    return ok;
}

static FILE* OpenRelative(const char* config, const char* name)
{
    const char* slash = strrchr(config, '/');
    size_t prefix = slash && *name != '/' ? (size_t)(slash - config + 1) : 0;
    char* path = allocMemory(prefix + strlen(name) + 1, 1);
    memcpy(path, config, prefix);
    strcpy(path + prefix, name);
    FILE* fp = NULL;
    if (!SamePath(path, opt.file.output.log) && !SamePath(path, opt.file.output.fdp) &&
        !SamePath(path, opt.file.output.seed_csv)) fp = fopen(path, "r");
    if (!fp) fprintf(stderr, "Invalid seed input path: %s\n", path);
    free(path);
    return fp;
}

static bool ParseStages(char* list, int width, mpz_t mask)
{
    char* rest;
    for (char* token = strtok_r(list, "_ ," SPACES, &rest); token;
         token = strtok_r(NULL, "_ ," SPACES, &rest)) {
        char* end;
        long stage = strtol(token, &end, 10);
        if (*end || stage < 1 || stage > width || mpz_tstbit(mask, stage - 1)) return false;
        mpz_setbit(mask, stage - 1);
    }
    return true;
}

static void FreeMasks(mpz_t* masks, int count)
{
    for (int i = 0; i < count; i++) mpz_clear(masks[i]);
    free(masks);
}

static bool ReadTaps(FILE* fp, int width, mpz_t** taps, int* channels)
{
    char *buffer = NULL, *line;
    size_t capacity = 0;
    while ((line = NextLine(fp, &buffer, &capacity))) {
        char* end;
        long index = strtol(line, &end, 10);
        char* colon = strchr(end, ':');  /* ASG出力には番号の後にラベルが付く場合がある */
        if (line == end || index != *channels || !colon) break;
        mpz_t* grown = realloc(*taps, (*channels + 1UL) * sizeof(mpz_t));
        if (!grown) break;
        *taps = grown;
        mpz_init(grown[index]);
        (*channels)++;
        if (!ParseStages(colon + 1, width, grown[index])) break;
    }
    bool ok = !line && feof(fp) && *channels > 0;
    free(buffer);
    return ok;
}

static void Combine(mpz_t out, mpz_t stages, mpz_t* state)
{
    mpz_set_ui(out, 0);
    for (mp_bitcnt_t i = mpz_scan1(stages, 0); i != (mp_bitcnt_t)-1; i = mpz_scan1(stages, i + 1))
        mpz_xor(out, out, state[i]);
}

static bool MapCell(SeedModel* model, bool* assigned, char* name, mpz_t tap, mpz_t* state)
{
    if (!strcmp(name, "-")) return true;  /* 空欄は不可。未使用枠は - かPO名で書く。 */
    for (int i = 0; i < n_pi; i++) {
        if (strcmp(name, pi[i]->name)) continue;
        if (assigned[i]) return false;
        assigned[i] = true;
        Combine(model->input_masks[i], tap, state);
        return true;
    }
    for (int i = 0; i < n_po; i++)
        if (!po[i]->n_out && !strcmp(name, po[i]->name)) return true;
    return false;
}

static bool ReadScan(FILE* fp, SeedModel* model, mpz_t feedback, mpz_t* taps, int channels)
{
    mpz_t* state = allocMemory(model->width, sizeof(mpz_t));
    for (int i = 0; i < model->width; i++) {
        mpz_init(state[i]);
        mpz_setbit(state[i], i);
    }
    bool* assigned = allocMemory(n_pi, sizeof(bool));
    mpz_t next;
    mpz_init(next);
    char *buffer = NULL, *line;
    size_t capacity = 0;
    bool ok = true;
    while (ok && (line = NextScanLine(fp, &buffer, &capacity))) {
        for (int i = 0; i < channels; i++) {
            char* comma = strchr(line, ',');
            if (comma) *comma = 0;
            if ((comma != NULL) != (i + 1 < channels) ||
                !MapCell(model, assigned, Trim(line), taps[i], state)) {
                ok = false;
                break;
            }
            if (comma) line = comma + 1;
        }
        /* 行0では初期状態を観測。全列の処理後に1回シフトする。 */
        Combine(next, feedback, state);
        for (int i = model->width - 1; i > 0; i--) mpz_swap(state[i], state[i - 1]);
        mpz_swap(state[0], next);
    }
    for (int i = 0; i < n_pi; i++) if (!assigned[i]) ok = false;
    free(assigned);
    free(buffer);
    mpz_clear(next);
    FreeMasks(state, model->width);
    return ok && feof(fp);
}

void SeedModelFree(SeedModel* model)
{
    FreeMasks(model->input_masks, n_pi);
    mpz_clear(model->population);
}

bool SeedModelRead(SeedModel* model, const char* path)
{
    char* values[KEY_COUNT] = {0};
    mpz_t feedback;
    mpz_init(feedback);
    mpz_t* taps = NULL;
    int channels = 0;
    bool ok = false;
    FILE *tap_file = NULL, *scan_file = NULL;
    if (!ReadKeys(path, values)) goto done;
    char* end;
    long width = strtol(values[BITS], &end, 10);
    if (*end || width < 1 || width > 4096) goto done;
    model->width = (int)width;
    if (!ParseStages(values[FEEDBACK], model->width, feedback) || !mpz_sgn(feedback)) goto done;
    model->exclude_zero = !values[ZERO] || !strcmp(values[ZERO], "exclude");
    if (!model->exclude_zero && strcmp(values[ZERO], "include")) goto done;
    model->timeout_seconds = opt.solver_timeout;
    tap_file = OpenRelative(path, values[TAPS]);
    scan_file = OpenRelative(path, values[SCAN]);
    if (!tap_file || !scan_file || !ReadTaps(tap_file, model->width, &taps, &channels)) goto done;
    mpz_init(model->population);
    mpz_setbit(model->population, model->width);
    if (model->exclude_zero) mpz_sub_ui(model->population, model->population, 1);
    model->input_masks = allocMemory(n_pi, sizeof(mpz_t));
    for (int i = 0; i < n_pi; i++) mpz_init(model->input_masks[i]);
    ok = ReadScan(scan_file, model, feedback, taps, channels);
    if (!ok) SeedModelFree(model);
done:
    if (!ok) fprintf(stderr, "Invalid seed model, scan or taps: %s\n", path);
    if (tap_file) fclose(tap_file);
    if (scan_file) fclose(scan_file);
    FreeMasks(taps, channels);
    mpz_clear(feedback);
    for (int i = 0; i < KEY_COUNT; i++) free(values[i]);
    return ok;
}
