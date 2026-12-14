/* Home's "For you" row on the phone (Taste: core/taste.h). Its name, the line that says what it holds now (from the
   approved pool), the pills (For you first, the moods this profile leans to, More), then the picks as a row of posters
   ending with "Rate a few". A pill changes the whole row; More opens the other moods as a sheet. On mobile data the
   titles already on the phone come first. Nothing is asked here: the engine builds on its own and the row reads it. */
#include "phone/phone.h"
#include "core/taste.h"
#include "core/tmdb.h"
#include "core/stremio.h"
#include "core/i18n.h"
#include "core/hit.h"
#include "core/anim.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/gfx.h"
#include "ui/img.h"
#include "screens/player.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

static ItemList fy; static unsigned fyVer = ~0u; static int fyFilter = -1; static TasteMoment fyM; static Scroll fyS, chipS;
static int pch[TMD_N], npch; /* the phone's pills: For you and every mood with picks enough, in one line that scrolls (no More); their order kept while the same moods stay */
static unsigned shownVer = ~0u; static char shown[48][16]; static int nshown;

static int on_mobile(void) { extern const char *crashrep_net(void); const char *n = crashrep_net(); return n && !strncmp(n, "mobile", 6); }
/* the picks for now: the engine's row, of the kind Home shows (Series or Films picked), on mobile data the downloaded first */
static void refresh(int filter) {
  if (fyVer == taste_version() && fyFilter == filter) return; fyVer = taste_version(); fyFilter = filter;
  itemlist_clear(&fy); ItemList all; memset(&all, 0, sizeof all); taste_row(&all, 40); taste_moment(&fyM);
  { int L[TMD_N], n = 0; for (int i = 0; i < fyM.nchips && n < TMD_N; i++) if (fyM.chips[i] != TMD_MORE) L[n++] = fyM.chips[i];
    int mo[TMD_N], nm = taste_moods_more(mo, TMD_N); for (int i = 0; i < nm && n < TMD_N; i++) { int in = 0; for (int k = 0; k < n; k++) in |= L[k] == mo[i]; if (!in && mo[i] != TMD_MORE) L[n++] = mo[i]; }
    int same = n == npch; for (int i = 0; same && i < n; i++) { int in = 0; for (int k = 0; k < npch; k++) in |= pch[k] == L[i]; same = in; }
    if (!same) { memcpy(pch, L, sizeof(int) * (size_t)n); npch = n; } }
  fy.items = calloc(all.n ? (size_t)all.n : 1, sizeof(Item)); fy.n = 0;
  extern int ph_dl_done_any(const char *id); int mob = on_mobile();
  for (int pass = mob ? 0 : 1; pass < 2; pass++) for (int i = 0; i < all.n; i++) { const Item *it = &all.items[i];
      if (filter && strcmp(it->type, filter == 1 ? "series" : "movie")) continue;
      int dl = ph_dl_done_any(it->id); if (mob && (pass == 0) != (dl != 0)) continue; fy.items[fy.n++] = *it; }
  itemlist_clear(&all); }
int ph_foryou_n(int filter) { refresh(filter); return fy.n; }
const Item *ph_foryou_item(int i) { return i >= 0 && i < fy.n ? &fy.items[i] : NULL; }
void ph_foryou_opened(int i) { if (i >= 0 && i < fy.n) taste_row_opened(fy.items[i].id); }
int ph_foryou_items(const Item **items) { refresh(fyFilter < 0 ? 0 : fyFilter); *items = fy.items; return fy.n; } /* (Arrange rows' picture of it) */

/* ---- the row's head: For you as its own big pill (the row's name, no line of words over it), the moods lined up
   after it, a little smaller, scrolling on their own; the one in use lit ---- */
static ItemList fyOld; static double swapAt = -10; static int oldTile; static float oldPos; /* (what was shown when a pill was taken: its own layout, the Rate a few card with it, where it was scrolled) */ /* (a mood taken: the picks shown before go, the new ones come in one after another) */
static void chip_act(int i, int b) { (void)b; if (i < 0 || i >= npch) return; int md = pch[i]; if (md == fyM.chosen || (md == TMD_FORYOU && fyM.chosen < 0)) return; pplat_haptic_k(HK_TICK, 0.5f);
  itemlist_clear(&fyOld); if (fy.n) { fyOld.items = malloc(sizeof(Item) * (size_t)fy.n); if (fyOld.items) { memcpy(fyOld.items, fy.items, sizeof(Item) * (size_t)fy.n); fyOld.n = fy.n; } } swapAt = app_now();
  { extern int ph_foryou_tile_now(void); oldTile = ph_foryou_tile_now(); } oldPos = fyS.pos; fyS.pos = 0; fyS.vel = 0; /* (the new picks start at their beginning: nothing scrolls under the change) */
  taste_pick_moment(md); }
static void pill(float bx, float y, float w, float ph, int md, int on, int big, int i, float fe) {
  float pk = press_k(bx, y, w, ph), holdFill = 0;
  if (big && SCR == SCR_HOME && !ph_sheet_on()) { float fx, fy, x0, y0; int held, down = ph_finger(&fx, &fy, &x0, &y0, &held); /* (the big pill held, as a row's name: Arrange rows, arranging, at For you) */
    if (down && !ph_over_bar(y0) && (held || hypotf(fx - x0, fy - y0) < 26) && x0 >= bx && x0 <= bx + w && y0 >= y && y0 <= y + ph) { float t = (float)(app_now() - ph_last_press()); float hf = clampf((t - 0.1f) / 0.38f, 0, 1); hf = hf * hf * (3 - 2 * hf); pk = fmaxf(pk, 0.4f * hf); holdFill = hf;
      if (t > 0.45f) { static double firedFor; if (firedFor != ph_last_press()) { firedFor = ph_last_press(); extern void ph_settings_arrange_from_home(const char *t); ph_settings_arrange_from_home(T("For you")); } } } } gfx_scale_push(1 - 0.05f * pk, 1 - 0.05f * pk, bx + w / 2, y + ph / 2);
  const float FZ = 30; float aL = fe > 0 ? clampf((bx - fe) / FZ, 0, 1) : 1, aR = fe > 0 ? clampf((bx + w - fe) / FZ, 0, 1) : 1; if (aR <= 0.003f) { gfx_scale_pop(); return; } /* (a mood sliding under For you: it fades into it, its left side first: no edge) */
  if (aL >= 0.999f) gfx_rrect(bx, y, w, ph, ph / 2, WHITE_A(pk > 0 ? (int)(18 + 22 * pk) : 14)); else { uint32_t c = WHITE_A(pk > 0 ? (int)(18 + 22 * pk) : 14); gfx_rrect_h(bx, y, w, ph, ph / 2, col_alpha(c, aL), col_alpha(c, aR)); }
  if (on) { if (aL >= 0.999f) gfx_rrect(bx, y, w, ph, ph / 2, col_alpha(ACC, 0.36f)); else gfx_rrect_h(bx, y, w, ph, ph / 2, col_alpha(ACC, 0.36f * aL), col_alpha(ACC, 0.36f * aR)); } if (holdFill > 0.01f) { gfx_clip_push(bx, y, w * holdFill, ph); gfx_rrect(bx, y, w, ph, ph / 2, col_alpha(ACC, 0.35f)); gfx_clip_pop(); } /* (held: its fill sweeps across it) */ if (!on) gfx_ring(bx, y, w, ph, ph / 2, 1, WHITE_A((int)(26 * aL * aL))); /* (the title page's pills: steady on any ground; the one in use in the accent) */
  int f = big ? F_H2 - 6 : F_SMALL + 1; float is = big ? 36 : 26, lx = big ? 26 : 20; uint32_t fg = WHITE_A(on ? 255 : 225);
  { float ia = fe > 0 ? clampf((bx + lx + is / 2 - fe) / FZ, 0, 1) : 1; if (ia > 0.003f) icon_draw(taste_moment_icon(md), bx + lx, y + ph / 2 - is / 2, is, col_alpha(fg, ia)); }
  if (fe > 0 && aL < 0.999f) text_draw_hfade(taste_moment_name(md), bx + lx + is + 10, y + ph / 2 - text_line_height(f) / 2.0f, f, 700, fg, 0, 0, fe, SB_W - fe, (int)FZ, 0); /* (its words fade into the edge, never cut) */
  else text_draw(big ? T("For you") : taste_moment_name(md), bx + lx + is + 10, y + ph / 2 - text_line_height(f) / 2.0f, f, big ? 800 : 700, fg, big ? -0.3f : 0, 0, ALIGN_START);
  gfx_scale_pop(); hit_act(bx, y, w, ph, chip_act, i, 0); }
static float chips_draw(float y) { /* For you fixed at the start; the moods scroll on their own beside it, fading into it as they pass under (no edge) */
  const float bigH = 74, ph = 56, gap = 10; int rtl = app_rtl(), fi = -1; for (int i = 0; i < npch; i++) if (pch[i] == TMD_FORYOU) fi = i;
  float bw = text_width(T("For you"), F_H2 - 6, 800, -0.3f) + 26 + 36 + 10 + 28, bx = rtl ? SB_W - PAD - bw : PAD; int fon = fyM.chosen < 0 || fyM.chosen == TMD_FORYOU;
  float w[TMD_N], tot = 0, E = PAD + bw, mx0 = E + 30, my = y + (bigH - ph) / 2; for (int i = 0; i < npch; i++) { w[i] = pch[i] == TMD_FORYOU ? 0 : text_width(taste_moment_name(pch[i]), F_SMALL + 1, 700, 0) + 20 + 26 + 10 + 22; if (w[i] > 0) tot += w[i] + gap; }
  float room = SB_W - mx0; chipS.max = tot - gap + PAD - room; if (chipS.max < 0) chipS.max = 0; scroll_tick(&chipS); ph_drag(rtl ? 0 : E, y, SB_W - E, bigH, &chipS, 0);
  gfx_clip_push(E, y - 8, SB_W - E, bigH + 16); float x = mx0 - chipS.pos;
  for (int i = 0; i < npch; i++) { if (w[i] <= 0) continue; int md = pch[i], on = md == fyM.chosen; if (x < SB_W && x + w[i] > E) pill(x, my, w[i], ph, md, on, 0, i, E); x += w[i] + gap; }
  gfx_clip_pop(); (void)rtl; (void)bx;
  pill(PAD, y, bw, bigH, TMD_FORYOU, fon, 1, fi >= 0 ? fi : 0, 0); /* (over them, fixed; a right-to-left page is mirrored whole by the phone's drawing) */
  return bigH; }

/* ---- Rate a few: the row's first card ---- */
static void rate_act(int a, int b) { (void)a; (void)b; extern void ph_rate_open(void); ph_rate_open(); }
/* the tile, as All channels' wall: what is left to rate, as two columns of its own posters drifting slowly opposite
   ways in the card, darkened, its words and the count over them (no coloured signs: Home's own colours only) */
static char tpU[12][256]; static int tpN; static int rq_unrated(void);
static void rate_card(float x, float y, float w, float h) {
  int pr = ph_pressed(x, y, w, h), n = rq_unrated(); float sc = pr ? 0.97f : 1, R = 18; double now = app_now(); gfx_scale_push(sc, sc, x + w / 2, y + h / 2);
  gfx_shadow(x, y + 8, w, h, R, 22, BLACK_A(110)); gfx_rrect(x, y, w, h, R, RGB(14, 13, 20));
  if (tpN > 0) { float g = 6, cwid = (w - 3 * g) / 2, chgt = cwid * 1.5f, step = chgt + g, col = (float)tpN; /* (each column its own posters, going round) */
    gfx_clip_push(x, y + 8, w, h - 16); /* (inside the card's round corners) */
    for (int c = 0; c < 2; c++) { float off = (float)fmod(now * 9.0 + c * step * 0.5, step * col), dir = c ? 1 : -1, cx = x + g + c * (cwid + g);
      for (int k = -1; k <= (int)(h / step) + 1; k++) { float yy = y + g + k * step + (dir < 0 ? -fmodf(off, step) : fmodf(off, step) - step); int idx = ((int)(off / step) * (dir < 0 ? 1 : -1) + k + c * 5 + 1200) % tpN;
        GLuint t = img_get_shaped(tpU[idx], (int)cwid, (int)chgt, 10, 1); if (t) ph_picture(t, cx, yy, cwid, chgt, 10, WHITE_A(255)); else gfx_rrect(cx, yy, cwid, chgt, 10, WHITE_A(10)); } }
    gfx_clip_pop(); }
  gfx_rrect_v(x, y, w, h, R, RGBA(14, 13, 20, 120), RGBA(10, 9, 15, 236)); /* (darkened, deepest at its foot where the words are) */
  { float t = (float)now, is = w * 0.34f, bob = 4 * sinf(t * 1.7f), br = 1 + 0.035f * sinf(t * 1.7f + 1.2f), cx = x + w / 2, cy = y + h * 0.46f + bob; /* (a white sign of cards, breathing a little) */
    gfx_scale_push(br, br, cx, cy); icon_draw("tm_cards", cx - is / 2, cy - is / 2, is, WHITE_A(235)); gfx_scale_pop(); }
  text_draw_wrapped(T("Rate a few"), x + w / 2, y + h - 30 - 2 * 34, w - 24, 2, F_BODY + 1, 800, WHITE_A(250), -0.2f, ALIGN_CENTER, 34);
  if (n > 0) { char c[12]; snprintf(c, sizeof c, "%d%s", n, n >= 30 ? "+" : ""); float bw = text_width(c, F_SMALL, 800, 0) + 26, bh = 40; /* (how many wait: top right) */
    gfx_rrect(x + w - 12 - bw, y + 12, bw, bh, bh / 2, BLACK_A(150)); gfx_ring(x + w - 12 - bw, y + 12, bw, bh, bh / 2, 1, WHITE_A(40)); text_draw(c, x + w - 12 - bw / 2, y + 12 + bh / 2 - text_line_height(F_SMALL) / 2.0f, F_SMALL, 800, WHITE_A(240), 0, 0, ALIGN_CENTER); }
  gfx_ring(x, y, w, h, R, 1, WHITE_A(pr ? 60 : 30)); gfx_scale_pop(); hit_act(x, y, w, h, rate_act, 0, 0); }

/* the row: its room taken from the start (a placeholder while the first picks are built), so nothing under it moves */
static int rq_unrated(void);
#define RATE_MIN 5 /* (the tile shows once this many watched titles are unmarked) */
static void rq_preview_open(void) { static int done; if (done || !getenv("SB_RATE_OPEN")) return; done = 1; extern void ph_rate_open(void); ph_rate_open(); } /* (the Mac preview: open it to look at, SB_RATE_DX / SB_RATE_DY hold a card mid-swipe) */
int ph_foryou_tile_now(void) { return rq_unrated() >= RATE_MIN && (fyM.chosen < 0 || fyM.chosen == TMD_FORYOU); }
float ph_foryou_row(float y, HitFn focus, int rowIdx, int focusedIdx, int filter) {
  if (!sb_signed_in()) return 0; /* (Taste builds for an account: signed out, no row) */
  rq_preview_open();
  refresh(filter); if (!tmdb_has_key() && !fy.n) return 0; /* (no TMDB key: never show infinite loading placeholders) */ const float cw = POSTER_W, ch = POSTER_H, gap = 14; int ready = taste_ready(), tile = rq_unrated() >= RATE_MIN && (fyM.chosen < 0 || fyM.chosen == TMD_FORYOU); /* (Rate a few only on For you itself, never a mood's picks, and only with enough watched titles left unmarked) */
  if (ready && !fy.n && !tile) return 0; /* (nothing to show: no row) */
  if (shownVer != taste_version()) { shownVer = taste_version(); nshown = 0; }
  float top = y; y += chips_draw(y) + 22; /* (the big For you pill is the row's name; the moods beside it) */
  if (!ready && !fy.n) { for (int c = 0; c < 4; c++) ph_box(PAD + c * (cw + gap), y, cw, ch, 14); return y + ch + 36 - top; } /* (the first picks on their way) */
  if (!fy.n) { rate_card(app_rtl() ? SB_W - PAD - cw : PAD, y, cw, ch); return y + ch + 36 - top; } /* (no picks yet: Rate a few, alone, starts it) */
  int n = fy.n, rtl = app_rtl(); fyS.max = (n + tile) * (cw + gap) - gap + 2 * PAD - SB_W; if (fyS.max < 0) fyS.max = 0; scroll_tick(&fyS); ph_drag(0, y, SB_W, ch + 8, &fyS, 0);
  float st = (float)(app_now() - swapAt);
  if (st < 0.18f && (fyOld.n || oldTile)) { float u = st / 0.18f, e = u * u; /* a pill taken: what was there goes first, as it was laid out (its Rate a few card too), nothing moving under it */
    gfx_opacity_push(1 - e); gfx_offset_push(-28 * e, 0);
    for (int j = 0; j < fyOld.n + oldTile; j++) { float x = PAD + j * (cw + gap) - oldPos; if (rtl) x = SB_W - x - cw; if (x > SB_W || x + cw < 0) continue;
      if (oldTile && j == 0) { rate_card(x, y, cw, ch); continue; } int i = j - oldTile; card_at(&fyOld.items[i], x, y, cw, ch, 0, 0, lift_key(&fyOld, i), 0); }
    gfx_offset_pop(); gfx_opacity_pop(); return y + ch + 36 - top; }
  for (int j = 0; j < n + tile; j++) { float x = PAD + j * (cw + gap) - fyS.pos; if (rtl) x = SB_W - x - cw; if (x > SB_W || x + cw < 0) continue;
    float ein = clampf((st - 0.18f - (float)j * 0.045f) / 0.32f, 0, 1); ein = 1 - (1 - ein) * (1 - ein) * (1 - ein); int fading = st < 2.5f && ein < 0.999f; if (fading) { if (ein <= 0.01f) continue; gfx_opacity_push(ein); gfx_offset_push(40 * (1 - ein), 0); } /* (then the new, one after another from the left, the Rate a few card first) */
    if (tile && j == 0) { rate_card(x, y, cw, ch); if (fading) { gfx_offset_pop(); gfx_opacity_pop(); } continue; } int i = j - tile;
    int pr = ph_pressed(x, y, cw, ch) || (focusedIdx == i && app_hold_progress() > 0);
    card_at(&fy.items[i], x, y, cw, ch, 0, 0, lift_key(&fy, i), pr); hit_add(x, y, cw, ch, focus, NULL, rowIdx, i);
    if (fading) { gfx_offset_pop(); gfx_opacity_pop(); }
    { int seen = 0; for (int k = 0; k < nshown; k++) if (!strcmp(shown[k], fy.items[i].id)) { seen = 1; break; } /* (shown: told once a version, for the resting and the fallback) */
      if (!seen && nshown < 48) { snprintf(shown[nshown++], sizeof shown[0], "%s", fy.items[i].id); taste_row_shown(&fy.items[i], i); } } }
  return y + ch + 36 - top; }

/* ---- Rate a few: what this profile watched (newest first), none marked yet;
   one tap each (Love, Like, Not for me) or Skip; the card goes, the next comes forward. Marks go as every mark does:
   the profile's set, synced to the TVs ---- */
#include "core/store.h"
#include "core/json.h"
#define RATE_MAX 30
/* watched enough to rate: a film marked or finished, or half of it (or 45 minutes) seen; a series marked, or 40
   minutes of it seen. A title only opened or played a moment is never offered */
static int rq_watched(const cJSON *x) { const cJSON *st = js_obj(x, "state"); double ow = js_num(st, "overallTimeWatched", 0), du = js_num(st, "duration", 0); int tw = js_num(st, "timesWatched", 0) > 0, fw = js_num(st, "flaggedWatched", 0) > 0;
  if (tw || fw) return 1; if (!strcmp(js_str(x, "type", ""), "series")) return ow >= 40 * 60000.0; return (du > 0 && ow >= 0.5 * du) || ow >= 45 * 60000.0; }
static int rq_unrated(void) { static double at = -10; static int n; if (app_now() - at < 3) return n; at = app_now(); n = 0; tpN = 0;
  const cJSON *lib = store_node("lib"), *x; if (!cJSON_IsObject(lib)) return 0;
  cJSON_ArrayForEach(x, lib) { if (!rq_watched(x)) continue;
    const char *id = js_str(x, "_id", ""); if (strncmp(id, "tt", 2) || taste_mark(id) != TASTE_NONE) continue;
    const char *pu = js_str(x, "poster", ""); if (*pu && tpN < 12) snprintf(tpU[tpN++], sizeof tpU[0], "%s", pu); /* (the tile's wall) */
    if (++n >= RATE_MAX) break; }
  return n; }
static Item rq[RATE_MAX]; static int rqN, rqAt, rqEndReset;
static int rq_has(const char *id) { for (int i = 0; i < rqN; i++) if (!strcmp(rq[i].id, id)) return 1; return 0; }
static void rq_add(const char *id, const char *type, const char *name, const char *poster) {
  if (rqN >= RATE_MAX || !id || strncmp(id, "tt", 2) || rq_has(id) || taste_mark(id) != TASTE_NONE) return; Item *it = &rq[rqN++]; memset(it, 0, sizeof *it);
  snprintf(it->id, sizeof it->id, "%s", id); snprintf(it->type, sizeof it->type, "%s", type ? type : "movie"); snprintf(it->name, sizeof it->name, "%s", name ? name : ""); snprintf(it->poster, sizeof it->poster, "%s", poster ? poster : ""); }
typedef struct { const cJSON *x; double t; } RqH;
static int rq_cmp(const void *a, const void *b) { double x = ((const RqH *)a)->t, y = ((const RqH *)b)->t; return x < y ? 1 : x > y ? -1 : 0; }
static void rq_build(void) {
  rqN = 0; rqAt = 0; rqEndReset = 1; const cJSON *lib = store_node("lib"), *x; int cap = cJSON_IsObject(lib) ? cJSON_GetArraySize(lib) : 0;
  RqH *h = calloc(cap ? (size_t)cap : 1, sizeof *h); int nh = 0;
  if (cap) cJSON_ArrayForEach(x, lib) { if (js_bool(x, "removed", 0) && !js_num(js_obj(x, "state"), "timesWatched", 0)) continue;
    if (!rq_watched(x)) continue;
    const char *mt = js_str(x, "_mtime", ""); double t = 0; { int Y, M, D, hh, mm; if (sscanf(mt, "%d-%d-%dT%d:%d", &Y, &M, &D, &hh, &mm) == 5) t = (((Y * 12.0 + M) * 31 + D) * 24 + hh) * 60 + mm; } h[nh].x = x; h[nh].t = t; nh++; }
  qsort(h, (size_t)nh, sizeof *h, rq_cmp);
  for (int i = 0; i < nh; i++) rq_add(js_str(h[i].x, "_id", NULL), js_str(h[i].x, "type", "movie"), js_str(h[i].x, "name", ""), js_str(h[i].x, "poster", ""));
  free(h);
  } /* (only what this profile watched: never picks it has not seen) */
/* Rate a few, as a dating app's deck: one poster on the dimmed page, the next ready under it (its picture asked ahead:
   never a blank card), the one carried tilting with the finger. Right Like, left Not for me, up Love; a flick counts
   as a long swipe; the round buttons under it do the same, with Undo (the last one back, its mark taken away) and
   Skip at the ends. A handle at the top says a swipe down closes it, from anywhere. Each mark its colour. */
static float rqDX, rqDY, rqFX, rqFY, rqVX, rqVY, rqLX, rqLY, rqPull, rqPullFrom, rqSA[4], rqBL[5]; static int rqDrag, rqFly, rqOnCard, rqClosing, rqBack, rqLock, rqSwipeShut; static double rqShutAt;
/* rqSA: each mark's wash on the card now (TASTE_NO..LOVE), eased; rqBL: each button's fill, eased; rqLock: what the finger moves (1 the card, 2 the whole page down) */
static float rq_ease_to(float v, float to, float rate) { return v + (to - v) * clampf(phDt * rate, 0, 1); }
static float smooth01(float x) { x = clampf(x, 0, 1); return x * x * (3 - 2 * x); } static double rqFlyAt, rqInAt, rqOpenPress, rqLT;
static struct { int at, was, how; } rqH[RATE_MAX]; static int rqHN; /* (what was done, for Undo) */
#define mk_col ph_mark_colour
static GfxTarget rqTg; /* (the carried card drawn here first, then shown turned) */
static void rq_go(int how) { if (rqAt >= rqN || rqFly) return; int m = how == 1 ? TASTE_LIKE : how == -1 ? TASTE_NO : how == 2 ? TASTE_LOVE : 0;
  if (rqHN < RATE_MAX) { rqH[rqHN].at = rqAt; rqH[rqHN].was = taste_mark(rq[rqAt].id); rqH[rqHN].how = how; rqHN++; }
  if (m) { taste_set_mark(rq[rqAt].id, rq[rqAt].type, m); pplat_haptic_k(m == TASTE_NO ? HK_TICK : HK_POP, 0.7f); } else pplat_haptic_k(HK_TICK, 0.4f);
  rqFly = how; rqFlyAt = app_now(); rqFX = rqDX; rqFY = rqDY; rqDrag = 0; rqBack = 0; rqLock = 0; if (m) app_refresh_boards(); }
static void rq_undo(void) { if (rqFly || !rqHN) return; rqHN--; int at = rqH[rqHN].at; taste_set_mark(rq[at].id, rq[at].type, rqH[rqHN].was); pplat_haptic_k(HK_TICK, 0.5f);
  rqAt = at; rqBack = rqH[rqHN].how ? rqH[rqHN].how : 3; rqInAt = app_now(); rqDX = rqDY = 0; for (int m = 0; m < 4; m++) rqSA[m] = 0; app_refresh_boards(); } /* (it comes back from the side it went; its mark gone everywhere) */
static void rq_btn(int how, int b) { (void)b; if (how == 9) rq_undo(); else rq_go(how); }
#ifdef SB_MACOS
static void rq_close_act(int a, int b) { (void)a; (void)b; rqClosing = 1; ph_sheet_close(); }
#endif
static const char *rq_poster(const Item *it, char *buf, size_t cap) { if (it->poster[0]) return it->poster; snprintf(buf, cap, "https://images.metahub.space/poster/medium/%s/img", it->id); return buf; }
static const char *rq_art(const Item *it, char *buf, size_t cap) { if (it->background[0]) return it->background; if (!strncmp(it->id, "tt", 2)) { snprintf(buf, cap, "https://images.metahub.space/background/medium/%s/img", it->id); return buf; } return rq_poster(it, buf, cap); } /* (the backdrop: no title printed on it, the logo says it) */
/* one card at its place, upright (drawn into the target when carried) */
static void rq_meta_in(cJSON *m, void *ud) { (void)m; (void)ud; } /* (the meta lands in its cache: the card reads it from there) */
static void rq_face(int i, float px, float py, float pw, float ph, float dx, float dy, int stamp) {
  char pb[200], pp[200]; GLuint t = img_get_shaped(rq_art(&rq[i], pb, sizeof pb), (int)pw, (int)ph, 26, 1); if (!t) t = img_get_shaped(rq_poster(&rq[i], pp, sizeof pp), (int)pw, (int)ph, 26, 1); if (!t || !ph_picture(t, px, py, pw, ph, 26, WHITE_A(255))) gfx_rrect(px, py, pw, ph, 26, RGB(28, 26, 36));
  gfx_rrect_v(px, py, pw, ph * 0.3f, 26, BLACK_A(90), BLACK_A(0)); gfx_rrect_v(px, py + ph * 0.35f, pw, ph * 0.65f, 26, BLACK_A(0), BLACK_A(235)); /* its logo at its foot, on a shade (its name when it has none) */
  { const cJSON *mt = sb_meta_cached(rq[i].type, rq[i].id); static char asked[RATE_MAX][16]; if (!mt) { int k = i % RATE_MAX; if (strcmp(asked[k], rq[i].id)) { snprintf(asked[k], sizeof asked[k], "%s", rq[i].id); sb_meta(rq[i].type, rq[i].id, rq_meta_in, NULL); } } /* (its meta asked once: the card fills in as it comes) */
    char line[200] = "", ds[400] = ""; float fb = py + ph - 30; int ldesc = 0;
    if (mt) { const char *rt = js_str(mt, "imdbRating", ""), *yr = js_str(mt, "releaseInfo", js_str(mt, "year", "")); const cJSON *gs = js_arr(mt, "genres"); if (!gs) gs = js_arr(mt, "genre"); char gn[90] = ""; int ng = 0; const cJSON *g;
      if (gs) cJSON_ArrayForEach(g, gs) if (cJSON_IsString(g) && ng < 2) { snprintf(gn + strlen(gn), sizeof gn - strlen(gn), "%s%s", ng ? ", " : "", g->valuestring); ng++; }
      if (*rt) snprintf(line, sizeof line, "\xe2\x98\x85 %s", rt); if (*yr) snprintf(line + strlen(line), sizeof line - strlen(line), "%s%.4s", line[0] ? "  \xc2\xb7  " : "", yr); if (gn[0]) snprintf(line + strlen(line), sizeof line - strlen(line), "%s%s", line[0] ? "  \xc2\xb7  " : "", gn);
      snprintf(ds, sizeof ds, "%s", js_str(mt, "description", "")); }
    if (ds[0]) { ldesc = 3; fb -= 3 * 30; text_draw_wrapped(ds, px + pw / 2, fb + 4, pw - 48, 3, F_SMALL - 2, 500, WHITE_A(200), 0, ALIGN_CENTER, 30); } /* (a few words of its story) */
    if (line[0]) { fb -= 40; text_draw(line, px + pw / 2, fb + 4, F_SMALL - 1, 700, WHITE_A(235), 0, pw - 40, ALIGN_CENTER); } /* (rating, year, genres) */
    (void)ldesc; fb -= 12;
    char lu[300]; sb_logo_of(&rq[i], lu, sizeof lu); float asp = 0, mw = pw - 70, mh = ph * 0.15f; GLuint lt = lu[0] ? img_get(lu, (int)mw, (int)mh, &asp) : 0;
    if (lt && asp > 0) { float lw = mw, lh = lw / asp; if (lh > mh) { lh = mh; lw = lh * asp; } gfx_image(lt, px + pw / 2 - lw / 2, fb - lh, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1); }
    else if (!lu[0] || app_now() - rqInAt > 0.9) text_draw_wrapped(rq[i].name, px + pw / 2, fb - 2 * 36, pw - 48, 2, F_BODY + 1, 800, WHITE_A(255), -0.2f, ALIGN_CENTER, 36); }
  if (!stamp) return; int best = 0; for (int m = 1; m <= 3; m++) { float k = smooth01(rqSA[m]); if (k > 0.004f) { uint32_t mc = mk_col(m); gfx_rrect(px, py, pw, ph, 26, col_alpha(mc, 0.18f * k)); gfx_ring(px, py, pw, ph, 26, 5, col_alpha(mc, k)); } if (rqSA[m] > rqSA[best]) best = m; } /* (each mark's colour washing in as far as the card goes its way) */
  if (!best || rqSA[best] < 0.02f) return; int m = best; float k = smooth01(rqSA[m]); uint32_t mc = mk_col(m); const char *nm = m == TASTE_LOVE ? T("Loved") : m == TASTE_LIKE ? T("Liked") : taste_mark_name(m);
  float bh = 70, bw = text_width(nm, F_BODY + 2, 900, 0.4f) + 34 + 14 + 50, bx = m == TASTE_LIKE ? px + 26 : m == TASTE_NO ? px + pw - 26 - bw : px + pw / 2 - bw / 2, by = py + 30; /* (the word on the side it comes from) */
  float s = 0.85f + 0.15f * k; gfx_opacity_push(k); gfx_scale_push(s, s, bx + bw / 2, by + bh / 2); gfx_rrect(bx, by, bw, bh, bh / 2, mc);
  icon_draw(taste_mark_icon(m), bx + 25, by + bh / 2 - 17, 34, WHITE_A(255)); text_draw(nm, bx + 25 + 34 + 14, by + bh / 2 - text_line_height(F_BODY + 2) / 2.0f, F_BODY + 2, 900, WHITE_A(255), 0.4f, 0, ALIGN_START); gfx_scale_pop(); gfx_opacity_pop(); }
/* a card on the page: moved, turned, scaled */
static void rq_card(int i, float px, float py, float pw, float ph, float dx, float dy, float deg, float sc, float al, int stamp) {
  if (i < 0 || i >= rqN || al <= 0.01f) return;
  gfx_opacity_push(al); gfx_shadow(px + dx + 6 * sc, py + dy + 18, pw * sc - 12, ph * sc - 6, 26, 46, BLACK_A((int)(150 * al)));
  if (fabsf(deg) > 0.05f) { float k = gfx_scale(); int tw = (int)ceilf(pw * k), th = (int)ceilf(ph * k);
    if (rqTg.fbo && (rqTg.w != tw || rqTg.h != th)) gfx_target_free(&rqTg);
    if (rqTg.fbo || gfx_target_create(&rqTg, tw, th)) { gfx_target_begin(&rqTg, 0); { float f = SB_W / pw; gfx_scale_push(f, f, 0, 0); rq_face(i, 0, 0, pw, ph, dx, dy, stamp); gfx_scale_pop(); } gfx_target_end(); /* (a target spans the page's width: the card drawn that much bigger fills it) */
      float w = pw * sc, h = ph * sc; gfx_image_rot(rqTg.tex, px + pw / 2 - w / 2 + dx, py + ph / 2 - h / 2 + dy, w, h, deg, WHITE_A(255), 0, 1, 1, 0); gfx_opacity_pop(); return; } }
  gfx_offset_push(dx, dy); gfx_scale_push(sc, sc, px + pw / 2, py + ph / 2); rq_face(i, px, py, pw, ph, dx, dy, stamp); gfx_scale_pop(); gfx_offset_pop(); gfx_opacity_pop(); }
static void rq_draw(float a) {
  /* a swipe down moves the whole page with the finger, whole (never see-through); let go far enough it slides away
     down while the dim goes, else it settles back */
  float pullY = rqPull; if (rqSwipeShut) { float t = smooth01((float)((app_now() - rqShutAt) / 0.3)); pullY = rqPullFrom + (SB_H * 1.05f - rqPullFrom) * t; }
  float pk0 = clampf(pullY / (SB_H * 0.9f), 0, 1); sheet_cover(rqSwipeShut ? fminf(a, 1 - pk0) : a * (1 - 0.6f * pk0)); float e = rqSwipeShut ? 1 : 1 - powf(1 - a, 3);
  if (rqFly && app_now() - rqFlyAt > 0.3) { rqFly = 0; rqAt++; rqDX = rqDY = 0; rqInAt = app_now(); for (int m = 0; m < 4; m++) rqSA[m] = 0; } /* (the next card comes clean: its washes start at nothing) */
  /* the layout: the top (handle, title, count), the buttons at the foot, the card as big as fits between, 2:3 */
  int land = SB_W > SB_H * 1.1f; float top = INS_T + (land ? 10 : 18), headH = land ? 84 : 112, btnBig = land ? 84 : 96, footH = btnBig + (land ? 40 : 64) + INS_B;
  float availH = SB_H - top - headH - footH, availW = (land ? SB_W * 0.5f : SB_W - 2 * PAD - 40), ph = fminf(availH, availW * 1.5f), pw = ph / 1.5f, px = SB_W / 2 - pw / 2, py = top + headH + (availH - ph) / 2;
  if (land) { px = SB_W * 0.34f - pw / 2; } /* (sideways: the card to the left of the middle, the buttons beside it) */
  gfx_opacity_push(e); gfx_offset_push(0, pullY);
  { float hy = top + 4;
#ifdef SB_MACOS
    float cx = PAD + 40, cy = top + 40, r = 40, pk = press_k(cx - r, cy - r, 2 * r, 2 * r), sc = 1 - 0.08f * pk;
    gfx_scale_push(sc, sc, cx, cy); gfx_circle(cx, cy, r, WHITE_A(22)); icon_draw("ph_x", cx - 18, cy - 18, 36, WHITE_A(230)); gfx_scale_pop();
    hit_act(cx - r - 8, cy - r - 8, 2 * r + 16, 2 * r + 16, rq_close_act, 0, 0);
#else
    gfx_rrect(SB_W / 2 - 30, hy, 60, 6, 3, WHITE_A(110)); /* the handle, and what it means */
#endif
    text_draw(T("Rate a few"), SB_W / 2, hy + (land ? 22 : 30), land ? F_H2 - 6 : F_H2 - 2, 800, WHITE_A(255), -0.2f, SB_W - 2 * PAD, ALIGN_CENTER); }
  if (rqAt >= rqN) { /* all done: a heart pops in, then it goes by itself */
    static double endAt; static int endFor = -1; if (rqEndReset) { rqEndReset = 0; endFor = -1; } if (endFor != rqN) { endFor = rqN; endAt = app_now(); }
    float u = clampf((float)((app_now() - endAt) / 0.35), 0, 1), q = u - 1, pop = 1 + 1.7f * q * q * q + 0.7f * q * q, cy = SB_H * 0.45f;
    gfx_scale_push(pop, pop, SB_W / 2, cy); gfx_circle(SB_W / 2, cy, 70, mk_col(TASTE_LOVE)); icon_draw(taste_mark_icon(TASTE_LOVE), SB_W / 2 - 40, cy - 40, 80, WHITE_A(255)); gfx_scale_pop();
    gfx_offset_pop(); gfx_opacity_pop(); if (app_now() - endAt > 1.1) { endFor = -1; rqClosing = 1; ph_sheet_close(); } return; }
  { char c[32]; snprintf(c, sizeof c, "%d / %d", rqAt + 1, rqN); text_draw(c, SB_W / 2, top + 4 + (land ? 22 : 30) + text_line_height(land ? F_H2 - 6 : F_H2 - 2) + 2, F_SMALL - 1, 700, WHITE_A(140), 0, 0, ALIGN_CENTER); }
  for (int k = 1; k <= 3; k++) if (rqAt + k < rqN) { char pb[200]; (void)img_get_shaped(rq_art(&rq[rqAt + k], pb, sizeof pb), (int)pw, (int)ph, 26, 1); } /* (the next ones' pictures asked now: never a blank card) */
  /* the finger: once it has gone a little way it moves the card (from the card, any way but down) or the page (down) */
  { float fx, fy, x0, y0; int held, down = ph_finger(&fx, &fy, &x0, &y0, &held); (void)held; double now = app_now();
    float noTop = land ? SB_H : py + ph + 20; /* (the buttons are taps, never a swipe's start) */
    if (!rqFly && !rqClosing) { if (down && !rqDrag && a > 0.99f && ph_last_press() > rqOpenPress && y0 < noTop && (!land || x0 < SB_W * 0.68f)) { rqDrag = 1; rqLock = 0; rqOnCard = x0 >= px && x0 <= px + pw && y0 >= py && y0 <= py + ph; rqVX = rqVY = 0; rqLX = fx; rqLY = fy; rqLT = now; rqBack = 0; }
      if (rqDrag && down) { float mx = fx - x0, my = fy - y0;
#ifdef SB_MACOS
        if (!rqLock && (fabsf(mx) > 12 || fabsf(my) > 12)) rqLock = rqOnCard ? 1 : 3; /* (3: nothing to move) */
#else
        if (!rqLock && (fabsf(mx) > 12 || fabsf(my) > 12)) rqLock = my > 0 && my > fabsf(mx) * 1.2f ? 2 : rqOnCard ? 1 : 3; /* (3: nothing to move) */
#endif
        if (rqLock == 1) { rqDX = mx; rqDY = fminf(my, 60 + (my - 60) * 0.25f); } else if (rqLock == 2) rqPull = my > 0 ? my : my * 0.2f;
        float dt = (float)(now - rqLT); if (dt > 0.004f) { rqVX = rqVX * 0.6f + 0.4f * (fx - rqLX) / dt; rqVY = rqVY * 0.6f + 0.4f * (fy - rqLY) / dt; rqLX = fx; rqLY = fy; rqLT = now; } }
      else if (rqDrag) { rqDrag = 0; float tx = SB_W * 0.22f, ty = SB_H * 0.13f; int flickX = fabsf(rqVX) > 1300 && fabsf(rqDX) > 30, flickU = rqVY < -1300 && rqDY < -30;
        if (rqLock == 0 && rqOnCard && now - ph_last_press() < 0.45 && rqAt < rqN) { Item it = rq[rqAt]; rqClosing = 1; ph_sheet_close(); DetailParams dp; memset(&dp, 0, sizeof dp); dp.it = it; app_go(SCR_DETAIL, &dp, 0); } /* (tapped: its page) */
        else if (rqLock == 2) { if (rqPull > SB_H * 0.12f || (rqVY > 1100 && rqPull > 40)) { rqClosing = 1; rqSwipeShut = 1; rqShutAt = now; rqPullFrom = rqPull; pplat_haptic_k(HK_TICK, 0.4f); ph_sheet_close(); } } /* swiped down: the page slides away */
        else if (rqLock == 1 && (rqDY < -ty || flickU) && -rqDY > fabsf(rqDX)) rq_go(2);
        else if (rqLock == 1 && (rqDX > tx || (flickX && rqVX > 0))) rq_go(1); else if (rqLock == 1 && (rqDX < -tx || (flickX && rqVX < 0))) rq_go(-1); rqLock = 0; }
      if (!rqDrag && !rqFly && !rqClosing) { float k = clampf(phDt * 13, 0, 1); rqDX -= rqDX * k; rqDY -= rqDY * k; rqPull -= rqPull * k; } } } /* (let go short: back to the middle) */
  { const char *hx = getenv("SB_RATE_DX"), *hy = getenv("SB_RATE_DY"); if ((hx || hy) && !rqDrag) { rqDX = hx ? (float)atof(hx) : 0; rqDY = hy ? (float)atof(hy) : 0; rqOnCard = 1; } if (getenv("SB_RATE_PULL") && !rqDrag) rqPull = (float)atof(getenv("SB_RATE_PULL")); } /* (the preview: a card held mid-swipe, never let go) */
  { float tx = SB_W * 0.22f, ty = SB_H * 0.13f, up = -rqDY > fabsf(rqDX) ? clampf(-rqDY / ty, 0, 1) : 0, side = up > 0 ? 0 : 1; float want[4] = { 0, side * clampf(-rqDX / tx, 0, 1), side * clampf(rqDX / tx, 0, 1), up }; /* (NO, LIKE, LOVE) */
    if (rqFly == 1) want[2] = 1; else if (rqFly == -1) want[1] = 1; else if (rqFly == 2) want[3] = 1; if (rqFly) for (int m = 1; m <= 3; m++) if (want[m] < 1) want[m] = 0;
    for (int m = 1; m <= 3; m++) rqSA[m] = rq_ease_to(rqSA[m], want[m], want[m] > rqSA[m] ? 22 : 12); } /* (eased both ways: never a jump) */
  /* the cards: the next under, the one now over it */
  float dx = rqDX, dy = rqDY, al = 1, sc = 1, u = 0, deg = rqDX / SB_W * 22;
  float pull = rqFly ? 1 : clampf(fmaxf(fabsf(rqDX) / (SB_W * 0.22f), -rqDY / (SB_H * 0.13f)), 0, 1), nsc = 0.92f + 0.08f * pull;
  if (rqFly) { u = clampf((float)((app_now() - rqFlyAt) / 0.3), 0, 1); float w = u * u * (3 - 2 * u);
    if (rqFly == 1 || rqFly == -1) { float vx = rqFly * fmaxf(SB_W * 1.4f, fabsf(rqVX) * 0.4f); dx = rqFX + vx * w; dy = rqFY + (rqVY * 0.12f) * w; deg = (rqFX / SB_W * 22) + rqFly * 14 * w; }
    else if (rqFly == 2) { dx = rqFX; dy = rqFY + (-SB_H * 1.1f - rqFY) * w; deg = rqFX / SB_W * 22; } else { sc = 1 - 0.15f * w; deg = 0; }
    al = rqFly == 3 ? 1 - w : 1; }
  else if (rqBack) { float q = 1 - clampf((float)((app_now() - rqInAt) / 0.32), 0, 1), w = q * q; /* (undone: back from where it went) */
    if (rqBack == 1 || rqBack == -1) { dx = rqBack * SB_W * 1.2f * w; deg = rqBack * 16 * w; } else if (rqBack == 2) dy = -SB_H * w; else { sc = 1 - 0.15f * w; al = 1 - w; } if (q <= 0) rqBack = 0; }
  /* (the next one, already full size under it, simply becomes the one now: no pulse) */
  rq_card(rqAt + 1, px, py, pw, ph, 0, 0, 0, nsc, 1, 0);
  rq_card(rqAt, px, py, pw, ph, dx, dy, deg, sc, al, !rqFly || rqFly != 3);
  /* the buttons: Undo, Not for me, Love, Like, Skip (sideways: a column beside the card) */
  { static const int HW[5] = { 9, -1, 2, 1, 3 }; float sz[5] = { btnBig * 0.66f, btnBig, btnBig * 0.82f, btnBig, btnBig * 0.66f }, gap = land ? 18 : 22, tot = 0; for (int k = 0; k < 5; k++) tot += sz[k] + (k ? gap : 0);
    float want[5] = { 0, rqSA[TASTE_NO], rqSA[TASTE_LOVE], rqSA[TASTE_LIKE], rqFly == 3 ? 1 : 0 }; float lit[5]; for (int k = 0; k < 5; k++) { rqBL[k] = rq_ease_to(rqBL[k], want[k], want[k] > rqBL[k] ? 20 : 7); lit[k] = smooth01(rqBL[k]); } /* (each fills and empties smoothly, after the card has gone too) */
    float bx = SB_W / 2 - tot / 2, byc = SB_H - INS_B - (land ? 30 : 44) - btnBig / 2; if (land) { bx = px + pw + 60; byc = 0; tot = 0; for (int k = 0; k < 5; k++) tot += sz[k] + (k ? gap : 0); }
    float cy0 = land ? SB_H / 2 - tot / 2 : 0;
    for (int k = 0; k < 5; k++) { float d = sz[k], cx = land ? bx + btnBig / 2 : bx + d / 2, cy = land ? cy0 + d / 2 : byc; int dis = k == 0 && !rqHN; uint32_t mc = k == 0 ? RGB(0xF5, 0xC5, 0x42) : k == 4 ? RGB(0x5A, 0xB4, 0xF0) : mk_col(HW[k] == -1 ? TASTE_NO : HW[k] == 2 ? TASTE_LOVE : TASTE_LIKE);
      float pk = press_k(cx - d / 2, cy - d / 2, d, d), l = fmaxf(lit[k], pk), s = 1 + 0.12f * l - 0.06f * pk;
      gfx_opacity_push(dis ? 0.35f : 1); gfx_scale_push(s, s, cx, cy);
      gfx_shadow(cx - d / 2, cy - d / 2 + 8, d, d, d / 2, 18, BLACK_A(120)); gfx_circle(cx, cy, d / 2, RGBA(30, 28, 38, 240)); if (l > 0.004f) gfx_circle(cx, cy, d / 2 * (0.55f + 0.45f * l), col_alpha(mc, l)); /* (its colour fills it as the card goes its way) */
      gfx_ring(cx - d / 2, cy - d / 2, d, d, d / 2, 1.5f, col_alpha(mc, 0.5f * (1 - l))); const char *ic = k == 0 ? "tm_undo" : k == 4 ? "tm_skip" : taste_mark_icon(HW[k] == -1 ? TASTE_NO : HW[k] == 2 ? TASTE_LOVE : TASTE_LIKE);
      float is = d * 0.44f; icon_draw(ic, cx - is / 2, cy - is / 2, is, l > 0.5f ? WHITE_A(255) : mc); gfx_scale_pop(); gfx_opacity_pop();
      if (!dis) hit_act(cx - d / 2 - 6, cy - d / 2 - 6, d + 12, d + 12, rq_btn, HW[k], 0);
      if (land) cy0 += d + gap; else bx += d + gap; } }
  gfx_offset_pop(); gfx_opacity_pop(); }
static const PhSheet rateSheet = { rq_draw, NULL, NULL, -680 };
void ph_rate_open(void) { rq_build(); if (!rqN) { toast(T("Nothing to rate yet"), 2000, NULL); return; } rqDX = rqDY = rqPull = 0; rqDrag = rqFly = rqClosing = rqBack = rqLock = rqSwipeShut = 0; rqHN = 0; for (int k = 0; k < 5; k++) rqBL[k] = 0; for (int m = 0; m < 4; m++) rqSA[m] = 0; rqInAt = app_now(); rqOpenPress = ph_last_press(); ph_sheet_open(&rateSheet); }

/* ---- the marks offered once when a film or a season's last episode ends (the player asks, the page back): the phone's
   own sheet, the title's poster and name, Love / Like / Not for me; picked, swiped away or ten seconds untouched: gone.
   Takes the TVs' card's place (screens/tasteoffer.c, not built on phones) ---- */
static Item ofIt; static int ofOpen; static double ofAt;
static void of_pick(int m, int b) { (void)b; taste_set_mark(ofIt.id, ofIt.type, m); pplat_haptic_k(m == TASTE_NO ? HK_TICK : HK_POP, 0.7f); toast(taste_mark_name(m), 1400, NULL); ph_sheet_close(); app_refresh_boards(); }
static void of_draw(float a) {
  { float fx, fy, x0, y0; int hl; if (ofOpen && app_now() - ofAt > 10 && !ph_finger(&fx, &fy, &x0, &y0, &hl)) { ofOpen = 0; ph_sheet_close(); } } /* (untouched: it goes) */
  const float pw = 120, ph = 180; float h = 46 + ph + 40 + 150 + INS_B, y = sheet_panel(h, a), px = PAD, py = y + 46, tx = px + pw + 28, tw = SB_W - PAD - tx;
  GLuint t = ofIt.poster[0] ? img_get_shaped(ofIt.poster, (int)pw, (int)ph, 16, 1) : 0; gfx_shadow(px, py + 8, pw, ph, 16, 24, BLACK_A(120)); if (!t || !ph_picture(t, px, py, pw, ph, 16, WHITE_A(255))) ph_box(px, py, pw, ph, 16);
  int nl = text_draw_wrapped(ofIt.name, tx, py + 18, tw, 3, F_H2 - 2, 800, TXT, -0.3f, ALIGN_START, 40); (void)nl;
  static const int MK[3] = { TASTE_LOVE, TASTE_LIKE, TASTE_NO }; float gap = 12, bw = (SB_W - 2 * PAD - 2 * gap) / 3, bh = 118, by = py + ph + 40;
  for (int k = 0; k < 3; k++) { float bx = PAD + k * (bw + gap); if (app_rtl()) bx = SB_W - bx - bw; float pk = press_k(bx, by, bw, bh); gfx_scale_push(1 - 0.04f * pk, 1 - 0.04f * pk, bx + bw / 2, by + bh / 2);
    glass_rrect(bx, by, bw, bh, 28, k == 0 ? (ACC | 0xff000000u) : RGBA(40, 36, 52, 236), 0.2f, 0.02f, 0.6f); gfx_ring(bx, by, bw, bh, 28, 1, WHITE_A(28));
    uint32_t c = k == 0 ? ACC_FG : WHITE_A(235); icon_draw(taste_mark_icon(MK[k]), bx + bw / 2 - 21, by + 20, 42, c);
    text_draw(taste_mark_name(MK[k]), bx + bw / 2, by + bh - 24 - text_line_height(F_SMALL + 1) / 2.0f, F_SMALL + 1, 700, c, 0, bw - 16, ALIGN_CENTER);
    gfx_scale_pop(); hit_act(bx, by, bw, bh, of_pick, MK[k], 0); } }
static void of_gone(void) { ofOpen = 0; }
static const PhSheet ofSheet = { of_draw, NULL, of_gone, -640 };
void tasteoffer_show(const Item *it) { (void)it; return; /* (the user, 2026-11-25: no sheet after a film; the marks are offered in the player at the credits) */ if (!it || !it->id[0] || player_open()) return; ofIt = *it; ofOpen = 1; ofAt = app_now(); ph_sheet_open(&ofSheet); }
int tasteoffer_open(void) { return ofOpen; }
