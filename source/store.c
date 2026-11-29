#include "store.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dupstr(const char *s) {
    size_t n = strlen(s ? s : "") + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s ? s : "", n);
    return p;
}

static void copy_to(char *dst, size_t n, const char *src) {
    snprintf(dst, n, "%s", src ? src : "");
}

static void defaults(Settings *st) {
    memset(st, 0, sizeof *st);
    st->view = VIEW_GRID; st->sort = SORT_NAME; st->desc = false;
    copy_to(st->rom_root, sizeof st->rom_root, "sdmc:/roms");
    st->show_art = true; st->auto_update = true;
}

static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 4 * 1024 * 1024) { fclose(f); return NULL; }
    char *buf = malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t r = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[r] = 0;
    return buf;
}

static cJSON *load_json(const Store *s, const char *name) {
    char path[160];
    snprintf(path, sizeof path, "%s/%s", s->dir, name);
    char *txt = read_all(path);
    if (!txt) return NULL;
    cJSON *j = cJSON_Parse(txt);
    free(txt);
    return j;
}

/* Takes ownership of j. */
static bool save_json(const Store *s, const char *name, cJSON *j) {
    if (!j) return false;
    char *txt = cJSON_Print(j);
    cJSON_Delete(j);
    if (!txt) return false;
    char path[160], tmp[170];
    snprintf(path, sizeof path, "%s/%s", s->dir, name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { free(txt); return false; }
    size_t len = strlen(txt);
    bool ok = fwrite(txt, 1, len, f) == len;
    ok = (fclose(f) == 0) && ok;
    free(txt);
    if (!ok) { remove(tmp); return false; }
    remove(path); /* newlib rename does not overwrite on FAT */
    if (rename(tmp, path) != 0) { remove(tmp); return false; }
    return true;
}

static int find_inst(const Store *s, const char *id) {
    for (int i = 0; i < s->n_inst; i++)
        if (strcmp(s->inst[i].id, id) == 0) return i;
    return -1;
}

static int find_fav(const Store *s, const char *id) {
    for (int i = 0; i < s->n_fav; i++)
        if (strcmp(s->fav[i], id) == 0) return i;
    return -1;
}

static int find_custom(const Store *s, const char *id) {
    for (int i = 0; i < s->n_cus; i++)
        if (strcmp(s->cus[i].id, id) == 0) return i;
    return -1;
}

static void free_inst(InstRec *r) {
    free(r->id); free(r->url); free(r->path); free(r->date);
}

static void load_installed(Store *s) {
    cJSON *j = load_json(s, "installed.json");
    if (!j) return;
    if (cJSON_IsObject(j)) {
        for (cJSON *e = j->child; e; e = e->next) {
            if (!e->string || !cJSON_IsObject(e)) continue;
            cJSON *u = cJSON_GetObjectItem(e, "url");
            cJSON *p = cJSON_GetObjectItem(e, "path");
            cJSON *d = cJSON_GetObjectItem(e, "date");
            if (!cJSON_IsString(u) || !cJSON_IsString(p)) continue;
            store_set_installed(s, e->string, u->valuestring, p->valuestring,
                                cJSON_IsString(d) ? d->valuestring : "");
        }
    }
    cJSON_Delete(j);
}

static void load_favorites(Store *s) {
    cJSON *j = load_json(s, "favorites.json");
    if (!j) return;
    if (cJSON_IsArray(j)) {
        cJSON *e;
        cJSON_ArrayForEach(e, j)
            if (cJSON_IsString(e) && find_fav(s, e->valuestring) < 0) store_toggle_fav(s, e->valuestring);
    }
    cJSON_Delete(j);
}

static void load_custom(Store *s) {
    cJSON *j = load_json(s, "custom_sources.json");
    if (!j) return;
    if (cJSON_IsArray(j)) {
        cJSON *e;
        cJSON_ArrayForEach(e, j) {
            cJSON *id = cJSON_GetObjectItem(e, "id");
            cJSON *nm = cJSON_GetObjectItem(e, "name");
            cJSON *ur = cJSON_GetObjectItem(e, "url");
            if (cJSON_IsString(id) && cJSON_IsString(nm) && cJSON_IsString(ur))
                store_add_custom(s, id->valuestring, nm->valuestring, ur->valuestring);
        }
    }
    cJSON_Delete(j);
}

static void load_settings(Store *s) {
    cJSON *j = load_json(s, "settings.json");
    if (!j) return;
    if (cJSON_IsObject(j)) {
        Settings *st = &s->set;
        cJSON *v;
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(j, "view")))
            st->view = v->valueint == VIEW_LIST ? VIEW_LIST : VIEW_GRID;
        if (cJSON_IsNumber(v = cJSON_GetObjectItem(j, "sort")))
            st->sort = (v->valueint == SORT_DEV || v->valueint == SORT_DATE || v->valueint == SORT_RATING) ? (SortKey)v->valueint : SORT_NAME;
        if (cJSON_IsBool(v = cJSON_GetObjectItem(j, "desc"))) st->desc = cJSON_IsTrue(v);
        if (cJSON_IsString(v = cJSON_GetObjectItem(j, "rom_root")) && v->valuestring[0] &&
            strlen(v->valuestring) < sizeof st->rom_root)
            copy_to(st->rom_root, sizeof st->rom_root, v->valuestring);
        if (cJSON_IsBool(v = cJSON_GetObjectItem(j, "show_art"))) st->show_art = cJSON_IsTrue(v);
        if (cJSON_IsBool(v = cJSON_GetObjectItem(j, "auto_update"))) st->auto_update = cJSON_IsTrue(v);
        v = cJSON_GetObjectItem(j, "disabled");
        if (cJSON_IsArray(v)) {
            cJSON *e;
            cJSON_ArrayForEach(e, v)
                if (cJSON_IsString(e) && strlen(e->valuestring) < sizeof st->disabled[0])
                    store_set_src_enabled(s, e->valuestring, false);
        }
    }
    cJSON_Delete(j);
}

void store_init(Store *s, const char *dir) {
    memset(s, 0, sizeof *s);
    copy_to(s->dir, sizeof s->dir, dir);
    defaults(&s->set);
    load_installed(s);
    load_favorites(s);
    load_custom(s);
    load_settings(s);
}

void store_free(Store *s) {
    for (int i = 0; i < s->n_inst; i++) free_inst(&s->inst[i]);
    free(s->inst);
    for (int i = 0; i < s->n_fav; i++) free(s->fav[i]);
    free(s->fav);
    free(s->cus);
    memset(s, 0, sizeof *s);
}

bool store_save_installed(const Store *s) {
    cJSON *o = cJSON_CreateObject();
    if (!o) return false;
    for (int i = 0; i < s->n_inst; i++) {
        cJSON *e = cJSON_AddObjectToObject(o, s->inst[i].id);
        if (!e) { cJSON_Delete(o); return false; }
        cJSON_AddStringToObject(e, "url", s->inst[i].url);
        cJSON_AddStringToObject(e, "path", s->inst[i].path);
        cJSON_AddStringToObject(e, "date", s->inst[i].date);
    }
    return save_json(s, "installed.json", o);
}

bool store_save_favorites(const Store *s) {
    cJSON *a = cJSON_CreateArray();
    if (!a) return false;
    for (int i = 0; i < s->n_fav; i++) cJSON_AddItemToArray(a, cJSON_CreateString(s->fav[i]));
    return save_json(s, "favorites.json", a);
}

bool store_save_settings(const Store *s) {
    const Settings *st = &s->set;
    cJSON *o = cJSON_CreateObject();
    if (!o) return false;
    cJSON_AddNumberToObject(o, "view", st->view);
    cJSON_AddNumberToObject(o, "sort", st->sort);
    cJSON_AddBoolToObject(o, "desc", st->desc);
    cJSON_AddStringToObject(o, "rom_root", st->rom_root);
    cJSON_AddBoolToObject(o, "show_art", st->show_art);
    cJSON_AddBoolToObject(o, "auto_update", st->auto_update);
    cJSON *d = cJSON_AddArrayToObject(o, "disabled");
    for (int i = 0; d && i < st->n_disabled; i++) cJSON_AddItemToArray(d, cJSON_CreateString(st->disabled[i]));
    return save_json(s, "settings.json", o);
}

bool store_save_custom(const Store *s) {
    cJSON *a = cJSON_CreateArray();
    if (!a) return false;
    for (int i = 0; i < s->n_cus; i++) {
        cJSON *e = cJSON_CreateObject();
        if (!e) continue;
        cJSON_AddStringToObject(e, "id", s->cus[i].id);
        cJSON_AddStringToObject(e, "name", s->cus[i].name);
        cJSON_AddStringToObject(e, "url", s->cus[i].url);
        cJSON_AddItemToArray(a, e);
    }
    return save_json(s, "custom_sources.json", a);
}

const InstRec *store_installed(const Store *s, const char *id) {
    int i = find_inst(s, id);
    return i < 0 ? NULL : &s->inst[i];
}

void store_set_installed(Store *s, const char *id, const char *url, const char *path, const char *date) {
    int i = find_inst(s, id);
    if (i >= 0) {
        InstRec *r = &s->inst[i];
        char *nu = dupstr(url), *np = dupstr(path), *nd = dupstr(date);
        free(r->url); free(r->path); free(r->date);
        r->url = nu; r->path = np; r->date = nd;
        return;
    }
    InstRec *n = realloc(s->inst, sizeof(InstRec) * (size_t)(s->n_inst + 1));
    if (!n) return;
    s->inst = n;
    InstRec *r = &s->inst[s->n_inst++];
    r->id = dupstr(id); r->url = dupstr(url); r->path = dupstr(path); r->date = dupstr(date);
}

void store_remove_installed(Store *s, const char *id) {
    int i = find_inst(s, id);
    if (i < 0) return;
    free_inst(&s->inst[i]);
    memmove(&s->inst[i], &s->inst[i + 1], sizeof(InstRec) * (size_t)(s->n_inst - i - 1));
    s->n_inst--;
}

bool store_update_available(const Store *s, const Game *g) {
    const InstRec *r = store_installed(s, g->id);
    return r && strcmp(r->url, g->url ? g->url : "") != 0;
}

bool store_is_fav(const Store *s, const char *id) { return find_fav(s, id) >= 0; }

void store_toggle_fav(Store *s, const char *id) {
    int i = find_fav(s, id);
    if (i >= 0) {
        free(s->fav[i]);
        memmove(&s->fav[i], &s->fav[i + 1], sizeof(char *) * (size_t)(s->n_fav - i - 1));
        s->n_fav--;
        return;
    }
    char **n = realloc(s->fav, sizeof(char *) * (size_t)(s->n_fav + 1));
    if (!n) return;
    s->fav = n;
    s->fav[s->n_fav] = dupstr(id);
    if (s->fav[s->n_fav]) s->n_fav++;
}

static int find_disabled(const Store *s, const char *src_id) {
    for (int i = 0; i < s->set.n_disabled; i++)
        if (strcmp(s->set.disabled[i], src_id) == 0) return i;
    return -1;
}

bool store_src_enabled(const Store *s, const char *src_id) { return find_disabled(s, src_id) < 0; }

void store_set_src_enabled(Store *s, const char *src_id, bool on) {
    Settings *st = &s->set;
    int i = find_disabled(s, src_id);
    if (on) {
        if (i < 0) return;
        memmove(st->disabled[i], st->disabled[i + 1], sizeof st->disabled[0] * (size_t)(st->n_disabled - i - 1));
        st->n_disabled--;
    } else if (i < 0 && st->n_disabled < 16 && strlen(src_id) < sizeof st->disabled[0]) {
        copy_to(st->disabled[st->n_disabled++], sizeof st->disabled[0], src_id);
    }
}

bool store_add_custom(Store *s, const char *id, const char *name, const char *url) {
    if (s->n_cus >= STORE_MAX_CUSTOM || find_custom(s, id) >= 0) return false;
    CustomSrc *n = realloc(s->cus, sizeof(CustomSrc) * (size_t)(s->n_cus + 1));
    if (!n) return false;
    s->cus = n;
    CustomSrc *c = &s->cus[s->n_cus++];
    memset(c, 0, sizeof *c);
    copy_to(c->id, sizeof c->id, id);
    copy_to(c->name, sizeof c->name, name);
    copy_to(c->url, sizeof c->url, url);
    return true;
}

void store_remove_custom(Store *s, const char *id) {
    int i = find_custom(s, id);
    if (i < 0) return;
    memmove(&s->cus[i], &s->cus[i + 1], sizeof(CustomSrc) * (size_t)(s->n_cus - i - 1));
    s->n_cus--;
}

static void default_path(const Store *s, const Game *g, char *out, size_t n) {
    snprintf(out, n, "%s/%s/%s", s->set.rom_root, g->sys ? g->sys : "", g->file ? g->file : "");
}

/* FAT is case-insensitive, so compare paths ASCII case-insensitively. */
static bool path_eq_ci(const char *a, const char *b) {
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return false;
    }
    return *a == *b;
}

static bool path_taken(const Store *s, const char *id, const char *path) {
    for (int i = 0; i < s->n_inst; i++)
        if (path_eq_ci(s->inst[i].path, path) && strcmp(s->inst[i].id, id) != 0) return true;
    return false;
}

int store_migrate(Store *s, const Catalog *c, FileExistsFn exists, const char *date) {
    int added = 0;
    for (int i = 0; i < c->count; i++) {
        const Game *g = &c->games[i];
        if (g->src != 0) continue; /* only the official catalog: v1.x never downloaded from other sources */
        if (!g->id || !g->url || !g->sys || !g->sys[0] || !g->file || !g->file[0]) continue;
        if (find_inst(s, g->id) >= 0) continue;
        char path[300];
        default_path(s, g, path, sizeof path);
        if (exists(path) && !path_taken(s, g->id, path)) {
            store_set_installed(s, g->id, g->url, path, date);
            added++;
        }
    }
    return added;
}

/* with no record for id, a file already on disk is someone else's (never overwrite it) */
static bool path_busy(const Store *s, const char *id, const char *path, FileExistsFn exists) {
    return path_taken(s, id, path) || (exists && exists(path));
}

void store_rom_path(const Store *s, const Game *g, FileExistsFn exists, char *out, size_t n) {
    const InstRec *rec = store_installed(s, g->id);
    if (rec) { snprintf(out, n, "%s", rec->path); return; }
    default_path(s, g, out, n);
    if (!path_busy(s, g->id, out, exists)) return;
    char base[300];
    default_path(s, g, base, sizeof base);
    const char *slash = strrchr(base, '/');
    char *dot = strrchr(base, '.');
    size_t cut = (dot && slash && dot > slash) ? (size_t)(dot - base) : strlen(base);
    for (int k = 2; k < 10000; k++) {
        snprintf(out, n, "%.*s-%d%s", (int)cut, base, k, base + cut);
        if (!path_busy(s, g->id, out, exists)) return;
    }
}
