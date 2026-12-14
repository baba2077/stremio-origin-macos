/* Who's watching on the phone (screens/whos.h's calls): one page over everything, three faces of it.
   - Pick: the faces two by two, names under them, a + while there is room. A tap chooses (the face grows to the
     middle with its chime and the page goes); a hold edits. A locked face asks for its code first, both ways.
   - Code: the face, four dots and a number pad. A wrong code: the face shakes its head; five wrong close it for 30 s.
   - Edit: the face big, its name, the faces to pick from, the colours, Lock, and Delete (held 1.4 s; never main).
   It shows at every start while Ask at start is on (Settings > Profiles), from Home's face, and from Settings. The
   TV's page (screens/whos.c) is never built on a phone: it is laid out for a remote. */
#include "phone/phone.h"
#include "screens/whos.h"
#include "core/profiles.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/store.h"
#include "core/hit.h"
#include "core/keys.h"
#include "ui/face.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/sound.h"
#include "platform/plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

enum { M_PICK, M_PIN, M_EDIT };
enum { PIN_CHOOSE, PIN_EDIT, PIN_SET, PIN_THEN }; /* PIN_THEN: a locked profile's code, then an action (Log out with main locked) */
static void (*pinThen)(void);
static struct {
  int open, closing, mode, from;          /* from: 0 the start (a face must be chosen), 1 Home or Settings */
  Tween in, modeK;
  char chosen[12]; double chooseAt; float cx0, cy0, d0; /* the chosen face growing from its tile */
  char pinId[12]; int pinFor, nd; char dig[8]; double shakeAt;
  char edId[12]; int isNew, editing, edFrom; unsigned seed; int pal; char name[64]; TEd ed;
  double delAt, delAskAt; int delHold;
  char holdId[12]; int holdUsed; double holdAt; /* a finger resting on a face: its editor after 0.5 s (the tap then does nothing) */
  Scroll fs, es; float fsY; /* the row of faces in the editor; the editor itself, taller than a short screen */
  int startShown, quick, enterL, outHide; /* outHide: swiped out and closing: what was on it stays gone while the page fades */ /* quick: the code asked from the bar's faces: back closes it (no page of faces behind it) */
} W;
static Screen page;
extern int player_open(void);

static const char *name_word(void) { const char *t = T("Name (of a person)"); return strcmp(t, "Name (of a person)") ? t : "Name"; } /* (its own key: "Name" alone is a title's name in some languages) */
static int cps(const char *s) { int n = 0; for (; *s; s++) if (((unsigned char)*s & 0xc0) != 0x80) n++; return n; }
static void set_mode(int m) { if (W.editing) { W.editing = 0; phone_keyboard(0); } W.delAskAt = 0; W.mode = m; tween_set(&W.modeK, 0); tween_to(&W.modeK, 1, 0.32f, EASE_OUT); }
static void open_page(int mode, int from) {
  if (player_open()) return; if (ph_sheet_on()) ph_sheet_close();
  if (!W.open) { tween_set(&W.in, 0); tween_to(&W.in, 1, 0.38f, EASE_OUT); }
  W.open = 1; W.closing = 0; W.from = from; W.quick = 0; W.outHide = 0; W.chosen[0] = 0; W.holdId[0] = 0; set_mode(mode); app_overlay = &page; }
static void close_page(void) { if (!W.open || W.closing) return; if (W.editing) { W.editing = 0; phone_keyboard(0); } W.closing = 1; tween_to(&W.in, 0, 0.3f, EASE_CSS_EASE); }
static void finish(void) { W.open = W.closing = 0; W.chosen[0] = 0; if (app_overlay == &page) app_overlay = NULL; }

/* ---- choosing ---- */
static void choose(const char *id, float cx, float cy, float d) {
  { int sw = strcmp(id, profiles_active()) != 0; if (sw && !profiles_use(id)) return; /* (a switch already on its way) */ if (sw) { extern void cast_profile_switched(const char *); cast_profile_switched(id); } } /* (the TV it is connected to switches too) */
  snprintf(W.chosen, sizeof W.chosen, "%s", id); W.chooseAt = app_now(); W.cx0 = cx; W.cy0 = cy; W.d0 = d;
  sound_play(SND_PROFILE); pplat_haptic_k(HK_POP, 0.8f); fprintf(stderr, "[whos] chose %s\n", id); }
static void pin_open(const char *id, int forWhat) { snprintf(W.pinId, sizeof W.pinId, "%s", id); W.pinFor = forWhat; W.nd = 0; W.dig[0] = 0; set_mode(M_PIN); }
static void edit_open(const char *id) {
  memset(&W.ed, 0, sizeof W.ed); W.fs.pos = 0; memset(&W.es, 0, sizeof W.es); W.delHold = 0; W.delAskAt = 0; W.isNew = !id; W.edId[0] = 0;
  if (id) { const Profile *p = profiles_get(id); if (!p) return; snprintf(W.edId, sizeof W.edId, "%s", id); profiles_short(p->name, W.name, sizeof W.name); W.seed = p->seed; W.pal = p->pal; }
  else { /* a new one: a face and a colour no one has yet */
    W.name[0] = 0; W.seed = face_starters[0]; W.pal = 0;
    for (int s = 0; s < FACE_STARTERS; s++) { int used = 0; for (int i = 0; i < profiles_count(); i++) if (face_kind(profiles_at(i)->seed) == face_kind(face_starters[s])) used = 1; if (!used) { W.seed = face_starters[s]; break; } }
    for (int c = 0; c < FACE_PALETTES; c++) { int pc = (c * 7) % FACE_PALETTES, used = 0; for (int i = 0; i < profiles_count(); i++) if (profiles_at(i)->pal == pc) used = 1; if (!used) { W.pal = pc; break; } } }
  W.ed.s = W.name; W.ed.cap = sizeof W.name; W.ed.kind = TED_NAME; W.ed.maxCh = PROF_NAME_MAX; ted_reset(&W.ed); set_mode(M_EDIT);
  if (W.isNew) { W.editing = 1; phone_keyboard(1); } }
static void tile_act(int i, int b) { (void)b;
  if (W.chosen[0] || W.holdUsed) { W.holdUsed = 0; return; }
  if (i >= profiles_count()) { edit_open(NULL); return; } /* the + */
  const Profile *p = profiles_at(i); if (!p) return;
  if (profiles_locked(p->id) && strcmp(p->id, profiles_active())) { pin_open(p->id, PIN_CHOOSE); return; } /* (the one in use is chosen again without its code) */
  float cx, cy, d; extern void ph_whos_tile(int i, float *cx, float *cy, float *d); ph_whos_tile(i, &cx, &cy, &d); choose(p->id, cx, cy, d); }
static void hold_edit(const char *id) { pplat_haptic_k(HK_POP, 0.7f); if (profiles_locked(id)) pin_open(id, PIN_EDIT); else edit_open(id); }

/* ---- the code ---- */
static void pin_key(int k, int b) { (void)b;
  if (W.pinFor != PIN_SET && profiles_pin_wait() > 0) return;
  if (k == 10) { if (W.nd) W.dig[--W.nd] = 0; pplat_haptic_k(HK_TICK, 0.4f); return; }
  if (W.nd >= 4) return; W.dig[W.nd++] = (char)('0' + k); W.dig[W.nd] = 0; pplat_haptic_k(HK_TICK, 0.5f); if (W.nd < 4) return;
  if (W.pinFor == PIN_SET) { profiles_set_pin(W.edId, W.dig); W.nd = 0; W.dig[0] = 0; set_mode(M_EDIT); return; }
  if (profiles_check_pin(W.pinId, W.dig)) { profiles_pin_right(); W.nd = 0; W.dig[0] = 0;
    if (W.pinFor == PIN_THEN) { void (*f)(void) = pinThen; pinThen = NULL; close_page(); if (f) f(); return; }
    if (W.pinFor == PIN_CHOOSE) { set_mode(M_PICK); choose(W.pinId, SB_W / 2, INS_T + 300, 200); } else edit_open(W.pinId); return; }
  profiles_pin_wrong(); W.shakeAt = app_now(); W.nd = 0; W.dig[0] = 0; pplat_haptic_k(HK_POP, 1); }

/* ---- the editor ---- */
static void ed_save_name(void) {
  char nm[64]; snprintf(nm, sizeof nm, "%s", W.name); char *s = nm; while (*s == ' ') s++; size_t n = strlen(s); while (n && s[n - 1] == ' ') s[--n] = 0;
  if (!n) return;
  if (W.isNew) { char id[12]; if (profiles_add(s, W.seed, W.pal, id, sizeof id)) { snprintf(W.edId, sizeof W.edId, "%s", id); W.isNew = 0; fprintf(stderr, "[whos] added %s\n", id); } }
  else { const Profile *p = profiles_get(W.edId); char cur[64] = ""; if (p) profiles_short(p->name, cur, sizeof cur); if (strcmp(cur, s)) profiles_rename(W.edId, s); } }
static void ed_back(int a, int b) { (void)a; (void)b; ed_save_name(); if (W.edFrom) { close_page(); return; } set_mode(M_PICK); }
static void ed_field(int a, int b) { (void)a; (void)b; W.editing = 1; phone_keyboard(1); }
static void ed_face(int g, int b) { (void)b; W.seed = face_starters[g]; if (!W.isNew) profiles_set_face(W.edId, W.seed, W.pal); pplat_haptic_k(HK_TICK, 0.5f); }
static void ed_pal(int g, int b) { (void)b; W.pal = g; if (!W.isNew) profiles_set_face(W.edId, W.seed, W.pal); pplat_haptic_k(HK_TICK, 0.5f); }
static void ed_lock(int a, int b) { (void)a; (void)b; if (W.isNew) { ed_save_name(); if (W.isNew) return; }
  if (profiles_locked(W.edId)) { profiles_set_pin(W.edId, NULL); pplat_haptic_k(HK_TICK, 0.6f); } else pin_open(W.edId, PIN_SET); }
static void ed_delete_now(void) {
  char id[12]; snprintf(id, sizeof id, "%s", W.edId);
  W.delHold = 0; W.delAskAt = 0;
  if (profiles_delete(id)) fprintf(stderr, "[whos] deleted %s\n", id);
  pplat_haptic_k(HK_POP, 1);
  W.edId[0] = 0;
  if (W.edFrom) close_page(); else set_mode(M_PICK);
}
static void ed_del_down(int a, int b) {
  (void)a; (void)b;
#ifdef SB_MACOS
  if (W.delAskAt > 0 && app_now() - W.delAskAt < 4.0) { ed_delete_now(); return; }
  W.delAskAt = app_now();
  pplat_haptic_k(HK_TICK, 0.6f);
#endif
} /* (only a hold deletes on touch; on macOS, hold or click twice to confirm) */

/* ---- drawing ---- */
static void backdrop(float a, unsigned seed, int pal) {
  uint32_t gt = face_glow(seed, pal); static float cr = -1, cg, cb; float tr = (gt >> 16) & 255, tg = (gt >> 8) & 255, tb = gt & 255; /* (the page's colour glides to a new face's or colour's, never jumps) */
  if (cr < 0 || !W.open) { cr = tr; cg = tg; cb = tb; } else { float kk = clampf(phDt * 5, 0, 1); cr += (tr - cr) * kk; cg += (tg - cg) * kk; cb += (tb - cb) * kk; }
  uint32_t g = ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb; gfx_rect(0, 0, SB_W, SB_H, RGBA(12, 10, 18, (int)(250 * a)));
  { float R = SB_W * 0.95f; gfx_alpha_tex(gfx_radial_tex(), SB_W * 0.25f - R, SB_H * 0.22f - R, 2 * R, 2 * R, col_alpha(g | 0xff000000u, 0.30f * a)); } /* (soft discs, one quad each: the face's colour washes the page) */
  { float R = SB_W * 0.8f; gfx_alpha_tex(gfx_radial_tex(), SB_W * 0.85f - R, SB_H * 0.82f - R, 2 * R, 2 * R, col_alpha(g | 0xff000000u, 0.18f * a)); } }
static void round_btn(float cx, float cy, const char *ic, HitFn act, int a) { float r = 40, pk = press_k(cx - r, cy - r, 2 * r, 2 * r), sc = 1 - 0.08f * pk;
  gfx_scale_push(sc, sc, cx, cy); gfx_circle(cx, cy, r, WHITE_A(22)); icon_draw(ic, cx - 18, cy - 18, 36, WHITE_A(230)); gfx_scale_pop(); hit_act(cx - r - 8, cy - r - 8, 2 * r + 16, 2 * r + 16, act, a, 0); }
static void back_act(int a, int b) { (void)a; (void)b; if (W.mode == M_PIN && W.quick) { close_page(); return; } if (W.mode == M_PIN) { set_mode(W.pinFor == PIN_SET ? M_EDIT : M_PICK); return; } if (W.mode == M_EDIT) { ed_back(0, 0); return; } close_page(); }

/* the faces: two to a row upright; sideways (a tablet too) all in one row; a last one alone in the middle */
/* a tablet: all in one row in the middle, bigger (iPadOS's own pickers), upright too */
static float tab_d(int tot) { return fminf(250, (SB_W - 8 * PAD - (tot - 1) * PAD) / tot - 40); } /* (clear of the edges: four margins a side) */
static int tab_row(int tot) { return ph_tablet() && tab_d(tot) >= 120; }
static int pick_cols(int tot) { if (tab_row(tot)) return tot; return SB_W > SB_H ? (tot < 5 ? tot : 5) : 2; }
static float D_PICK(void) { int tot = profiles_count() + (profiles_count() < PROF_MAX), cols = pick_cols(tot); if (tab_row(tot)) return tab_d(tot); float colW = (SB_W - (cols + 1) * PAD) / cols; return fminf(SB_W > SB_H ? 190 : 220, colW * (SB_W > SB_H ? 0.82f : 0.74f)); }
void ph_whos_tile(int i, float *cx, float *cy, float *d) { int n = profiles_count() + (profiles_count() < PROF_MAX), cols = pick_cols(n), tr = tab_row(n); float D = D_PICK(), rowH = D + 110, colW = tr ? D + 40 : SB_W > SB_H ? D + 70 : (SB_W - 3 * PAD) / 2;
  int rows = (n + cols - 1) / cols; float top = tr ? SB_H / 2 - D / 2 : fmaxf(INS_T + (SB_W > SB_H ? 170 : 230), SB_H / 2 - rows * rowH / 2 + 20);
  int r = i / cols, c = i % cols, inRow = r == rows - 1 ? n - r * cols : cols; float rowW = inRow * colW + (inRow - 1) * PAD;
  *cx = SB_W / 2 - rowW / 2 + colW / 2 + c * (colW + PAD); *cy = top + r * rowH + D / 2; *d = D; }

static void draw_pick(float a) {
  int n = profiles_count(); float D = D_PICK();
  float ca = W.chosen[0] ? fmaxf(0, 1 - (float)(app_now() - W.chooseAt) / 0.28f) : 1; ca = ca * ca * (3 - 2 * ca); /* (a face chosen: everything but it goes together, smoothly) */
  float ty = INS_T + 120; if (tab_row(n + (n < PROF_MAX))) { float cx, cy, d; ph_whos_tile(0, &cx, &cy, &d); ty = cy - d / 2 - 150; } /* (a tablet: the question just over the row) */
  text_draw(T("Who's watching?"), SB_W / 2, ty - 24 * (1 - ca), ph_tablet() ? F_H1 + 10 : F_H1, 800, col_alpha(TXT, a * ca), -0.4f, SB_W - 2 * PAD, ALIGN_CENTER);
  if (W.from && ca > 0.01f) { gfx_opacity_push(ca); round_btn(PAD + 40, INS_T + 60, "ph_x", back_act, 0); gfx_opacity_pop(); }
  int tot = n + (n < PROF_MAX);
  int NF = tab_row(tot) ? F_BODY + 4 : F_BODY; /* (a tablet's bigger faces: their names a little bigger) */
  for (int i = 0; i < tot; i++) { float cx, cy, d; ph_whos_tile(i, &cx, &cy, &d);
    float pk = press_hv(cx - D / 2, cy - D / 2, D, D + 70), sc = 1 - 0.05f * pk + 0.05f * phHv; gfx_scale_push(sc, sc, cx, cy);
    if (i == n) { gfx_ring(cx - D * 0.42f, cy - D * 0.42f, D * 0.84f, D * 0.84f, D * 0.42f, 3, WHITE_A((int)(70 * a * ca))); icon_draw("ph_plus", cx - 30, cy - 30, 60, WHITE_A((int)(180 * a * ca)));
      text_draw(T("Add"), cx, cy + D / 2 + 18, NF, 700, col_alpha(TXT2, a * ca), 0, D + 40, ALIGN_CENTER); }
    else { const Profile *p = profiles_at(i); if (W.chosen[0] && !strcmp(W.chosen, p->id)) { char nm[64]; profiles_short(p->name, nm, sizeof nm); text_draw(nm, cx, cy + D / 2 + 18, NF, 700, col_alpha(TXT, a * ca), 0, D + 40, ALIGN_CENTER); gfx_scale_pop(); continue; } /* (its face rises; its name stays and fades with the rest) */
      float fa = a * ca;
      int act = !strcmp(p->id, profiles_active()); if (act) gfx_ring_out(cx - D / 2, cy - D / 2, D, D, D / 2, 4, col_alpha(ACC, 0.9f * fa));
      face_draw(p->seed, p->pal, cx, cy, D, NULL, fa);
      char nm[64]; profiles_short(p->name, nm, sizeof nm); float tw = text_width(nm, NF, 700, 0), lk = profiles_locked(p->id) ? 34 : 0;
      text_draw(nm, cx - lk / 2, cy + D / 2 + 18, NF, 700, col_alpha(TXT, fa), 0, D + 40, ALIGN_CENTER);
      if (lk) icon_draw("pf_lock", cx - lk / 2 + tw / 2 + 8, cy + D / 2 + 18 + text_line_height(NF) / 2.0f - 13, 26, col_alpha(TXT2, fa)); }
    gfx_scale_pop(); hit_act(cx - D / 2 - 10, cy - D / 2 - 10, D + 20, D + 80, tile_act, i, 0); }
  /* a finger resting on a face: its editor */
  { float fx, fy, x0, y0; int held; if (!W.chosen[0] && ph_finger(&fx, &fy, &x0, &y0, &held) && fabsf(fx - x0) < 24 && fabsf(fy - y0) < 24) {
      int hitI = -1; for (int i = 0; i < n; i++) { float cx, cy, d; ph_whos_tile(i, &cx, &cy, &d); if (fabsf(x0 - cx) < D / 2 + 10 && y0 > cy - D / 2 - 10 && y0 < cy + D / 2 + 70) hitI = i; }
      if (hitI >= 0) { const char *id = profiles_at(hitI)->id; if (strcmp(W.holdId, id)) { snprintf(W.holdId, sizeof W.holdId, "%s", id); W.holdAt = app_now(); }
        else if (W.holdAt > 0 && app_now() - W.holdAt > 0.5) { W.holdAt = 0; W.holdUsed = 1; hold_edit(id); } } }
    else { W.holdId[0] = 0; W.holdAt = 0; } }
  /* the chosen one rising to the middle, then the page goes */
  if (W.chosen[0] && !profiles_switching() && !W.closing) close_page(); /* (chosen: the page fades at once while its face flies to the bar, drawn over the fade: whos_fly) */
}

static void draw_pin(float a) {
  const Profile *p = profiles_get(W.mode == M_PIN && W.pinFor == PIN_SET ? W.edId : W.pinId); if (!p) { set_mode(M_PICK); return; }
  int tb = ph_tablet(); float kw = fminf(150, (SB_W - 2 * PAD - 40) / 3), kh = 104, cW = 3 * kw + 40 + 120, cH = 934, cX = SB_W / 2 - cW / 2, cY = fmaxf(56, (SB_H - cH) / 2); /* a tablet: the code on a card in the middle, as iPadOS's passcode */
  if (tb) { gfx_shadow(cX, cY + 16, cW, cH, 44, 50, BLACK_A((int)(130 * a))); gfx_rrect(cX, cY, cW, cH, 44, RGBA(26, 22, 34, (int)(235 * a))); gfx_ring(cX, cY, cW, cH, 44, 1, WHITE_A((int)(26 * a))); }
  if (tb) round_btn(cX + 64, cY + 64, "ph_back", back_act, 0); else round_btn(PAD + 40, INS_T + 60, "ph_back", back_act, 0);
  float cy = tb ? cY + 215 : INS_T + 250, D = 170; double st = app_now() - W.shakeAt; FaceLife life; memset(&life, 0, sizeof life);
  if (st < 0.7) life.turn = sinf((float)st * 30) * (float)(1 - st / 0.7);
  face_draw(W.pinFor == PIN_SET ? W.seed : p->seed, W.pinFor == PIN_SET ? W.pal : p->pal, SB_W / 2, cy, D, st < 0.7 ? &life : NULL, a);
  char nm[64]; profiles_short(W.pinFor == PIN_SET ? W.name : p->name, nm, sizeof nm); text_draw(nm, SB_W / 2, cy + D / 2 + 20, F_H2, 800, col_alpha(TXT, a), 0, SB_W - 2 * PAD, ALIGN_CENTER);
  float dy = cy + D / 2 + 100; for (int i = 0; i < 4; i++) { float x = SB_W / 2 + (i - 1.5f) * 48; if (i < W.nd) gfx_circle(x, dy, 11, col_alpha(TXT, a)); else gfx_ring(x - 11, dy - 11, 22, 22, 11, 2.5f, WHITE_A((int)(120 * a))); }
  double wait = W.pinFor == PIN_SET ? 0 : profiles_pin_wait(); float ka = wait > 0 ? 0.35f : 1;
  if (wait > 0) { char s[16]; snprintf(s, sizeof s, "%d", (int)ceil(wait)); text_draw(s, SB_W / 2, dy + 34, F_BODY, 700, col_alpha(TXT2, a), 0, 0, ALIGN_CENTER); }
  float kx0 = SB_W / 2 - 1.5f * kw - 20, ky0 = tb ? dy + 90 : fmaxf(dy + 90, SB_H - INS_B - 40 - 4 * kh - 30);
  for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) { int k = r < 3 ? r * 3 + c + 1 : c == 1 ? 0 : c == 2 ? 10 : -1; if (k < 0) continue;
    float x = kx0 + c * (kw + 20), y = ky0 + r * kh, pk = press_k(x, y, kw, kh - 12);
    gfx_rrect(x, y, kw, kh - 12, (kh - 12) / 2, WHITE_A((int)((14 + 26 * pk) * a * ka)));
    if (k == 10) icon_draw("backspace", x + kw / 2 - 18, y + (kh - 12) / 2 - 18, 36, WHITE_A((int)(220 * a * ka)));
    else { char s[4]; snprintf(s, sizeof s, "%d", k); text_draw(s, x + kw / 2, y + (kh - 12) / 2 - text_line_height(F_H2) / 2.0f, F_H2, 600, col_alpha(TXT, a * ka), 0, 0, ALIGN_CENTER); }
    hit_act(x, y, kw, kh - 12, pin_key, k, 0); }
}

static float edEnd; /* where the editor's last row ends, unscrolled (a tablet's card is that tall) */
static void ed_buttons(void) { round_btn(PAD + 40, INS_T + 60, "ph_back", back_act, 0); if (W.name[0] && cps(W.name) > 0) round_btn(SB_W - PAD - 40, INS_T + 60, "ph_check", ed_back, 0); }
static void draw_edit(float a) {
  ph_drag(0, 0, SB_W, SB_H, &W.es, 1); scroll_tick(&W.es); /* (the whole editor scrolls when it is taller than the screen) */
  float D = 200, cy = INS_T + 220 - W.es.pos; face_draw(W.seed, W.pal, SB_W / 2, cy, D, NULL, a);
  /* the name */
  float fy = cy + D / 2 + 36, fw = fminf(SB_W - 2 * PAD, 560), fx = SB_W / 2 - fw / 2;
  gfx_rrect(fx, fy, fw, 92, 46, WHITE_A((int)((W.editing ? 30 : 16) * a))); if (W.editing) gfx_ring(fx, fy, fw, 92, 46, 2, col_alpha(ACC, a));
  hit_act(fx, fy, fw, 92, ed_field, 0, 0);
  if (ted_field(&W.ed, fx + 34, fy, fw - 68, 92, F_H2, 700, TXT, name_word(), WHITE_A(100), W.editing, 0)) ed_field(0, 0);
  float y = fy + 92 + 44;
  /* the faces */
  text_draw(T("Face"), PAD + 8, y, F_SMALL, 800, col_alpha(TXT3, a), 0.6f, 0, ALIGN_START); y += 46;
  W.fsY = y; { float d = 112, gap = 18, rw = FACE_STARTERS * (d + gap) - gap + 2 * PAD; W.fs.max = fmaxf(0, rw - SB_W); ph_drag(0, y - 10, SB_W, d + 20, &W.fs, 0); scroll_tick(&W.fs);
    gfx_clip_push(0, y - 12, SB_W, d + 24);
    for (int g = 0; g < FACE_STARTERS; g++) { float cx = PAD + d / 2 + g * (d + gap) - W.fs.pos, ccy = y + d / 2; if (cx < -d || cx > SB_W + d) continue;
      int on = face_kind(W.seed) == face_kind(face_starters[g]); if (on) gfx_ring_out(cx - d / 2, ccy - d / 2, d, d, d / 2, 4, col_alpha(ACC, a));
      face_draw(face_starters[g], W.pal, cx, ccy, d, NULL, a); hit_act(cx - d / 2, ccy - d / 2, d, d, ed_face, g, 0); }
    gfx_clip_pop(); y += d + 40; }
  /* the colours: big, five to a row upright (four rows), ten sideways */
  text_draw(T("Colour"), PAD + 8, y, F_SMALL, 800, col_alpha(TXT3, a), 0.6f, 0, ALIGN_START); y += 46;
  { int per = SB_W > SB_H ? 10 : 5, rows = (FACE_PALETTES + per - 1) / per; float cw = (SB_W - 2 * PAD) / per, r = fminf(SB_W > SB_H ? 36 : 48, cw / 2 - 10), gap = 22;
    for (int g = 0; g < FACE_PALETTES; g++) { float cx = PAD + cw / 2 + (g % per) * cw, ccy = y + r + (g / per) * (2 * r + gap); uint32_t gr, fg; face_colors(g, &gr, &fg);
      float pk = press_hv(cx - r, ccy - r, 2 * r, 2 * r), sc = 1 - 0.08f * pk + 0.08f * phHv; gfx_scale_push(sc, sc, cx, ccy);
      if (g == W.pal) gfx_ring_out(cx - r, ccy - r, 2 * r, 2 * r, r, 4, col_alpha(TXT, a)); gfx_circle(cx, ccy, r, col_alpha(gr | 0xff000000u, a));
      if (g == W.pal) icon_draw("ph_check", cx - 18, ccy - 18, 36, col_alpha(BLACK_A(170), a)); gfx_scale_pop();
      hit_act(cx - cw / 2, ccy - r - gap / 2, cw, 2 * r + gap, ed_pal, g, 0); }
    y += rows * (2 * r + gap) + 24; }
  /* Lock, and Delete (held) */
  if (!W.isNew) { float rw = SB_W - 2 * PAD, pk = press_k(PAD, y, rw, 96); int lk = profiles_locked(W.edId);
    gfx_rrect(PAD, y, rw, 96, 28, WHITE_A((int)((12 + 14 * pk) * a))); icon_draw(lk ? "pf_lock" : "pf_unlock", PAD + 26, y + 26, 44, WHITE_A((int)(215 * a)));
    text_draw(T("Lock"), PAD + 92, y + 48 - text_line_height(F_BODY) / 2.0f, F_BODY, 600, col_alpha(TXT, a), 0, rw - 240, ALIGN_START); switch_draw(PAD + rw - 26 - 84, y + 48 - 24, lk);
    hit_act(PAD, y, rw, 96, ed_lock, 0, 0); y += 96 + 24;
    if (strcmp(W.edId, PROF_MAIN)) { float bw = fminf(rw, 500), bx = SB_W / 2 - bw / 2;
      int down = ph_pressed(bx, y, bw, 84);
      if (W.delAskAt > 0 && app_now() - W.delAskAt >= 4.0) W.delAskAt = 0;
      if (down && !W.delHold) { W.delHold = 1; W.delAt = app_now(); sound_play(SND_HOLD); } else if (!down) W.delHold = 0;
      float prog = W.delHold ? fminf(1, (float)(app_now() - W.delAt) / 1.4f) : 0; if (W.delHold) ph_hold_feel(prog);
      const char *dlb = W.delAskAt > 0 ? T("Click again to delete") : T("Delete");
      float dpk = press_hv(bx, y, bw, 84), dhv = phHv;
      gfx_scale_push(1 - 0.03f * dpk + 0.02f * dhv, 1 - 0.03f * dpk + 0.02f * dhv, SB_W / 2, y + 42);
      gfx_rrect(bx, y, bw, 84, 42, RGBA(0xe5, 0x48, 0x48, (int)(((W.delAskAt > 0 ? 120 : 46) + 28 * dhv + 20 * dpk) * a))); if (prog > 0) { gfx_clip_push(bx, y, bw * prog, 84); gfx_rrect(bx, y, bw, 84, 42, RGBA(0xe5, 0x48, 0x48, (int)(150 * a))); gfx_clip_pop(); }
      icon_draw("pf_delete", SB_W / 2 - text_width(dlb, F_BODY, 700, 0) / 2 - 44, y + 42 - 17, 34, RGBA(0xf5, 0x9a, 0x9a, (int)(255 * a)));
      text_draw(dlb, SB_W / 2 + 22, y + 42 - text_line_height(F_BODY) / 2.0f, F_BODY, 700, RGBA(0xf5, 0x9a, 0x9a, (int)(255 * a)), 0, 0, ALIGN_CENTER);
      gfx_scale_pop();
      hit_act(bx, y, bw, 84, ed_del_down, 0, 0);
      if (prog >= 1) { ed_delete_now(); } } }
  W.es.max = fmaxf(0, y + 84 + W.es.pos - (SB_H - INS_B - 30)); /* (its end in reach: the editor scrolls only as far as it is tall) */ edEnd = y + 84 + W.es.pos;
  ed_buttons(); /* (on top: the content passes under them) */
}

/* a tablet: the editor on a card in the middle (riding above the keyboard), the page's colour around it */
static void draw_edit(float a);
static void draw_edit_card(void) { static float edH = 1000; float cw = fminf(860, SB_W - 80), avail = SB_H - KB_H - 112, ch = fminf(edH, avail), cx = SB_W / 2 - cw / 2, cy = fmaxf(56, (SB_H - KB_H - ch) / 2);
  gfx_shadow(cx, cy + 16, cw, ch, 44, 50, BLACK_A(130)); gfx_rrect(cx, cy, cw, ch, 44, RGBA(26, 22, 34, 235)); gfx_ring(cx, cy, cw, ch, 44, 1, WHITE_A(26));
  float sT = INS_T, sB = INS_B; INS_T = cy - 20; INS_B = SB_H - (cy + ch); gfx_clip_push(cx, cy, cw, ch); phone_pane_push(cx, cw); draw_edit(1); phone_pane_pop(); gfx_clip_pop(); INS_T = sT; INS_B = sB;
  edH = edEnd - cy + 30; hit_shield(0, 0, SB_W, cy); hit_shield(0, cy + ch, SB_W, SB_H - cy - ch); } /* (what scrolls out of the card takes no finger) */
static void p_draw(void) {
  float a = W.in.v; if (!W.open || a <= 0.001f) return; /* (gone, or not yet in: nothing drawn, nothing caught; the app draws a closed page each frame for its leaving motion) */
  const Profile *fp = W.mode == M_EDIT ? NULL : profiles_get(W.mode == M_PIN ? W.pinId : profiles_active());
  backdrop(a, fp ? fp->seed : W.seed, fp ? fp->pal : W.pal); hit_shield(0, 0, SB_W, SB_H); /* (first: what the page draws lies over it) */
  /* a swipe from the left edge: back (the editor or the code to the faces; the faces opened from Home or Settings
     closed), the page following the finger; at the start a face is chosen first: no way past it */
  static float swX, swBackFrom, outFrom; static int swOn, outGo; static double swBackAt = -9, outAt; float sx = 0, sa = 1;
  { float fx, fy, x0, y0; int held, down = ph_finger(&fx, &fy, &x0, &y0, &held), can = !(W.mode == M_PICK && !W.from) && !W.chosen[0] && !W.editing && !outGo;
    int band = W.mode == M_EDIT && y0 > W.fsY - 20 && y0 < W.fsY + 132; /* (the row of faces scrolls sideways: from there, the edge only) */
    if (down && can && (x0 < SB_W * (band ? 0.12f : 0.6f)) && fx - x0 > 12 && fabsf(fy - y0) * 1.2f < fx - x0) /* (from anywhere on the left, as the app's pages go back: the very edge belongs to the system's own gesture) */ { swOn = 1; swX = fx - x0; }
    else if (!down && swOn) { swOn = 0; if (swX > SB_W * 0.25f) { pplat_haptic_k(HK_TICK, 0.5f); outGo = 1; outAt = app_now(); outFrom = swX * 0.9f; } else { swBackFrom = swX * 0.9f; swBackAt = app_now(); } swX = 0; } /* (let go: far enough, it carries on out with the swipe; not, it eases back) */
    else if (!down) swX = 0;
    if (swOn) sx = swX * 0.9f; /* (the page with the finger, closely) */
    else if (outGo) { float t = clampf((float)(app_now() - outAt) / 0.24f, 0, 1), e = 1 - (1 - t) * (1 - t); sx = outFrom + (SB_W * 0.7f - outFrom) * e; sa = 1 - e;
      if (t >= 1) { outGo = 0; sx = 0; sa = 1; W.enterL = 1; back_act(0, 0); if (W.closing) { W.outHide = 1; W.enterL = 0; } } }
    else { float t = clampf((float)(app_now() - swBackAt) / 0.28f, 0, 1); if (t < 1) { float e = 1 - powf(1 - t, 3); sx = swBackFrom * (1 - e); } } }
  float mk = W.modeK.v; if (mk > 0.999f) W.enterL = 0; float ex = W.enterL ? -70 * (1 - mk) : 0; /* (the page gone back to comes in from the left, as a page under a swipe) */
  gfx_opacity_push(a * mk * sa * (1 - fminf(0.4f, sx / SB_W))); gfx_offset_push(sx + ex, W.enterL ? 0 : 30 * (1 - mk)); /* (one fade for everything on it: buttons, the name, the switches go with the faces, never left behind) */
  if (W.outHide && W.closing) {} else if (W.mode == M_PICK) draw_pick(1); else if (W.mode == M_PIN) draw_pin(1); else if (ph_tablet()) draw_edit_card(); else draw_edit(1);
  gfx_offset_pop(); gfx_opacity_pop();
  if (W.chosen[0] && W.mode == M_PICK) { const Profile *p = profiles_get(W.chosen); float t = fminf(1, (float)(app_now() - W.chooseAt) / 0.32f), e = 1 - powf(1 - t, 3); /* the chosen face, straight to its place on the bar, quick, whole (never fading with the page); the bar's own face is under it there */
    extern void ph_bar_face(float *x, float *y, float *d); float bx, by, bd; ph_bar_face(&bx, &by, &bd);
    if (p) face_draw(p->seed, p->pal, W.cx0 + (bx - W.cx0) * e, W.cy0 + (by - W.cy0) * e, W.d0 + (bd - W.d0) * e, NULL, 1); } }
static void p_tick(float dt) { tween_tick(&W.in, dt); tween_tick(&W.modeK, dt); if (W.closing && W.in.v <= 0.001f) finish(); }
static int p_key(int k) {
  if (W.mode == M_EDIT && W.editing) {
#ifdef SB_MACOS
    if (k == K_BACK) { W.editing = 0; phone_keyboard(0); ed_save_name(); return 1; }
#else
    if (k == K_BACK) { if (W.name[0]) ted_backspace(&W.ed); else { W.editing = 0; phone_keyboard(0); } return 1; }
#endif
    if (k == K_OK) { W.editing = 0; phone_keyboard(0); ed_save_name(); return 1; } if (ted_key(&W.ed, k)) return 1; return 1; }
  if (k == K_BACK) { if (W.mode == M_PICK && !W.from) return 1; back_act(0, 0); return 1; } /* (at the start a face is chosen: Back does not slip past it) */
  return 1; }
static void p_text(const char *u) { if (W.mode != M_EDIT || !W.editing) return;
  for (const char *p = u; *p; ) { int l = 1; unsigned char c = (unsigned char)*p; if (c >= 0xf0) l = 4; else if (c >= 0xe0) l = 3; else if (c >= 0xc0) l = 2; if (c < 0x20) { p++; continue; }
    if (cps(W.name) >= PROF_NAME_MAX) break; char one[8]; memcpy(one, p, (size_t)l); one[l] = 0; ted_insert(&W.ed, one); p += l; } }
static Screen page = { .key = p_key, .tick = p_tick, .draw = p_draw, .text = p_text };

/* ---- whos.h ---- */
void whos_person_refresh(void) {
  const char *lang = getenv("SB_LANG") ? getenv("SB_LANG") : store_get("uiLang", "auto"), *want = strcmp(lang, "auto") ? lang : i18n_tv_lang();
  if (strcmp(want, i18n_lang())) { i18n_init(plat_asset_dir(), lang); text_set_rtl(i18n_rtl()); text_gc(); }
  accent_apply(); app_refresh_boards(); }
void whos_init(void) { profiles_on_switch(whos_person_refresh); }
void profcarry_applied(void) { whos_person_refresh(); } /* (the account brought new preferences or profiles) */
void whos_tick(void) {
  if (SCR == SCR_LOGIN) { W.startShown = 0; return; } /* (signing in: the page comes once Home is there, as at a start) */
  if (W.startShown || !app_splash_done) return;
  if (!profiles_on() || !profiles_ask_at_start() || (getenv("SB_NO_WHOS") && *getenv("SB_NO_WHOS"))) { /* (development: SB_NO_WHOS=1 skips it, empty shows it) */ W.startShown = 1; return; }
  extern int welcome_is_open(void); if (app_launch_cast || player_open()) { W.startShown = 1; return; } if (app_overlay || welcome_is_open() || SCR != SCR_HOME) return;
  W.startShown = 1; open_page(M_PICK, 0); }
/* the bar's faces held up (phone.c): a face picked on the fly; a locked one (not the one watching) asks its code on the page */
void whos_quick(const char *id) { if (!profiles_on() || !id) return; if (!strcmp(id, profiles_active())) return;
  if (profiles_locked(id)) { open_page(M_PICK, 1); pin_open(id, PIN_CHOOSE); W.quick = 1; return; }
  if (!profiles_use(id)) return; { extern void cast_profile_switched(const char *); cast_profile_switched(id); } sound_play(SND_PROFILE); pplat_haptic_k(HK_POP, 0.8f); fprintf(stderr, "[whos] chose %s (on the fly)\n", id); }
void whos_lock_then(const char *id, void (*then)(void)) { if (!id || !then) return; if (!profiles_locked(id)) { then(); return; }
  open_page(M_PICK, 1); pin_open(id, PIN_THEN); W.quick = 1; pinThen = then; } /* (Back: nothing done) */
int whos_start_done(void) { return W.startShown; } /* (the start's Who's watching settled: shown, or not to be shown) */
void whos_open(int manage) { (void)manage; if (!profiles_on()) return; open_page(M_PICK, 1); }
void whos_edit(const char *id) { if (!profiles_on()) return; open_page(M_PICK, 1); W.edFrom = 1; if (id && profiles_locked(id)) pin_open(id, PIN_EDIT); else edit_open(id); }
void whos_edit_from(const char *id, float x, float y, float d) { (void)x; (void)y; (void)d; whos_edit(id); }
void whos_strip_open(void) { whos_open(0); }
int  whos_is_open(void) { return W.open; }
int  whos_covers(void) { return W.open && !W.closing && W.in.v > 0.999f; }
void whos_bar_face(float cx, float cy, float d, float focus) { (void)focus; const Profile *p = profiles_get(profiles_active()); if (p) face_draw(p->seed, p->pal, cx, cy, d, NULL, 1); }
void whos_bar_target(float *cx, float *cy, float *d) { *cx = SB_W - PAD - 30; *cy = INS_T + 40; *d = 60; }
void whos_open_on(const char *id) { (void)id; whos_open(0); }
void whos_cast_badge(const char *id) { (void)id; }
void whos_player_badge(void) {}
int whos_fit_check(const char *assetDir) { (void)assetDir; return 0; } /* (the TV page's words fit its boxes; the phone's are measured as they draw) */

/* crash reports: the phone's own card asking to send them (src/phone/s_sheets.c, the TVs' screens/crashcard.c) */
int  crashcard_fit_check(const char *assetDir) { (void)assetDir; return 0; }
