/* Library (filters, sort, a grid), Search (the field, suggestions, results), and sign-in. */
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "phone/phone.h"
#include "ui/img.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/store.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/orbs.h"
#include "core/coll.h"
#include <math.h>
#include <sys/statvfs.h>

/* ---- Library ---- */
/* the same as the TV's: All, Movies, Series, In progress, Watched, Not watched (each with its count), four orders
   (recently added, recently watched, A-Z, newest), then Downloads: what is kept on the phone */
#define LNF 7
static const char *LF_LB[LNF] = { "All", "Movies", "Series", "In progress", "Watched", "Not watched", "Collections" };
static const int LF_ORD[LNF] = { 0, 5, 1, 2, 3, 4, 6 }; /* as shown: All, Not watched, then Movies, Series, In progress, Watched */
static void lib_filter(int a, int b);
static void lib_pick(int pos, int b) { lib_filter(LF_ORD[pos], b); }
static const char *LS_KEY[4] = { "added", "watched", "az", "year" };
static const char *LS_LB[4] = { "Recently added", "Recently watched", "A\xe2\x80\x93Z", "Newest" };
typedef struct { Item it; double added, seen; int year, cw, done; } LibIt;
static struct { LibIt *all; int nall; ItemList shown; unsigned lib; int filter, fi, counts[LNF]; Scroll v; Timer1 sw; int swDir; char lbl[LNF][64]; } L;
static double iso_ms(const cJSON *v) {
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring) { struct tm tm; memset(&tm, 0, sizeof tm); int ms = 0;
    if (sscanf(v->valuestring, "%d-%d-%dT%d:%d:%d.%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec, &ms) >= 6) { tm.tm_year -= 1900; tm.tm_mon -= 1; return (double)timegm(&tm) * 1000 + ms; } }
  return 0;
}
static int lib_sort_key(void) { const char *k = store_get("libSort", "added"); for (int i = 0; i < 4; i++) if (!strcmp(k, LS_KEY[i])) return i; return 0; }
static int lpass(const LibIt *o, int f) { switch (f) { case 0: return 1; case 1: return !strcmp(o->it.type, "movie"); case 2: return !strcmp(o->it.type, "series"); case 3: return o->cw; case 4: return o->done; case 5: return !o->done && !o->cw; default: return 0; } } /* (Downloads: none kept yet) */
/* the collections the Library's titles are in: one card each (its poster, its name), once its details are in and it
   has two titles or more; made again whenever more is known (as the TV's) */
static ItemList LC; static unsigned lcVer = ~0u, lcLib = ~0u;
static void lib_colls(void) {
  if (lcVer == coll_version() && lcLib == L.lib) return; lcVer = coll_version(); lcLib = L.lib; itemlist_clear(&LC); LC.items = calloc(64, sizeof(Item)); int asks = 0;
  for (int j = 0; j < L.nall && LC.n < 64; j++) { const Item *o = &L.all[j].it; char key[24]; const char *nm; if (coll_of(o->type, o->id, key, sizeof key, &nm) != 1) continue;
    int dup = 0; char cid[64]; snprintf(cid, sizeof cid, "coll:%s", key); for (int k = 0; k < LC.n && !dup; k++) dup = !strcmp(LC.items[k].id, cid); if (dup) continue;
    int kn = asks < 8 ? coll_known(key) : 0; if (kn == 0) { asks++; continue; } if (kn < 0) continue; const Coll *c = coll_get(key); if (!c || c->n < 2) continue;
    Item *it = &LC.items[LC.n++]; memset(it, 0, sizeof *it); snprintf(it->type, sizeof it->type, "collection"); snprintf(it->id, sizeof it->id, "%s", cid); snprintf(it->name, sizeof it->name, "%s", c->name[0] ? c->name : nm);
    snprintf(it->poster, sizeof it->poster, "%s", c->poster[0] ? c->poster : o->poster); snprintf(it->background, sizeof it->background, "%s", c->backdrop[0] ? c->backdrop : o->background); snprintf(it->videoId, sizeof it->videoId, "%s", o->id); }
  L.counts[6] = LC.n; if (L.filter == 6) { itemlist_clear(&L.shown); L.shown.items = calloc(LC.n ? LC.n : 1, sizeof(Item)); L.shown.n = LC.n; memcpy(L.shown.items, LC.items, sizeof(Item) * LC.n); } }
static int g_lsk;
static int lcmp(const void *a, const void *b) { const LibIt *x = a, *y = b; double d;
  if (g_lsk == 2) return strcasecmp(x->it.name, y->it.name);
  if (g_lsk == 3 && y->year != x->year) return y->year - x->year;
  if (g_lsk == 1 && (d = y->seen - x->seen) != 0) return d > 0 ? 1 : -1;
  d = y->added - x->added; return d > 0 ? 1 : d < 0 ? -1 : 0; }
static void lib_build(void) {
  free(L.all); L.all = NULL; L.nall = 0; L.lib = lib_version(); cJSON *lib = store_node("lib");
  int cap = cJSON_IsObject(lib) ? cJSON_GetArraySize(lib) : 0; L.all = calloc(cap ? cap : 1, sizeof *L.all); const cJSON *x;
  if (cap) cJSON_ArrayForEach(x, lib) {
    if (js_bool(x, "removed", 0) || !js_str(x, "name", "")[0]) continue;
    LibIt *o = &L.all[L.nall++]; Item *it = &o->it; const cJSON *st = js_obj(x, "state");
    snprintf(it->id, sizeof it->id, "%s", js_str(x, "_id", "")); snprintf(it->type, sizeof it->type, "%s", !strcmp(js_str(x, "type", ""), "series") ? "series" : "movie");
    snprintf(it->name, sizeof it->name, "%s", js_str(x, "name", "")); snprintf(it->poster, sizeof it->poster, "%s", js_str(x, "poster", ""));
    snprintf(it->background, sizeof it->background, "%s", js_str(x, "background", "")); snprintf(it->logo, sizeof it->logo, "%s", js_str(x, "logo", ""));
    const char *vid = js_str(st, "video_id", ""); snprintf(it->videoId, sizeof it->videoId, "%s", *vid ? vid : it->id);
    o->year = atoi(js_str(x, "year", "")); if (!o->year) o->year = atoi(js_str(x, "releaseInfo", ""));
    o->added = iso_ms(cJSON_GetObjectItemCaseSensitive(x, "_ctime")); if (!o->added) o->added = iso_ms(cJSON_GetObjectItemCaseSensitive(x, "_mtime"));
    o->seen = iso_ms(cJSON_GetObjectItemCaseSensitive(st, "lastWatched"));
    CwInfo ci; o->cw = lib_cw_info(it, &ci) && ci.pct > 0.01f; if (o->cw) { it->progress = ci.pct; it->left = ci.leftMin; } o->done = lib_item_watched(it); }
  g_lsk = lib_sort_key(); qsort(L.all, L.nall, sizeof *L.all, lcmp);
  for (int f = 0; f < LNF; f++) { L.counts[f] = 0; for (int j = 0; j < L.nall; j++) if (lpass(&L.all[j], f)) L.counts[f]++; }
  itemlist_clear(&L.shown); L.shown.items = calloc(L.nall ? L.nall : 1, sizeof(Item)); L.shown.n = 0;
  for (int j = 0; j < L.nall; j++) if (lpass(&L.all[j], L.filter)) L.shown.items[L.shown.n++] = L.all[j].it;
  lcVer = ~0u; lib_colls(); /* (the collections: their own cards) */
}
static int lf_pos(int f) { for (int p = 0; p < LNF; p++) if (LF_ORD[p] == f) return p; return 0; }
static void lib_filter(int a, int b) { (void)b; if (a == L.filter) return; L.swDir = lf_pos(a) > lf_pos(L.filter) ? 1 : -1; /* (from the chip's side as shown) */ L.filter = a; L.v.pos = 0; lib_build(); timer_start(&L.sw, 0.34f); } /* the grid slides in from the chip's side */
static void sort_pick(int i) { if (i < 0 || i > 3) return; store_set("libSort", LS_KEY[i]); lib_build(); timer_start(&L.sw, 0.34f); L.swDir = 0; }
static void sort_act(int a, int b) { (void)a; (void)b; const char *o[4]; for (int i = 0; i < 4; i++) o[i] = T(LS_LB[i]); choices_open(T("Order"), o, 4, lib_sort_key(), sort_pick); }
static void lib_focus(int a, int i) { (void)a; L.fi = i; if (i >= 0 && i < L.shown.n) { accent_tint_fetch(L.shown.items[i].id, L.shown.items[i].poster, L.shown.items[i].logo); ph_logo_ahead(&L.shown.items[i]); } }
static void lib_enter(const void *p) { (void)p; bg_clear(); extern int app_entered_by_swipe; if (!app_entered_by_swipe || !L.all || L.lib != lib_version()) lib_build(); L.sw.on = 0; } /* (swiped to: already built and on screen as it is) */
static void lib_tick(float dt) { timer_tick(&L.sw, dt); if (L.lib != lib_version()) lib_build(); else if (L.all) lib_colls(); }
static void lib_draw(void) {
  if (!L.all || L.lib != lib_version()) lib_build(); /* (drawn before it is entered: a page swiped in shows its titles, not an empty grid that fills on landing) */
  ph_drag(0, 0, SB_W, SB_H - INS_B - BAR_H, &L.v, 1); scroll_tick(&L.v);
  float y = INS_T + 200 - L.v.pos; int tb = ph_tablet(); /* (under the header) */
  float sk = L.sw.on ? ease_apply(EASE_OUT, timer_x(&L.sw)) : 1; gfx_opacity_push(0.2f + 0.8f * sk); gfx_offset_push(110 * L.swDir * (1 - sk), L.swDir ? 0 : 30 * (1 - sk));
  if (0) {}
  else if (tb && (!sb_signed_in() || !L.shown.n)) { float cy = y + fmaxf(220, (SB_H - y) * 0.3f); /* a tablet: in the middle, its sign over it */
    ph_empty(cy, !sb_signed_in() ? "ph_user" : "ph_lib", !sb_signed_in() ? T("Library") : L.nall ? T("Nothing here yet") : T("Your library is empty."), !sb_signed_in() ? T("Sign in to keep your Library and where you stopped, the same as on your TV.") : L.nall ? T("Try another filter") : NULL); y = cy + 330; }
  else if (!sb_signed_in()) text_draw_wrapped(T("Sign in to keep your Library and where you stopped, the same as on your TV."), PAD, y + 20, SB_W - 2 * PAD, 4, F_BODY, 500, TXT2, 0, ALIGN_START, 34);
  else if (!L.shown.n) text_draw_wrapped(L.nall ? T("Nothing here yet. Try another filter") : T("Your library is empty."), PAD, y + 20, SB_W - 2 * PAD, 3, F_BODY, 500, TXT2, 0, ALIGN_START, 34);
  else y += poster_grid(&L.shown, y, lib_focus, 0, L.fi);
  gfx_offset_pop(); gfx_opacity_pop();
  L.v.max = y + L.v.pos - (SB_H - INS_B - BAR_H - ctx_room()) + 30;
  if (L.v.max < 0) L.v.max = 0;
/* the header: the name large in the middle, under it a pill with how many and the order (a tap changes the order);
     scrolled, it gathers into a slim bar of glass with the name alone */
  /* a tablet: the name and the pill scroll away with the posters (under the chips, fading), the order comes onto the
     bar's line at its right, as an iPad's own pages keep their buttons in the bar */
  float tsc = tb ? L.v.pos : 0, tfa = tb ? 1 - clampf(L.v.pos / 120, 0, 1) : 1; if (tb) { ph_bar_trail("lib_sort", sort_act, clampf((L.v.pos - 70) / 90, 0, 1)); gfx_clip_push(0, INS_T - 8, SB_W, SB_H); gfx_opacity_push(tfa); }
  if (tfa > 0.01f) { float k = tb ? 0 : clampf(L.v.pos / 140, 0, 1); k = k * k * (3 - 2 * k); float hh = INS_T + 190 - 100 * k;
    (void)hh; phone_top_glass(INS_T, k); /* (as Home: only the status bar's soft edge; the name and the order button float on their own pills) */ /* the glass melts into the posters, no edge */
    float ty = INS_T + 30 - 14 * k - tsc, px = F_H1 + 10 - (F_H1 + 10 - TITLE_SMALL) * k;
    float libNameX, libGrpW; /* scrolled: the name in a pill of the bar's glass and the order button beside it, centred together */
    { float mw = SB_W - 2 * (PAD + 60 + 16); float fp = ph_fit_px(T("Library"), px, 900, -1.0f + 0.6f * k, mw);
      float ntw = text_width(T("Library"), (int)fp, 900, -1.0f + 0.6f * k), nth = text_line_height((int)fp); libGrpW = ntw + 2 * TITLE_PX;
      libNameX = SB_W / 2 - (ph_island_pages() ? 0 : (12 + 76) / 2.0f * k); /* (the island's: the name stays in the middle, under it) */ ph_island_name(T("Library"), "ph_lib"); ph_title_pill(libNameX - ntw / 2, ty + (text_line_height((int)px) - nth) / 2.0f, ntw, nth, k);
      gfx_opacity_push(ph_island_pages() ? 1 - k : 1); text_draw(T("Library"), libNameX, ty + (text_line_height((int)px) - text_line_height((int)fp)) / 2.0f, (int)fp, 900, TXT, -1.0f + 0.6f * k, mw, ALIGN_CENTER); gfx_opacity_pop(); } /* (clear of the order button beside it, in every language) */
    /* the order: a pill with the count under the name; scrolled, it gathers into a round button at the top right */
    char n[16], line[120]; snprintf(n, sizeof n, "%d", L.counts[0]); snprintf(line, sizeof line, "%s  \xc2\xb7  %s", T1("{n} titles", "n", n), T(LS_LB[lib_sort_key()]));
    float tw = text_width(line, F_SMALL, 700, 0), w0 = tw + 76, h0 = 54, x0 = SB_W / 2 - w0 / 2, y0 = INS_T + 108 - tsc;
    float d = 76, x1 = libNameX + libGrpW / 2 + 12, y1 = ty + text_line_height((int)px) / 2.0f - d / 2;
    float w = w0 + (d - w0) * k, h = h0 + (d - h0) * k, x = x0 + (x1 - x0) * k, py = y0 + (y1 - y0) * k;
    float pk = press_hv(x, py, w, h), sc = 1 - 0.05f * pk + 0.05f * phHv; gfx_scale_push(sc, sc, x + w / 2, py + h / 2);
    if (k < 0.99f) { gfx_opacity_push(1 - k); gfx_rrect(x, py, w, h, h / 2, WHITE_A(pk > 0 ? (int)(16 + 24 * pk) : 14)); gfx_ring(x, py, w, h, h / 2, 1, WHITE_A(30)); gfx_opacity_pop(); } ph_top_pill(x, py, w, h, k, pk); /* (scrolled: the same glass as the name's) */
    { float isz = 30 + 8 * k; icon_draw("lib_sort", x + (18 + (w / 2 - isz / 2 - 18) * k), py + h / 2 - isz / 2, isz, ACC2); }
    if (k < 0.6f) { gfx_opacity_push(1 - k / 0.6f); gfx_clip_push(x, py, w, h); text_draw(line, x + 56, py + h / 2 - text_line_height(F_SMALL) / 2.0f, F_SMALL, 700, WHITE_A(225), 0, 0, ALIGN_LEFT); gfx_clip_pop(); gfx_opacity_pop(); }
    gfx_scale_pop(); hit_act(x, py, w, h, sort_act, 0, 0); }
  if (tb) { gfx_opacity_pop(); gfx_clip_pop(); }
  ctx_row(lib_pick); for (int p = 0; p < LNF; p++) { int i = LF_ORD[p]; snprintf(L.lbl[p], sizeof L.lbl[p], "%s  %d", T(LF_LB[i]), L.counts[i]); ctx_add(L.lbl[p], i == L.filter); } ctx_pinned(); /* (the Library's filters stay put) */
}
/* the Library's sections for a tablet's sidebar: their names as shown, the one chosen, how many (once built) */
int ph_lib_section_n(void) { return LNF; }
const char *ph_lib_section(int p, int *on, char *count, int cap) { int i = LF_ORD[p]; *on = i == L.filter; if (L.all) snprintf(count, cap, "%d", L.counts[i]); else count[0] = 0; return T(LF_LB[i]); }
void ph_lib_section_go(int p) { if (p >= 0 && p < LNF) lib_filter(LF_ORD[p], 0); }
static int lib_key(int k) { if (k == K_OK && L.fi >= 0 && L.fi < L.shown.n) { app_open_item(&L.shown.items[L.fi]); return 1; } if (k == K_CH_UP) { scroll_top(&L.v); return 1; } if (k == K_BACK) { app_go(SCR_HOME, NULL, 1); return 1; } return 0; }
static const Item *lib_focused(void) { return L.fi >= 0 && L.fi < L.shown.n ? &L.shown.items[L.fi] : NULL; }
/* ---- Downloads: what is kept on the phone (the third tab): a card per film or episode alone, or per season (its
   episodes inside when open). A tap plays a finished one, pauses or goes on with one under way; swiped left it is
   deleted (a tick of the phone as it passes the point of no return); held, the stream it came from in full. Select
   picks several (a season's card: all its episodes) to delete at once ---- */
#include "core/best.h"
#include "screens/player.h"
#include "core/stremio.h"
#include <ctype.h>
#include <SDL2/SDL.h>
void pplat_haptic(void);
static Scroll dlV;
static void dl_settings_act(int a, int b);
static double dlIn; /* when the page came (the cards rise in one after the other) */
static void dl_enter(const void *p) { (void)p; bg_clear(); extern int app_entered_by_swipe; dlIn = app_entered_by_swipe ? app_now() - 10 : app_now(); } /* (swiped to: it was already on screen, no second entrance) */
int ph_dl_after_film(const Dl *d); const char *ph_dl_wait_word(const Dl *d);
#ifdef SB_MACOS
static const char *st_word(int st) { return st == DL_RUNNING ? T("Downloading") : st == DL_QUEUED ? (ph_dl_waiting_wifi() ? T("Waiting for Wi-Fi") : T("Waiting")) : st == DL_PAUSED ? T("Paused") : st == DL_FAILED ? T("Stopped: click to try again") : st == DL_CHOOSING ? T("Finding a stream") : st == DL_NOSTREAM ? T("No stream suits this Mac: click to try again") : st == DL_INPACK ? T("In the season\xe2\x80\x99s pack") : st == DL_DONE ? T("Downloaded") : ""; }
#else
static const char *st_word(int st) { return st == DL_RUNNING ? T("Downloading") : st == DL_QUEUED ? (ph_dl_waiting_wifi() ? T("Waiting for Wi-Fi") : T("Waiting")) : st == DL_PAUSED ? T("Paused") : st == DL_FAILED ? T("Stopped: tap to try again") : st == DL_CHOOSING ? T("Finding a stream") : st == DL_NOSTREAM ? ph_td("No stream suits this phone: tap to try again", "No stream suits this iPad: tap to try again") : st == DL_INPACK ? T("In the season\xe2\x80\x99s pack") : st == DL_DONE ? T("Downloaded") : ""; }
#endif
static void bytes_s(double b, char *o, size_t c) { if (b >= 1e9) snprintf(o, c, "%.1f GB", b / 1e9); else snprintf(o, c, "%.0f MB", b / 1e6); }
/* per card or row, by its key: its swipe, its shown numbers (read once a second: no digits racing), its eased bar */
typedef struct { char k[260]; Scroll s; float sx, sv; int drag, past, gone; double goneAt, readAt; float svPad; long long got, size, spd; int conns, nconns; Tween bar, paused, sel, pastT, lift; double fx0; int live; float ax, ay; int placed; } DlRow; /* ax, ay: a tablet's card where it is drawn, gliding to its place in the grid (in the page, not the screen) */
static DlRow DR[96]; static int nDR;
static DlRow *dr(const char *k) { for (int i = 0; i < nDR; i++) if (!strcmp(DR[i].k, k)) { DR[i].live = 1; return &DR[i]; }
  int f = nDR < 96 ? nDR++ : -1; if (f < 0) { for (int i = 0; i < 96; i++) if (!DR[i].live) { f = i; break; } if (f < 0) f = 0; }
  memset(&DR[f], 0, sizeof DR[f]); snprintf(DR[f].k, sizeof DR[f].k, "%s", k); DR[f].live = 1; return &DR[f]; }
static void dr_read(DlRow *r, long long got, long long size, long long spd, int force) { if (force || !r->readAt || app_now() - r->readAt > 1.0) { r->readAt = app_now(); r->got = got; r->size = size; r->spd = spd; r->conns = r->nconns; } }
/* the seasons shown open; what is picked in Select */
static char dlOpen[64][260]; static int nOpen;
static int is_open(const char *k) { for (int i = 0; i < nOpen; i++) if (!strcmp(dlOpen[i], k)) return 1; return 0; }
static void grp_key(const Dl *d, char *k, size_t c) { if (ph_dl_group_is_coll(d)) snprintf(k, c, "%s", d->group); else snprintf(k, c, "%s|%s", d->id, d->group); } /* (a collection's films: one group across their titles) */
static int selMode; static Tween selT; static char selK[128][110]; static int nSel;
static void sel_key(const Dl *d, char *k, size_t c) { snprintf(k, c, "%s|%s", d->id, d->vid); }
static int is_sel(const Dl *d) { char k[110]; sel_key(d, k, sizeof k); for (int i = 0; i < nSel; i++) if (!strcmp(selK[i], k)) return 1; return 0; }
static void sel_set(const Dl *d, int on) { char k[110]; sel_key(d, k, sizeof k); for (int i = 0; i < nSel; i++) if (!strcmp(selK[i], k)) { if (!on) { memmove(selK[i], selK[i + 1], (size_t)(nSel - i - 1) * sizeof selK[0]); nSel--; } return; } if (on && nSel < 128) snprintf(selK[nSel++], 110, "%s", k); }
static int same_grp(const Dl *a, const Dl *b) { return !strcmp(a->group, b->group) && (ph_dl_group_is_coll(a) || !strcmp(a->id, b->id)); }
static int grp_count(const Dl *d) { int n = 0; for (int j = 0; j < ph_dl_count(); j++) if (same_grp(ph_dl_get(j), d)) n++; return n; }
static int grp_all_sel(const Dl *d) { for (int j = 0; j < ph_dl_count(); j++) { const Dl *o = ph_dl_get(j); if (same_grp(o, d) && !is_sel(o)) return 0; } return 1; }
static void grp_sel(const Dl *d, int on) { for (int j = 0; j < ph_dl_count(); j++) { const Dl *o = ph_dl_get(j); if (same_grp(o, d)) sel_set(o, on); } }
/* deleting: the file, the engine's task and its part files, the entry; then "Deleted" */
static void del_vid(const char *id, const char *vid) { for (int j = ph_dl_count() - 1; j >= 0; j--) { const Dl *o = ph_dl_get(j); if (!strcmp(o->id, id) && !strcmp(o->vid, vid)) { ph_dl_remove(j); return; } } }
static void del_grp(const char *id, const char *g) { int cl = !strncmp(g, "coll:", 5); for (int j = ph_dl_count() - 1; j >= 0; j--) { const Dl *o = ph_dl_get(j); if ((cl || !strcmp(o->id, id)) && !strcmp(o->group, g)) ph_dl_remove(j); } }
static void tip_ok(int a, int b) { (void)a; (void)b; store_set("dlTipSeen", "true"); pplat_haptic_k(HK_PICK, 0.6f); }
static int dl_hold_ended(void);
static void dl_pause_act(int i, int b) { (void)b; if (dl_hold_ended()) return; ph_dl_retry(i); pplat_haptic_k(HK_PICK, 0.6f); } /* its own button: pause or go on */
static void dl_tap(int i, int b) { (void)b; const Dl *d = ph_dl_get(i); if (!d || dl_hold_ended()) return;
  if (selMode) { sel_set(d, !is_sel(d)); pplat_haptic_k(HK_PICK, 0.6f); return; }
  if (d->state == DL_DONE) ph_dl_play(i); else if ((d->state == DL_RUNNING || d->state == DL_QUEUED || d->state == DL_PAUSED) && d->url[0]) ph_dl_play_any(i); /* still coming: it plays now, from its stream */ else if (d->state == DL_INPACK) { for (int j = 0; j < ph_dl_count(); j++) { const Dl *o = ph_dl_get(j); if (j != i && !strcmp(o->url, d->url) && o->state == DL_DONE) { ph_dl_play(j); return; } } } else ph_dl_retry(i); }
static void grp_tap(int i, int b) { (void)b; const Dl *d = ph_dl_get(i); if (!d || dl_hold_ended()) return;
  if (selMode && b != 1) { grp_sel(d, !grp_all_sel(d)); pplat_haptic_k(HK_PICK, 0.8f); return; } /* (a season's card in Select: all its episodes) */
  char k[260]; grp_key(d, k, sizeof k); for (int q = 0; q < nOpen; q++) if (!strcmp(dlOpen[q], k)) { memmove(dlOpen[q], dlOpen[q + 1], (size_t)(nOpen - q - 1) * sizeof dlOpen[0]); nOpen--; return; } if (nOpen < 64) snprintf(dlOpen[nOpen++], 260, "%s", k); }
/* held: the stream it came from, in full */
static double dlHoldId = -1, dlHoldFired = -2, dlHoldAt;
static int dl_held(float x, float y, float w, float h) { if (selMode || !ph_pressed(x, y, w, h) || ph_dragging()) return 0; double id = ph_last_press(); if (id != dlHoldId) { dlHoldId = id; dlHoldAt = app_now(); }
  if (ph_right_click() && dlHoldFired != id) { dlHoldFired = id; ph_hold_mark(); pplat_haptic_k(HK_POP, 1); store_set("dlHoldSeen", "true"); store_set("dlTipSeen", "true"); return 1; }
  if (dlHoldFired != id) ph_hold_feel((float)((app_now() - dlHoldAt - 0.1) / 0.4)); /* ticks as it fills */
  if (app_now() - dlHoldAt > 0.5 && dlHoldFired != id) { dlHoldFired = id; pplat_haptic_k(HK_POP, 1); store_set("dlHoldSeen", "true"); store_set("dlTipSeen", "true"); return 1; } return 0; }
static int dl_hold_ended(void) { return dlHoldFired == ph_last_press(); }
#ifdef SB_MACOS
static void dl_info_open(int i);
static void dl_info_act(int i, int b) { (void)b; if (dl_hold_ended()) return; dl_info_open(i); }
#endif
/* ---- the stream in full: its poster and name, what it is at a glance (chips), then the addon's own words, the file ---- */
static int dlInfo = -1; static Scroll dliV;
/* words laid into a width, broken inside a word when one is longer than the line (file names): nothing runs out */
static int wrap_lines(const char *t, float w, int size, int weight, char out[][300], int max) { int n = 0; char cur[300] = ""; const char *p = t;
  while (*p && n < max) { const char *e = p; while (*e && *e != ' ' && *e != '\n') e++; char word[300]; snprintf(word, sizeof word, "%.*s", (int)(e - p), p);
    char tryb[600]; snprintf(tryb, sizeof tryb, "%s%s%s", cur, cur[0] ? " " : "", word);
    if (text_width(tryb, size, weight, 0) <= w) snprintf(cur, sizeof cur, "%s", tryb);
    else { if (cur[0]) { snprintf(out[n++], 300, "%s", cur); cur[0] = 0; if (n >= max) break; }
      while (text_width(word, size, weight, 0) > w && n < max) { int k = (int)strlen(word); while (k > 1) { char c2[300]; snprintf(c2, sizeof c2, "%.*s", k, word); if (text_width(c2, size, weight, 0) <= w) break; k--; } while (k > 1 && (word[k] & 0xC0) == 0x80) k--; /* (never inside a letter) */
        snprintf(out[n++], 300, "%.*s", k, word); memmove(word, word + k, strlen(word + k) + 1); }
      snprintf(cur, sizeof cur, "%s", word); }
    p = e; if (*p == ' ') p++; else if (*p == '\n') { if (n < max) { snprintf(out[n++], 300, "%s", cur); cur[0] = 0; } p++; } }
  if (cur[0] && n < max) snprintf(out[n++], 300, "%s", cur); return n; }
static float info_box(float x, float y, float w, const char *head, const char *body, int size, int weight, uint32_t col, int maxl, float lh) {
  static char L[40][300]; int n = wrap_lines(body, w - 48, size, weight, L, maxl < 40 ? maxl : 40); float h = (head ? 58 : 22) + n * lh + 20;
  gfx_rrect(x, y, w, h, 22, WHITE_A(10)); gfx_ring(x, y, w, h, 22, 1, WHITE_A(22)); gfx_clip_push(x, y, w, h);
  float yy = y + 22; if (head) { text_draw(head, x + 24, yy, F_TINY, 800, ACC2, 0.5f, w - 48, ALIGN_START); yy += 36; }
  for (int i = 0; i < n; i++) text_draw(L[i], x + 24, yy + i * lh, size, weight, col, 0, w - 48, ALIGN_START); gfx_clip_pop(); return h; }
/* Play on TV: a finished download, served from the phone (its menu when held; a button on it while a TV is connected) */
static void dl_cast_act(int i, int b) { (void)b; if (dl_hold_ended() && b != 1) return; if (b == 1) ph_sheet_close(); pplat_haptic_k(HK_TICK, 0.6f); ph_dl_cast(i); }
#ifdef SB_MACOS
static void dl_reveal_act(int i, int b) { (void)b; const Dl *d = ph_dl_get(i); if (!d || !d->file[0]) return; extern void macos_reveal_in_finder(const char *path); macos_reveal_in_finder(d->file); }
static void dli_close_act(int a, int b) { (void)a; (void)b; ph_sheet_close(); }
#endif
static int dliDelArmed; static double dliDelAt;
static void dli_gone(void) { dliDelArmed = 0; }
static void dl_del_act(int i, int b) {
  (void)b;
  const Dl *d = ph_dl_get(i);
  if (!d) { dliDelArmed = 0; ph_sheet_close(); return; }
  if (!dliDelArmed || app_now() - dliDelAt > 4.0) {
    dliDelArmed = 1;
    dliDelAt = app_now();
    pplat_haptic_k(HK_TICK, 0.5f);
    return;
  }
  dliDelArmed = 0;
  ph_dl_remove(i);
  dlInfo = -1;
  ph_sheet_close();
  toast(T("Deleted"), 1400, NULL);
  pplat_haptic();
}
static void dli_draw(float a) { const Dl *d = ph_dl_get(dlInfo); if (!d) { ph_sheet_close(); return; } float h = SB_H * 0.74f, y0 = sheet_panel(h, a), cw = SB_W - 2 * PAD;
  if (dliDelArmed && app_now() - dliDelAt > 4.0) dliDelArmed = 0;
#ifdef SB_MACOS
  { float cr = 28, ccx = SB_W - PAD - cr, ccy = y0 + 54; float cpk = press_hv(ccx - cr, ccy - cr, 2 * cr, 2 * cr);
    gfx_circle(ccx, ccy, cr, WHITE_A(16 + (int)(24 * cpk + 12 * phHv))); gfx_ring(ccx - cr, ccy - cr, 2 * cr, 2 * cr, cr, 1, WHITE_A(30));
    icon_draw("ph_x", ccx - 14, ccy - 14, 28, WHITE_A(225));
    hit_act(ccx - cr - 8, ccy - cr - 8, 2 * cr + 16, 2 * cr + 16, dli_close_act, 0, 0); }
#endif
  ph_drag(0, y0 + 30, SB_W, h - 30, &dliV, 1); scroll_tick(&dliV); gfx_clip_push(0, y0 + 24, SB_W, h - 24); float y = y0 + 44 - dliV.pos;
  /* its name and episode; then boxes: the addon and its name for the stream, the stream's own lines, the file */
#ifdef SB_MACOS
  int nl = text_draw_wrapped(d->name, PAD, y, cw - 84, 2, F_H2, 800, TXT, -0.3f, ALIGN_START, 44); y += nl * 44 + 4;
#else
  int nl = text_draw_wrapped(d->name, PAD, y, cw, 2, F_H2, 800, TXT, -0.3f, ALIGN_START, 44); y += nl * 44 + 4;
#endif
  { char st[200]; char sz[32] = ""; if (d->size > 0) bytes_s((double)d->size, sz, sizeof sz); snprintf(st, sizeof st, "%s%s%s%s%s", d->ep, d->ep[0] ? "  \xc2\xb7  " : "", st_word(d->state), sz[0] ? "  \xc2\xb7  " : "", sz); text_draw(st, PAD, y, F_SMALL, 600, TXT2, 0, cw, ALIGN_START); y += 50; }
  if (d->state == DL_DONE) { button(PAD, y, cw, 80, "ph_cast", T("Play on TV"), 1, dl_cast_act, dlInfo, 1); y += 94; }
#ifdef SB_MACOS
  if (d->file[0]) { button(PAD, y, cw, 80, "ph_ext", T("Show in Finder"), 0, dl_reveal_act, dlInfo, 0); y += 94; }
#endif
  { float pk = press_k(PAD, y, cw, 80), hv = pk > 0 ? 0 : ph_hover(PAD, y, cw, 80), k = 1 - 0.05f * pk + 0.02f * hv;
    const char *dlLbl = dliDelArmed ? T("Click again to delete") : T("Delete download");
    uint32_t fg = dliDelArmed ? WHITE_A(250) : RGB(0xf5, 0x7b, 0x7b);
    gfx_scale_push(k, k, PAD + cw / 2, y + 40);
    if (dliDelArmed) {
      gfx_rrect(PAD, y, cw, 80, 12, RGB(0xe5, 0x3e, 0x3e));
      gfx_rrect_v(PAD, y, cw, 80, 12, WHITE_A(35), WHITE_A(0));
    } else {
      gfx_rrect(PAD, y, cw, 80, 12, RGBA(0xe5, 0x3e, 0x3e, 34));
      gfx_ring(PAD, y, cw, 80, 12, 1, RGBA(0xef, 0x6b, 0x6b, 95));
    }
    float tw = text_width(dlLbl, F_BODY, 700, 0), iw = 36, g = 12, bx = PAD + cw / 2 - (iw + g + tw) / 2;
    icon_draw("ph_trash", bx, y + 40 - 18, 36, fg);
    text_draw(dlLbl, bx + iw + g, y + 40 - text_line_height(F_BODY) / 2.0f, F_BODY, 700, fg, 0, cw - 20, ALIGN_LEFT);
    if (pk > 0) gfx_rrect(PAD, y, cw, 80, 12, WHITE_A((int)(24 * pk)));
    if (hv > 0.002f) gfx_rrect(PAD, y, cw, 80, 12, WHITE_A((int)(18 * hv)));
    gfx_scale_pop();
    hit_act(PAD, y, cw, 80, dl_del_act, dlInfo, 0);
    y += 98; }
  if (!d->info[0]) { y += info_box(PAD, y, cw, NULL, T("No details kept for this download."), F_SMALL, 500, TXT2, 3, 32) + 14; }
  else { const char *p = d->info, *e1 = strchr(p, '\n'); char addon[200], rest[900]; snprintf(addon, sizeof addon, "%.*s", e1 ? (int)(e1 - p) : (int)strlen(p), p); p = e1 ? e1 + 1 : p + strlen(p);
    const char *e2 = strchr(p, '\n'); char name[400]; snprintf(name, sizeof name, "%.*s", e2 ? (int)(e2 - p) : (int)strlen(p), p); p = e2 ? e2 + 1 : p + strlen(p); snprintf(rest, sizeof rest, "%s", p);
    char *fl = strrchr(rest, '\n'); char file[300] = ""; if (fl && d->file[0] == 0) { snprintf(file, sizeof file, "%s", fl + 1); }
    if (name[0]) y += info_box(PAD, y, cw, addon[0] ? addon : NULL, name, F_BODY, 700, TXT, 6, 36) + 14;
    if (rest[0]) y += info_box(PAD, y, cw, T("DETAILS"), rest, F_SMALL, 500, WHITE_A(210), 30, 32) + 14; }
  if (d->file[0]) { const char *fn = strrchr(d->file, '/'); y += info_box(PAD, y, cw, T("FILE"), fn ? fn + 1 : d->file, F_SMALL, 500, TXT2, 6, 32) + 14; }
  dliV.max = y + dliV.pos - (y0 + h) + 40; if (dliV.max < 0) dliV.max = 0; gfx_clip_pop(); }
static const PhSheet dliSheet = { dli_draw, NULL, dli_gone };
static void dl_info_open(int i) { dlInfo = i; dliDelArmed = 0; memset(&dliV, 0, sizeof dliV); ph_sheet_open(&dliSheet); }
/* a swipe left on a card or a row: it follows the finger, a tick when it is far enough, let go there it slides away and is deleted */
static float swipe(DlRow *r, float x, float y, float w, float h) { /* (its own drag state, kept with the row: the finger's system holds on to it) */
  r->s.free = 1; r->s.max = 0; if (!selMode && !r->gone) ph_drag(x, y, w, h, &r->s, 0);
  float dt = phDt > 0.05f ? 0.05f : phDt;
  if (r->s.drag) { float p = r->s.pos, nx = p < 0 ? -36 * (1 - 1 / (1 - p / 120)) : p; /* left freely; right only a little, against a pull */
      if (dt > 0) r->sv = r->sv * 0.4f + (nx - r->sx) / dt * 0.6f; r->sx = nx; r->drag = 1;
      int past = r->sx > w * 0.42f; if (past != r->past) { r->past = past; pplat_haptic_k(past ? HK_CLICK : HK_TICK, past ? 1 : 0.4f); } } /* past the line: a click; back: a soft tick */
  else { if (r->drag) { r->drag = 0; if (r->past || r->sv > 1800) { r->gone = 1; r->goneAt = app_now(); store_set("dlTipSeen", "true"); if (r->sv < 2600) r->sv = 2600; pplat_haptic_k(HK_THUD, 1); } }
    if (r->gone) { r->sv *= 1 + 2.5f * dt; r->sx += r->sv * dt; if (r->sx > w * 1.3f) r->sx = w * 1.3f; } /* away, faster as it goes */
    else { const float k = 520, c = 2 * sqrtf(520) * 0.68f; for (int q = 0; q < 3; q++) { float h2 = dt / 3, acc = -k * r->sx - c * r->sv; r->sv += acc * h2; r->sx += r->sv * h2; } /* home on a spring, a breath past it */
      if (fabsf(r->sx) < 0.3f && fabsf(r->sv) < 4) { r->sx = 0; r->sv = 0; } r->past = 0; } }
  tween_to(&r->pastT, r->past || r->gone ? 1 : 0, 0.22f, EASE_WEB); tween_tick(&r->pastT, phDt);
  tween_to(&r->lift, r->drag ? 1 : 0, 0.18f, EASE_WEB); tween_tick(&r->lift, phDt);
  r->s.pos = r->sx; r->s.vel = 0; return r->sx; }
/* under a row being swiped: red opening in the gap the finger makes, the bin growing in it; past the line the red
   fills behind the whole row and the bin pops */
static void swipe_under(DlRow *R, float x, float y, float w, float h, float sx, float r) { if (sx < 1 && R->pastT.v < 0.01f) return;
  float gap = sx > 0 ? sx : 0, pt = R->pastT.v, open = clampf(gap / (w * 0.42f), 0, 1);
  float gx = x + w - gap - 24 * pt * 0 , gw = gap + r; float fx = gx + (x - gx) * pt, fw = gw + (w - gw) * pt; /* the gap, then all of it */
  gfx_rrect(fx, y, fw > 0 ? fw : 0, h, r, col_mix(RGB(0xc0, 0x34, 0x34), RGB(0xe5, 0x3e, 0x3e), pt));
  float icx = x + w - (gap > 0 ? gap / 2 : 0) - (1 - open) * 0, icy = y + h / 2; if (pt > 0) icx = icx + (x + w - 60 - icx) * pt;
  float sc = (0.55f + 0.45f * open) * (1 + 0.22f * sinf(pt * (float)M_PI)); gfx_opacity_push(clampf(gap / 50, 0, 1)); gfx_scale_push(sc, sc, icx, icy); icon_draw("ph_trash", icx - 20, icy - 20, 40, WHITE_A(255)); gfx_scale_pop(); gfx_opacity_pop(); }
/* the bar and its words, quiet: one line, read once a second */
/* a download's numbers, quiet and readable, read once a second: its size (how far of how much), then how fast and how
   long left; compact (an episode's row): one line */
int ph_dl_peers(const Dl *d, char *out, int cap);
static char rowEta[48]; /* an episode row's time left, drawn by its row on the line above (across from its name) */
static void prog_line(DlRow *r, const Dl *dd, float x, float y, float w, int st, int compact) { if (compact) rowEta[0] = 0;
  char l1[96] = "", l2[200] = "", a[32], b2[32], pl[160]; int tor = st == DL_RUNNING && dd && ph_dl_peers(dd, pl, sizeof pl); /* a torrent: its peers and speed, as in the player */ long long got = r->got, size = r->size;
  if (size > 0) { bytes_s((double)size, b2, sizeof b2); if (st == DL_DONE || got >= size) snprintf(l1, sizeof l1, "%s", b2); else { bytes_s((double)got, a, sizeof a); if (compact) snprintf(l1, sizeof l1, "%s / %s", a, b2); else snprintf(l1, sizeof l1, "%s %s %s", a, T("of"), b2); } } /* (an episode row: short) */
  if (st == DL_RUNNING && r->spd > 0 && size > got) { char sp[32], m[16], eta[48]; if (r->spd >= 1000000) snprintf(sp, sizeof sp, "%.1f MB/s", r->spd / 1e6); else snprintf(sp, sizeof sp, "%.0f KB/s", r->spd / 1e3);
    long long left = (size - got) / (r->spd > 0 ? r->spd : 1); if (left >= 3600) { snprintf(m, sizeof m, "%lld", left / 3600); snprintf(eta, sizeof eta, "%s", T1("{n} h left", "n", m)); } else if (left >= 60) { snprintf(m, sizeof m, "%lld", left / 60); snprintf(eta, sizeof eta, "%s", T1("{m} min left", "m", m)); } else snprintf(eta, sizeof eta, "%s", T("Less than a minute left"));
    if (compact) { snprintf(l2, sizeof l2, "%s", sp); snprintf(rowEta, sizeof rowEta, "%s", eta); } /* (an episode in its series: its own speed, the series' header the total) */ else if (tor) snprintf(l2, sizeof l2, "%s  \xc2\xb7  %s  \xc2\xb7  %s", pl, sp, eta); else snprintf(l2, sizeof l2, "%s  \xc2\xb7  %s", sp, eta); } /* (a torrent: its peers, its own speed, its time left; the same on every row) */
  else if (tor) snprintf(l2, sizeof l2, "%s", pl); /* (no speed yet: finding peers) */
  if (compact) { char one[200]; snprintf(one, sizeof one, "%s%s%s", l1, l1[0] && l2[0] ? "  \xc2\xb7  " : "", l2); text_draw(one, x, y, F_TINY + 1, 600, TXT3, 0, w, ALIGN_START); return; }
  text_draw(l1, x, y, F_SMALL, 600, TXT2, 0, w, ALIGN_START); if (l2[0]) text_draw(l2, x, y + 32, F_SMALL - 1, 600, TXT3, 0, w, ALIGN_START); }
static float dcX = PAD, dcW = -1; static int dcAnim, dcSnap; /* a tablet: the card's column (x, width), and its place eased (a card gone: the others glide into theirs) */
static float dl_card(int i, float y, float ink) {
  const Dl *d = ph_dl_get(i); int n = ph_dl_count(); float x = dcW > 0 ? dcX : PAD, w = dcW > 0 ? dcW : SB_W - 2 * PAD; char key[260]; grp_key(d, key, sizeof key);
  int ne = d->group[0] ? grp_count(d) : 1, grp = ne > 1, emin = 9999, emax = 0;
  long long got = 0, size = 0, spd = 0; int conns = 0, cnt = 0, done = 0, run = 0, choose = 0, bad = 0, paused = 0;
  for (int j = 0; j < n; j++) { const Dl *o = ph_dl_get(j); if (grp ? !same_grp(o, d) : j != i) continue; cnt++; long long os = o->size; got += o->state == DL_DONE ? os : o->got; size += os; if (o->state == DL_RUNNING) { spd += o->speed; conns += o->conns; }
    done += o->state == DL_DONE || o->state == DL_INPACK; run += o->state == DL_RUNNING || o->state == DL_QUEUED; choose += o->state == DL_CHOOSING; bad += o->state == DL_NOSTREAM || o->state == DL_FAILED; paused += o->state == DL_PAUSED;
    const char *c = strrchr(o->vid, ':'); int e = c ? atoi(c + 1) : 0; if (e < emin) emin = e; if (e > emax) emax = e; }
  DlRow *R = dr(grp ? key : d->vid); int st = grp ? (done == cnt ? DL_DONE : run ? DL_RUNNING : choose ? DL_CHOOSING : paused ? DL_PAUSED : bad ? DL_FAILED : DL_PAUSED) : d->state;
  if (dcAnim) { float ty = y + dlV.pos; if (!R->placed || dcSnap) { R->ax = x; R->ay = ty; R->placed = 1; } else { float kk = clampf(phDt * 12, 0, 1); R->ax += (x - R->ax) * kk; R->ay += (ty - R->ay) * kk; if (fabsf(R->ax - x) < 0.5f) R->ax = x; if (fabsf(R->ay - ty) < 0.5f) R->ay = ty; } x = R->ax; y = R->ay - dlV.pos; }
  static int lastSt[96]; int ri = (int)(R - DR); R->nconns = conns; dr_read(R, got, size, spd, lastSt[ri] != st); lastSt[ri] = st; /* (a change of state: read at once) */
  /* how open: the season's episodes slide down under it */
  int open = grp && is_open(key); static Tween opT[96]; tween_to(&opT[ri], open ? 1 : 0, 0.34f, EASE_WEB); tween_tick(&opT[ri], phDt); float ok = opT[ri].v;
  float h = 236, rowH = 96, extra = grp ? (cnt * rowH + 12) * ok : 0;
  float fold = R->gone ? clampf((float)((app_now() - R->goneAt - 0.18) / 0.28), 0, 1) : 0; fold = fold * fold * (3 - 2 * fold); float H = (h + extra) * (1 - fold);
  if (R->gone && fold >= 1) { if (grp) del_grp(d->id, d->group); else del_vid(d->id, d->vid); toast(T("Deleted"), 1400, NULL); R->gone = 0; R->sx = 0; return 0; }
  gfx_opacity_push(ink * (1 - fold)); gfx_offset_push(0, 40 * (1 - ink));
  if (y + H > -20 && y < SB_H && H > 4) { gfx_clip_push(0, y, SB_W, H);
    tween_to(&R->sel, selMode ? 1 : 0, 0.3f, EASE_WEB); tween_tick(&R->sel, phDt); float sk = R->sel.v, inset = 64 * sk; /* Select: a round tick slides in on the left */
    int picked = grp ? grp_all_sel(d) : is_sel(d);
    float sx = swipe(R, x, y, w, h); swipe_under(R, x, y, w, h + extra, sx, 24); gfx_offset_push(-sx, 0); { float lk = 1 - 0.015f * R->lift.v; gfx_scale_push(lk, lk, x + w / 2, y + h / 2); } if (R->lift.v > 0.01f) gfx_shadow(x, y + 8 * R->lift.v, w, h, 24, 24 * R->lift.v, BLACK_A((int)(110 * R->lift.v))); /* taken: it lifts a little off the page */
    gfx_rrect(x, y, w, h + extra, 24, SURF); gfx_ring(x, y, w, h + extra, 24, 1, picked && selMode ? col_alpha(ACC2 | 0xff000000u, 0.9f) : WHITE_A(12));
    float pk = press_hv(x, y, w, h); if (pk > 0 && sx < 2) gfx_rrect(x, y, w, h, 24, WHITE_A((int)(14 * pk)));
    if (sk > 0.01f) { float cx = x + 20 + 22 * sk, cy = y + h / 2; gfx_opacity_push(sk); gfx_ring(cx - 16, cy - 16, 32, 32, 16, 2, picked ? ACC2 : WHITE_A(110)); if (picked) { gfx_circle(cx, cy, 16, ACC2 | 0xff000000u); icon_draw("ph_check", cx - 12, cy - 12, 24, RGB(14, 12, 20)); } gfx_opacity_pop(); }
    float pw = 120, ph = 180, px = x + 15 + inset; int cg = grp && ph_dl_group_is_coll(d); const char *pst = d->poster; /* (a collection: its own poster and name, its films under it) */
    if (cg) { char ck[24]; const char *a0 = d->group + 5, *u = strchr(a0, '\x1f'); snprintf(ck, sizeof ck, "%.*s", u ? (int)(u - a0) : (int)strlen(a0), a0); const Coll *c = coll_get(ck); if (c && c->poster[0]) pst = c->poster; }
    GLuint t = pst[0] ? img_get_shaped(pst, (int)pw, (int)ph, 14, 2) : 0; if (!t || !ph_picture(t, px, y + 15, pw, ph, 14, WHITE_A(255))) ph_box(px, y + 15, pw, ph, 14);
    int tvb = !grp && !selMode && d->state == DL_DONE && cast_connected(); /* a TV connected: Play on TV beside Play */
    int two = !grp && st != DL_DONE && d->state != DL_CHOOSING && d->url[0] && st != DL_FAILED && st != DL_NOSTREAM;
#ifdef SB_MACOS
    int hasInfo = !grp && !selMode;
    float reserveR = (tvb || two) ? (hasInfo ? 258 : 170) : (hasInfo ? 186 : 96);
#else
    float reserveR = ((!grp && d->state != DL_DONE && d->url[0]) || tvb) ? 170 : 96;
#endif
    float tx = px + pw + 22, tw = x + w - tx - reserveR; int nl = text_draw_wrapped(cg ? ph_dl_group_name(d) : d->name, tx, y + 22, tw, cg ? 2 : 1 + !d->ep[0], F_BODY + 1, 800, TXT, 0, ALIGN_START, 34);
    char sub[200], c1[16]; if (grp) { snprintf(c1, sizeof c1, "%d", cnt); char r1[16], r2[16]; snprintf(r1, sizeof r1, "%d", emin); snprintf(r2, sizeof r2, "%d", emax);
      if (cg) snprintf(sub, sizeof sub, "%s", T1("{n} films", "n", c1)); else snprintf(sub, sizeof sub, "%s  \xc2\xb7  %s", d->group, emax - emin + 1 == ne && emin > 0 ? T2("Episodes {a}\xe2\x80\x93{b}", "a", r1, "b", r2) : T1("{n} episodes", "n", c1)); } else snprintf(sub, sizeof sub, "%s", d->ep);
    if (sub[0]) text_draw(sub, tx, y + 26 + nl * 34, F_SMALL, 600, TXT2, 0, tw, ALIGN_START);
    const char *stw; char sw[96]; if (grp) { char c2[16]; snprintf(c1, sizeof c1, "%d", done); snprintf(c2, sizeof c2, "%d", cnt); if (done == cnt) stw = T("Downloaded"); else if (choose) stw = T("Finding streams"); else if (run) { snprintf(sw, sizeof sw, "%s", T2("Downloading  {a} of {b}", "a", c1, "b", c2)); stw = sw; } else if (bad) stw = T("Some have no stream: open to try again"); else stw = T("Paused"); } else stw = ph_dl_wait_word(d) ? ph_dl_wait_word(d) : st_word(st);
    int warm = st == DL_CHOOSING; uint32_t scol = st == DL_FAILED || st == DL_NOSTREAM ? RGB(0xef, 0x8f, 0x8a) : st == DL_RUNNING ? ACC2 : st == DL_DONE ? ACC3 : TXT2;
    { float sy0 = y + h - 118, pc = R->size > 0 && st != DL_DONE ? 100.0f * R->got / R->size : -1; char sl[140]; if (pc >= 0 && !grp) snprintf(sl, sizeof sl, "%s  \xc2\xb7  %d%%", stw, (int)pc); else snprintf(sl, sizeof sl, "%s", stw); /* its state, plain to see: a dot of its colour, the word, how far */
      if (warm) spinner(tx + 9, sy0 + text_line_height(F_SMALL) / 2.0f, 9); else gfx_circle(tx + 7, sy0 + text_line_height(F_SMALL) / 2.0f, 6, scol | 0xff000000u);
      text_draw(sl, tx + 24, sy0, F_SMALL, 800, scol, 0, dcAnim ? tw - 24 : tw + 40, ALIGN_START); } /* (a tablet: clear of its button) */
    prog_line(R, grp ? NULL : d, tx, y + h - 80, tw + 60, st, 0);
    float pr = R->size > 0 ? (float)((double)R->got / R->size) : 0; tween_to(&R->bar, pr, 1.0f, EASE_CSS_EASE); tween_tick(&R->bar, phDt); /* (eased across each second's reading: smooth, never racing) */
    tween_to(&R->paused, st == DL_RUNNING || st == DL_CHOOSING || st == DL_DONE ? 0 : 1, 0.3f, EASE_CSS_EASE); tween_tick(&R->paused, phDt);
    if (st != DL_DONE) { float bw = x + w - 24 - tx; gfx_rrect(tx, y + h - 22, bw, 6, 3, WHITE_A(30)); gfx_rrect(tx, y + h - 22, bw * R->bar.v, 6, 3, col_mix(ACC | 0xff000000u, WHITE_A(140), R->paused.v)); }
    /* the button: play when kept; else pause and go on, the two signs crossing over */
    { float bx = x + w - 66, by = y + h / 2 - 6; if (grp) { icon_draw_rot("ph_chev", bx - 18, by - 18, 36, WHITE_A(200), 90 * ok); hit_act(bx - 40, y, 80, h, grp_tap, i, 1); }
      else if (st == DL_DONE) { gfx_circle(bx, by, 36, WHITE_A(240)); icon_draw("play", bx - 20, by - 20, 40, RGB(14, 12, 20)); if (tvb) { float qx = bx - 78; gfx_circle(qx, by, 28, WHITE_A(20)); icon_draw("ph_cast", qx - 15, by - 15, 30, WHITE_A(235)); } }
      else if (!warm && d->url[0] && st != DL_FAILED && st != DL_NOSTREAM) { float pz = R->paused.v, qx = bx - 78; /* coming: play now (white), and pause / go on beside it */
        gfx_circle(bx, by, 32, WHITE_A(240)); icon_draw("play", bx - 17, by - 17, 34, RGB(14, 12, 20)); hit_act(bx - 40, y, 80, h, dl_tap, i, 0);
        gfx_circle(qx, by, 28, WHITE_A(20)); gfx_opacity_push(1 - pz); icon_draw("p_pause", qx - 15, by - 15, 30, WHITE_A(235)); gfx_opacity_pop(); gfx_opacity_push(pz); icon_draw("ph_down", qx - 15, by - 15, 30, WHITE_A(235)); gfx_opacity_pop(); hit_act(qx - 34, by - 40, 68, 80, dl_pause_act, i, 0); }
      else if (!warm) { float pz = R->paused.v; gfx_circle(bx, by, 36, WHITE_A(20)); gfx_opacity_push(1 - pz); icon_draw("p_pause", bx - 18, by - 18, 36, WHITE_A(235)); gfx_opacity_pop(); gfx_opacity_push(pz); icon_draw(st == DL_FAILED || st == DL_NOSTREAM ? "restart" : "play", bx - 18, by - 18, 36, WHITE_A(235)); gfx_opacity_pop(); }
#ifdef SB_MACOS
      if (hasInfo) {
        float ix = (tvb || two) ? bx - 146 : bx - 74, ir = 26;
        float ipk = press_hv(ix - ir, by - ir, 2 * ir, 2 * ir);
        gfx_circle(ix, by, ir, WHITE_A(16 + (int)(26 * ipk + 12 * phHv)));
        gfx_ring(ix - ir, by - ir, 2 * ir, 2 * ir, ir, 1, WHITE_A(30));
        icon_draw("info", ix - 14, by - 14, 28, WHITE_A(225));
      }
#endif
    }
    if (sx < 2) {
#ifdef SB_MACOS
      float bx = x + w - 66, by = y + h / 2 - 6;
      if (hasInfo) {
        float ix = (tvb || two) ? bx - 146 : bx - 74;
        hit_act(x, y, (ix - 34) - x, h, dl_tap, i, 0);
        hit_act(ix - 30, by - 36, 60, 72, dl_info_act, i, 0);
        if (st == DL_DONE) hit_act(bx - 42, y, 84, h, dl_tap, i, 0);
        else if (!two) hit_act(bx - 42, y, 84, h, dl_tap, i, 0);
      } else {
        hit_act(x, y, w - (grp ? 90 : two ? 170 : 0), h, grp ? grp_tap : dl_tap, i, 0);
      }
      if (tvb) hit_act(x + w - 178, y + h / 2 - 46, 68, 80, dl_cast_act, i, 0);
      if (!grp && dl_held(x, y, w, h)) dl_info_open(i);
#else
      hit_act(x, y, w - (grp ? 90 : two ? 170 : 0), h, grp ? grp_tap : dl_tap, i, 0); /* (its own two buttons on the right while it comes; else all of it plays) */ if (tvb) hit_act(x + w - 178, y + h / 2 - 46, 68, 80, dl_cast_act, i, 0); if (!grp && dl_held(x, y, w, h)) dl_info_open(i);
#endif
    }
    /* its episodes */
    if (ok > 0.004f) { float ry = y + h; int r = 0; for (int j = 0; j < n; j++) { const Dl *o = ph_dl_get(j); if (!same_grp(o, d)) continue;
        float rk = ok >= 0.999f ? 1 : clampf(ok * 1.5f - fminf((float)r, 5) * 0.1f, 0, 1); /* (opening: the first rows come in one after another; open: every row whole, the 16th of a season too, never faded to nothing) */ rk = 1 - (1 - rk) * (1 - rk); r++; DlRow *E = dr(o->vid); E->nconns = o->conns; dr_read(E, o->state == DL_DONE ? o->size : o->got, o->size, o->state == DL_RUNNING ? o->speed : 0, 0);
        float colk = E->gone ? clampf((float)((app_now() - E->goneAt - 0.16) / 0.26), 0, 1) : 0; colk = colk * colk * (3 - 2 * colk); /* gone off the side: its room folds shut, the rows below glide up */
        gfx_opacity_push(rk * (1 - colk)); gfx_offset_push(0, (1 - rk) * -14); float rx = x + 8, rw = w - 16, rh = (rowH - 8) * (1 - colk); gfx_clip_push(rx - 2, ry, rw + 4, rh + 2);
        float esx = ok > 0.9f ? swipe(E, rx, ry, rw, rowH - 8) : 0; swipe_under(E, rx, ry, rw, rh, esx, 18); gfx_offset_push(-esx, 0); { float lk = 1 - 0.02f * E->lift.v; gfx_scale_push(lk, lk, rx + rw / 2, ry + rh / 2); }
        if (esx > 0.5f || E->lift.v > 0.01f) { if (E->lift.v > 0.01f) gfx_shadow(rx, ry + 6 * E->lift.v, rw, rh, 18, 18 * E->lift.v, BLACK_A((int)(110 * E->lift.v))); gfx_rrect(rx, ry, rw, rh, 18, SURF); } /* (solid while it moves: the red never shows through it) */
        int ep = is_sel(o); gfx_rrect(rx, ry, rw, rh, 18, ep && selMode ? col_alpha(ACC, 0.22f) : WHITE_A(8)); float ppk = press_hv(rx, ry, rw, rh); if (ppk > 0 && esx < 2) gfx_rrect(rx, ry, rw, rh, 18, WHITE_A((int)(14 * ppk)));
        float ex0 = rx + 24 + inset; if (sk > 0.01f) { float cx = rx + 16 + 22 * sk, cy = ry + rh / 2; gfx_opacity_push(sk); gfx_ring(cx - 13, cy - 13, 26, 26, 13, 2, ep ? ACC2 : WHITE_A(110)); if (ep) gfx_circle(cx, cy, 13, ACC2 | 0xff000000u); gfx_opacity_pop(); }
        float cx = rx + rw - 44, cy = ry + rh / 2;
        int eplay = o->state != DL_DONE && o->state != DL_CHOOSING && o->url[0] && o->state != DL_FAILED && o->state != DL_NOSTREAM;
        int etv = !selMode && o->state == DL_DONE && cast_connected();
#ifdef SB_MACOS
        int hasEpInfo = !selMode;
        float eix = (etv || eplay) ? cx - 120 : cx - 64;
        float eRight = hasEpInfo ? eix - 34 : rx + rw - 164;
#else
        float eRight = rx + rw - 164;
#endif
        rowEta[0] = 0;
        { const char *w2 = ph_dl_wait_word(o) ? ph_dl_wait_word(o) : st_word(o->state); float tw2 = text_draw(w2, ex0, ry + 50, F_TINY, 700, o->state == DL_NOSTREAM || o->state == DL_FAILED ? RGB(0xef, 0x8f, 0x8a) : o->state == DL_RUNNING ? ACC2 : TXT3, 0, rw * 0.5f, ALIGN_START);
          if (E->size > 0) { text_draw("\xc2\xb7", ex0 + tw2 + 10, ry + 50, F_TINY, 700, TXT3, 0, 0, ALIGN_START); prog_line(E, o, ex0 + tw2 + 24, ry + 50, eRight - (ex0 + tw2 + 24), o->state, 1); } }
        { float ew = rowEta[0] ? text_width(rowEta, F_TINY, 600, 0) + 16 : 0; /* its name, and across from it its time left (clear of its ring) */
          if (rowEta[0]) text_draw(rowEta, eRight, ry + 14 + (text_line_height(F_SMALL + 1) - text_line_height(F_TINY)) / 2.0f, F_TINY, 600, TXT3, 0, 0, ALIGN_END);
          text_draw(cg ? o->name : o->ep, ex0, ry + 14, F_SMALL + 1, 700, TXT, 0, eRight - ew - ex0 - 8, ALIGN_START); } /* (a collection's row: its film's name) */
        /* its ring: fills as it comes; paused, the pause sign comes into it */
        float opr = E->size > 0 ? (float)((double)E->got / E->size) : 0; tween_to(&E->bar, opr, 1.0f, EASE_CSS_EASE); tween_tick(&E->bar, phDt); tween_to(&E->paused, o->state == DL_PAUSED || o->state == DL_FAILED ? 1 : 0, 0.3f, EASE_CSS_EASE); tween_tick(&E->paused, phDt); float pz = E->paused.v;
        if (eplay) { float px2 = cx - 64; gfx_circle(px2, cy, 22, WHITE_A(235)); icon_draw("play", px2 - 12, cy - 12, 24, RGB(14, 12, 20)); if (ok > 0.9f && esx < 2) hit_act(px2 - 30, ry, 60, rh, dl_tap, j, 0); } /* coming: play now */
        if (etv) { float px2 = cx - 64; gfx_circle(px2, cy, 22, WHITE_A(20)); icon_draw("ph_cast", px2 - 12, cy - 12, 24, WHITE_A(235)); } /* (a TV connected: Play on TV beside it) */
#ifdef SB_MACOS
        if (hasEpInfo) {
          float ir = 20, ipk = press_hv(eix - ir, cy - ir, 2 * ir, 2 * ir);
          gfx_circle(eix, cy, ir, WHITE_A(16 + (int)(24 * ipk + 12 * phHv)));
          gfx_ring(eix - ir, cy - ir, 2 * ir, 2 * ir, ir, 1, WHITE_A(30));
          icon_draw("info", eix - 11, cy - 11, 22, WHITE_A(225));
        }
#endif
        if (o->state == DL_DONE) { gfx_circle(cx, cy, 24, WHITE_A(235)); icon_draw("play", cx - 14, cy - 14, 28, RGB(14, 12, 20)); } else if (o->state == DL_CHOOSING) spinner(cx, cy, 12);
        else { gfx_ring(cx - 22, cy - 22, 44, 44, 22, 3, WHITE_A(34)); uint32_t rc = col_mix(ACC2 | 0xff000000u, WHITE_A(150), pz); int qn = (int)(60 * E->bar.v); for (int q = 0; q <= qn && q <= 60; q++) { float an = q * 6 * (float)M_PI / 180; gfx_circle(cx + 20.5f * sinf(an), cy - 20.5f * cosf(an), 1.6f, rc); }
          gfx_opacity_push(pz); gfx_rrect(cx - 6, cy - 8, 4, 16, 2, WHITE_A(235)); gfx_rrect(cx + 2, cy - 8, 4, 16, 2, WHITE_A(235)); gfx_opacity_pop(); gfx_opacity_push(1 - pz); icon_draw("ph_down", cx - 11, cy - 11, 22, WHITE_A(200)); gfx_opacity_pop(); }
        gfx_scale_pop(); gfx_offset_pop(); gfx_clip_pop(); gfx_offset_pop(); gfx_opacity_pop();
        if (E->gone && app_now() - E->goneAt > 0.44) { char id[SB_ID], vid[SB_VID]; snprintf(id, sizeof id, "%s", o->id); snprintf(vid, sizeof vid, "%s", o->vid); E->gone = 0; E->sx = 0; del_vid(id, vid); toast(T("Deleted"), 1400, NULL); break; }
#ifdef SB_MACOS
        if (ok > 0.9f && esx < 2) {
          hit_act(rx, ry, (hasEpInfo ? (eix - 26) : (rx + rw - 100)) - rx, rh, dl_tap, j, 0);
          if (hasEpInfo) hit_act(eix - 26, ry, 52, rh, dl_info_act, j, 0);
          hit_act(rx + rw - 76, ry, 76, rh, o->state == DL_DONE ? dl_tap : dl_pause_act, j, 0);
          if (etv) hit_act(cx - 64 - 30, ry, 60, rh, dl_cast_act, j, 0);
          if (dl_held(rx, ry, rw, rh)) dl_info_open(j);
        }
#else
        if (ok > 0.9f && esx < 2) { hit_act(rx, ry, rw - 100, rh, dl_tap, j, 0); hit_act(rx + rw - 76, ry, 76, rh, o->state == DL_DONE ? dl_tap : dl_pause_act, j, 0); if (etv) hit_act(cx - 64 - 30, ry, 60, rh, dl_cast_act, j, 0); if (dl_held(rx, ry, rw, rh)) dl_info_open(j); }
#endif
        ry += rowH * ok * (1 - colk); } }
    gfx_scale_pop(); gfx_offset_pop(); gfx_clip_pop(); }
  gfx_offset_pop(); gfx_opacity_pop(); return H + 16 * (1 - fold); }
/* Select: the button at the top left, the bar over the tabs (all or none, delete what is picked) */
static void sel_toggle(int a, int b) { (void)a; (void)b; selMode = !selMode; nSel = 0; pplat_haptic_k(HK_PICK, 0.6f); }
static void sel_all(int a, int b) { (void)a; (void)b; int all = nSel >= ph_dl_count(); nSel = 0; if (!all) for (int j = 0; j < ph_dl_count(); j++) sel_set(ph_dl_get(j), 1); pplat_haptic(); }
static void sel_del(int a, int b) { (void)a; (void)b; if (!nSel) return; int n = 0; for (int j = ph_dl_count() - 1; j >= 0; j--) { const Dl *o = ph_dl_get(j); if (is_sel(o)) { ph_dl_remove(j); n++; } } nSel = 0; selMode = 0; char c[16]; snprintf(c, sizeof c, "%d", n); toast(n == 1 ? T("Deleted") : T1("{n} deleted", "n", c), 1600, NULL); pplat_haptic(); }
/* a tablet: under the name, a pill with the room they take: how many, their size, what is free where they go (read
   every few seconds); a tap opens the downloads' settings (the place, the folder, the quality), as the Library's order */
long long ph_dl_bytes(void);
static void dl_room_pill(float y) { static double fr = -1, mine, at = -9; if (app_now() - at > 3) { at = app_now(); const char *dir = store_get("dlDir", ""); struct statvfs v; fr = statvfs(*dir ? dir : store_data_dir(), &v) ? -1 : (double)v.f_bavail * v.f_frsize; mine = (double)ph_dl_bytes(); }
  char c[16], a[32], b[32], line[200]; snprintf(c, sizeof c, "%d", ph_dl_count()); bytes_s(mine, a, sizeof a); if (fr >= 0) { bytes_s(fr, b, sizeof b); snprintf(line, sizeof line, "%s  \xc2\xb7  %s  \xc2\xb7  %s %s", T1("{n} downloads", "n", c), a, b, T("free")); } else snprintf(line, sizeof line, "%s  \xc2\xb7  %s", T1("{n} downloads", "n", c), a);
  float tw = text_width(line, F_SMALL, 700, 0), w = fminf(tw + 76, SB_W - 2 * PAD), h = 54, x = SB_W / 2 - w / 2, pk = press_hv(x, y, w, h), sc = 1 - 0.05f * pk + 0.05f * phHv; gfx_scale_push(sc, sc, x + w / 2, y + h / 2);
  gfx_rrect(x, y, w, h, h / 2, WHITE_A(pk > 0 ? (int)(16 + 24 * pk) : 14)); gfx_ring(x, y, w, h, h / 2, 1, WHITE_A(30)); icon_draw("ph_down", x + 18, y + h / 2 - 15, 30, ACC2);
  text_draw(line, x + 56, y + h / 2 - text_line_height(F_SMALL) / 2.0f, F_SMALL, 700, WHITE_A(225), 0, w - 76, ALIGN_LEFT); gfx_scale_pop(); hit_act(x, y, w, h, dl_settings_act, 0, 0); }
static void dl_draw(void) {
  for (int i = 0; i < nDR; i++) DR[i].live = 0;
  ph_drag(0, 0, SB_W, SB_H - INS_B - BAR_H, &dlV, 1); scroll_tick(&dlV);
  int tb = ph_tablet(), two = tb && (SB_W - 2 * PAD - 24) / 2 >= 550; /* a tablet: two columns of cards when each is about as wide as a phone's (an iPad mini upright: one, in the middle) */
  if (!two) phone_col_push(1100); /* (sideways, a tablet: a readable width, in the middle) */
  int n = ph_dl_count(); float y = INS_T + (tb && n ? 200 : 150) - dlV.pos; if (!n && selMode) selMode = 0; /* (a tablet: the room line under the name) */
  { /* the first visit: what can be done with a download, shown once (gone on "Got it", or once a download is held or swiped) */
    static Tween tipT; int show = n && !store_bool("dlTipSeen", 0); static int seenT; if (!seenT) { seenT = 1; tween_set(&tipT, show); } tween_to(&tipT, show ? 1 : 0, 0.35f, EASE_WEB); tween_tick(&tipT, phDt);
    if (tipT.v > 0.01f) { float th = 236, k = tipT.v, x = PAD, w = SB_W - 2 * PAD, ty = y - 6; gfx_clip_push(0, ty - 4, SB_W, th * k + 4); gfx_opacity_push(k);
      ph_glass(x, ty, w, th, 26, RGBA(16, 14, 22, 110)); gfx_ring(x, ty, w, th, 26, 1, WHITE_A(30));
      float t = (float)fmod(app_now(), 2.4), sl = t < 0.4f ? 0 : t < 1.3f ? (t - 0.4f) / 0.9f : t < 1.9f ? 1 : 1 - (t - 1.9f) / 0.5f; sl = sl * sl * (3 - 2 * sl); /* a little card swiped left, again and again */
      float mx = x + 26, mw = 92, mh = 56, my = ty + 26; gfx_rrect(mx, my, mw, mh, 14, RGB(0xe5, 0x3e, 0x3e)); icon_draw("ph_trash", mx + mw - 38, my + mh / 2 - 14, 28, WHITE_A((int)(255 * sl)));
      gfx_clip_push(mx, my, mw, mh); gfx_rrect(mx - 44 * sl, my, mw, mh, 14, RGB(0x3a, 0x36, 0x48)); gfx_rrect(mx - 44 * sl + 10, my + 12, 22, 32, 6, WHITE_A(60)); gfx_rrect(mx - 44 * sl + 40, my + 18, 38, 6, 3, WHITE_A(90)); gfx_rrect(mx - 44 * sl + 40, my + 32, 26, 6, 3, WHITE_A(50)); gfx_clip_pop(); /* (inside its own lane) */
#ifdef SB_MACOS
      text_draw(T("Drag left to delete (or use Select)"), mx + mw + 22, my + mh / 2 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 700, TXT, 0, w - mw - 70, ALIGN_START);
      float hy = my + mh + 22, hp = (float)fmod(app_now(), 2.0) < 1.2 ? (float)(fmod(app_now(), 2.0) / 1.2) : 0; /* a finger held: a ring filling */
      gfx_circle(mx + mw / 2, hy + 28, 24, WHITE_A(20)); for (int q = 0; q <= 30; q++) { if (q > 30 * hp) break; float an = q * 12 * (float)M_PI / 180; gfx_circle(mx + mw / 2 + 22 * sinf(an), hy + 28 - 22 * cosf(an), 2.2f, ACC2 | 0xff000000u); } gfx_circle(mx + mw / 2, hy + 28, 9, WHITE_A(200));
      text_draw(T("Right-click a download to see details or reveal in Finder"), mx + mw + 22, hy + 28 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 700, TXT, 0, w - mw - 70, ALIGN_START);
#else
      text_draw(T("Swipe left to delete"), mx + mw + 22, my + mh / 2 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 700, TXT, 0, w - mw - 70, ALIGN_START);
      float hy = my + mh + 22, hp = (float)fmod(app_now(), 2.0) < 1.2 ? (float)(fmod(app_now(), 2.0) / 1.2) : 0; /* a finger held: a ring filling */
      gfx_circle(mx + mw / 2, hy + 28, 24, WHITE_A(20)); for (int q = 0; q <= 30; q++) { if (q > 30 * hp) break; float an = q * 12 * (float)M_PI / 180; gfx_circle(mx + mw / 2 + 22 * sinf(an), hy + 28 - 22 * cosf(an), 2.2f, ACC2 | 0xff000000u); } gfx_circle(mx + mw / 2, hy + 28, 9, WHITE_A(200));
      text_draw(T("Hold one to see its stream"), mx + mw + 22, hy + 28 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 700, TXT, 0, w - mw - 70, ALIGN_START);
#endif
      { const char *gl = T("Got it"); float gw = text_width(gl, F_SMALL, 800, 0) + 44, gx = x + w - 20 - gw, gy = ty + th - 20 - 54; gfx_rrect(gx, gy, gw, 54, 27, WHITE_A(235)); text_draw(gl, gx + gw / 2, gy + 27 - text_line_height(F_SMALL) / 2.0f, F_SMALL, 800, RGB(14, 12, 20), 0, 0, ALIGN_CENTER); if (k > 0.9f) hit_act(gx - 8, gy - 8, gw + 16, 70, tip_ok, 0, 0); }
      gfx_opacity_pop(); gfx_clip_pop(); y += (th + 18) * k; } }
  if (!n) { float cy = INS_T + 88 + (SB_H - INS_T - 88 - INS_B - BAR_H) * 0.38f - dlV.pos;
    { float t = (float)app_now(), bob = sinf(t * 2.2f) * 8, pul = 1 + 0.04f * sinf(t * 2.2f + 1); gfx_circle(SB_W / 2, cy, 84 * pul, col_alpha(ACC, 0.22f)); gfx_ring(SB_W / 2 - 84 * pul, cy - 84 * pul, 168 * pul, 168 * pul, 84 * pul, 1.5f, col_alpha(ACC2 | 0xff000000u, 0.4f)); icon_draw("ph_down", SB_W / 2 - 42, cy - 42 + bob, 84, ACC3); }
    text_draw(T("Nothing downloaded yet"), SB_W / 2, cy + 128, F_H2 - 2, 800, TXT, -0.2f, SB_W - 2 * PAD, ALIGN_CENTER);
    text_draw_wrapped(T("Use Download on a film or an episode: it plays here without a connection."), SB_W / 2, cy + 190, SB_W - 2 * PAD - 40, 4, F_BODY, 500, TXT2, 0, ALIGN_CENTER, 34); y = cy + 300; }
  int shown = 0, col = 0, cols = two ? 2 : 1; float rowH = 0, cgap = 24; static float lastW, lastH; dcAnim = tb; dcSnap = SB_W != lastW || SB_H != lastH; lastW = SB_W; lastH = SB_H; /* (turned or resized: every card straight to its new place) */
  dcW = two ? (SB_W - 2 * PAD - cgap) / 2 : -1;
  for (int i = 0; i < n; i++) { const Dl *d = ph_dl_get(i); if (d->group[0] && grp_count(d) > 1) { int first = 1; for (int j = 0; j < i; j++) if (same_grp(ph_dl_get(j), d)) first = 0; if (!first) continue; } /* a season: one card */
    float ink = clampf((float)((app_now() - dlIn - 0.05 - shown * 0.06) / 0.4), 0, 1); ink = 1 - (1 - ink) * (1 - ink) * (1 - ink); shown++;
    if (!two) { y += dl_card(i, y, ink); n = ph_dl_count(); continue; }
    dcX = PAD + col * (dcW + cgap); float ch = dl_card(i, y, ink); n = ph_dl_count(); if (ch > rowH) rowH = ch; if (++col == cols) { y += rowH; rowH = 0; col = 0; } } /* (two a row, the row as tall as its taller card: a season opened makes room under both) */
  y += rowH; dcW = -1; dcAnim = 0;
  tween_to(&selT, selMode ? 1 : 0, 0.3f, EASE_WEB); tween_tick(&selT, phDt);
  dlV.max = y + dlV.pos - (SB_H - INS_B - BAR_H) + 20 + 120 * selT.v; if (dlV.max < 0) dlV.max = 0;
  { float k = clampf(dlV.pos / 140, 0, 1); k = k * k * (3 - 2 * k); phone_top_glass(INS_T, k); float px = F_H1 + 10 - (F_H1 + 10 - TITLE_SMALL) * k, cy = INS_T + 34 - 18 * k + text_line_height((int)px) / 2.0f;
    /* a tablet: the name, the room line under it and the settings scroll away with the cards (fading under the bar's
       row), the settings coming onto the bar's line at its right as the Library's order; Select stays where a phone has it */
    float sk0 = k, tsc = 0, tfa = 1; if (tb) { tsc = dlV.pos; tfa = 1 - clampf(dlV.pos / 120, 0, 1); k = 0; px = F_H1 + 10; ph_bar_trail("ph_sliders", dl_settings_act, clampf((dlV.pos - 70) / 90, 0, 1)); gfx_clip_push(0, INS_T - 8, SB_W, SB_H); gfx_opacity_push(tfa); }
    float cyT = INS_T + 34 - tsc + text_line_height((int)px) / 2.0f; if (!tb) cyT = cy;
    if (tb && n) dl_room_pill(INS_T + 108 - tsc);
    if (tfa > 0.01f) { float sw = n ? text_width(selMode ? T("Done") : T("Select"), F_SMALL, 700, 0) + 40 : 0, side = (sw > 72 ? sw : 72) + 16, mw = SB_W - 2 * (PAD + side); float fp = ph_fit_px(T("Downloads"), px, 900, -1.0f + 0.6f * k, mw); /* (between Select and its settings, in every language) */
      { float ntw = text_width(T("Downloads"), (int)fp, 900, -1.0f + 0.6f * k), nth = text_line_height((int)fp); ph_island_name(T("Downloads"), "ph_down"); ph_title_pill(SB_W / 2 - ntw / 2, INS_T + 34 - 18 * k - tsc + (text_line_height((int)px) - nth) / 2.0f, ntw, nth, k); } /* (scrolled: the name on a pill of the bar's glass, as the Library's) */
      gfx_opacity_push(ph_island_pages() ? 1 - k : 1); text_draw(T("Downloads"), SB_W / 2, INS_T + 34 - 18 * k - tsc + (text_line_height((int)px) - text_line_height((int)fp)) / 2.0f, (int)fp, 900, TXT, -1.0f + 0.6f * k, mw, ALIGN_CENTER); gfx_opacity_pop(); }
    if (tfa > 0.01f) { float r = 36, cx = SB_W - PAD - r, cy = cyT, pk = press_k(cx - r, cy - r, 2 * r, 2 * r), sc = 1 - 0.08f * pk; /* its settings, beside its name */
      gfx_scale_push(sc, sc, cx, cy); ph_glass(cx - r, cy - r, 2 * r, 2 * r, r, RGBA(16, 14, 22, 92)); gfx_ring(cx - r, cy - r, 2 * r, 2 * r, r, 1, WHITE_A(30)); icon_draw("ph_sliders", cx - 20, cy - 20, 40, WHITE_A(230)); gfx_scale_pop();
      hit_act(cx - r - 8, cy - r - 8, 2 * r + 16, 2 * r + 16, dl_settings_act, 0, 0); }
    if (tb) { gfx_opacity_pop(); gfx_clip_pop(); k = sk0; px = F_H1 + 10 - (F_H1 + 10 - TITLE_SMALL) * k; }
    if (n) { const char *sl = selMode ? T("Done") : T("Select"); float w = text_width(sl, F_SMALL, 700, 0) + 40, h2 = 72, x = PAD, pk = press_k(x, cy - h2 / 2, w, h2), sc = 1 - 0.06f * pk; /* Select, on the other side */
      gfx_scale_push(sc, sc, x + w / 2, cy); gfx_rrect(x, cy - h2 / 2, w, h2, h2 / 2, WHITE_A(pk > 0 ? (int)(18 + 22 * pk) : 14)); if (selMode) gfx_rrect(x, cy - h2 / 2, w, h2, h2 / 2, col_alpha(ACC, 0.36f)); else gfx_ring(x, cy - h2 / 2, w, h2, h2 / 2, 1, WHITE_A(26)); /* (as the title page's pills: flat, no glass) */ text_draw(sl, x + w / 2, cy - text_line_height(F_SMALL) / 2.0f, F_SMALL, 700, TXT, 0, 0, ALIGN_CENTER); gfx_scale_pop();
      hit_act(x - 8, cy - h2 / 2 - 8, w + 16, h2 + 16, sel_toggle, 0, 0); } }
  if (selT.v > 0.01f) { float bh = 92, by = SB_H - INS_B - BAR_H - bh - 24 + (1 - selT.v) * 160, bx = PAD, bw = SB_W - 2 * PAD; if (tb && bw > 900) { bx = SB_W / 2 - 450; bw = 900; } gfx_opacity_push(selT.v); /* (a tablet: no wider than a sheet, in the middle) */ /* the bar: all or none, delete */
    gfx_rrect(bx, by, bw, bh, bh / 2, RGBA(30, 28, 38, 248)); gfx_ring(bx, by, bw, bh, bh / 2, 1, WHITE_A(26)); /* (a plain bar: no glow under it, no glass) */
    const char *al = nSel >= n && n ? T("Select none") : T("Select all"); text_draw(al, bx + 34, by + bh / 2 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 700, TXT, 0, 0, ALIGN_START); hit_act(bx, by, bw / 2, bh, sel_all, 0, 0);
    char dlb[48], c[16]; snprintf(c, sizeof c, "%d", nSel); snprintf(dlb, sizeof dlb, "%s", nSel ? T1("Delete {n}", "n", c) : T("Delete")); float dw = text_width(dlb, F_SMALL + 1, 800, 0) + 50, dx = bx + bw - 12 - dw;
    gfx_rrect(dx, by + 12, dw, bh - 24, (bh - 24) / 2, nSel ? RGB(0xe5, 0x3e, 0x3e) : WHITE_A(20)); text_draw(dlb, dx + dw / 2, by + bh / 2 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 800, nSel ? WHITE_A(255) : TXT3, 0, 0, ALIGN_CENTER); hit_act(dx, by, dw, bh, sel_del, 0, 0);
    gfx_opacity_pop(); }
  phone_col_pop();
}
static void dl_settings_act(int a, int b) { (void)a; (void)b; void ph_settings_downloads(void); ph_settings_downloads(); app_go(SCR_SET, NULL, 0); }
static int dl_key(int k) { if (k == K_BACK && selMode) { selMode = 0; nSel = 0; return 1; } if (k == K_BACK) { app_go(SCR_HOME, NULL, 1); return 1; } if (k == K_CH_UP) { scroll_top(&dlV); return 1; } return 0; }
Screen phDl = { dl_enter, NULL, dl_key, NULL, dl_draw, NULL, NULL, NULL, NULL };
Screen phLib = { lib_enter, NULL, lib_key, lib_tick, lib_draw, lib_focused, NULL, NULL, NULL };

/* ---- Search ---- */
static float g_q_link(float xr, float y, const char *label, HitFn act) { float w = text_width(label, F_SMALL + 1, 700, 0), h = 60, x0 = xr - w; int pr = press_k(x0 - 14, y, w + 28, h) > 0.3f; /* quiet words to tap, at the end of a line */
  text_draw(label, x0, y + h / 2 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 700, pr ? WHITE_A(255) : ACC2, 0, 0, ALIGN_LEFT); hit_act(x0 - 14, y, w + 28, h, act, 0, 0); return w; }
#define MAXQ 12
static struct { char q[160]; double typedAt; int asked, sugAsked, editing; CatalogDef defs[MAXQ]; ItemList res[MAXQ]; int nd, got; char sug[6][128]; int nsug; ItemList sugItems; unsigned gen; Scroll v; int fr, fi; } Q;
static void q_got(ItemList *l, int cached, void *ud) { (void)cached; unsigned t = (unsigned)(uintptr_t)ud; if ((t >> 8) != (Q.gen & 0xffffff) || !l) { if (l) itemlist_free(l); return; } int k = t & 255; if (k < Q.nd) { itemlist_clear(&Q.res[k]); Q.res[k] = *l; free(l); Q.got++; } else itemlist_free(l); }
static void q_sug(ItemList *l, char names[6][128], int nn, void *ud) { if ((unsigned)(uintptr_t)ud != Q.gen) { if (l) itemlist_free(l); return; } Q.nsug = nn > 6 ? 6 : nn; for (int i = 0; i < Q.nsug; i++) snprintf(Q.sug[i], 128, "%s", names[i]); itemlist_clear(&Q.sugItems); if (l) { Q.sugItems = *l; free(l); } }
static Scroll qS[MAXQ];
/* a link instead of words (a stream's address, http or https, or a magnet link): one card, it plays as it is, nothing
   searched (as the TVs' Search, LG main 9ba2484c). The link button beside the field takes the one copied */
static char qLink[2100]; static int qLinkHint; static TEd qE; /* (the field's editor, defined below) */
static int is_link(const char *s) { while (*s == ' ') s++; return !strncasecmp(s, "http://", 7) || !strncasecmp(s, "https://", 8) || !strncasecmp(s, "magnet:", 7); }
static void link_take(const char *u) { while (*u == ' ') u++; snprintf(qLink, sizeof qLink, "%s", u); char *e = qLink + strlen(qLink); while (e > qLink && (e[-1] == ' ' || e[-1] == '\n' || e[-1] == '\r' || e[-1] == '\t')) *--e = 0; }
/* what a link is called: a magnet's name (dn=), else its file's name, else its site */
static void link_label(char *out, size_t cap, char *host, size_t hcap) { const char *u = qLink; out[0] = 0; if (host) host[0] = 0;
  if (!strncasecmp(u, "magnet:", 7)) { const char *d = strstr(u, "dn="); if (host) snprintf(host, hcap, "magnet"); if (d) { d += 3; size_t o = 0;
      for (; *d && *d != '&' && o + 1 < cap; d++) { if (*d == '+') out[o++] = ' '; else if (*d == '%' && isxdigit((unsigned char)d[1]) && isxdigit((unsigned char)d[2])) { char hx[3] = { d[1], d[2], 0 }; out[o++] = (char)strtol(hx, NULL, 16); d += 2; } else out[o++] = *d; } out[o] = 0; } }
  else { const char *h = strstr(u, "://"); h = h ? h + 3 : u; size_t hl = strcspn(h, "/?#"); if (host) snprintf(host, hcap, "%.*s", (int)(hl < 80 ? hl : 80), h);
    const char *pth = h + hl, *q = pth + strcspn(pth, "?#"), *b = q; while (b > pth && b[-1] != '/') b--; size_t o = 0;
    for (const char *c = b; c < q && o + 1 < cap; c++) { if (*c == '%' && c + 2 < q && isxdigit((unsigned char)c[1]) && isxdigit((unsigned char)c[2])) { char hx[3] = { c[1], c[2], 0 }; out[o++] = (char)strtol(hx, NULL, 16); c += 2; } else out[o++] = *c == '+' ? ' ' : *c; } out[o] = 0; }
  { char *dot = strrchr(out, '.'); if (dot && dot > out && strlen(dot) <= 5) { static const char *EXT[] = { ".mp4", ".mkv", ".avi", ".mov", ".webm", ".m4v", ".ts", ".m3u8", ".mpd", ".flv", ".wmv" }; for (unsigned i = 0; i < sizeof EXT / sizeof *EXT; i++) if (!strcasecmp(dot, EXT[i])) { *dot = 0; break; } } } /* (a film's name, not its file's kind) */
  if (!out[0]) snprintf(out, cap, "%s", host && host[0] ? host : T("Link")); }
static void search_layer_close(void); /* (Search over a page: put away before the film comes, as a title opened from it) */
static void play_link(void) {
  if (!qLink[0]) return; Stream st; memset(&st, 0, sizeof st); char nm[200]; link_label(nm, sizeof nm, NULL, 0);
  if (!strncasecmp(qLink, "magnet:", 7)) { if (!sb_magnet_url(qLink, st.url, sizeof st.url)) { toast(T("This magnet link names no torrent"), 2600, NULL); pplat_haptic_k(HK_THUD, 1); return; } st.p2p = 1; }
  else snprintf(st.url, sizeof st.url, "%s", qLink);
  snprintf(st.title, sizeof st.title, "%s", nm); snprintf(st.name, sizeof st.name, "%s", T("Link"));
  fprintf(stderr, "[search] a link played (%s)\n", st.p2p ? "torrent" : "address"); Q.editing = 0; phone_keyboard(0);
  { extern void ph_search_player_sync(int); ph_search_player_sync(1); }
  player_next_art(nm, "", "", ""); player_play_at(&st, "movie", "link", "link", 0); }
/* the field holds a link: the whole one (a long one pasted is cut in the field: the copied one it began from) */
static void link_sync(void) { if (!is_link(Q.q)) { if (qLink[0] && !qLinkHint) qLink[0] = 0; return; } qLinkHint = 0; const char *q = Q.q; while (*q == ' ') q++;
  if (qLink[0] && !strncmp(qLink, q, strlen(q))) return;
  char *c = SDL_HasClipboardText() ? SDL_GetClipboardText() : NULL; const char *cc = c; if (cc) while (*cc == ' ') cc++;
  if (cc && is_link(cc) && !strncmp(cc, q, strlen(q))) link_take(cc); else link_take(q); if (c) SDL_free(c); }
static void link_btn_act(int a, int b) { (void)a; (void)b; pplat_haptic_k(HK_TICK, 1);
  char *c = SDL_HasClipboardText() ? SDL_GetClipboardText() : NULL; const char *cc = c; if (cc) while (*cc == ' ') cc++;
  if (cc && is_link(cc)) { link_take(cc); snprintf(Q.q, sizeof Q.q, "%s", qLink); qE.len = (int)strlen(Q.q); qE.cur = qE.anc = 0; qE.scroll = 0; /* (its start shown: where it is from) */ for (int i = 0; i < Q.nd; i++) itemlist_clear(&Q.res[i]); Q.nd = Q.got = 0; Q.nsug = 0; Q.gen++; Q.asked = Q.sugAsked = 1; Q.editing = 0; phone_keyboard(0); fprintf(stderr, "[search] a copied link taken\n"); }
  else { Q.q[0] = 0; qE.cur = qE.anc = qE.len = 0; qLink[0] = 0; qLinkHint = 1; Q.editing = 1; phone_keyboard(1); } /* (none copied: the field opens for one, saying so) */
  if (c) SDL_free(c); }
static void link_card_act(int a, int b) { (void)a; (void)b; play_link(); }
static void q_ask(void) { for (int i = 0; i < Q.nd; i++) itemlist_clear(&Q.res[i]); Q.nd = Q.got = 0; Q.gen++; memset(qS, 0, sizeof qS); /* (a tablet's shelves: back to their starts) */ if (!Q.q[0] || is_link(Q.q)) Q.nsug = 0; itemlist_clear(&Q.sugItems); /* (the suggestions already shown stay) */ if (!Q.q[0] || is_link(Q.q)) return; /* (a link: its card, nothing searched) */
  Q.nd = sb_search_defs(Q.q, Q.defs, MAXQ); fprintf(stderr, "[search] asked: %d catalogs\n", Q.nd); for (int i = 0; i < Q.nd; i++) sb_catalog(&Q.defs[i], q_got, (void *)(uintptr_t)(((Q.gen & 0xffffff) << 8) | i)); if (!Q.sugAsked) { Q.sugAsked = 1; sb_suggest(Q.q, q_sug, (void *)(uintptr_t)Q.gen); } }
/* the suggestions on their own, as soon as the typing pauses a moment: long before the posters */
static unsigned sugGen; static void q_sug_only(ItemList *l, char names[6][128], int nn, void *ud) { if ((unsigned)(uintptr_t)ud != sugGen) { if (l) itemlist_free(l); return; } Q.nsug = nn > 6 ? 6 : nn; for (int i = 0; i < Q.nsug; i++) snprintf(Q.sug[i], 128, "%s", names[i]); itemlist_free(l); }
static void q_changed(void) { Q.typedAt = app_now(); Q.asked = 0; Q.sugAsked = 0; Q.fr = -1; } /* (typed in the system's own field) */
static TEd qE; static TEd *q_ed(void) { if (!qE.s) { qE.s = Q.q; qE.cap = sizeof Q.q; qE.kind = TED_SEARCH; qE.changed = q_changed; } return &qE; }
static void q_text(const char *t) { ted_insert(q_ed(), t); Q.typedAt = app_now(); Q.asked = 0; Q.sugAsked = 0; Q.fr = -1; }
static void field_act(int a, int b) { (void)a; (void)b; Q.fr = -1; Q.editing = 1; phone_keyboard(1); }
static void clear_act(int a, int b) { (void)a; (void)b; Q.q[0] = 0; qLink[0] = 0; qLinkHint = 0; Q.fr = -1; q_ask(); Q.editing = 1; phone_keyboard(1); }
static void unedit_act(int a, int b) { (void)a; (void)b; Q.editing = 0; phone_keyboard(0); if (Q.q[0] && !Q.asked) { Q.asked = 1; q_ask(); } }
static void q_recent_add(const char *q);
static void sug_act(int i, int b) { (void)b; if (i < Q.nsug) { snprintf(Q.q, sizeof Q.q, "%s", Q.sug[i]); q_recent_add(Q.q); Q.asked = 1; q_ask(); Q.editing = 0; phone_keyboard(0); } }
static void q_focus(int r, int i) { Q.fr = r; Q.fi = i; if (r >= 0 && r < Q.nd && i < Q.res[r].n) accent_tint_fetch(Q.res[r].items[i].id, Q.res[r].items[i].poster, Q.res[r].items[i].logo); }
static void q_enter(const void *p) { (void)p; bg_clear(); Q.fr = -1; if (!Q.q[0]) { Q.editing = 1; phone_keyboard(1); } }
static void q_leave(void) { phone_keyboard(0); Q.editing = 0; }
static void q_tick(float dt) { (void)dt; link_sync(); if (qLink[0] && !qLinkHint) { Q.sugAsked = Q.asked = 1; Q.nsug = 0; return; } if (!Q.sugAsked && Q.q[0] && app_now() - Q.typedAt > 0.12) { Q.sugAsked = 1; sugGen++; sb_suggest(Q.q, q_sug_only, (void *)(uintptr_t)sugGen); } /* the words first */
  if (!Q.asked && Q.q[0] && app_now() - Q.typedAt > 0.45) { Q.asked = 1; q_ask(); } }
static void so_key_back(void);
static void close_act(int a, int b) { (void)a; (void)b; so_key_back(); }
/* what was searched (asked with Return, a suggestion or a result opened): the latest first, eight kept, per profile.
   Kept on every device; a tablet's Search shows them before anything is typed */
static void q_recent_add(const char *q) { if (!q || !q[0]) return; cJSON *a = cJSON_CreateArray(); cJSON_AddItemToArray(a, cJSON_CreateString(q)); const cJSON *o = store_node("searchRecent"), *x;
  if (cJSON_IsArray(o)) cJSON_ArrayForEach(x, o) { if (cJSON_GetArraySize(a) >= 8) break; if (cJSON_IsString(x) && strcasecmp(x->valuestring, q)) cJSON_AddItemToArray(a, cJSON_CreateString(x->valuestring)); }
  store_set_node("searchRecent", a); }
static int rec_n(void) { const cJSON *o = store_node("searchRecent"); return cJSON_IsArray(o) ? cJSON_GetArraySize(o) : 0; }
static const char *rec_get(int i) { const cJSON *x = cJSON_GetArrayItem(store_node("searchRecent"), i); return cJSON_IsString(x) ? x->valuestring : ""; }
static void rec_act(int i, int b) { if (i < 0 || i >= rec_n()) return; if (b) { cJSON *a = cJSON_CreateArray(); for (int j = 0; j < rec_n(); j++) if (j != i) cJSON_AddItemToArray(a, cJSON_CreateString(rec_get(j))); store_set_node("searchRecent", a); pplat_haptic_k(HK_PICK, 0.5f); return; } /* (its x: that one goes) */
  snprintf(Q.q, sizeof Q.q, "%s", rec_get(i)); ted_reset(q_ed()); q_recent_add(Q.q); Q.asked = 1; Q.sugAsked = 1; Q.nsug = 0; q_ask(); Q.editing = 0; phone_keyboard(0); }
static void rec_clear(int a, int b) { (void)a; (void)b; store_set_node("searchRecent", cJSON_CreateArray()); pplat_haptic_k(HK_PICK, 0.6f); }
/* ---- a tablet's Search: the field at the top under the bar (as the iPad's own apps: no keyboard to ride on with a
   keyboard attached), suggestions dropping from it, the recent searches under it before anything is typed; the results
   as shelves, one a kind (one kind alone: a grid) ---- */
/* the link's card: what it is and where from, the play mark on the accent; a tap plays it (its height and gap) */
static float link_card(float cx0, float ccy, float cw) {
    char nm[200], host[96]; link_label(nm, sizeof nm, host, sizeof host); float ch = 168, d = 104; int pr = ph_pressed(cx0, ccy, cw, ch);
    gfx_scale_push(pr ? 0.98f : 1, pr ? 0.98f : 1, cx0 + cw / 2, ccy + ch / 2); gfx_shadow(cx0, ccy + 8, cw, ch, 32, 30, BLACK_A(120)); glass_rrect(cx0, ccy, cw, ch, 32, RGBA(34, 31, 44, 240), 0.2f, 0.02f, 0.6f);
    float dx = cx0 + 32, dy = ccy + (ch - d) / 2; gfx_circle(dx + d / 2, dy + d / 2, d / 2, ACC | 0xff000000u); gfx_rrect_v(dx, dy, d, d, d / 2, WHITE_A(60), WHITE_A(0)); icon_draw("p_play", dx + d / 2 - 24, dy + d / 2 - 26, 52, ACC_FG);
    float tx = dx + d + 28, tw = cx0 + cw - 32 - tx; int nl = text_wrap_count(nm, tw, 2, F_BODY + 4, 800, -0.2f); if (nl < 1) nl = 1; float lh = text_line_height(F_BODY + 4), sh2 = text_line_height(F_SMALL), tot = nl * lh + 8 + sh2, ty = ccy + (ch - tot) / 2;
    text_draw_wrapped(nm, tx, ty, tw, 2, F_BODY + 4, 800, TXT, -0.2f, ALIGN_START, lh);
    { char sub[200]; snprintf(sub, sizeof sub, "%s  \xc2\xb7  %s", T("Play link"), host); text_draw(sub, tx, ty + nl * lh + 8, F_SMALL, 600, ACC2, 0, tw, ALIGN_START); }
    gfx_scale_pop(); hit_act(cx0, ccy, cw, ch, link_card_act, 0, 0); return ch + 30; }
static void q_draw_tab(void) {
  float fw = fminf(SB_W - 2 * PAD, 1100), fx = SB_W / 2 - fw / 2, fh = 88, fieldY = INS_T + 6, top = fieldY + fh + 22, bot = SB_H - (KB_H > INS_B ? KB_H : INS_B);
  if (Q.editing) hit_act(0, 0, SB_W, SB_H, unedit_act, 0, 0);
  ph_drag(0, top - 22, SB_W, bot - top + 22, &Q.v, 1); scroll_tick(&Q.v);
  float y = top + 8 - Q.v.pos; gfx_clip_push(0, fieldY + fh / 2, SB_W, SB_H);
  if (qLink[0] && !qLinkHint) y += link_card(fx, y + 10, fw); /* (a link: its card alone, as on the phone) */
  else if (!Q.q[0]) { int rn = rec_n(); /* nothing typed: the recent searches, else what it finds */
    if (rn) { text_draw(T("Recent"), fx, y, F_H2 - 2, 800, TXT, -0.3f, fw - 200, ALIGN_START); g_q_link(fx + fw, y - 6, T("Clear"), rec_clear); y += 64;
      for (int i = 0; i < rn; i++) { float rh = 80, pr = ph_pressed(fx, y, fw - 90, rh); if (pr) gfx_rrect(fx - 12, y, fw + 24, rh, 18, WHITE_A(16));
        icon_draw("ph_search", fx + 4, y + rh / 2 - 18, 36, WHITE_A(110)); text_draw(rec_get(i), fx + 60, y + rh / 2 - text_line_height(F_BODY) / 2.0f, F_BODY, 500, TXT, 0, fw - 160, ALIGN_START);
        icon_draw("ph_x", fx + fw - 40, y + rh / 2 - 16, 32, WHITE_A(press_hv(fx + fw - 80, y, 92, rh) > 0.3f ? 230 : 110)); if (i < rn - 1) gfx_rect(fx + 60, y + rh, fw - 60, 1, WHITE_A(18));
        hit_act(fx - 12, y, fw - 80, rh, rec_act, i, 0); hit_act(fx + fw - 80, y, 92, rh, rec_act, i, 1); y += rh; } }
    else { float cy = top + (bot - top) * 0.3f; ph_empty(cy, "ph_search", T("Search"), T("Films, series and people, from your addons.")); y = cy + 330; } }
  else { int ord[MAXQ], no = 0, used[MAXQ] = { 0 }, nres = 0; for (int i = 0; i < Q.nd; i++) if (!used[i]) for (int j = i; j < Q.nd; j++) if (!used[j] && !strcmp(Q.defs[j].type, Q.defs[i].type)) { used[j] = 1; ord[no++] = j; }
    for (int o = 0; o < no; o++) nres += Q.res[ord[o]].n > 0;
    for (int o = 0; o < no; o++) { int i = ord[o]; if (Q.res[i].n <= 0) continue; char t[200]; snprintf(t, sizeof t, "%s", Q.defs[i].title); int words = 0; for (char *c = t; *c; c++) if (*c != ' ' && *c != '.' && (unsigned char)*c != 0xc2 && (unsigned char)*c != 0xb7 && *c != '-') { words = 1; break; }
      if (!words) { const char *ty = Q.defs[i].type; snprintf(t, sizeof t, "%s", !strcmp(ty, "collection") ? T("Collections") : !strcmp(ty, "movie") ? T("Movies") : !strcmp(ty, "series") ? T("Series") : !strcmp(ty, "tv") || !strcmp(ty, "channel") ? T("Channels") : ty); if (t[0] >= 'a' && t[0] <= 'z') t[0] -= 32; }
      if (nres > 1) { y += row_draw(t, &Q.res[i], 0, y, &qS[i], i, q_focus, Q.fr == i ? Q.fi : -1); continue; } /* (a shelf a kind: every kind at a glance) */
      if (t[0]) { text_draw(t, PAD, y, (int)((F_H2 - 2) * ph_tk() + 0.5f), 800, TXT, -0.3f, SB_W - 2 * PAD, ALIGN_START); y += 52 * ph_tk(); }
      y += poster_grid(&Q.res[i], y, q_focus, i, Q.fr == i ? Q.fi : -1) + 20; }
    if (Q.asked && Q.got < Q.nd) { spinner(SB_W / 2, y + 50, 20); y += 100; }
    else if (Q.asked && Q.nd && !nres) { float cy = top + (bot - top) * 0.3f; ph_empty(cy, "ph_search", T("None found"), NULL); y = cy + 200; } }
  gfx_clip_pop();
  if (Q.editing && Q.q[0] && Q.nsug) hit_act(0, 0, SB_W, SB_H, unedit_act, 0, 0); /* dropdown open: clicking anywhere outside dismisses it */
  Q.v.max = y + Q.v.pos - bot + 40; if (Q.v.max < 0) Q.v.max = 0;
  gfx_rrect_v(0, fieldY + fh / 2, SB_W, top - fieldY - fh / 2 + 6, 0, col_alpha(PAGE | 0xff000000u, 0.9f), col_alpha(PAGE | 0xff000000u, 0)); /* (what scrolls up fades under the field) */
  /* the field, the link button beside it (the phone's twin) */
  float lr = fh / 2, ffw = fw - 2 * lr - 12, cy = fieldY + fh / 2; gfx_shadow(fx, fieldY + 6, ffw, fh, fh / 2, 22, BLACK_A(120)); glass_rrect(fx, fieldY, ffw, fh, fh / 2, RGBA(34, 31, 44, 240), 0.2f, 0.02f, 0.6f); if (Q.editing) gfx_ring(fx, fieldY, ffw, fh, fh / 2, 2, col_alpha(ACC2, 0.8f));
  icon_draw("ph_search", fx + 22, cy - 20, 40, WHITE_A(150));
  hit_act(fx, fieldY, 76, fh, field_act, 0, 0); if (ted_field(q_ed(), fx + 76, fieldY, ffw - 160, fh, F_BODY + 2, 500, TXT, qLinkHint ? T("Paste a link") : T("Titles, people, genres"), WHITE_A(105), Q.editing, 0)) field_act(0, 0);
  if (Q.q[0]) { icon_draw("ph_x", fx + ffw - 62, cy - 20, 40, WHITE_A(160)); hit_act(fx + ffw - 84, fieldY, 84, fh, clear_act, 0, 0); }
  { float lx = fx + ffw + 12; int on = qLinkHint || (qLink[0] != 0), lp = ph_pressed(lx, fieldY, 2 * lr, 2 * lr); /* lit while a link is in the field */
    gfx_shadow(lx, fieldY + 6, 2 * lr, 2 * lr, lr, 22, BLACK_A(120)); glass_rrect(lx, fieldY, 2 * lr, 2 * lr, lr, lp ? RGBA(60, 56, 74, 240) : RGBA(34, 31, 44, 236), 0.2f, 0.02f, 0.6f);
    if (on) gfx_ring(lx, fieldY, 2 * lr, 2 * lr, lr, 2, col_alpha(ACC2, 0.8f)); icon_draw("ph_link", lx + lr - 22, cy - 22, 44, on ? (ACC2 | 0xff000000u) : WHITE_A(240)); hit_act(lx, fieldY, 2 * lr, 2 * lr, link_btn_act, 0, 0); }
  /* the suggestions: dropping from the field, nearest it first, never under the keyboard */
  if (Q.q[0] && Q.nsug && Q.editing) { float rh = 76, sy = fieldY + fh + 12; int ns = Q.nsug; while (ns > 1 && sy + ns * rh + 16 > bot - 16) ns--; float sh = ns * rh + 16;
    gfx_shadow(fx, sy, fw, sh, 26, 30, BLACK_A(130)); glass_rrect(fx, sy, fw, sh, 26, RGBA(30, 27, 40, 245), 0.16f, 0.02f, 0.6f); hit_shield(fx, sy, fw, sh);
    for (int i = 0; i < ns; i++) { float ry = sy + 8 + i * rh; float pk = press_hv(fx + 8, ry, fw - 16, rh); if (pk > 0) gfx_rrect(fx + 8, ry, fw - 16, rh, 18, WHITE_A((int)(18 * pk)));
      icon_draw("ph_search", fx + 24, ry + 20, 36, WHITE_A(110)); text_draw(Q.sug[i], fx + 76, ry + rh / 2 - text_line_height(F_BODY) / 2.0f, F_BODY, 500, TXT, 0, fw - 100, ALIGN_START); hit_act(fx + 8, ry, fw - 16, rh, sug_act, i, 0); } }
}
static void q_draw(void) {
  if (ph_tablet()) { q_draw_tab(); return; }
  float fieldY = SB_H - (KB_H > INS_B ? KB_H : INS_B) - 18 - 88, top = INS_T + 88; /* the field rides on the keyboard */
  ph_drag(0, top, SB_W, fieldY - top, &Q.v, 1); scroll_tick(&Q.v);
  float y = top + 10 - Q.v.pos;
  /* the rows of one kind together (every collections row next to each other, then films, series...: in the order each kind first came), each with a heading:
     the catalog's name, or, when it has no words, its kind */
  { int ord[MAXQ], no = 0, used[MAXQ] = { 0 }; for (int i = 0; i < Q.nd; i++) if (!used[i]) for (int j = i; j < Q.nd; j++) if (!used[j] && !strcmp(Q.defs[j].type, Q.defs[i].type)) { used[j] = 1; ord[no++] = j; }
    for (int o = 0; o < no; o++) { int i = ord[o]; if (Q.res[i].n <= 0) continue; char t[200]; snprintf(t, sizeof t, "%s", Q.defs[i].title); int words = 0; for (char *c = t; *c; c++) if (*c != ' ' && *c != '.' && (unsigned char)*c != 0xc2 && (unsigned char)*c != 0xb7 && *c != '-') { words = 1; break; }
      if (!words) { const char *ty = Q.defs[i].type; snprintf(t, sizeof t, "%s", !strcmp(ty, "collection") ? T("Collections") : !strcmp(ty, "movie") ? T("Movies") : !strcmp(ty, "series") ? T("Series") : !strcmp(ty, "tv") || !strcmp(ty, "channel") ? T("Channels") : ty); if (t[0] >= 'a' && t[0] <= 'z') t[0] -= 32; }
      if (t[0]) { text_draw(t, PAD, y, F_H2 - 2, 800, TXT, -0.3f, SB_W - 2 * PAD, ALIGN_START); y += 52; }
      y += poster_grid(&Q.res[i], y, q_focus, i, Q.fr == i ? Q.fi : -1) + 20; } }
  if (Q.q[0] && Q.asked && Q.got < Q.nd) spinner(SB_W / 2, y + 50, 20);
  if (qLink[0] && !qLinkHint) y += link_card(PAD, y + 10, SB_W - 2 * PAD);
  else if (!Q.q[0]) { float iy = top + (fieldY - top) * 0.35f; icon_draw("ph_search", SB_W / 2 - 50, iy, 100, WHITE_A(40)); text_draw_wrapped(T("Films, series and people, from your addons."), SB_W / 2, iy + 130, SB_W - 4 * PAD, 3, F_BODY, 500, TXT2, 0, ALIGN_CENTER, 34); }
  else if (Q.asked && Q.got >= Q.nd) { int any = 0; /* (none asked at all: said too, never a blank page) */ for (int i = 0; i < Q.nd; i++) any += Q.res[i].n; if (!any) text_draw(T("None found"), PAD, y + 10, F_BODY, 500, TXT2, 0, 0, ALIGN_START); }
  Q.v.max = y + Q.v.pos - fieldY + 40;
  { float th = INS_T + 88; gfx_rect(0, 0, SB_W, th, col_alpha(PAGE | 0xff000000u, 0.6f)); text_draw(T("Search"), PAD, INS_T + 44 - text_line_height(F_H2) / 2.0f, F_H2, 800, TXT, -0.3f, 0, ALIGN_START); }
  if (Q.editing && KB_H > 0) hit_act(0, 0, SB_W, SB_H, close_act, 0, 0); /* typing: a tap anywhere else puts the keyboard away and goes back to the page */
  /* the bottom: the page fades under it, suggestions rise above the field, nearest the thumb first */
  gfx_rrect_v(0, fieldY - 100, SB_W, SB_H - fieldY + 100, 0, col_alpha(PAGE | 0xff000000u, 0), col_alpha(PAGE | 0xff000000u, 0.95f));
  if (Q.q[0] && Q.nsug && Q.editing) { float rh = 76, sh = Q.nsug * rh + 16, sy = fieldY - 16 - sh;
    gfx_shadow(PAD - 8, sy, SB_W - 2 * PAD + 16, sh, 26, 30, BLACK_A(130)); glass_rrect(PAD - 8, sy, SB_W - 2 * PAD + 16, sh, 26, RGBA(30, 27, 40, 245), 0.16f, 0.02f, 0.6f); hit_shield(PAD - 8, sy, SB_W - 2 * PAD + 16, sh);
    for (int i = 0; i < Q.nsug; i++) { float ry = sy + 8 + (Q.nsug - 1 - i) * rh; if (ph_pressed(PAD, ry, SB_W - 2 * PAD, rh)) gfx_rrect(PAD, ry, SB_W - 2 * PAD, rh, 18, WHITE_A(16));
      icon_draw("ph_search", PAD + 16, ry + 20, 36, WHITE_A(110)); text_draw(Q.sug[i], PAD + 68, ry + rh / 2 - text_line_height(F_BODY) / 2.0f, F_BODY, 500, TXT, 0, SB_W - 2 * PAD - 84, ALIGN_START); hit_act(PAD, ry, SB_W - 2 * PAD, rh, sug_act, i, 0); } }
  float r = 44, cy = fieldY + 44; int pr = ph_pressed(18, fieldY, 2 * r, 2 * r); gfx_shadow(18, fieldY + 6, 2 * r, 2 * r, r, 22, BLACK_A(120)); glass_rrect(18, fieldY, 2 * r, 2 * r, r, pr ? RGBA(60, 56, 74, 240) : RGBA(34, 31, 44, 236), 0.2f, 0.02f, 0.6f);
  icon_draw("ph_back", 18 + r - 22, cy - 22, 44, WHITE_A(240)); hit_act(18, fieldY, 2 * r, 2 * r, close_act, 0, 0);
  float fx = 18 + 2 * r + 12, fw = SB_W - 18 - fx - (2 * r + 12); gfx_shadow(fx, fieldY + 6, fw, 88, 44, 22, BLACK_A(120));
  glass_rrect(fx, fieldY, fw, 88, 44, RGBA(34, 31, 44, 240), 0.2f, 0.02f, 0.6f); if (Q.editing) gfx_ring(fx, fieldY, fw, 88, 44, 2, col_alpha(ACC2, 0.8f));
  icon_draw("ph_search", fx + 22, cy - 20, 40, WHITE_A(150));
  hit_act(fx, fieldY, 76, 88, field_act, 0, 0); if (ted_field(q_ed(), fx + 76, fieldY, fw - 160, 88, F_BODY + 2, 500, TXT, qLinkHint ? T("Paste a link") : T("Titles, people, genres"), WHITE_A(105), Q.editing, 0)) field_act(0, 0);
  if (Q.q[0]) { icon_draw("ph_x", fx + fw - 62, cy - 20, 40, WHITE_A(160)); hit_act(fx + fw - 84, fieldY, 84, 88, clear_act, 0, 0); }
  { float lx = fx + fw + 12; int on = qLinkHint || (qLink[0] != 0), lp = ph_pressed(lx, fieldY, 2 * r, 2 * r); /* the link button, the back button's twin: lit while a link is in the field */
    gfx_shadow(lx, fieldY + 6, 2 * r, 2 * r, r, 22, BLACK_A(120)); glass_rrect(lx, fieldY, 2 * r, 2 * r, r, lp ? RGBA(60, 56, 74, 240) : RGBA(34, 31, 44, 236), 0.2f, 0.02f, 0.6f);
    if (on) gfx_ring(lx, fieldY, 2 * r, 2 * r, r, 2, col_alpha(ACC2, 0.8f));
    icon_draw("ph_link", lx + r - 22, cy - 22, 44, on ? (ACC2 | 0xff000000u) : WHITE_A(240)); hit_act(lx, fieldY, 2 * r, 2 * r, link_btn_act, 0, 0); }
}
static int q_key(int k) {
  if (Q.editing && ted_key(q_ed(), k)) return 1;
  if (Q.editing && k == K_BACK) { if (Q.q[0]) { ted_backspace(q_ed()); Q.typedAt = app_now(); Q.asked = 0; Q.sugAsked = 0; } else { Q.editing = 0; phone_keyboard(0); } return 1; }
  if (Q.editing && k == K_OK) { if (qLink[0] && !qLinkHint) { play_link(); return 1; } Q.editing = 0; phone_keyboard(0); q_recent_add(Q.q); Q.asked = 1; q_ask(); return 1; }
  if (k == K_OK && Q.fr >= 0 && Q.fr < Q.nd && Q.fi < Q.res[Q.fr].n) { app_open_item(&Q.res[Q.fr].items[Q.fi]); return 1; }
  if (k == K_CH_UP) { scroll_top(&Q.v); Q.editing = 1; phone_keyboard(1); return 1; }
  return 0; }
static const Item *q_focused(void) { return Q.fr >= 0 && Q.fr < Q.nd && Q.fi < Q.res[Q.fr].n ? &Q.res[Q.fr].items[Q.fi] : NULL; }
Screen phSearch = { q_enter, q_leave, q_key, q_tick, q_draw, q_focused, NULL, q_text, NULL };

/* ---- sign-in ---- */
static struct { char email[128], pass[128]; int field, busy, errF; double errAt; char err[200]; } G; /* errF: where the error shows: 0 under Email, 1 under Password, 2 under Continue */
static void on_lib(int changed, void *ud) { (void)changed; (void)ud; app_refresh_boards(); }
static void on_addons(int changed, void *ud) { (void)changed; (void)ud; }
static void g_error(int f, const char *msg) { G.errF = f; G.errAt = app_now(); snprintf(G.err, sizeof G.err, "%s", msg); pplat_haptic_k(HK_THUD, 1); }
static int has(const char *s, const char *w) { for (; s && *s; s++) if (!strncasecmp(s, w, strlen(w))) return 1; return 0; }
static void on_login(int ok, const char *err, void *ud) { (void)ud; G.busy = 0;
  if (!ok) { if (has(err, "No connection")) g_error(2, T("No connection. Check your internet and try again."));
    else if (has(err, "pass")) g_error(1, T("Wrong password"));
    else if (has(err, "user") || has(err, "email") || has(err, "found")) g_error(0, T("No account with this email"));
    else g_error(2, err && *err ? err : T("Could not sign in. Try again.")); return; }
  phone_keyboard(0); if (!store_node("lib") || !cJSON_GetArraySize(store_node("lib"))) { store_set("accent", "logo"); accent_apply(); } /* an account signed in: its colours from each title's logo, to begin with */ sb_sync_addons(on_addons, NULL); sb_pull_library(on_lib, NULL); app_go(SCR_HOME, NULL, 1); }
static void go_act(int a, int b) { (void)b; if (a == 1) { phone_keyboard(0); app_go(SCR_HOME, NULL, 1); return; } if (G.busy) return; G.err[0] = 0;
  { const char *at = strchr(G.email, '@'); if (!G.email[0]) { g_error(0, T("Enter your email")); return; } if (!at || at == G.email || !strchr(at, '.')) { g_error(0, T("That email doesn\u2019t look right")); return; } }
  if (!G.pass[0]) { g_error(1, T("Enter your password")); return; } G.busy = 1; phone_keyboard(0); sb_login(G.email, G.pass, on_login, NULL); }
static void g_changed(void) { if (G.err[0] && (G.errF == G.field || G.errF == 2)) G.err[0] = 0; } /* (typing again: the error goes) */
static TEd gE, gP; static TEd *g_ed(void) { if (!gE.s) { gE.changed = gP.changed = g_changed; gE.s = G.email; gE.cap = sizeof G.email; gE.lower = 1; gE.kind = TED_EMAIL; gE.maxCh = 0; gP.kind = TED_PASS; gP.s = G.pass; gP.cap = sizeof G.pass; } return G.field ? &gP : &gE; }
static void field2_act(int a, int b) { (void)b; G.field = a; phone_keyboard(1); }
static void g_text(const char *t) { char *f = G.field ? G.pass : G.email; if (G.err[0] && (G.errF == G.field || G.errF == 2)) G.err[0] = 0; /* typing again: it goes */ (void)f; ted_insert(g_ed(), t); }
static Orbs gOrbs; static double gT0;
static void g_enter(const void *p) { (void)p; bg_clear(); if (!G.email[0]) { const char *em = js_str(store_node("user"), "email", ""); if (*em) { snprintf(G.email, sizeof G.email, "%s", em); G.field = 1; } } /* (signed in before: its email already there) */ G.busy = 0; memset(&gOrbs, 0, sizeof gOrbs); orbs_place(&gOrbs, 0, 2.2f); gT0 = app_now(); }
static void link_act(int a, int b) { (void)b;
  if (a) { /* Forgot password: Stremio's page for the email typed, as its web app opens it (the bare page is a 404) */
    const char *at = strchr(G.email, '@'); if (!G.email[0]) { g_error(0, T("Enter your email")); return; } if (!at || at == G.email || !strchr(at, '.') || strchr(G.email, ' ')) { g_error(0, T("That email doesn\xe2\x80\x99t look right")); return; }
    char u[400]; snprintf(u, sizeof u, "https://www.strem.io/reset-password/%s", G.email); phone_keyboard(0); pplat_open_url(u); return; }
  phone_keyboard(0); pplat_open_url("https://web.stremio.com/#/intro?form=sign-up"); }
void ph_liquid_bubble(float x, float y, float w, float h, float r, float press); void ph_glass_grab_liquid(void);
/* a field as a line: its words over a hairline that turns the accent while typing in it */
/* an error under its place: a red dot and a short line, coming in; returns the room it takes */
static float g_err_line(float x, float y, float w) { float k = ease_apply(EASE_OUT, (float)(app_now() - G.errAt) / 0.3f);
  gfx_opacity_push(k); gfx_offset_push(0, -8 * (1 - k)); uint32_t c = RGB(0xff, 0x8a, 0x80); float lh = text_line_height(F_SMALL);
  gfx_circle(x + 6, y + lh / 2, 6, c); int n = text_draw_wrapped(G.err, x + 24, y, w - 24, 2, F_SMALL, 600, c, 0, ALIGN_START, lh + 4);
  gfx_offset_pop(); gfx_opacity_pop(); return n * (lh + 4) + 14; }
static void g_field(float x, float y, float w, const char *value, const char *hint, int focused, int secret, int idx) {
  int bad = G.err[0] && G.errF == idx; float st = (float)(app_now() - G.errAt), sh = bad && st < 0.45f ? sinf(st * 46) * 12 * (1 - st / 0.45f) : 0; /* a little shake where it went wrong */
  gfx_offset_push(sh, 0);
  char shown[400]; if (secret) { int n = 0; for (const char *p = value; *p && n < 80; p++) if ((*p & 0xc0) != 0x80) { memcpy(shown + n * 3, "\xe2\x80\xa2", 3); n++; } shown[n * 3] = 0; } else snprintf(shown, sizeof shown, "%s", value);
  float h = 84, ty = y + h / 2 - text_line_height(F_BODY + 2) / 2.0f, tw = 0;
  (void)shown; (void)ty; (void)tw; g_ed(); if (ted_field(idx ? &gP : &gE, x, y, w, h, F_BODY + 2, 500, TXT, hint, WHITE_A(110), focused, secret)) field2_act(idx, 0);
  gfx_rect(x, y + h - 2, w, 2, WHITE_A(40)); if (bad) gfx_rect(x, y + h - 2, w, 2, RGB(0xff, 0x8a, 0x80)); else if (focused) gfx_rect(x, y + h - 2, w, 2, 0xffb794ffu);
  gfx_offset_pop(); }
/* words you can tap, quiet */
static float g_link(float x, float y, const char *label, int px, int align, HitFn act, int a) {
  float w = text_width(label, px, 600, 0), h = 60, x0 = align == ALIGN_END ? x - w : x; int pr = press_k(x0 - 12, y, w + 24, h) > 0.3f;
  text_draw(label, x0, y + h / 2 - text_line_height(px) / 2.0f, px, 600, WHITE_A(pr ? 255 : 175), 0, 0, ALIGN_LEFT); hit_act(x0 - 12, y, w + 24, h, act, a, 0); return w; }
static void kb_off_act(int a, int b) { (void)a; (void)b; phone_keyboard(0); }
static void g_draw(void) {
  float t = (float)(app_now() - gT0), in = ease_apply(EASE_OUT, t / 0.7f);
  gfx_rect(0, 0, SB_W, SB_H, PAGE);
  { orbs_step(&gOrbs, app_dt(), 0, 1, 2.2f); Orbs w = gOrbs; for (int i = 0; i < 2; i++) { float ph = i * 2.1f; w.p[i][0] += sinf(t * 0.55f + ph) * SB_W * 0.07f; w.p[i][1] += cosf(t * 0.43f + ph * 1.3f) * SB_H * 0.05f; } /* the start screen's glows, drifting on */
    uint32_t sv[4] = { ACC, ACC2, ACC3, ACC_D }; ACC = 0xff8c5cffu; ACC2 = 0xffb794ffu; ACC3 = 0xffc9b8ffu; ACC_D = 0xff5b34e6u; orbs_draw(&w, 1); ACC = sv[0]; ACC2 = sv[1]; ACC3 = sv[2]; ACC_D = sv[3]; }
  ph_glass_grab_liquid(); /* the glows under the mark's glass */
  int typing = SDL_IsTextInputActive() || phone_keyboard_on(); float X = PAD + 8, W = SB_W - 2 * X; /* (the system's own field: SDL's input never starts, the keyboard's state says it) */
  int side = SB_W > SB_H * 1.25f; float LX = X, LW = side ? SB_W * 0.5f - X - 40 : W; if (side) W = LW; /* sideways: the mark and the title on the left half, the form on the right, the links under the title */
  if (typing) hit_act(0, 0, SB_W, SB_H, kb_off_act, 0, 0); /* a tap outside the fields: the keyboard goes */
  float kb = clampf(KB_H / (SB_H * 0.3f), 0, 1), y = side ? fmaxf(INS_T + 24, (SB_H - 340) / 2) : INS_T + SB_H * 0.1f * (1 - kb) + 24 * kb; /* the keyboard up: the mark goes to the top, still there */
  gfx_opacity_push(in);
  /* the mark: the play sign and the name on a bubble of the bar's liquid glass, hugging them */
  { float h = 92, ic = 52, tw = text_width("ORIGIN", 30, 800, 12), w = 30 + ic + 18 + tw + 30 - 12, x = X - 6; gfx_offset_push(0, 16 * (1 - in));
    ph_liquid_bubble(x, y, w, h, h / 2, 0);
    gfx_rrect_v(x + 30, y + (h - ic) / 2, ic, ic, ic / 2, RGB(0x6a, 0x45, 0xe0), RGB(0x2f, 0x1a, 0x9e)); { float S = ic * 512 / 264.0f, cx = x + 30 + ic / 2, cy = y + h / 2; icon_draw("o_play", cx - S * 256 / 512, cy - S * 226 / 512, S, WHITE_A(255)); }
    text_draw("ORIGIN", x + 30 + ic + 18, y + h / 2 - text_line_height(30) / 2.0f, 30, 800, WHITE_A(250), 12, 0, ALIGN_LEFT); gfx_offset_pop(); y += h + SB_H * 0.07f * (1 - kb) + 36 * kb;
    if (KB_H > 0 && !side) { float need = 96 + 84 + 108 + 128 + 84 + (G.err[0] ? 60 : 0), over = y + need - (SB_H - KB_H - 24); if (over > 0) y -= over; } } /* the rest above the keyboard (under the mark if it must) */
  { float k = ease_apply(EASE_OUT, (t - 0.08f) / 0.7f); gfx_offset_push(0, 22 * (1 - k));
    text_draw(T("Sign in"), X, y, 76, 800, WHITE_A(255), -2.2f, W, ALIGN_START); y += 96;
    text_draw(T("Use your Stremio account"), X, y, F_BODY, 500, TXT2, 0, W, ALIGN_START); y += 84; gfx_offset_pop(); }
  if (side) { X = SB_W * 0.5f + 24; W = SB_W - X - PAD - 8; y = KB_H > 0 ? INS_T + 24 : fmaxf(INS_T + 24, (SB_H - 330) / 2); } /* (the form on the right half: centred, or at the top with the keyboard up) */
  { float k = ease_apply(EASE_OUT, (t - 0.16f) / 0.7f); gfx_offset_push(0, 22 * (1 - k));
    static float rm[2] = { 24, 44 }; float er = 12 + text_line_height(F_SMALL) + 4 + 14; /* the room under a field opens for its error, smoothly */
    for (int i = 0; i < 2; i++) { float tg = G.err[0] && G.errF == i ? er + (i ? 20 : 0) : (i ? 44 : 24); rm[i] += (tg - rm[i]) * clampf(phDt * 16, 0, 1); }
    g_field(X, y, W, G.email, T("Email"), typing && G.field == 0, 0, 0); y += 84; if (G.err[0] && G.errF == 0) g_err_line(X, y + 12, W); y += rm[0];
    g_field(X, y, W, G.pass, T("Password"), typing && G.field == 1, 1, 1); y += 84; if (G.err[0] && G.errF == 1) g_err_line(X, y + 12, W); y += rm[1];
    /* Sign in: a pill hugging its words, at the end of the line; Forgot password at its start */
    { int ok = G.email[0] && G.pass[0]; const char *lb = G.busy ? T("Signing in…") : T("Continue"); float h = 84, tw = text_width(lb, F_BODY + 1, 750, 0), w = 40 + tw + 14 + 30 + 34, x = X + W - w; float pk = press_k(x, y, w, h);
      gfx_scale_push(1 - 0.04f * pk, 1 - 0.04f * pk, x + w / 2, y + h / 2);
      ph_liquid_bubble(x, y, w, h, h / 2, pk); if (ok) gfx_rrect(x, y, w, h, h / 2, col_alpha(0xff7a4cf5u, 0.5f)); /* the bar's glass; lit, the accent inside it, as the bar's lit pills */
      text_draw(lb, x + 40, y + h / 2 - text_line_height(F_BODY + 1) / 2.0f, F_BODY + 1, 750, WHITE_A(ok ? 255 : 140), 0, 0, ALIGN_LEFT);
      if (G.busy) spinner(x + w - 34 - 15, y + h / 2, 13); else icon_draw("ph_chev", x + w - 34 - 30, y + h / 2 - 15, 30, WHITE_A(ok ? 255 : 140));
      gfx_scale_pop(); hit_act(x, y, w, h, go_act, 0, 0);
      g_link(X, y + 12, T("Forgot password?"), F_SMALL, ALIGN_START, link_act, 1);
      if (G.err[0] && G.errF == 2) g_err_line(X, y + h + 24, W); }
    gfx_offset_pop(); }
  if (!typing) { float ly = SB_H - INS_B - 60 - 36; if (side) { X = LX; W = LW; } gfx_rect(X, ly - 22, W, 1, WHITE_A(22)); /* (sideways: under the title, the left half) */
    g_link(X, ly, T("Create account"), F_SMALL, ALIGN_START, link_act, 0); g_link(X + W, ly, T("Not now"), F_SMALL, ALIGN_END, go_act, 1); }
  gfx_opacity_pop();
}
static int g_key(int k) { char *f = G.field ? G.pass : G.email;
  if (SDL_IsTextInputActive() && ted_key(g_ed(), k)) return 1;
  if (k == K_BACK) { if (SDL_IsTextInputActive()) { if (f[0]) ted_backspace(g_ed()); else phone_keyboard(0); return 1; } if (phone_keyboard_on()) { phone_keyboard(0); return 1; } /* (the system's own field: it deletes itself; Back puts the keyboard away) */ app_quit(); return 1; }
  if (k == K_OK) { if ((SDL_IsTextInputActive() || phone_keyboard_on()) && !G.field) { G.field = 1; return 1; } go_act(0, 0); return 1; } return 0; } /* (the email's Next: on to the password) */
Screen phLogin = { g_enter, NULL, g_key, NULL, g_draw, NULL, NULL, g_text, NULL };

/* ---- Search as a layer: it fades in over the page you are on, the keyboard comes up with it, Back fades it away ---- */
static Tween sA; static int sOpen, sSuspended;
static int so_key(int k) {
  if (k == K_BACK) { if (Q.editing && Q.q[0] && Q.nsug) { unedit_act(0, 0); return 1; } sOpen = 0; sSuspended = 0; Q.editing = 0; phone_keyboard(0); tween_to(&sA, 0, 0.2f, EASE_CSS_EASE); return 1; }
  if (k == K_OK && !Q.editing && Q.fr >= 0 && Q.fr < Q.nd && Q.fi < Q.res[Q.fr].n) { Item it = Q.res[Q.fr].items[Q.fi]; void ph_search_leave_to_page(void); ph_search_leave_to_page(); app_open_item(&it); return 1; }
  return q_key(k); }
static void search_layer_close(void) { extern Screen searchLayer; extern void ph_sheet_clear_under(void); sSuspended = 0; ph_sheet_clear_under(); if (app_overlay != &searchLayer) return; sOpen = 0; tween_set(&sA, 0); app_overlay = NULL; }
static void so_tick(float dt) { tween_tick(&sA, dt); q_tick(dt); if (!sOpen && sA.v <= 0.001f) { extern Screen searchLayer; if (app_overlay == &searchLayer) app_overlay = NULL; } }
static void so_draw(void) {
  extern int player_shown(void); if (player_shown()) return;
  float a = sA.v; if (a <= 0.001f) return; hit_shield(0, 0, SB_W, SB_H);
  gfx_rect(0, 0, SB_W, SB_H + (ph_tablet() ? 4 : 0), col_alpha(PAGE | 0xff000000u, (ph_tablet() ? 1.0f : 0.9f) * a)); /* (a tablet: a page of its own, the one under it hidden) */
  gfx_opacity_push(a); float dy = 30 * (1 - ease_apply(EASE_OUT, a)); gfx_offset_push(0, dy); q_draw(); gfx_offset_pop(); gfx_opacity_pop();
  if (ph_tablet()) { void phone_bar_draw_late(void); phone_bar_draw_late(); } /* a tablet: its top bar stays over it, Search lit in it */
}
static const Item *so_focused(void) { return q_focused(); }
/* a result tapped (or OK on it): search closes and the title opens, the keyboard up or not */
void ph_search_leave_to_page(void) { extern Screen searchLayer; extern void app_back_mark_search(void); extern void ph_sheet_clear_under(void); q_recent_add(Q.q); app_back_mark_search(); sSuspended = 0; sOpen = 0; Q.editing = 0; phone_keyboard(0); tween_set(&sA, 0); ph_sheet_clear_under(); if (app_overlay == &searchLayer) app_overlay = NULL; }
static void so_open(const Item *it) { Item c = *it; ph_search_leave_to_page(); app_open_item(&c); }
Screen searchLayer = { NULL, NULL, so_key, so_tick, so_draw, so_focused, so_open, q_text, NULL, NULL };
static void so_kb_gone(void) { Q.editing = 0; }
void ph_search_stop_edit(void) { Q.editing = 0; phone_keyboard(0); }
void ph_search_open(void) { extern void (*phKeyboardGone)(void); phKeyboardGone = so_kb_gone; if (app_overlay && app_overlay != &searchLayer) return; app_overlay = &searchLayer; sSuspended = 0; sOpen = 1; tween_to(&sA, 1, 0.24f, EASE_WEB); Q.fr = -1; Q.editing = 1; phone_keyboard(1); }
void ph_search_restore(void) { extern void (*phKeyboardGone)(void); phKeyboardGone = so_kb_gone; if (app_overlay && app_overlay != &searchLayer) return; app_overlay = &searchLayer; sSuspended = 0; sOpen = 1; tween_to(&sA, 1, 0.2f, EASE_WEB); Q.fr = -1; Q.editing = 0; phone_keyboard(0); }
void ph_search_player_sync(int playing) {
  extern int ph_sheet_under_search(void); extern void ph_sheet_clear_under(void);
  if (playing) {
    if (sOpen || app_overlay == &searchLayer || ph_sheet_under_search()) {
      sSuspended = 1; q_recent_add(Q.q); sOpen = 0; Q.editing = 0; phone_keyboard(0); tween_set(&sA, 0); ph_sheet_clear_under();
      if (app_overlay == &searchLayer) app_overlay = NULL;
    }
  } else if (sSuspended && (!app_overlay || app_overlay == &searchLayer)) {
    sSuspended = 0; ph_search_restore();
  }
}
int ph_search_on(void) { return sOpen; }
int ph_search_shown(void) { return (sOpen || app_overlay == &searchLayer) && sA.v > 0.001f; } /* (drawn this frame: open, or still fading) */
static void so_key_back(void);
void ph_search_close(void) { if (sOpen) so_key_back(); } /* (a place in the bar tapped: search goes, the page shows) */
static void so_key_back(void) { extern void ph_sheet_clear_under(void); sSuspended = 0; sOpen = 0; Q.editing = 0; phone_keyboard(0); ph_sheet_clear_under(); tween_to(&sA, 0, 0.2f, EASE_CSS_EASE); }
/* the keyboard's delete key: the field being typed in (the search layer, or the sign-in page) */
void phone_backspace(void) {
  if (sOpen) { if (Q.q[0]) { ted_backspace(q_ed()); Q.typedAt = app_now(); Q.asked = 0; Q.sugAsked = 0; } return; }
  if (SCR == SCR_LOGIN) { ted_backspace(g_ed()); return; }
  extern int ted_active_backspace(void);
  ted_active_backspace();
}
