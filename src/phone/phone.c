/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* The shell: the layout's shape, the finger (a tap is the pointer's click, a finger that rests is OK held, a
   swipe scrolls the region under it with momentum), the bar of tabs, the sheets, and the play hook that sends
   a stream to the connected TV. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "phone/phone.h"
#include "ui/img.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "screens/player.h"

float sb_layout_w = 720, sb_layout_h = 1600, INS_T, INS_B, KB_H, phDt = 1 / 60.0f;
static float pxPerUnit = 1; static double insAt; static float insT0; /* insT0: the status bar alone (INS_T adds the tablet's top bar) */
static float top_room(void);
#include "core/video.h"
#include "core/p2p.h"
#include "core/store.h"
#include "core/json.h"
#include "core/stremio.h"
#include "core/profiles.h"
#include "ui/face.h"
static int lastDw, lastDh; int phPlayerLayout; /* the player is up: its own sideways rows */
static int tabRaw; /* the size makes it a tablet (decided in phone_layout, before its units grow upright) */
static int tab_off(void) { static int off = -1; if (off < 0) off = getenv("SB_NOTABLET") != NULL; return off; }
int ph_tablet(void) { return !tab_off() && !phPlayerLayout && tabRaw; } /* a regular width (an iPad, a tablet, an unfolded phone, upright or sideways; not Split View's halves (a 13" half is 1204 across), Slide Over or a phone sideways; an iPad mini upright, 1302, is one): the tablet's own layout, top tab bar and sidebar. Only the size decides (1250 by 950 units at a phone's 1.75 a dp), so a window resized in Stage Manager follows */
int ph_tabw(void) { return !phPlayerLayout && SB_W > SB_H && SB_H >= 950; } /* a tablet (or an unfolded phone) held sideways: the pages laid out as a hub; a phone sideways is never this tall */
int ph_tablet_seen(void) { static int seen; if (ph_tablet()) seen = 1; return seen; } /* a tablet's layout was up once: an iPad (or a tablet) even in a narrow window now, never a phone */
float ph_tk(void) { return 1; } /* (a tablet upright: its units grow as they do sideways now (phone_layout), so its cards and rows need no growing of their own) */
__attribute__((weak)) int pplat_tablet_device(void) { return -1; } /* (a platform that can't say what it is: the size decides) */
__attribute__((weak)) int pplat_ipad(void) { return 0; } /* (an iPad itself, never a size: Android's tablets keep the phone's words) */
const char *ph_td(const char *phone, const char *ipad) {
#ifdef SB_MACOS
  const char *s = T(ipad);
  const char *p = strstr(s, "iPad");
  if (!p) return s;
  static char bufs[4][256]; static int bi;
  char *dst = bufs[bi++ & 3]; size_t pre = (size_t)(p - s); if (pre > 240) pre = 240;
  snprintf(dst, 256, "%.*sMac%s", (int)pre, s, p + 4);
  return dst;
#else
  return pplat_ipad() ? T(ipad) : T(phone);
#endif
}
static int padPl; /* the player on a tablet (an iPad): not turned, its own size of things (decided in phone_layout) */
static int pad_dev(int dw, int dh) { if (tab_off()) return 0; int t = pplat_tablet_device(); if (t >= 0) return t; float d = pplat_density(); if (d <= 0) d = 1; return fminf(dw, dh) / d >= 600; } /* the device (an iPad in any window: Split View, Slide Over, Stage Manager), else the screen's short side */
int ph_player_pad(void) { return phPlayerLayout && padPl; } /* the player is up on a tablet: upright as sideways, its controls a sensible size for the screen */
static double turnAt; /* the player opened on an upright screen: the phone is turning sideways */
int phone_player_turning(void) { return phPlayerLayout && !padPl && lastDh > lastDw && app_now() - turnAt < 1.2; } /* (until the turn lands: the page stays, the player never drawn upright; a screen that never turns: shown anyway after 1.2 s) */
void phone_relayout(void) { if (phPlayerLayout && lastDh > lastDw && !pad_dev(lastDw, lastDh)) turnAt = app_now(); if (lastDw > 0) { phone_layout(lastDw, lastDh); gfx_resize(lastDw, lastDh); } } /* the player opened or closed: its own layout or the pages', and the drawing's scale with it (the screen's shape may not change, so no resize comes to do it: the pages drawn at the player's scale, small in a corner, touches off) */
static float colX, colR; static int colOn, colPane; /* (a sheet in its column: below; colR: the room on its right; colPane: a pane of a split page, its own drags) */
#define FULLW (SB_W + (colOn ? colX + colR : 0)) /* the whole screen's width, a sheet in its column or not */
void phone_layout(int dw, int dh) { lastDw = dw; lastDh = dh; padPl = phPlayerLayout && pad_dev(dw, dh);
  if (padPl) { /* the player on a tablet, any shape (upright, sideways, a window of Stage Manager): the phone's player
                  units (900 rows over a 430 pt phone) grown a little with the screen (held further off: 11" an eighth,
                  13" a fifth), the short side deciding both ways so a turn keeps their size; never fewer than 960
                  across and 780 down (a narrow window: smaller, all there) */
    float d = pplat_density(); if (d <= 0) d = 1; float sp = fminf(dw, dh) / d, g = 1 + clampf((sp - 430) * 0.00033f, 0, 0.25f);
    pxPerUnit = d * 430 * g / 900; pxPerUnit = fminf(pxPerUnit, fminf(dw / 960.0f, dh / 780.0f)); sb_layout_w = floorf(dw / pxPerUnit); sb_layout_h = floorf(dh / pxPerUnit); tabRaw = 0; }
  else if (dw > dh && !phPlayerLayout) { /* sideways, the pages: the same size of things as upright (1.75 units per dp), more room across */
    float d = pplat_density(); pxPerUnit = d > 0 ? d / 1.75f : 1; if (pxPerUnit < 0.5f) pxPerUnit = 0.5f;
    { float uh = dh / pxPerUnit; if (uh > TABW_H) { float th = TABW_H + (uh - TABW_H) * 0.4f; pxPerUnit = dh / th; } } /* a tablet held sideways: things grow with the screen (held further off than a phone), 7" as it was, a 10" a fifth bigger, a 13" a third */
    sb_layout_w = floorf(dw / pxPerUnit); sb_layout_h = floorf(dh / pxPerUnit); tabRaw = sb_layout_w >= 1250 && sb_layout_h >= 950; }
  else if (dw > dh) { sb_layout_h = 900; sb_layout_w = floorf(900.0f * dw / dh); pxPerUnit = dh / 900.0f; tabRaw = 0; } /* sideways (a film): the TV player's layout, in 900 rows (a fifth bigger than the TV's 1080: a phone is held close but it is small) */
  else { /* upright: 1.75 units per dp, so every phone shows things at the same physical size (720 on a 411 dp phone); a
            tablet or an unfolded phone gets more room, not bigger things */
    float d = pplat_density(); float dp = d > 0 ? dw / d : 411; sb_layout_w = floorf(clampf(dp * 1.75f, 640, 1800)); pxPerUnit = dw / sb_layout_w; sb_layout_h = floorf(dh / pxPerUnit);
    tabRaw = !phPlayerLayout && sb_layout_w >= 1250 && sb_layout_h >= 950;
    if (tabRaw && !tab_off() && sb_layout_w > TABW_H) { sb_layout_w = floorf(TABW_H + (sb_layout_w - TABW_H) * 0.4f); pxPerUnit = dw / sb_layout_w; sb_layout_h = floorf(dh / pxPerUnit); } } /* a tablet upright: things grow as they do sideways (the short side decides both ways), so a turn keeps their size: 11" a fifth bigger, 13" a third; the mini (1302 across) stays a tablet, a 13" Split View half (1204) a phone */
  float t, b; pplat_insets(&t, &b); insT0 = t / pxPerUnit; INS_T = insT0 + top_room(); INS_B = b / pxPerUnit; insAt = app_now();
  video_set_surface(dw, dh); extern void player_layout_changed(void); player_layout_changed(); /* the picture placed for the new shape (the plane reads it in the new pixels) */
  fprintf(stderr, "[phone] layout %.0fx%.0f for %dx%d, bars %.0f / %.0f\n", sb_layout_w, sb_layout_h, dw, dh, INS_T, INS_B);
}

/* ---- the finger ---- */
#define HOLD_AFTER 0.28
typedef struct { float x, y, w, h; Scroll *s; int axis, pull; } DragR; static int dragFloor[2]; /* (the first drag a sheet asked for this frame: with a sheet open, nothing under it moves) */
static DragR drags[2][64]; static int nDrag[2], cur;
extern int phOut;
int phGhostGlass; /* a page drawn under another whose own glass was grabbed for it (Settings' list): real glass */
int phGhost; /* a page drawn as a picture only (under one being swiped away): it moves nothing, takes no finger */
static void scr_rect(float *x, float *y, float *w, float *h) { float x1 = *x + *w, y1 = *y + *h; gfx_to_screen(x, y); gfx_to_screen(&x1, &y1); *w = x1 - *x; *h = y1 - *y; if (colOn && !colPane && *x <= colX + 1 && *x + *w >= colX + SB_W - 1) { *x = 0; *w = FULLW; } } /* (a page's whole width in a column: the whole screen still scrolls it) */ /* (a box where it lands: a sheet in its column, a page moved) */
void ph_drag(float x, float y, float w, float h, Scroll *s, int axis) { if (phGhost) return; scr_rect(&x, &y, &w, &h); if (!phOut && nDrag[cur] < 64) drags[cur][nDrag[cur]++] = (DragR){ x, y, w, h, s, axis, 0 }; }
void ph_drag_pull(float x, float y, float w, float h, Scroll *s) { scr_rect(&x, &y, &w, &h); if (!phOut && nDrag[cur] < 64) drags[cur][nDrag[cur]++] = (DragR){ x, y, w, h, s, 1, 1 }; }
typedef struct { float x, y, w, h; int n; float cx[8], cw[8]; HitFn set; } ScrubR;
static ScrubR scrubs[2][4]; static int nScrub[2];
void ph_scrub(float x, float y, float w, float h, int n, const float *cx, const float *cw, HitFn set) { if (nScrub[cur] >= 4 || n <= 0) return; ScrubR *r = &scrubs[cur][nScrub[cur]++]; r->x = x; r->y = y; r->w = w; r->h = h; r->n = n > 8 ? 8 : n; for (int i = 0; i < r->n; i++) { r->cx[i] = cx[i]; r->cw[i] = cw[i]; } r->set = set; }
static int inside(float px, float py, float x, float y, float w, float h);
static int scrub_cell(const ScrubR *r, float x) { int best = 0; float bd = 1e9f; for (int i = 0; i < r->n; i++) { float m = r->cx[i] + r->cw[i] / 2, d = x > m ? x - m : m - x; if (d < bd) { bd = d; best = i; } } return best; }
static int inside(float px, float py, float x, float y, float w, float h) { return px >= x && py >= y && px < x + w && py < y + h; }
static struct { int edge, tabs; int down, drag, pressed; float x0, y0, x, y, lx, ly; double t0, lt; float vel; Scroll *s; int axis; float hp[8]; double ht[8]; int hn; ScrubR sc; int scOn, scCell; Scroll *caught; float moved; int rc, rcSkip; unsigned rcFrame; } F; /* rc: a right-click's hold (its wait already over) */ /* moved: the farthest the finger went from where it came down */ /* caught: a moving list stopped by this finger (the gesture not decided yet) */
void phone_tap_point(float *x, float *y);
static Timer1 flyT; static char flyPic[512]; static float flyX, flyY; static int flySlot; static double flyPulse = -9;
/* the bubble waits for its round copy of the poster (made from the poster already there: a moment), at most 0.4 s, so
   it never flies empty */
static double flyWaitAt;
void ph_fly(const char *poster, int slot) { snprintf(flyPic, sizeof flyPic, "%s", poster ? poster : ""); phone_tap_point(&flyX, &flyY); flySlot = slot;
  fprintf(stderr, "[fly] poster %s\n", !flyPic[0] ? "none" : img_get_shaped(flyPic, 160, 160, 80, 2) ? "ready" : "waiting");
  if (flyPic[0] && !img_get_shaped(flyPic, 160, 160, 80, 2)) { flyWaitAt = app_now(); flyT.on = 0; } else { flyWaitAt = 0; timer_start(&flyT, 0.7f); } }
/* the round poster the bubble carries, made while the page or sheet that can send it is open: ready before the tap (made at the tap, it often missed the wait) */
void ph_fly_ready(const Item *it) { char pb[600]; const char *u = sb_poster_of(it, pb, sizeof pb); if (u && *u) img_get_shaped(u, 160, 160, 80, 2); }
static void fly_wait(void) { if (!flyWaitAt) return; if (img_get_shaped(flyPic, 160, 160, 80, 2) || img_shaped_failed(flyPic, 160, 160, 80, 2) || app_now() - flyWaitAt > 0.4) { fprintf(stderr, "[fly] waited %.2f s: %s\n", app_now() - flyWaitAt, img_get_shaped(flyPic, 160, 160, 80, 2) ? "in" : "not in"); flyWaitAt = 0; timer_start(&flyT, 0.7f); } }
static float backK; static Tween backT; static int backGoing; static float backVel; static float backFX, backFY, backLx, backLy, backLk = 1; static Tween backGo; /* a swipe back: how far, its settling, going, the finger's speed */
static const PhSheet *sheet; /* the sheet up */
static const Scr STRIP[4] = { SCR_SET, SCR_HOME, SCR_LIB, SCR_DISC };
static float tabDx; static Tween tabT; static int tabGoing, tabTo = -1; static float tabVel;
static int strip_at(Scr s) { for (int i = 0; i < 4; i++) if (STRIP[i] == s) return i; return -1; }
/* the finger's speed from its last 80 ms of movement (each event's own time: several come within one frame) */
static void hist_add(float p, double t) { int i = F.hn % 8; F.hp[i] = p; F.ht[i] = t; F.hn++; }
static float caughtVel; static double caughtAt; /* a list still gliding when the finger caught it: its speed, and when */
static float hist_vel(double now) { int n = F.hn < 8 ? F.hn : 8; if (n < 2) return 0; int last = (F.hn - 1) % 8; double t1 = F.ht[last]; float p1 = F.hp[last]; if (now - t1 > 0.06) return 0;
#ifdef SB_IOS
  const double win = 0.04; /* (iOS: the finger's speed as it leaves the glass, as UIKit's lists take it: a hard flick is still speeding up, and 80 ms of it averaged gave a slower glide than the throw) */
#else
  const double win = 0.08;
#endif
  for (int k = 1; k < n; k++) { int i = (F.hn - 1 - k) % 8; if (t1 - F.ht[i] >= win || k == n - 1) { double dt = t1 - F.ht[i]; return dt > 0.005 ? (float)((p1 - F.hp[i]) / dt) : 0; } } return 0; }
/* a hold's feel: soft ticks growing as it fills (with the swell drawn), nothing once it has fired (its pop is the firer's) */
static double feelAt; static int feelStage;
void ph_hold_feel(float prog) { if (app_now() - feelAt > 0.12) feelStage = 0; feelAt = app_now(); if (prog <= 0.02f) { feelStage = 0; return; }
  static const float at[3] = { 0.12f, 0.45f, 0.78f }, sc[3] = { 0.22f, 0.38f, 0.6f }; while (feelStage < 3 && prog >= at[feelStage]) { pplat_haptic_k(HK_TICK, sc[feelStage]); feelStage++; } }
static Tween holdK; static float holdVel, holdLastX, holdRx = -1, holdRy = -1; static int holdOn;
/* held on a row of choices (still a moment, or sliding): that row's highlight swells, lifts and follows the finger;
   the other rows stay as they are */
static float pillLight(float want) { static float v; float k = clampf(phDt * (want > v ? 14 : 6), 0, 1); v += (want - v) * k; return v; } /* (the pill's light eases in and fades out: never gone at once as the finger starts to slide) */
static int under_bar(float x, float y, float h);
static float held_k(float x, float y, float w, float h) { return inside(holdRx + 1, holdRy + 1, x, y, w, h) && !under_bar(x, y, h) ? holdK.v : 0; } /* (held on the bar: a page's row reaching under it is not held) */
static void hold_tick(void) {
  int was = holdOn; holdOn = F.down && F.scOn && (F.drag == 3 || (!F.drag && app_now() - F.t0 > 0.16));
  if (holdOn && !was) { holdRx = F.sc.x; holdRy = F.sc.y; pplat_haptic_k(HK_TICK, 0.45f); } /* a short tick: the hold has started */
  tween_to(&holdK, holdOn ? 1 : 0, holdOn ? 0.2f : 0.32f, holdOn ? EASE_OUT_BACK : EASE_WEB); tween_tick(&holdK, phDt);
  float v = phDt > 0 ? (F.x - holdLastX) / phDt : 0; holdLastX = F.x; holdVel += ((holdOn ? v : 0) - holdVel) * (phDt * 10 > 1 ? 1 : phDt * 10);
}
static int pressStale; static float barTop = 1e9f, barBot = 1e9f; /* (last frame's; a tablet: its bar at the top, from 0 to barBot) */
static int sideShown, sideDrawing; /* (a tablet's sidebar out: only it reacts to a finger) */
static int in_bar(float y) { return y >= barTop && y <= barBot; }
int ph_over_bar(float y) { return y >= barTop - 110 && y <= barBot + 110; } /* (the bar and its row of choices: a hold there is theirs (the profile's face), never a row's under them) */
/* a press under the bar: only the bar's own things (wholly inside its band) take it */
static int barDrawing, sheetDrawing, sheetShown; /* (a sheet open: only what it draws reacts to a finger) */ /* (the bar, its row of choices and the mini player being drawn: theirs the presses that start on them) */
static int under_bar(float x, float y, float h) { (void)x; (void)y; (void)h; if (sheetShown && !sheetDrawing) return 1; if (sideShown && !sideDrawing) return 1; return in_bar(F.y0) && !barDrawing && !sheet && !app_overlay; } /* (a sheet open: the page and the bar under it never light up under the finger) */ /* (started on the bar: nothing of the page under it is pressed or held, even a card wholly inside its band) */
int ph_pressed(float x, float y, float w, float h) { scr_rect(&x, &y, &w, &h); return F.down && !F.drag && !pressStale && !under_bar(x, y, h) && app_now() - F.t0 > 0.03 && inside(F.x0, F.y0, x, y, w, h); }
int ph_dragging(void) { return F.down && F.drag; }
static float relX = -1, relY = -1; static double relAt;
void phone_tap_point(float *x, float *y) { if (relX >= 0) { *x = relX; *y = relY; } else { *x = SB_W / 2; *y = SB_H / 2; } }
/* a page leaving by Back: drawn once more, shrinking toward where it was opened and fading */
int phOut;
void phone_out(void (*draw)(void), float k) {
  extern void app_nav_origin(float *x, float *y); float ox, oy; app_nav_origin(&ox, &oy); float e = ease_apply(EASE_CSS_EASEOUT, k), sc = 1 - 0.14f * e;
  phOut = 1; gfx_opacity_push(1 - e); gfx_scale_push(sc, sc, ox, oy); draw(); gfx_scale_pop(); gfx_opacity_pop(); phOut = 0;
}
/* the press: only the thing the finger came down on, never what shows up under it afterwards (a menu opened by a
   hold, the next page, a row that moved in): the pressed thing is the smallest box asking while the finger is down,
   and only that same box fades after the lift */
static SbRect pressR, pressNow; static int pressFrame = -1; static double dragFadeAt; static int dragFadeOn; /* (a press that became a drag or a held slide: its light fades as after a lift, never gone at once) */ static int frameNo; unsigned app_frame_no(void) { return (unsigned)frameNo; }
void ph_press_cancel(void) { pressStale = 1; relAt = -10; pressR.w = 0; } /* new things under a finger still down: none of them pressed */
float press_k(float x, float y, float w, float h) { scr_rect(&x, &y, &w, &h);
  if (F.down && !F.drag && !pressStale && !under_bar(x, y, h) && inside(F.x0, F.y0, x, y, w, h)) {
    if (pressFrame != frameNo) { pressFrame = frameNo; pressR = pressNow; pressNow = rect(x, y, w, h); } else if (w * h < pressNow.w * pressNow.h) pressNow = rect(x, y, w, h);
    float t = (float)(app_now() - F.t0) / 0.08f; return t > 1 ? 1 : t; }
  if (F.down && F.drag && !pressStale && pressNow.w > 0 && fabsf(x - pressNow.x) < 2 && fabsf(y - pressNow.y) < 2 && fabsf(w - pressNow.w) < 2 && fabsf(h - pressNow.h) < 2) { if (!dragFadeOn) { dragFadeOn = 1; dragFadeAt = app_now(); } float t = (float)(app_now() - dragFadeAt) / 0.3f; if (t < 1) return (1 - t) * (1 - t); return 0; }
  if (!F.down && pressR.w > 0 && fabsf(x - pressR.x) < 2 && fabsf(y - pressR.y) < 2 && fabsf(w - pressR.w) < 2 && fabsf(h - pressR.h) < 2) { float t = (float)(app_now() - relAt) / 0.3f; if (t < 1) return (1 - t) * (1 - t); }
  return 0;
}
/* where the free room ends at the bottom: above the bar (and its row of choices when it shows), above the player's controls */
float phone_free_bottom(void) { if (player_shown()) return SB_H - 210; if (SCR == SCR_LOGIN || !app_splash_done || ph_tablet()) return SB_H - INS_B - 40; /* (a tablet: its bar is at the top) */ return barTop < SB_H ? barTop : SB_H - INS_B - 130; }
/* the finger now, for a grid that is held and slid across (Appearance's colours): where, where it touched, whether it
   rests long enough to be a hold (then the page no longer scrolls under it) */
int ph_finger(float *x, float *y, float *x0, float *y0, int *held) { *x = F.x; *y = F.y; *x0 = F.x0; *y0 = F.y0; *held = F.pressed && !F.drag; return F.down; }
/* right to left (Arabic): every page is drawn mirrored about the middle, its words and pictures kept their way round; the player keeps its own way */
int ph_rtl_mirror(void) { return i18n_rtl() && !player_shown(); }
int ph_settings_direct(void); /* (Settings opened at a page from elsewhere: the swipe back goes there) */
static Screen sheetHost; /* (below) */
/* the pointer (a mouse or a trackpad, below): on while it is what is used; a finger on the glass puts its light and the
   keyboard's focus ring away */
static struct { int on, btn, rcUp; float x, y, nx, ny; double at; } PT; /* btn: its button holds the page's finger (1 left, 3 right) */
static int kbRing; /* the keyboard's focus ring shows (a key moved it; a touch or the pointer moving puts it away) */
static void finger_in(const SDL_Event *e);
void phone_finger(const SDL_Event *e, int w, int h) { (void)w; (void)h; PT.on = 0; kbRing = 0; finger_in(e); }
static void finger_in(const SDL_Event *e) { { extern void app_touch(void); app_touch(); } /* (a finger is activity: what waits for a still screen waits for it too) */
  float x = e->tfinger.x * SB_W, y = e->tfinger.y * SB_H; double now = e->tfinger.timestamp / 1000.0; /* the event's own time (the frame's clock is the same for every event in it) */
  if (ph_rtl_mirror()) x = SB_W - x; /* (right to left: the pages are drawn mirrored, the finger is read the same way) */
  if (e->type == SDL_FINGERDOWN) { if (F.down) return; pressStale = 0; pressR.w = 0; pressNow.w = 0; pressFrame = -1; dragFadeOn = 0; memset(&F, 0, sizeof F); F.down = 1; F.x0 = F.x = F.lx = x; F.y0 = F.y = F.ly = y; F.t0 = app_now(); F.lt = now;
    if (player_shown() && app_overlay != &sheetHost) { extern int phone_player_finger(const SDL_Event *e); phone_player_finger(e); F.down = 0; return; } /* the player has its own touch (src/phone/player_phone.c) */
    { extern int app_can_back(void);
#ifdef SB_MACOS
      F.edge = 0; F.tabs = 0; (void)ph_settings_direct; (void)app_can_back;
#else
      F.edge = !sheet && !app_overlay && !sideShown && !backGoing && app_can_back() && SCR != SCR_HOME && SCR != SCR_DISC && SCR != SCR_LIB && SCR != SCR_LOGIN && SCR != SCR_SET; (void)ph_settings_direct; F.tabs = !sheet && !app_overlay && !sideShown && !tabGoing && strip_at(SCR) >= 0 && (ph_tablet() ? y > barBot : y < SB_H - INS_B - BAR_H - 100); /* (not on the bar or its choices) */
#endif
    } /* from the left edge of an inner page: maybe a swipe back */
    { int p = cur ^ 1; for (int i = nScrub[p] - 1; i >= 0; i--) if (inside(x, y, scrubs[p][i].x, scrubs[p][i].y, scrubs[p][i].w, scrubs[p][i].h)) { F.sc = scrubs[p][i]; F.scOn = 1; F.scCell = -1; break; } } /* held on a row of choices: sliding picks */
    /* a moving list stops under the finger */
    int p = cur ^ 1; for (int i = nDrag[p] - 1; i >= (sheet ? dragFloor[p] : 0); i--) if (inside(x, y, drags[p][i].x, drags[p][i].y, drags[p][i].w, drags[p][i].h) && fabsf(drags[p][i].s->vel) > 30) { caughtVel = drags[p][i].s->vel; caughtAt = now; drags[p][i].s->vel = 0; drags[p][i].s->drag = 1; F.caught = drags[p][i].s; break; } /* (held still; which way the finger goes decides: a scroll, a page swipe, a swipe back) */
    return; }
  if (player_shown() && app_overlay != &sheetHost) { extern int phone_player_finger(const SDL_Event *e); phone_player_finger(e); return; }
  if (!F.down) return;
  if (e->type == SDL_FINGERMOTION) { F.x = x; F.y = y; { float dm = hypotf(x - F.x0, y - F.y0); if (dm > F.moved) F.moved = dm; }
    if (F.tabs && !F.drag && hypotf(x - F.x0, y - F.y0) > 12) { int side = 0, p = cur ^ 1; for (int i = 0; i < nDrag[p]; i++) if (drags[p][i].axis == 0 && inside(F.x0, F.y0, drags[p][i].x, drags[p][i].y, drags[p][i].w, drags[p][i].h)) side = 1;
      int i = strip_at(SCR), j = x < F.x0 ? i + 1 : i - 1; if (!side && fabsf(x - F.x0) > fabsf(y - F.y0) * 1.3f && j >= 0 && j < 4) { F.drag = 8; tabVel = 0; if (F.caught) { F.caught->drag = 0; F.caught = NULL; } } else F.tabs = 0; } /* sideways where no row scrolls sideways: the next page */
    if (F.drag == 8) { int i = strip_at(SCR); float dx = x - F.x0; if ((dx < 0 && i == 3) || (dx > 0 && i == 0)) dx *= 0.25f; tabDx = dx; double dt = now - F.lt; if (dt > 0.001) tabVel = tabVel * 0.4f + (float)((x - F.lx) / dt) * 0.6f; F.lx = x; F.ly = y; F.lt = now; return; }
    if (F.edge && !F.drag && hypotf(x - F.x0, y - F.y0) > 9) { int side = 0, p = cur ^ 1; for (int i = 0; i < nDrag[p]; i++) if (drags[p][i].axis == 0 && inside(F.x0, F.y0, drags[p][i].x, drags[p][i].y, drags[p][i].w, drags[p][i].h)) side = 1;
      if (x - F.x0 > 0 && fabsf(x - F.x0) > fabsf(y - F.y0) * 1.2f && (!side || F.x0 < SB_W * 0.12f)) { F.drag = 7; backVel = 0; if (F.caught) { F.caught->drag = 0; F.caught = NULL; } } else F.edge = 0; } /* sideways to the right, where no row scrolls sideways (or from the edge): the page goes */ /* the page goes with the finger */
    if (F.drag == 7) { backFX = x; backFY = y; backK = clampf(hypotf(x - F.x0, y - F.y0) / SB_W, 0, 1); double dt = now - F.lt; if (dt > 0.001) backVel = backVel * 0.4f + (float)((x - F.lx) / SB_W / dt) * 0.6f; F.lx = x; F.ly = y; F.lt = now; return; }
    if (F.scOn && (F.drag == 3 || (!F.drag && fabsf(x - F.x0) > 10))) { F.drag = 3; int c = scrub_cell(&F.sc, x); if (c != F.scCell) { if (F.scCell >= 0 || c != scrub_cell(&F.sc, F.x0)) F.sc.set(c, 0); F.scCell = c; } F.lx = x; F.ly = y; F.lt = now; return; }
    if (!F.drag && !F.pressed && hypotf(x - F.x0, y - F.y0) > 12) { int axis = fabsf(x - F.x0) > fabsf(y - F.y0) ? 0 : 1; int p = cur ^ 1; F.drag = 1;
      for (int pass = 0; pass < 2 && !F.s; pass++) for (int i = nDrag[p] - 1; i >= (sheet ? dragFloor[p] : 0); i--) { DragR *d = &drags[p][i]; if ((pass == 0 ? d->axis == axis : 1) && inside(F.x0, F.y0, d->x, d->y, d->w, d->h)) { F.s = d->s; F.axis = d->axis; break; } }
      if (F.s && F.axis == 1 && y > F.y0 && F.s->pos <= 0.5f) for (int i = 0; i < nDrag[p]; i++) { DragR *d = &drags[p][i]; if (d->pull && d->s != F.s && inside(F.x0, F.y0, d->x, d->y, d->w, d->h)) { F.s = d->s; break; } } /* a list at its top pulled down: the sheet goes with the finger */
      if (F.caught && F.caught != F.s) F.caught->drag = 0; F.caught = NULL; /* (another list, or none: the stopped one is free again) */
      if (F.s) { F.s->drag = 1; F.s->vel = 0; F.lx = F.x0; F.ly = F.y0; hist_add(F.axis ? F.y0 : F.x0, F.lt); } } /* from where the finger went down: the content keeps up with it */
    if (F.s) { float d = F.axis ? F.ly - y : F.lx - x; Scroll *s = F.s; if (!s->free && (s->pos < 0 || s->pos > s->max)) d *= 0.4f; s->pos += d; if (s->stopTop && s->pos < 0) s->pos = 0; hist_add(F.axis ? y : x, now); }
    else if (F.pressed) app_pointer_move(x, y);
    F.lx = x; F.ly = y; F.lt = now; return; }
  if (e->type == SDL_FINGERUP) { F.down = 0;
    if (F.drag == 8) { int i = strip_at(SCR), j = tabDx < 0 ? i + 1 : i - 1; tween_set(&tabT, tabDx);
      if (j >= 0 && j < 4 && (fabsf(tabDx) > SB_W * 0.3f || (fabsf(tabVel) > 900 && (tabVel < 0) == (tabDx < 0)))) { tabTo = STRIP[j]; tabGoing = 1; tween_to(&tabT, tabDx < 0 ? -SB_W : SB_W, 0.24f, EASE_OUT); }
      else { tabTo = -1; tabGoing = 1; tween_to(&tabT, 0, 0.28f, EASE_WEB); } return; } /* far enough or flung: the next page; else back in place */
    if (F.drag == 7) { tween_set(&backT, backK); if (backK > 0.28f || (backVel > 1.1f && backK > 0.05f)) { backGoing = 1; accent_scope(NULL, NULL, NULL); /* the page it goes back to has its own colour: it starts fading in now, not after */ tween_set(&backGo, 0); tween_to(&backGo, 1, 0.26f, EASE_WEB); } else tween_to(&backT, 0, 0.3f, EASE_WEB); return; } /* far enough or flung: into where it came from; else it settles back */ /* far enough or flung: gone; else back in place */
    if (F.caught) { F.caught->drag = 0; F.caught = NULL; if (!F.drag) { F.pressed = 0; return; } } /* a touch that only stopped a moving list: nothing under it is pressed */
    if (F.s) { hist_add(F.axis ? y : x, now); F.s->drag = 0; F.s->vel = -hist_vel(now);
#ifdef SB_IOS
      if (caughtVel != 0 && now - caughtAt < 0.6 && (caughtVel > 0) == (F.s->vel > 0) && fabsf(F.s->vel) > 600) { F.s->vel += caughtVel; if (fabsf(F.s->vel) > 30000) F.s->vel = F.s->vel > 0 ? 30000 : -30000; } /* (iOS: flicked again the way it was gliding: faster, as UIKit's lists) */
#endif
      caughtVel = 0; F.s = NULL; return; } /* a fling: the content carries on at the finger's speed */
    if (F.pressed) { app_pointer_button(0, x, y); F.pressed = 0; return; }
    if (F.drag) return;
    if (F.moved > 28) return; /* a swipe that nothing took (a back swipe slightly off, a page that does not scroll): never a tap on what it started over */
    relX = F.x0; relY = F.y0; relAt = app_now(); if (pressFrame >= 0) pressR = pressNow; /* the box it pressed: only it fades */
    app_pointer_move(x, y); app_pointer_button(1, x, y); app_pointer_button(0, x, y); }
}
void scroll_to(Scroll *s, float to) { s->vel = 0; if (fabsf(s->pos - to) <= 0.5f) { s->pos = to; s->toTop = 0; return; } s->toTop = 1; s->from = s->pos; s->to = to; s->at = app_now(); }
void scroll_top(Scroll *s) { scroll_to(s, 0); }
void scroll_tick(Scroll *s) { if (phGhost) return; float dt = phDt;
  if (s->max < 0) s->max = 0; if (s->drag) { s->toTop = 0; return; } /* (a finger takes it from there) */
#ifdef SB_MACOS
  if (s->wq != 0) { float st = fabsf(s->wq) < 0.5f ? s->wq : s->wq * (1 - expf(-dt * 28)); s->pos += st; s->wq -= st; s->toTop = 0; s->vel = 0; if (s->pos < 0) { s->pos = 0; s->wq = 0; } if (s->pos > s->max) { s->pos = s->max; s->wq = 0; } return; }
  if (s->wAt > 0 && app_now() - s->wAt > 0.07) { s->wAt = 0; s->wn = 0; s->wv = 0; } /* (macOS sends native momentum phases: no delayed fake fling) */
#else
  if (s->wq != 0) { float st = fabsf(s->wq) < 0.5f ? s->wq : s->wq * (1 - expf(-dt * 20)); s->pos += st; s->wq -= st; s->toTop = 0; s->vel = 0; if (s->pos < 0) { s->pos = 0; s->wq = 0; } if (s->pos > s->max) { s->pos = s->max; s->wq = 0; } return; } /* a wheel or two fingers on a trackpad: eased in (a mouse's notch glides, never jumps) */
  if (s->wAt > 0 && app_now() - s->wAt > 0.07) { if (s->wn >= 4 && fabsf(s->wv) > 900) s->vel = s->wv * 0.8f; s->wAt = 0; s->wn = 0; s->wv = 0; } /* fingers lifted off a trackpad still moving (a system with no glide of its own): the phone's glide carries on */
#endif
  if (s->toTop) { float k = (float)((app_now() - s->at) / 0.5); float to = s->to > s->max ? s->max : s->to < 0 ? 0 : s->to; if (k >= 1) { s->toTop = 0; s->pos = to; } else { float e = k < 0.5f ? 4 * k * k * k : 1 - powf(-2 * k + 2, 3) / 2; s->pos = s->from + (to - s->from) * e; } s->vel = 0; return; } /* a smooth glide to a place (the top, a category), 0.5 s */
  if (fabsf(s->vel) > 8) { s->pos += s->vel * dt; s->vel *= expf(-dt * 2.1f); } else s->vel = 0; /* a long, soft glide (iOS-like) */
  if (s->stopTop && s->pos < 0) { s->pos = 0; if (s->vel < 0) s->vel = 0; } /* (a fling up to the top stops there) */
  float t = s->pos < 0 ? 0 : s->pos > s->max ? s->max : s->pos;
  if (t != s->pos) { s->vel *= expf(-dt * 22); float k = dt * 12 > 1 ? 1 : dt * 12; s->pos += (t - s->pos) * k; if (fabsf(t - s->pos) < 0.5f) s->pos = t; } /* past an end: it stretches, then springs back */
}
/* the keyboard: asked for again on every tap of a field (it may have been put away by the phone's own Back, which the
   app never hears); its height read while it moves, so the field rides on top of it; put away by the phone, the
   field lets go of it too */
static int kbOn; static double kbAt; static int kbSeen;
__attribute__((weak)) int pplat_hw_keyboard(void) { return 0; } /* a hardware keyboard is there (iOS answers): its keys type, no keyboard on the screen (a field put away only by the app) */
int ph_editing(void) { return kbOn; }
void (*phKeyboardGone)(void);
__attribute__((weak)) int pplat_field_native(void) { return 0; }
__attribute__((weak)) void pplat_field_show(const void *o, float x, float y, float w, float h, float f, int b, uint32_t c, const char *t, int k, int m) { (void)o; (void)x; (void)y; (void)w; (void)h; (void)f; (void)b; (void)c; (void)t; (void)k; (void)m; }
__attribute__((weak)) int pplat_field_take(char *out, int cap) { (void)out; (void)cap; return 0; }
__attribute__((weak)) void pplat_field_hide(void) {}
float ph_px_per_unit(void) { return pxPerUnit; }
int phone_keyboard_on(void) { return kbOn; } /* (asked for: SDL's text input, or the system's own field) */
void phone_keyboard(int on) { int nat = pplat_field_native(); if (!on) pplat_field_hide(); if (on && kbOn && KB_H > 0 && (nat || SDL_IsTextInputActive())) return; /* already up: not again */ if (on) { if (!nat) { if (SDL_IsTextInputActive()) SDL_StopTextInput(); SDL_StartTextInput(); } kbAt = app_now(); kbSeen = 0; } else if (kbOn && SDL_IsTextInputActive()) SDL_StopTextInput(); kbOn = on; } /* (nat: the system's own field brings its keyboard when it is drawn; SDL's hidden one never also comes up) */
static void keyboard_tick(void) {
  static int n; if (!kbOn && KB_H <= 0.5f && (n++ % 30)) return; /* still: now and then only */
  float px = pplat_keyboard(), u = px / pxPerUnit; KB_H += (u - KB_H) * (phDt * 22 > 1 ? 1 : phDt * 22); if (fabsf(u - KB_H) < 0.5f) KB_H = u;
  if (kbOn && px > 0) kbSeen = 1;
  if (kbOn && kbSeen && px <= 0 && app_now() - kbAt > 0.5 && !pplat_hw_keyboard()) { kbOn = 0; if (SDL_IsTextInputActive()) SDL_StopTextInput(); pplat_field_hide(); if (phKeyboardGone) phKeyboardGone(); }
}

/* ---- sheets ---- */
static const PhSheet *closing, *queued; static Screen *sheetUnder; static Tween sheetA; /* queued: the next sheet, opened once the one going has gone */ static Scroll pull;
void ph_sheet_clear_under(void) { sheetUnder = NULL; }
int ph_sheet_under_search(void) { extern Screen searchLayer; return sheetUnder == &searchLayer; }
static int host_key(int k) { if (sheet && sheet->key && sheet->key(k)) return 1; if (k == K_BACK) { ph_sheet_close(); return 1; } return 1; }
static void host_tick(float dt) { tween_tick(&sheetA, dt);
  if (sheet && !pull.drag && (pull.pos < -170 || (pull.pos < -30 && pull.vel < -900))) ph_sheet_close(); /* let go far enough down, or flicked down: it goes */
  if (sheet) scroll_tick(&pull);
  if (!sheet && sheetA.v <= 0.001f) { sheetShown = 0; if (closing && closing->gone) closing->gone(); closing = NULL;
    if (queued) { Screen *keepUnder = sheetUnder; const PhSheet *q = queued; queued = NULL; if (app_overlay && app_overlay->key == host_key) app_overlay = NULL; sheetUnder = keepUnder; ph_sheet_open(q); }
    else { extern Screen searchLayer; extern int ph_search_on(void); extern int player_shown(void); if (app_overlay && app_overlay->key == host_key) app_overlay = (!player_shown() && sheetUnder == &searchLayer && ph_search_on()) ? &searchLayer : NULL; sheetUnder = NULL; } } }
/* sideways or on a tablet: a sheet keeps a phone's width, in the middle (its dim, its touch shield and the glass it reads
   still the whole screen) */
static int colLift; /* the column lifted for a moment (a dim, a grab of the whole screen): nests inside whatever was pushed since */
static void col_begin(void) { if (!colOn && (colX > 0 || colR > 0)) { colOn = 1; colLift = 0; sb_layout_w -= colX + colR; gfx_offset_push(colX, 0); } else if (!colOn) colPane = 0; }
static void col_end(void) { if (colOn) { colOn = 0; gfx_offset_pop(); sb_layout_w += colX + colR; } colX = colR = 0; colPane = 0; }
static void col_off(void) { if (colOn) { colOn = 0; colLift = 1; gfx_offset_push(-colX, 0); sb_layout_w += colX + colR; } }
static void col_on(void) { if (colLift) { colLift = 0; colOn = 1; gfx_offset_pop(); sb_layout_w -= colX + colR; } }
void phone_col_push(float maxW) { if (colOn || SB_W <= maxW + 40) return; colX = colR = (SB_W - maxW) / 2; col_begin(); } /* a page kept to a readable width in the middle (sideways, a tablet) */
void phone_col_pop(void) { if (!colPane) col_end(); } /* (inside a pane: the pane stays) */
void phone_pane_push(float x, float w) { if (colOn) return; colX = x; colR = SB_W - x - w; colPane = 1; col_begin(); } /* a pane of a split page (Settings on a tablet): drawn as a page of that width there, its drags its own */
void phone_pane_pop(void) { if (colPane) col_end(); }
int phone_in_pane(void) { return colOn && colPane; }
static struct { float r[4], lw, lh; int on, below; unsigned at; } ancNext, anc; /* (lw, lh: the layout it was taken in: turned or resized, a popover becomes a card in the middle) */ /* a tablet: the next sheet as a popover by what opened it (screen units), and the one up */
static void host_draw(void) { const PhSheet *s = sheet ? sheet : closing; sheetShown = s && sheetA.v > 0.001f; if (!sheetShown) return; float cw = SB_W > 900 ? 760 : SB_W; if (s->wide > 0 && SB_W > SB_H && SB_W > 900) cw = fminf(SB_W - 40, s->wide); if (s->wide < 0 && SB_W > 900) cw = fminf(SB_W - 40, -s->wide); /* (wide < 0: a small sheet, no wider than that on a wide screen) */ if (anc.on && (anc.lw != SB_W || anc.lh != SB_H)) anc.on = 0; int pop = anc.on && ph_tablet(); float px = (SB_W - cw) / 2, e = 1 - powf(1 - sheetA.v, 3);
  if (pop) { const float *r = anc.r; cw = fminf(cw, 640); anc.below = r[1] + r[3] < SB_H * 0.25f; /* (a top button: under it, in line with it) */
    if (anc.below) px = r[0] + r[2] / 2 - cw / 2; else if (r[0] + r[2] + 8 + cw <= SB_W - 8) px = r[0] + r[2] + 8; else if (r[0] - 8 - cw >= 8) px = r[0] - 8 - cw; else px = (SB_W - cw) / 2; px = clampf(px, 8, SB_W - cw - 8);
    (void)e; gfx_opacity_push(clampf(sheetA.v * 1.6f, 0, 1)); } /* (it fades in where it is, settling a little) */
  colX = px; colR = SB_W - px - cw; colPane = 0; col_begin(); sheetDrawing = 1; s->draw(sheetA.v); sheetDrawing = 0; col_end(); if (pop) gfx_opacity_pop(); }
static int host_origin(float *x, float *y) { *x = SB_W / 2; *y = SB_H; return 1; }
static Screen sheetHost = { NULL, NULL, host_key, host_tick, host_draw, NULL, NULL, NULL, host_origin, NULL };
void ph_sheet_open(const PhSheet *s) { extern Screen searchLayer; if (F.down) ph_press_cancel(); if (app_overlay && app_overlay != &sheetHost && app_overlay != &searchLayer) return;
  if (!sheet && closing && closing != s && sheetA.v > 0.001f) { queued = s; return; } /* another sheet still going: this one rises after it */
  if (app_overlay == &searchLayer) { extern void ph_search_stop_edit(void); sheetUnder = &searchLayer; ph_search_stop_edit(); }
  queued = NULL; closing = NULL; sheet = s; app_overlay = &sheetHost; anc = ancNext; if (frameNo - ancNext.at > 1) anc.on = 0; ancNext.on = 0; memset(&pull, 0, sizeof pull); pull.free = 1; tween_to(&sheetA, 1, 0.34f, EASE_WEB); phone_keyboard(0); }
void ph_sheet_close(void) { if (!sheet) { queued = NULL; return; } closing = sheet; sheet = NULL; pull.drag = 0; pull.vel = 0; tween_to(&sheetA, 0, 0.24f, EASE_CSS_EASE); }
int ph_sheet_on(void) { return sheet != NULL || queued != NULL; }
static void dim_act(int a, int b) { (void)a; (void)b; ph_sheet_close(); }
static void glass_grab(float top); static void lglass(float x, float y, float w, float h, float r, uint32_t tint); static void lglass_old(float x, float y, float w, float h, float r, uint32_t tint); static void glass_uv(float x, float y, float w, float h, float *u0, float *v0, float *u1, float *v1);
/* swiping back: from the left edge of an inner page, the page follows the finger off to the right; let go past a third
   (or flung) and it goes, else it settles back */
/* the pages side by side: Settings, Home, Library, Downloads; a sideways swipe where nothing scrolls sideways moves
   between them, the page following the finger, its neighbour coming in beside it */
float phone_tab_dx(int *nb) { int i = strip_at(SCR); float dx = F.down && F.drag == 8 ? tabDx : tabT.v; *nb = -1; if (i < 0 || fabsf(dx) < 0.5f) return 0;
  int j = dx < 0 ? i + 1 : i - 1; if (j >= 0 && j < 4) *nb = STRIP[j]; return dx; }
static void tab_tick(void) { { int i = strip_at(SCR); if (i >= 0 && SCR != SCR_HOME && ((i > 0 && STRIP[i - 1] == SCR_HOME) || (i < 3 && STRIP[i + 1] == SCR_HOME))) { void ph_home_keep(void); ph_home_keep(); } } /* (Home beside: its spotlight's picture kept ready) */ tween_tick(&tabT, phDt); if (tabGoing && fabsf(tabT.v - tabT.to) < 0.5f) { extern int phoneSwipeBack; tabGoing = 0; tween_set(&tabT, 0); if (tabTo >= 0) { phoneSwipeBack = 1; app_go((Scr)tabTo, NULL, 1); } tabTo = -1; } }
float phone_back_k(void) { return F.down && F.drag == 7 ? backK : backT.v; }
static float bar_back_k(void) { float b = phone_back_k(); return backGoing ? b + (1 - b) * backGo.v : b; } /* the bar's buttons: let go, they carry on with the page going out (they held still at the finger's last point, then jumped to the end: 2026-11-20) */
/* the page as a card under the finger: how big (k) and moved by (tx, ty), the spot first touched staying under it;
   gone > 0: let go far enough, shrinking toward where the page was opened from (ox, oy) */
void phone_back_card(float *k, float *tx, float *ty, float *alpha, float ox, float oy) {
  float b = phone_back_k(); float e = 1 - (1 - b) * (1 - b); float kk = 1 - 0.32f * e, cx = SB_W / 2, cy = SB_H / 2;
  if (F.down && F.drag == 7) { backLx = (backFX - cx) - kk * (F.x0 - cx); backLy = (backFY - cy) - kk * (F.y0 - cy); backLk = kk; *k = kk; *tx = backLx; *ty = backLy; *alpha = 1; return; }
  if (backGoing) { float g = backGo.v, k1 = 0.18f; *k = backLk + (k1 - backLk) * g; *tx = backLx + ((ox - cx) - backLx) * g; *ty = backLy + ((oy - cy) - backLy) * g; *alpha = 1 - g * g; return; } /* into where it came from */
  float q = backLk < 1 ? b / (1 - backLk + 0.0001f) * 0.32f : 0; q = b > 0 ? clampf(b / clampf(backK, 0.001f, 1), 0, 1) : 0; *k = 1 - (1 - backLk) * q; *tx = backLx * q; *ty = backLy * q; *alpha = 1; /* settling back */
}
static void back_tick(void) { tween_tick(&backT, phDt); tween_tick(&backGo, phDt); if (backGoing && backGo.v > 0.995f) { extern int phoneSwipeBack; backGoing = 0; phoneSwipeBack = 1; tween_set(&backT, 0); app_back(); } }
/* the panel: a card of glass floating over the page, its handle at the top; it rises in, follows the finger down */
double ph_last_press(void) { return F.t0; } /* when the last (or current) finger touched */
int ph_right_click(void) { return F.down && F.rc; }
/* a sheet that draws its own card (one shape, its own ground): the dim, the pull, the touch shield; no glass of ours
   under it (whose rim would show round its card). Gives its top; its card is the same place (12 in, h - INS_B + 10 tall) */
int ph_sheet_shown(void) { return sheet || (closing && sheetA.v > 0.001f); } /* (a sheet drawn this frame: open, or still going) */
float ph_sheet_pulled(void) { return (sheet || sheetA.v > 0.001f) && pull.pos < 0 ? -pull.pos : 0; } /* (also while it goes: the frame it is let go) */ /* (how far the open sheet is pulled down by the finger) */
/* where a sheet's card is: a phone's rises from the bottom; a tablet's is a card in the middle (rising into it from the
   bottom, as iPadOS's form sheets), rounded all round, the page dimmed behind it, a tap beside it closes it */
void ph_sheet_anchor(float x, float y, float w, float h) { gfx_to_screen(&x, &y); ancNext.r[0] = x; ancNext.r[1] = y; ancNext.r[2] = w; ancNext.r[3] = h; ancNext.on = 1; ancNext.at = frameNo; ancNext.lw = SB_W; ancNext.lh = SB_H; } /* (taken by a sheet opened in this frame or the next only) */
int ph_sheet_anchored(float r[4]) { if (!anc.on || !ph_tablet()) return 0; r[0] = anc.r[0] - (colOn ? colX : 0); r[1] = anc.r[1]; r[2] = anc.r[2]; r[3] = anc.r[3]; return 1; } /* (in the sheet's own units: its column) */
static float sheet_top(float ch, float e, float pulled) { float m = 12; if (!ph_tablet()) return SB_H - INS_B - m - ch * e + pulled + (1 - e) * (INS_B + m);
  if (anc.on) { float y = anc.below ? anc.r[1] + anc.r[3] + 14 - m : anc.r[1] - m; y = clampf(y, insT0 + 16, fmaxf(insT0 + 16, SB_H - ch - 16)); return y + (1 - e) * 16 + pulled; } /* a popover: under its button (a top one), else beside it, its top level with it */
  float yc = fmaxf(insT0 + 16, fminf(fmaxf((SB_H - ch) / 2, INS_T + 16), SB_H - INS_B - 16 - ch)); return yc + (1 - e) * (SB_H - yc) + pulled; } /* (clear of the top bar when it fits under it: a tall card cut through the tab bar) */
float sheet_panel_bare(float h, float a) {
  float m = 12, e = 1 - powf(1 - a, 3), pulled = pull.pos < 0 ? -pull.pos : 0, ch = h - INS_B + 10, y = sheet_top(ch, e, pulled);
  float dimK = a * (1 - (pulled / (ch + 1)) * 0.8f); { int c = colOn; col_off(); gfx_rect(0, 0, SB_W, SB_H, BLACK_A((int)(130 * dimK))); hit_act(0, 0, SB_W, SB_H, dim_act, 0, 0); if (c) col_on(); }
  hit_shield(m, y, SB_W - 2 * m, ch); dragFloor[cur] = nDrag[cur];
#ifndef SB_MACOS
  ph_drag_pull(0, 0, SB_W, SB_H, &pull); ph_drag_pull(m, y, SB_W - 2 * m, ch, &pull);
#endif
  return y; } /* (a finger anywhere while it is open moves the sheet, never the page under it) */
/* a sheet with no card at all (Rate a few): the page dimmed and shut off under it, nothing pulled */
void sheet_cover(float a) { int c = colOn; col_off(); gfx_rect(0, 0, SB_W, SB_H, BLACK_A((int)(236 * a))); hit_shield(0, 0, SB_W, SB_H); /* (deep: the page's own bars never show through) */ if (c) col_on(); dragFloor[cur] = nDrag[cur]; }
static void sheet_glass(float top, int moving);
float sheet_panel(float h, float a) {
  float m = 12, e = 1 - powf(1 - a, 3), pulled = pull.pos < 0 ? -pull.pos : 0, ch = h - INS_B + 10, y = sheet_top(ch, e, pulled);
  float dimK = a * (1 - (pulled / (ch + 1)) * 0.8f); { int c = colOn; col_off(); gfx_rect(0, 0, SB_W, SB_H, BLACK_A((int)(130 * dimK))); hit_act(0, 0, SB_W, SB_H, dim_act, 0, 0); sheet_glass(y > 0 ? y : 0, a < 0.999f || pulled > 0.5f); if (c) col_on(); } lglass_old(m, y, SB_W - 2 * m, ch, 44, RGBA(20, 18, 28, 196)); hit_shield(m, y, SB_W - 2 * m, ch);
  dragFloor[cur] = nDrag[cur];
#ifndef SB_MACOS
  ph_drag_pull(0, 0, SB_W, SB_H, &pull); ph_drag_pull(m, y, SB_W - 2 * m, ch, &pull);
  if (!ph_tablet()) gfx_rrect(SB_W / 2 - 30, y + 14, 60, 6, 3, WHITE_A(70)); /* (its handle: a phone's; a tablet's card has none) */
#endif
  return y;
}
/* a list of choices */
static struct { char title[128]; char l[14][128]; int n, cur, wt[14]; void (*pick)(int); Scroll v; } CH; /* wt: a row's own weight (a font's name in that font), 0 the list's */
static void ch_act(int i, int b) { (void)b; ph_sheet_close(); if (CH.pick) CH.pick(i); }
static void ch_draw(float a) {
  float rowH = 92, listH = CH.n * rowH, maxList = SB_H * 0.6f; if (listH > maxList) listH = maxList; float h = 116 + listH + INS_B + 24, y = sheet_panel(h, a), x0 = 12 + 20, xw = SB_W - 2 * x0;
#ifdef SB_MACOS
  text_draw(CH.title, SB_W / 2, y + 40, F_BODY + 2, 800, TXT, -0.2f, SB_W - 2 * PAD - 120, ALIGN_CENTER);
  { float cr = 26, ccx = SB_W - PAD - cr, ccy = y + 54; float cpk = press_hv(ccx - cr, ccy - cr, 2 * cr, 2 * cr);
    gfx_circle(ccx, ccy, cr, WHITE_A(16 + (int)(24 * cpk + 12 * phHv))); gfx_ring(ccx - cr, ccy - cr, 2 * cr, 2 * cr, cr, 1, WHITE_A(30));
    icon_draw("ph_x", ccx - 13, ccy - 13, 26, WHITE_A(225));
    hit_act(ccx - cr - 8, ccy - cr - 8, 2 * cr + 16, 2 * cr + 16, dim_act, 0, 0); }
#else
  text_draw(CH.title, SB_W / 2, y + 40, F_BODY + 2, 800, TXT, -0.2f, SB_W - 2 * PAD, ALIGN_CENTER);
#endif
  float top = y + 100; gfx_clip_push(0, top, SB_W, listH); CH.v.max = CH.n * rowH - listH; scroll_tick(&CH.v); ph_drag(0, top, SB_W, listH, &CH.v, 1);
  gfx_rrect(x0, top - CH.v.pos, xw, CH.n * rowH, 26, WHITE_A(10)); /* the list's own group, as on a phone's settings */
  for (int i = 0; i < CH.n; i++) { float ry = top + i * rowH - CH.v.pos; if (ry + rowH < top || ry > top + listH) continue; int on = i == CH.cur;
    { float pk = press_hv(x0, ry, xw, rowH); if (pk > 0) gfx_rrect(x0, ry, xw, rowH, i == 0 || i == CH.n - 1 ? 26 : 0, WHITE_A((int)(22 * pk))); }
    if (i) gfx_rect(x0 + 28, ry, xw - 28, 1, WHITE_A(16));
    text_draw(CH.l[i], x0 + 28, ry + rowH / 2 - text_line_height(F_BODY) / 2.0f, F_BODY, CH.wt[i] ? CH.wt[i] : on ? 700 : 500, on ? TXT : WHITE_A(215), 0, xw - 110, ALIGN_START);
    if (on) icon_draw("ph_check", x0 + xw - 64, ry + rowH / 2 - 20, 40, ACC2);
    hit_act(x0, ry, xw, rowH, ch_act, i, 0); }
  gfx_clip_pop();
}
static const PhSheet chSheet = { ch_draw, NULL, NULL };
void choices_open(const char *title, const char **lines, int n, int cur, void (*pick)(int i)) {
  snprintf(CH.title, sizeof CH.title, "%s", title); CH.n = n > 14 ? 14 : n; for (int i = 0; i < CH.n; i++) snprintf(CH.l[i], sizeof CH.l[i], "%s", lines[i]); CH.cur = cur; CH.pick = pick; memset(&CH.v, 0, sizeof CH.v); memset(CH.wt, 0, sizeof CH.wt); ph_sheet_open(&chSheet); }
void choices_weights(const int *wt, int n) { for (int i = 0; i < n && i < 14; i++) CH.wt[i] = wt[i]; } /* (after choices_open: each row in its own font) */
int choices_up(void) { return sheet == &chSheet; }

/* ---- the bar at the bottom: the profile (or Back) on the left, the three places in a glass pill, Search and
   the TV on the right; a row of the page's own choices floats just above it and slides away while the page
   scrolls down. Everything a thumb needs is down here. ---- */
static const Scr TABS[3] = { SCR_HOME, SCR_LIB, SCR_DISC }; /* Home, Library, Downloads (Downloads lives in the screen slot Discover had) */
/* the pill's four places: Home, Library, Downloads, and Search (a layer over the page it is opened on) */
extern int ph_search_on(void); extern void ph_search_open(void), ph_search_close(void);
static int pill_at(void) { if (ph_search_on()) return 3; for (int i = 0; i < 3; i++) if (SCR == TABS[i]) return i; return -1; }
static void tab_act(int i, int b) { (void)b; extern void app_back_clear(void);
  if (i == 3) { ph_sheet_close(); ph_search_open(); return; } /* (again: its field and keyboard, as before) */
  sheetUnder = NULL;
  if (ph_search_on()) { ph_search_close(); if (SCR != TABS[i]) { ph_sheet_close(); app_back_clear(); app_go(TABS[i], NULL, 1); } return; } /* (from search: the place, as it was) */
  if (SCR == TABS[i]) { if (screens[SCR]->key) screens[SCR]->key(K_CH_UP); return; } /* the tab again: back to its top */
  ph_sheet_close(); app_back_clear(); app_go(TABS[i], NULL, 1); }
static void tab_set(int i, int b) { (void)b; if (i == pill_at()) return; tab_act(i, 0); }
static int is_root(void) { return SCR == SCR_HOME || SCR == SCR_DISC || SCR == SCR_LIB; }
static void lglass_p(float x, float y, float w, float h, float r, uint32_t tint, float press);
static float qpDrawAt[2]; static int gmLight; /* the next grab's sharp backdrop made light (the top's strip) */
static int qpOpen, qpUsed, lastOver = -1; static double qpAt; static Tween qpA; /* the profiles on the fly: held on the profile button, they rise over it */
static void left_act(int a, int b) { (void)a; (void)b; if (qpUsed) { qpUsed = 0; return; } /* (the hold opened the faces: the lift is not a tap) */ if (is_root()) app_go(SCR_SET, NULL, 0); else app_back(); }
static void qp_close(int a, int b) { (void)a; (void)b; qpOpen = 0; tween_to(&qpA, 0, 0.28f, EASE_CSS_EASE); }
static void qp_pick(int i, int b) { (void)b; const Profile *p = profiles_at(i); qp_close(0, 0); if (!p) return; extern void whos_quick(const char *id); whos_quick(p->id); }
/* the faces over the profile button: who is watching first, a tap switches (a locked one asks its code on the page).
   They grow out of the button and go back into it; the light under the finger glides from face to face with it; held
   and slid, letting go on a face picks it; pulled down, the card follows the finger and goes; nothing under it moves */
static void lglass_old(float x, float y, float w, float h, float r, uint32_t tint);
static Scroll qpBlock[2]; static float qpHl = -1, qpHlV, qpPull;
static void qp_draw(float cx, float cy) { tween_tick(&qpA, phDt); float k = qpA.v; if (k <= 0.005f) { qpHl = -1; qpPull = 0; return; } int n = profiles_count(); if (n < 1) return;
  int up = ph_tablet(); float rowH = 92, pw = 330, ph = n * rowH + 24, px = fmaxf(12, cx - 46), py = up ? cy + 60 : cy - 60 - ph, e = 1 - powf(1 - k, 3); /* (a tablet: under its button at the top) */
  hit_shield(0, 0, SB_W, SB_H); hit_act(0, 0, SB_W, SB_H, qp_close, 0, 0); for (int a = 0; a < 2; a++) { qpBlock[a].max = 0; qpBlock[a].pos = 0; ph_drag(0, 0, SB_W, SB_H, &qpBlock[a], a); } /* (the page under it: not scrolled, not swiped) */
  static int slideOn, wasDown; int over = -1; float fy = 0; { float fx, x0, y0; int held, down = ph_finger(&fx, &fy, &x0, &y0, &held); int inCard = x0 >= px && x0 <= px + pw && (up ? y0 >= py - 80 && y0 <= py + ph : y0 >= py && y0 <= py + ph + 80);
    { static double outFor; if (down && qpOpen && !qpUsed && !slideOn && !inCard && outFor != ph_last_press()) { outFor = ph_last_press(); qp_close(0, 0); ph_press_cancel(); } } /* (a finger down anywhere outside it: it goes at once, as iOS's own menus) */
    if (down && qpOpen && (qpUsed || slideOn)) { slideOn = 1; if (fx >= px - 20 && fx <= px + pw + 20 && fy >= py + 12 && fy < py + 12 + n * rowH) over = (int)((fy - py - 12) / rowH); }
    else if (down && qpOpen && inCard && (up ? y0 - fy : fy - y0) > 6) { qpPull = up ? y0 - fy : fy - y0; } /* (pulled down: the card goes with the finger; a tablet: pushed up, into its button) */
    if (!down && wasDown) { if (slideOn) { slideOn = 0; qpUsed = 0; if (lastOver >= 0 && lastOver < n) { pplat_haptic_k(HK_TICK, 0.6f); qp_pick(lastOver, 0); } } else if (qpPull > 90) qp_close(0, 0); }
    if (!down && !(qpPull > 90)) qpPull *= 1 - clampf(phDt * 14, 0, 1); /* (not far enough: back up softly) */
    static int ov = -1; if (over != ov && over >= 0) pplat_haptic_k(HK_TICK, 0.35f); ov = over; lastOver = over; wasDown = down; }
  float dy = qpPull * 0.85f; py += up ? -dy : dy; float sc = 0.35f + 0.65f * e; /* (from the button and back into it) */
  gfx_opacity_push(k * (1 - clampf(qpPull / 260, 0, 0.6f))); gfx_scale_push(sc, sc, cx, cy);
  gfx_shadow(px, py + 10, pw, ph, 34, 40, BLACK_A(120)); lglass_old(px, py, pw, ph, 34, RGBA(16, 14, 22, 120));
  /* the light: on the face under the finger, gliding there on a spring (the one watching when no finger) */
  { int act = 0; for (int i = 0; i < n; i++) if (!strcmp(profiles_at(i)->id, profiles_active())) act = i; float want = over >= 0 ? over : act;
    if (qpHl < 0) { qpHl = want; qpHlV = 0; } float dt = phDt > 0.05f ? 0.05f : phDt; for (int q = 0; q < 4; q++) { float h2 = dt / 4, acc = -420 * (qpHl - want) - 2 * sqrtf(420) * 0.85f * qpHlV; qpHlV += acc * h2; qpHl += qpHlV * h2; }
    float hy = py + 12 + qpHl * rowH; gfx_rrect(px + 8, hy + 4, pw - 16, rowH - 8, 30, WHITE_A(over >= 0 ? 34 : 18)); }
  for (int i = 0; i < n; i++) { const Profile *p = profiles_at(i); float ry = py + 12 + i * rowH;
    int act = !strcmp(p->id, profiles_active()); if (act) gfx_ring_out(px + 22, ry + 12, 68, 68, 34, 3, col_alpha(ACC, 0.9f)); face_draw(p->seed, p->pal, px + 56, ry + rowH / 2, 68 * (i == over ? 1.08f : 1), NULL, 1);
    char nm[64]; profiles_short(p->name, nm, sizeof nm); text_draw(nm, px + 108, ry + rowH / 2 - text_line_height(F_BODY) / 2.0f, F_BODY, act ? 800 : 600, TXT, 0, pw - 160, ALIGN_START);
    if (profiles_locked(p->id)) icon_draw("pf_lock", px + pw - 50, ry + rowH / 2 - 13, 26, WHITE_A(150)); hit_act(px, ry, pw, rowH, qp_pick, i, 0); }
  gfx_scale_pop(); gfx_opacity_pop(); }
static float tvBtn[3]; /* the TV button where it was drawn (x, y, r): a tablet's cast sheet a popover under it */
static void tv_act(int a, int b) { (void)a; (void)b; if (ph_tablet() && tvBtn[2] > 0) ph_sheet_anchor(tvBtn[0] - tvBtn[2], tvBtn[1] - tvBtn[2], 2 * tvBtn[2], 2 * tvBtn[2]); cast_open(); }
/* the row of choices above the bar: a page fills it while it draws (ctx_row_*), the bar shows it */
typedef struct { char l[8][64]; int on[8], n; float ap[8]; /* ap: how far each chip is in (0..1: coming or going, it grows or shrinks in its place) */ HitFn act, set; int nset; Tween show; float lastPos; int seen; } CxRow;
static CxRow CX, CXN; /* CXN: the page next to it, drawn while it is swiped across (its own row: never mixed into this one) */
#define CXW (phGhost ? &CXN : &CX)
void ctx_row(HitFn act) { CxRow *c = CXW; c->n = 0; c->act = act; c->set = NULL; c->nset = 0; c->seen = 1; }
void ctx_slide(HitFn set, int n) { CxRow *c = CXW; c->set = set; c->nset = n; } /* the first n chips: a held finger sliding across picks them (set(i)) */
void ctx_add_k(const char *label, int on, float k) { CxRow *c = CXW; if (c->n < 8) { snprintf(c->l[c->n], 64, "%s", label); c->on[c->n] = on; c->ap[c->n] = clampf(k, 0, 1); c->n++; } }
void ctx_add(const char *label, int on) { ctx_add_k(label, on, 1); }
void ctx_scrolled(float pos) { if (phGhost) return; float d = pos - CX.lastPos; CX.lastPos = pos; if (pos < 40 || d < -4) tween_to(&CX.show, 1, 0.22f, EASE_WEB); else if (d > 4) tween_to(&CX.show, 0, 0.22f, EASE_WEB); }
void ctx_pinned(void) { if (phGhost) return; tween_to(&CX.show, 1, 0.22f, EASE_WEB); } /* a page whose choices always stay (the Library's) */
static float bar_w(void) { float m = ph_tabw() ? 640 : 760; return SB_W - 36 < m ? SB_W - 36 : m; } /* (a tablet sideways: a phone's own bar width, so the page's choices fit beside it) */
static float cx_tot(const CxRow *C) { float tot = 0; for (int i = 0; i < C->n; i++) tot += (text_width(C->l[i], F_BODY, 700, 0) + 56 + 10) * C->ap[i]; return tot; }
static float cx_avail(void) { return SB_W / 2 - bar_w() / 2 - PAD - 24; }
static int cx_beside(const CxRow *C) { return ph_tabw() && !ph_tablet() && C->n && cx_avail() >= 320; } /* a tablet sideways: the choices on the bar's own line, left of it, never over the page (more than fit: they scroll there) */
float ctx_room(void) { return CX.n && !cx_beside(&CX) && !ph_tablet() ? 92 : 0; } /* (a tablet: the row is under its top bar, its room in INS_T) */
/* the bar's middle line: at the bottom, 18 above the gesture bar; a tablet: at the top, 16 under the status bar */
static float bar_cy(void) { return ph_tablet() ? insT0 + 16 + 44 : SB_H - INS_B - 18 - 44; }
#define TB_ROOM (16 + 88 + 14.0f) /* a tablet: the top bar's room under the status bar */
static float top_room(void) { if (!ph_tablet() || SCR == SCR_LOGIN || !app_splash_done || player_shown()) return 0; return TB_ROOM + phMiniH + (SCR == SCR_LIB ? 72 + 14 : 0); } /* (and the mini player under it; the Library: its choices, always there, under them) */
/* Liquid glass: the strip of the page under the bar is copied each frame, taken down to an eighth and blurred
   (two small targets, six passes: well under a millisecond), then shown inside each control's shape with a light
   tint, a bright rim, light from the top and a soft shadow, so what scrolls under the bar shows through it. */
static int needGm; /* the next grab is for liquid glass (the bar, a bubble): its sharp backdrop too (full size, heavy: only then) */
static GLuint grabTex, picTex; static int grabW, grabH; static GfxTarget gmA[2], gmS[2], *gm = gmA; static int gmOk; /* gm: the page under the bar lightly blurred (the liquid glass's backdrop, 6 px) */ /* picTex: the player's glass (glassOk 2) */ static GfxTarget gbA[2], gbP[2], gbS[2], *gb = gbA; static float sgTop, sgH, sgY = -1; static double sgAt = -9; static int sgOk; /* gbS: the page under a sheet at rest, blurred and kept (as Settings' gbP) */ static float pgTop, pgH; static double pgAt = -9; static int pgOk; /* gbP: the page under Settings' cards, blurred and kept (gb points at it while it is made) */ static float glassTop, glassH; static int glassOk;
static void glass_band(float top, float bottom);
static void glass_grab(float top) { int c = colOn; col_off(); glass_band(top, SB_H); if (c) col_on(); } /* (the whole screen, a column on or not) */
/* the page under a sheet, blurred for its card: fresh while the sheet moves (rising, pulled, going); at rest kept and
   blurred again a few times a second (a copy of the screen and six blur passes every frame, ~6 ms: the sheets ran
   under the screen's rate). Its own buffers: a sheet over Settings keeps Settings' copy as it is */
static void sheet_glass(float top, int moving) { extern int gfx_in_target(void); if (phGhost || gfx_in_target()) return; double now = app_now(); extern int player_shown(void);
  if (moving || !sgOk || fabsf(top - sgY) > 0.5f || now - sgAt > 0.12 || player_shown()) { gb = gbS; glass_grab(top); gb = gbA; sgOk = glassOk == 1; sgAt = now; sgTop = glassTop; sgH = glassH; sgY = top; } /* (over a film: the picture moves under it, fresh each frame) */
  if (sgOk) { glassTop = sgTop; glassH = sgH; glassOk = 4; } }
double ph_grab_ms; /* (development: the glass's copy and blurs, read by the slow-frame log) */
static void glass_band_(float top, float bottom);
static void glass_band(float top, float bottom) { Uint64 tq = SDL_GetPerformanceCounter(); glass_band_(top, bottom); ph_grab_ms += (double)(SDL_GetPerformanceCounter() - tq) * 1000.0 / (double)SDL_GetPerformanceFrequency(); }
static int lvl_fit(GfxTarget *t, int w, int h) { if (t->fbo && (t->w != w || t->h != h)) gfx_target_free(t); return t->fbo || gfx_target_create(t, w, h); }
static void lvl_blit(GfxTarget *d, GLuint tex, float u0, float v0, float u1, float v1) { gfx_target_begin(d, 0xff000000u); gfx_image(tex, 0, 0, SB_W, d->h * SB_W / (float)d->w, 0, WHITE_A(255), u0, v0, u1, v1); gfx_target_end(); }
static void glass_band_(float top, float bottom) {
  extern int gfx_in_target(void); if (phGhost || gfx_in_target()) return; glassOk = 0; /* (a page drawn under a swipe, or into a picture: no grab in the middle of it; what was grabbed for it stays) */ /* (a page drawn under a swipe, or into a picture: no grab in the middle of it, its glass plain) */ float sc = gfx_scale(); int W = (int)(SB_W * sc + 0.5f), H = (int)((bottom - top) * sc + 0.5f), Y = (int)((SB_H - bottom) * sc + 0.5f); if (W < 8 || H < 8) return;
  gfx_flush();
#ifdef SB_IOS
  Uint64 tqA = SDL_GetPerformanceCounter();
#endif
  GLuint srcTex = 0; float su0 = 0, sv0 = 1, su1 = 1, sv1 = 0; /* (what the blurs read: the copy below, or on iOS the frame itself) */
#ifdef SB_IOS
  { extern unsigned ios_scene_tex(int *w, int *h); int SW = 0, SH = 0; GLuint st = ios_scene_tex(&SW, &SH); /* the frame is drawn offscreen there: its band read directly, no copy (src/phone/ios/scene_ios.c) */
    if (st && SW > 0 && SH > 0) { srcTex = st; su1 = (float)W / SW; sv0 = (float)(Y + H) / SH; sv1 = (float)Y / SH; } }
  if (!srcTex) {
#endif
  if (!grabTex || grabW != W || grabH != H) { if (grabTex) gfx_tex_free(grabTex); unsigned char *z = calloc((size_t)W * H, 4); grabTex = gfx_tex_create(z, W, H, 4, 1); free(z); grabW = W; grabH = H; }
  glBindTexture(GL_TEXTURE_2D, grabTex); glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, Y, W, H); gfx_invalidate_state(); srcTex = grabTex;
#ifdef SB_IOS
  }
#endif
  int bw = W / 4 > 4 ? W / 4 : 4, bh = H / 4 > 4 ? H / 4 : 4; /* (a quarter of the screen's pixels: smooth under the glass, no blocks) */
  for (int i = 0; i < 2; i++) { if (gb[i].fbo && (gb[i].w != bw || gb[i].h != bh)) gfx_target_free(&gb[i]); if (!gb[i].fbo && !gfx_target_create(&gb[i], bw, bh)) return; }
  gfx_target_begin(&gb[0], 0xff000000u); gfx_image(srcTex, 0, 0, SB_W, bh * SB_W / bw, 0, WHITE_A(255), su0, sv0, su1, sv1); gfx_target_end();
#ifdef SB_MACOS
  static const float spread[4] = { 1.2f, 2.0f, 2.8f, 3.0f };
  for (int i = 0; i < 4; i++) { gfx_blur_pass(&gb[1], gb[0].tex, bw, bh, 0, spread[i]); gfx_blur_pass(&gb[0], gb[1].tex, bw, bh, 1, spread[i]); }
#else
  static const float spread[8] = { 1.0f, 1.4f, 1.8f, 2.2f, 2.6f, 3.0f, 3.0f, 3.0f }; /* (the same softness as three wide steps (2, 3.6, 5.2), made of small ones: a 9-tap pass with taps more than ~3 texels apart leaves lines and steps in the glass) */
  for (int i = 0; i < 8; i++) { gfx_blur_pass(&gb[1], gb[0].tex, bw, bh, 0, spread[i]); gfx_blur_pass(&gb[0], gb[1].tex, bw, bh, 1, spread[i]); }
#endif
  Uint64 tqB = SDL_GetPerformanceCounter(); /* (iOS: the glass's parts timed, see below) */
#ifdef SB_IOS
  { extern double ph_glass_a; ph_glass_a += (double)(tqB - tqA) * 1000.0 / (double)SDL_GetPerformanceFrequency(); }
#endif
  gmOk = 0; if (needGm && gmLight) { needGm = 0; gmLight = 0; int mw = W / 2 > 4 ? W / 2 : 4, mh = H / 2 > 4 ? H / 2 : 4; gmOk = 1; /* (the top's strip: the bar's own pixels, two pass pairs at the bar's step (its backdrop a touch crisper, never softer), the strip as short as its pills) */ /* (the top's strip, under its pills: half the pixels, two passes; a full copy of its own every frame cost the scroll its top rate) */
    for (int i = 0; i < 2; i++) { if (gm[i].fbo && (gm[i].w != mw || gm[i].h != mh)) gfx_target_free(&gm[i]); if (!gm[i].fbo && !gfx_target_create(&gm[i], mw, mh)) gmOk = 0; }
    if (gmOk) { gfx_target_begin(&gm[0], 0xff000000u); gfx_image(srcTex, 0, 0, SB_W, mh * SB_W / mw, 0, WHITE_A(255), su0, sv0, su1, sv1); gfx_target_end(); float sp0 = 6.0f * 1.75f * sc / 1.7f / 2.0f / 2.0f; int np = (int)ceilf(2 * sp0 * sp0 / 6.25f); if (np < 2) np = 2;
#ifdef SB_MACOS
      if (np > 3) np = 3;
#else
      if (np > 9) np = 9;
#endif
      float sp = sqrtf(2 * sp0 * sp0 / np); /* (half the pixels: the same blur as two wide passes, as np passes of at most ~2.5 texels: no lines) */
      for (int k = 0; k < np; k++) { gfx_blur_pass(&gm[1], gm[0].tex, mw, mh, 0, sp); gfx_blur_pass(&gm[0], gm[1].tex, mw, mh, 1, sp); } } }
  else if (needGm) { needGm = 0; int mw = W / 2 > 4 ? W / 2 : 4, mh = H / 2 > 4 ? H / 2 : 4; gmOk = 1; /* (two pass pairs, as the top's strip: every pill's glass the same) */ /* at the screen's own resolution: no texel ever shows through the glass */ for (int i = 0; i < 2; i++) { if (gm[i].fbo && (gm[i].w != mw || gm[i].h != mh)) gfx_target_free(&gm[i]); if (!gm[i].fbo && !gfx_target_create(&gm[i], mw, mh)) gmOk = 0; }
    if (gmOk) { gfx_target_begin(&gm[0], 0xff000000u); gfx_image(srcTex, 0, 0, SB_W, mh * SB_W / mw, 0, WHITE_A(255), su0, sv0, su1, sv1); gfx_target_end(); float sp0 = 6.0f * 1.75f * sc / 1.7f / 2.0f / 2.0f; int np = (int)ceilf(2 * sp0 * sp0 / 6.25f); if (np < 2) np = 2;
#ifdef SB_MACOS
      if (np > 3) np = 3;
#else
      if (np > 9) np = 9;
#endif
      float sp = sqrtf(2 * sp0 * sp0 / np); /* (half the pixels: the same blur as two wide passes, as np passes of at most ~2.5 texels: no lines) */ /* (the library's 6 px in screen pixels, over four passes: a 9-tap pass is about 1.7 of its steps wide; four of them smooth out its taps) */
      for (int k = 0; k < np; k++) { gfx_blur_pass(&gm[1], gm[0].tex, mw, mh, 0, sp); gfx_blur_pass(&gm[0], gm[1].tex, mw, mh, 1, sp); } } }
  glassTop = top; glassH = bottom - top; glassOk = 1;
#ifdef SB_IOS
  { static double cA, cB, cN; static Uint64 tqA0; (void)tqA0; double hz = (double)SDL_GetPerformanceFrequency(); cB += (double)(SDL_GetPerformanceCounter() - tqB) * 1000.0 / hz; cN++;
    if (cN >= 120) { fprintf(stderr, "[glass] %.0f grabs: copy and small blur %.2f ms, sharp backdrop %.2f ms each\n", cN, cA / cN, cB / cN); cA = cB = cN = 0; } extern double ph_glass_a; cA += ph_glass_a; ph_glass_a = 0; }
#endif
}
#ifdef SB_IOS
double ph_glass_a;
#endif
static void lglass_old(float x, float y, float w, float h, float r, uint32_t tint);
/* the bar's pills alone: liquid-glass-react's glass (its shadow 0 12 40 at 25 %, then the glass); everything else keeps
   the plain glass below. press: 0..1 (its highlights) */
static void lglass_p(float x, float y, float w, float h, float r, uint32_t tint, float press) {
  { float hv = ph_hover(x, y, w, h); if (hv > 0) press = fmaxf(press, 0.3f * hv); } /* (the pointer over a pill or a round button: its light, a little) */
  if (glassOk == 1 && gmOk && !getenv("SB_OLDGLASS")) { float u0, v0, u1, v1; glass_uv(x, y, w, h, &u0, &v0, &u1, &v1); (void)tint;
    { float n = w * 0.013f + h * 0.007f, tm = (float)app_now() * (1 + 0.13f * n) + 17.0f * n, ph = 2.39f * n; /* (each pill's own pace, from its size: from its place on screen, a row scrolled made its light jump) */ /* a lens drifting along it on its own pace, as the main build's bar */
      float su = 0.5f + 0.42f * (0.55f * sinf(tm * 0.27f + ph) + 0.3f * sinf(tm * 0.43f + 2.0f + 1.7f * ph) + 0.15f * sinf(tm * 0.71f + 4.4f + 2.3f * ph)); gfx_lens_spot(su, 0.9f); }
    gfx_shadow(x, y + 21, w, h, r, 70, BLACK_A(64)); gfx_liquid_lens(gm[0].tex, gb[0].tex, x, y, w, h, r, fminf(95 * 1.75f, fminf(w, h) * 1.45f), press, /* (bent in measure with its size: a small pill bent as hard as the bar showed the blur's grain) */ u0, v0, u1, v1); return; } /* (bent a little harder than liquid-glass-react's 70) */
  lglass_old(x, y, w, h, r, tint); }
__attribute__((unused)) static void lglass(float x, float y, float w, float h, float r, uint32_t tint) { lglass_p(x, y, w, h, r, tint, 0); }
/* its "elasticity" (0.15): near the finger (within 200 of its edges) it leans towards it and stretches along that way;
   pressed, 0.96; each eased over 0.2 s */
typedef struct { float tx, ty, sx, sy; } Elx;
static void elastic(Elx *e, float x, float y, float w, float h, int pressed) { float tx = 0, ty = 0, sx = 1, sy = 1, cx = x + w / 2, cy = y + h / 2;
  if (F.down) { float dx = F.x - cx, dy = F.y - cy, ex = fmaxf(0, fabsf(dx) - w / 2), ey = fmaxf(0, fabsf(dy) - h / 2), ed = sqrtf(ex * ex + ey * ey), zone = 200 * 1.75f;
    if (ed < zone) { float fade = 1 - ed / zone, cd = sqrtf(dx * dx + dy * dy); tx = dx * 0.15f * 0.1f * fade; ty = dy * 0.15f * 0.1f * fade;
      if (cd > 0) { float nx = dx / cd, ny = dy / cd, si = fminf(cd / (300 * 1.75f), 1) * 0.15f * fade; sx = fmaxf(0.8f, 1 + fabsf(nx) * si * 0.3f - fabsf(ny) * si * 0.15f); sy = fmaxf(0.8f, 1 + fabsf(ny) * si * 0.3f - fabsf(nx) * si * 0.15f); } } }
  if (pressed) { sx = sy = 0.96f; }
  float k = clampf(phDt / 0.2f * 2.2f, 0, 1); e->tx += (tx - e->tx) * k; e->ty += (ty - e->ty) * k; e->sx += (sx - e->sx) * k; e->sy += (sy - e->sy) * k; if (e->sx == 0) { e->sx = e->sy = 1; } }
static void el_push(const Elx *e, float cx, float cy) { gfx_offset_push(e->tx, e->ty); gfx_scale_push(e->sx ? e->sx : 1, e->sy ? e->sy : 1, cx, cy); }
static void el_pop(void) { gfx_scale_pop(); gfx_offset_pop(); }
/* the words and signs on it: the library's text shadow (0 2 12, 40 % black) */
static void soft_shadow(float x, float y, float w, float h) { gfx_shadow(x, y + 3.5f, w, h, h / 2, 21, BLACK_A(102)); }
static void glass_uv(float x, float y, float w, float h, float *u0, float *v0, float *u1, float *v1) { float ax = x, ay = y, bx = x + w, by = y + h; gfx_to_screen(&ax, &ay); gfx_to_screen(&bx, &by); gfx_mirror_span(&ax, &bx); /* where it really is (a page sliding, a pill leaning): the page under it there */
  *u0 = ax / FULLW; *u1 = bx / FULLW; *v0 = 1 - (ay - glassTop) / glassH; *v1 = 1 - (by - glassTop) / glassH; }
static void lglass_old(float x, float y, float w, float h, float r, uint32_t tint) {
  if (phGhost && !phGhostGlass) { gfx_rrect(x, y, w, h, r, WHITE_A(10)); gfx_rrect(x, y, w, h, r, tint); gfx_rrect_v(x, y, w, h, r, WHITE_A(28), WHITE_A(4)); gfx_ring(x, y, w, h, r, 1.5f, WHITE_A(46)); return; } /* a page drawn under one being swiped: its glass would read a copy of another page (light blocks); plain, the same look */
  if (glassOk) { float u0, v0, u1, v1; glass_uv(x, y, w, h, &u0, &v0, &u1, &v1);
    gfx_image(glassOk == 2 ? picTex : glassOk == 3 ? gbP[0].tex : glassOk == 4 ? gbS[0].tex : gb[0].tex, x, y, w, h, r, WHITE_A(255), u0, v0, u1, v1); gfx_rrect(x, y, w, h, r, tint); }
  else gfx_rrect(x, y, w, h, r, RGBA(30, 28, 40, 235));
  gfx_rrect_v(x, y, w, h, r, WHITE_A(28), WHITE_A(4));                /* light from the top, over the whole shape (a part of it with this corner breaks the curve) */
  gfx_ring(x, y, w, h, r, 1.5f, WHITE_A(46));                          /* the rim (one line: no second outline) */
}
/* a pill of the main bar's liquid glass at the top (a title's name, the Library's order button), its ring too */
void ph_top_pill(float x, float y, float w, float h, float k, float press) {
  if (k <= 0.01f || w <= 0) return; gfx_opacity_push(k); lglass_p(x, y, w, h, h / 2, RGBA(16, 14, 22, 92), press); gfx_ring(x, y, w, h, h / 2, 1, WHITE_A(44)); gfx_opacity_pop(); }
static char islName[160]; static const char *islIcon; static int islWantNow; /* the next title pill's words and sign when the Dynamic Island holds them; islWantNow: the island is wide this frame (the status bar gives way) */
void ph_island_name(const char *name, const char *icon) { snprintf(islName, sizeof islName, "%s", name ? name : ""); islIcon = icon; }
__attribute__((weak)) void pplat_status_hidden(int on) { (void)on; } /* (iOS: the clock and battery hidden while the island is wide) */
__attribute__((weak)) int pplat_island_pt(float *top, float *w, float *h) { (void)top; (void)w; (void)h; return 0; } /* (iOS: the model's own island, in the app's points) */
void ph_island_geom(float *cx, float *it, float *iw, float *ih, float *u) { float uu = pplat_density() / pxPerUnit, t = 11.33f, w = 126, h = 37.33f; pplat_island_pt(&t, &w, &h); *u = uu; *cx = SB_W / 2.0f; *iw = w * uu; *ih = h * uu; *it = t * uu; } /* the Dynamic Island in layout units (Apple's size: 126 x 37.33 points, 11.33 from the top) */
float ph_island_side(void) { float cx, it, iw, ih, u; ph_island_geom(&cx, &it, &iw, &ih, &u); return 52 * u; } /* the island open: always this much each side of the camera (52 points: wide enough for a name or a logo, never wider), on every page */
float ph_island_room(void) { float cx, it, iw, ih, u; ph_island_geom(&cx, &it, &iw, &ih, &u); return SB_W / 2.0f - iw / 2 - 30 * u; } /* room on each side of the camera, in the island's line */
static Tween islT; static int islWant; /* the island open (1) or as iOS has it (0): it pops open and closes on its own clock, with a little spring, as the system's does, never dragged by the scroll */
float ph_island_open(int want) { if (want) islWant = 1; return islT.v; } /* a page asks for the island to hold its name this frame; how open it is now (may pass 1 a little: the spring) */
void ph_island_rect(float side, float v, float *x, float *y, float *w, float *h) { float cx, it, iw, ih, u; ph_island_geom(&cx, &it, &iw, &ih, &u); /* the island's outline as drawn: the same on both sides of the camera; it starts inside the real island (never a sliver below or beside it while it opens or closes, whatever the model) and, open, covers it with 2 points to spare all round */
  float e = clampf(v, 0, 1.2f), m = (-3 + 5 * fminf(e, 1)) * u, S = side * v; *x = cx - iw / 2 - S - m; *w = iw + 2 * S + 2 * m; *y = it - m; *h = ih + 2 * m; }
void ph_island_draw(float side, float v) { float x, y, w, h; ph_island_rect(side, v, &x, &y, &w, &h); if (w < 0 || h < 0) return; gfx_rrect(x, y, w, h, h / 2, 0xff000000u); }
void ph_island_frame(void) { int w = islWant && ph_island_title(); islWant = 0; if (w != (islT.to > 0.5f)) tween_to(&islT, w, w ? 0.5f : 0.32f, w ? EASE_OUT_BACK : EASE_OUT); tween_tick(&islT, phDt); pplat_status_hidden(islT.v > 0.15f); (void)islWantNow; }
static uint32_t titleTint, titleTint2; /* the next title pill's colours (a title page: its poster's, its logo's), 0 the bar's own */
void ph_title_tint(uint32_t c) { titleTint = c; titleTint2 = 0; }
void ph_title_tint2(uint32_t a, uint32_t b) { titleTint = a; titleTint2 = b; }
static float titleRmax; /* the next title pill's corners at most this round (a name on two lines keeps a one-line pill's ends) */
void ph_title_rmax(float r) { titleRmax = r; }
void ph_title_pill(float x, float y, float w, float h, float k) { uint32_t t = titleTint; titleTint = 0; float rm = titleRmax; titleRmax = 0; if (w <= 0) return;
  if (ph_island_pages()) { /* an iPhone with a Dynamic Island, upright: the page's name goes inside the island, which pops open on its own (as the system's does for a call or a timer), always to the same size: the page's sign left of the camera, its name right; the clock and battery give way while it is open */
    float cx, it, iw, ih, u; ph_island_geom(&cx, &it, &iw, &ih, &u); float v = ph_island_open(k > 0.5f); if (v <= 0.01f) return;
    float side = ph_island_side(), pad = 10 * u, slot = side - 2 * pad, isz = 17 * u; int fs = (int)(14 * u); float tw = islName[0] ? text_width(islName, fs, 700, 0) : 0;
    while (tw > slot && fs > (int)(10 * u)) { fs--; tw = text_width(islName, fs, 700, 0); } if (tw > slot) tw = slot; /* (a long name: smaller, then cut) */
    float a = clampf((v - 0.6f) / 0.4f, 0, 1); ph_island_draw(side, v);
    if (a > 0.01f) { gfx_opacity_push(a); float S = side * fminf(v, 1); if (islIcon) icon_draw(islIcon, cx - iw / 2 - S / 2 - isz / 2, it + ih / 2 - isz / 2, isz, WHITE_A(255));
      if (tw > 0) text_draw(islName, cx + iw / 2 + S / 2, it + ih / 2 - text_line_height(fs) / 2.0f, fs, 700, WHITE_A(255), 0, slot, ALIGN_CENTER); gfx_opacity_pop(); }
    return; }
  if (!t) { float X = x - TITLE_PX, Y = y - TITLE_PY, W2 = w + 2 * TITLE_PX, H2 = h + 2 * TITLE_PY, R = rm > 0 ? fminf(H2 / 2, rm) : H2 / 2; if (k <= 0.01f) return;
    gfx_opacity_push(k); lglass_p(X, Y, W2, H2, R, RGBA(16, 14, 22, 92), 0); gfx_ring(X, Y, W2, H2, R, 1, WHITE_A(44)); gfx_opacity_pop(); return; }
  float X = x - TITLE_PX, Y = y - TITLE_PY, W2 = w + 2 * TITLE_PX, H2 = h + 2 * TITLE_PY; if (k <= 0.01f) return; /* (the title's own colour in the bar's glass: the pill carries its poster) */
  titleTint2 = 0; gfx_opacity_push(k); lglass_p(X, Y, W2, H2, H2 / 2, RGBA(16, 14, 22, 92), 0); /* (the bar's liquid glass, bending what is under it; its colour laid in it, deeper at the foot) */
  gfx_rrect_v(X, Y, W2, H2, H2 / 2, col_alpha(t | 0xff000000u, 0.30f), col_alpha(t | 0xff000000u, 0.50f)); gfx_rrect_v(X, Y, W2, H2 * 0.55f, H2 / 2, WHITE_A(30), WHITE_A(0)); gfx_ring(X, Y, W2, H2, H2 / 2, 1, col_alpha(col_mix(t | 0xff000000u, WHITE_A(255), 0.55f), 0.55f)); gfx_opacity_pop(); } /* (the bar's liquid glass, a single tint of the title's colour in it) */
/* the glass from a picture of the whole screen (the player's film, copied small): blurred once, then each panel shows
   its part (ph_glass) until the next one */
void ph_glass_picture(const unsigned char *rgba, int w, int h) {
  static GLuint t; static int tw, th; if (!t || tw != w || th != h) { if (t) gfx_tex_free(t); t = gfx_tex_create(rgba, w, h, 4, 1); tw = w; th = h; } else gfx_tex_update(t, rgba, 0, 0, w, h, 4);
  for (int i = 0; i < 2; i++) { if (gb[i].fbo && (gb[i].w != w || gb[i].h != h)) gfx_target_free(&gb[i]); if (!gb[i].fbo && !gfx_target_create(&gb[i], w, h)) { glassOk = 0; return; } }
  gfx_flush(); gfx_target_begin(&gb[0], 0xff000000u); gfx_image(t, 0, 0, SB_W, h * SB_W / w, 0, WHITE_A(255), 0, 0, 1, 1); gfx_target_end();
  static const float spread[3] = { 1.2f, 2.0f, 2.8f };
  for (int i = 0; i < 3; i++) { gfx_blur_pass(&gb[1], gb[0].tex, w, h, 0, spread[i]); gfx_blur_pass(&gb[0], gb[1].tex, w, h, 1, spread[i]); }
  /* each new copy blends over the ones before (a frame or two behind the film, but smooth, not stepping) */
  static GfxTarget acc[2]; static int cur, have; for (int i = 0; i < 2; i++) { if (acc[i].fbo && (acc[i].w != w || acc[i].h != h)) { gfx_target_free(&acc[i]); have = 0; } if (!acc[i].fbo && !gfx_target_create(&acc[i], w, h)) { glassOk = 0; return; } }
  int nx = cur ^ 1; float bh = h * SB_W / w; gfx_target_begin(&acc[nx], 0xff000000u);
#ifdef SB_IOS
  if (0) {} /* (iOS: a copy for every frame of the film: each one taken whole, the panels' frost no longer a frame or two behind) */
#else
  if (have) { gfx_image(acc[cur].tex, 0, 0, SB_W, bh, 0, WHITE_A(255), 0, 1, 1, 0); gfx_image(gb[0].tex, 0, 0, SB_W, bh, 0, WHITE_A(110), 0, 1, 1, 0); }
#endif
  else gfx_image(gb[0].tex, 0, 0, SB_W, bh, 0, WHITE_A(255), 0, 1, 1, 0);
  gfx_target_end(); cur = nx; have = 1; picTex = acc[cur].tex;
  glassTop = 0; glassH = SB_H; glassOk = 2;
}
void ph_glass_off(void) { glassOk = 0; }
/* the player's glass: the film itself, copied as often as the copies come back, made smaller in halves (each step
   averages 2x2 pixels), blurred where it is small and brought back up with a smoothing pass: a deep, even frost with no
   bending (2026-11-19: the lens "refracted too much and distorted"). The last copy stays until the next: a late copy no
   longer flicked the controls to the plain glass and back */
static GfxTarget pm[2], pmQ, pmE, pmS, pmS2, pmE2, pf[2]; static GLuint pmSrc; static int pmW, pmH, pmOk; static double pmAt;
void ph_glass_picture_live(const unsigned char *rgba, int w, int h) {
  extern float ph_vid_rect[4]; float vx = ph_vid_rect[0], vy = ph_vid_rect[1], vw = ph_vid_rect[2] > 1 ? ph_vid_rect[2] : SB_W, vh = ph_vid_rect[3] > 1 ? ph_vid_rect[3] : SB_H;
  if (!pmSrc || pmW != w || pmH != h) { if (pmSrc) gfx_tex_free(pmSrc); pmSrc = gfx_tex_create(rgba, w, h, 4, 1); pmW = w; pmH = h; } else gfx_tex_update(pmSrc, rgba, 0, 0, w, h, 4);
  int tw = (int)(SB_W / 2), th = (int)(SB_H / 2); /* the whole screen half size, the film where it is on it (black around it, as the bars are) */
  int qw = tw / 2 > 4 ? tw / 2 : 4, qh = th / 2 > 4 ? th / 2 : 4, ew = tw / 4 > 4 ? tw / 4 : 4, eh = th / 4 > 4 ? th / 4 : 4, sw = tw / 8 > 4 ? tw / 8 : 4, sh = th / 8 > 4 ? th / 8 : 4;
  if (!lvl_fit(&pm[0], tw, th) || !lvl_fit(&pmQ, qw, qh) || !lvl_fit(&pmE, ew, eh) || !lvl_fit(&pmS, sw, sh) || !lvl_fit(&pmS2, sw, sh) || !lvl_fit(&pmE2, ew, eh) || !lvl_fit(&pf[0], qw, qh) || !lvl_fit(&pf[1], qw, qh)) { pmOk = 0; return; }
  gfx_flush(); gfx_target_begin(&pm[0], 0xff000000u); gfx_image(pmSrc, vx, vy, vw, vh, 0, WHITE_A(255), 0, 0, 1, 1); gfx_target_end();
  lvl_blit(&pmQ, pm[0].tex, 0, 1, 1, 0); lvl_blit(&pmE, pmQ.tex, 0, 1, 1, 0); lvl_blit(&pmS, pmE.tex, 0, 1, 1, 0);
  { static const float sp[2] = { 1.0f, 1.5f }; for (int k = 0; k < 2; k++) { gfx_blur_pass(&pmS2, pmS.tex, sw, sh, 0, sp[k]); gfx_blur_pass(&pmS, pmS2.tex, sw, sh, 1, sp[k]); } }
  lvl_blit(&pmE2, pmS.tex, 0, 1, 1, 0); lvl_blit(&pf[0], pmE2.tex, 0, 1, 1, 0); gfx_blur_pass(&pf[1], pf[0].tex, qw, qh, 0, 1.0f); gfx_blur_pass(&pf[0], pf[1].tex, qw, qh, 1, 1.0f);
  pmOk = 1; pmAt = app_now(); }
void ph_glass_picture_reset(void) { pmOk = 0; }
/* a shape of it: the frost where the shape is, a soft light along its top, a fine rim; 0 before the first copy (the caller's plain glass then) */
int ph_liquid_pic(float x, float y, float w, float h, float r, float press) {
  if (!pmOk) return 0; { extern VidState video_state(void); if (app_now() - pmAt > 0.7 && video_state() != VID_PAUSED) return 0; } /* (paused: no new copies come, the last one is the picture: the glass stays, not the plain dark one) */
  float ax = x, ay = y, bx = x + w, by = y + h; gfx_to_screen(&ax, &ay); gfx_to_screen(&bx, &by); gfx_mirror_span(&ax, &bx);
  float u0 = ax / FULLW, u1 = bx / FULLW, v0 = 1 - ay / SB_H, v1 = 1 - by / SB_H;
  gfx_image(pf[0].tex, x, y, w, h, r, WHITE_A(255), u0, v0, u1, v1);
  gfx_rrect_v(x, y, w, h, r, WHITE_A((int)(22 + 20 * press)), WHITE_A((int)(4 + 10 * press))); gfx_ring(x, y, w, h, r, 1.2f, WHITE_A(40)); return 1; }
/* a bubble of the bar's liquid glass anywhere on a page that grabbed its glass (ph_glass_grab) */
void ph_liquid_bubble(float x, float y, float w, float h, float r, float press) { if (glassOk == 1 && gmOk) { float u0, v0, u1, v1; glass_uv(x, y, w, h, &u0, &v0, &u1, &v1); gfx_shadow(x, y + 18, w, h, r, 50, BLACK_A(80)); gfx_liquid_lens(gm[0].tex, gb[0].tex, x, y, w, h, r, 60 * 1.75f, press, u0, v0, u1, v1); } else { gfx_shadow(x, y + 18, w, h, r, 50, BLACK_A(80)); gfx_rrect(x, y, w, h, r, WHITE_A(40)); gfx_ring(x, y, w, h, r, 1.5f, WHITE_A(90)); } }

void ph_glass(float x, float y, float w, float h, float r, uint32_t tint) { lglass_old(x, y, w, h, r, tint); } /* (pages' glass: the plain one) */
void ph_glass_grab(void) { glass_grab(0); }
/* the page under the cards, when it is only the page's slow glows (Settings at rest): blurred into its own copy a few
   times a second, not every frame (a copy of the screen and six blur passes, ~6 ms: Settings ran at 30 a second).
   fresh: something under the cards moves now (a page sliding in or out): blurred this frame */
void ph_glass_grab_page(int fresh) { extern int gfx_in_target(void); if (phGhost || gfx_in_target()) return; double now = app_now();
  if (fresh || !pgOk || now - pgAt > 0.12 || pgH != SB_H) { gb = gbP; glass_grab(0); gb = gbA; pgOk = glassOk == 1; pgAt = now; pgTop = glassTop; pgH = glassH; }
  if (pgOk) { glassTop = pgTop; glassH = pgH; glassOk = 3; } }
/* the page under a menu that opened over it: blurred while it opens, then kept as it was (refreshed under a still
   menu, what moved behind showed through the frost as a flicker) */
void ph_glass_grab_still(int fresh) { extern int gfx_in_target(void); if (phGhost || gfx_in_target()) return;
  if (fresh || !pgOk || pgH != SB_H) { gb = gbP; glass_grab(0); gb = gbA; pgOk = glassOk == 1; pgAt = app_now(); pgTop = glassTop; pgH = glassH; }
  if (pgOk) { glassTop = pgTop; glassH = pgH; glassOk = 3; } }
/* a hold that opened something under the finger: that finger's lift picks nothing there (only a new touch does) */
static double holdPress = -1;
void ph_hold_mark(void) { holdPress = ph_last_press(); }
int ph_hold_finger(void) { return holdPress >= 0 && ph_last_press() == holdPress; }
void ph_glass_grab_liquid(void) { needGm = 1; glass_grab(0); }
/* a sheet's card of liquid glass (cast, the remote, a stream's card): fresh while it moves or over a film; at rest the
   page under it kept, blurred again a few times a second (grabbed and blurred twice every frame, it ran the cast sheet
   at 68 a second on a 120 Hz phone). Its own buffers, swapped in for the drawing only */
static int slOk; static double slAt = -9; static float slTop, slH, slK;
void ph_liquid_sheet(float x, float y, float w, float h, float r, int moving) { extern int gfx_in_target(void); extern int player_shown(void); double now = app_now();
  if (phGhost || gfx_in_target()) return;
  float key = x + 3 * y + 7 * w + 11 * h;
  if (moving || !slOk || now - slAt > 0.12 || player_shown() || fabsf(key - slK) > 0.5f) { GfxTarget *ob = gb, *om = gm; gb = gbS; gm = gmS; needGm = 1; glass_grab(0); slOk = glassOk == 1 && gmOk; gb = ob; gm = om; slAt = now; slTop = glassTop; slH = glassH; slK = key; }
  if (!slOk) return; GfxTarget *ob = gb, *om = gm; int oo = glassOk, og = gmOk; float ot = glassTop, oh = glassH;
  gb = gbS; gm = gmS; glassOk = 1; gmOk = 1; glassTop = slTop; glassH = slH; ph_liquid_bubble(x, y, w, h, r, 0);
  gb = ob; gm = om; glassOk = oo; gmOk = og; glassTop = ot; glassH = oh; } /* (for a bubble of liquid glass on a page) */
int ph_glass_full(void) { return glassOk == 1 && glassTop < 0.5f && glassH > SB_H - 1; } /* (the whole page grabbed just now) */ /* the page so far, blurred: what ph_glass shows */
static void circle_btn(float cx, float cy, float r, const char *icon, uint32_t tint, int lit, HitFn act) {
  static Elx E[8]; static int ne, rr; static float ex0[8]; int ei = -1; for (int i = 0; i < ne; i++) if (ex0[i] == cx) ei = i; if (ei < 0) { ei = ne < 8 ? ne++ : rr++ % 8; ex0[ei] = cx; memset(&E[ei], 0, sizeof E[ei]); } /* (each button's own, by where it is; turned or resized many times: the oldest place taken over, never one shared by two) */
  float pk = press_k(cx - r, cy - r, 2 * r, 2 * r); elastic(&E[ei], cx - r, cy - r, 2 * r, 2 * r, pk > 0.5f); el_push(&E[ei], cx, cy);
  lglass_p(cx - r, cy - r, 2 * r, 2 * r, r, lit ? col_alpha(ACC, 0.75f) : RGBA(16, 14, 22, 92), pk); if (lit) gfx_circle(cx, cy, r - 3, col_alpha(ACC, 0.45f));
  soft_shadow(cx - 26, cy - 26, 52, 52); icon_draw(icon, cx - 26, cy - 26, 52, tint); el_pop(); hit_act(cx - r, cy - r, 2 * r, 2 * r, act, 0, 0);
}
/* one row of choices: slot 0 the page's own (pressable, scrollable), 1 the page swiped in, 2 a row going away; moved
   across by xoff; k its showing (it rises from below). The chosen one's white pill rides a spring and stretches the
   way it goes, as the bar's drop does */
static void cx_draw(CxRow *C, int slot, float xoff, float k, int live) {
  if (k <= 0.01f || !C->n) return; float cy = bar_cy(), r = 44, ry = cy - r - 24 - 72 - phMiniH + (1 - k) * 100, h = 72, tot = cx_tot(C); /* (over the cast mini player when it is there) */
  if (ph_tablet()) ry = cy + r + 14 + phMiniH - (1 - k) * 60; /* (a tablet: under its top bar and the mini player) */
  int beside = cx_beside(C); if (beside) ry = cy - h / 2 + (1 - k) * 100; /* (a tablet sideways: on the bar's line) */
  float cs = 1; int fpx = F_BODY; { float vw0 = beside ? cx_avail() : SB_W - 36, t0 = tot - 10; if (t0 > vw0 && t0 * 0.8f <= vw0) { cs = vw0 / t0 * 0.99f; fpx = (int)(F_BODY * cs); tot = 0; for (int i = 0; i < C->n; i++) tot += (text_width(C->l[i], fpx, 700, 0) + 56 * cs + 10) * C->ap[i]; } } /* (a little too many for the width, a tablet upright: a little smaller so all fit; far too many, a phone: they scroll as ever) */
  static Scroll cxS[3]; static int lastSel[3] = { -2, -2, -2 }, cxGo[3]; static float cxTo[3]; Scroll *S = &cxS[slot]; float vw = beside ? cx_avail() : SB_W - 36, over = tot - 10 - vw; S->max = over > 0 ? over : 0;
  { int se = -1; float sx = 18, want = 0; for (int i = 0; i < C->n; i++) { float w = (text_width(C->l[i], fpx, 700, 0) + 56 * cs) * C->ap[i]; if (C->on[i]) { se = i; want = beside ? sx - 18 + w / 2 - vw / 2 : sx + w / 2 - SB_W / 2; } sx += w + 10 * C->ap[i]; }
    if (live && over > 0) { if (beside) ph_drag(PAD, ry - 6, vw, 84, S, 0); else ph_drag(0, ry - 6, SB_W, 84, S, 0); }
    if (se != lastSel[slot]) { if (lastSel[slot] != -2 && !S->drag) { S->vel = 0; S->free = 0; } lastSel[slot] = se; cxTo[slot] = clampf(want, 0, S->max); cxGo[slot] = 1; if (!live) S->pos = cxTo[slot]; }
    if (S->drag) cxGo[slot] = 0; if (cxGo[slot]) { S->pos += (cxTo[slot] - S->pos) * clampf(phDt * 10, 0, 1); if (fabsf(cxTo[slot] - S->pos) < 0.5f) cxGo[slot] = 0; } else scroll_tick(S); }
  float scrollOff = beside || tot >= SB_W - 36 ? S->pos : 0; /* (the row's own scroll: the chosen one's spring lives in the row's content, so it rides a swipe exactly) */
  float x = (beside ? PAD - S->pos : tot < SB_W - 36 ? (SB_W - tot + 10) / 2 : 18 - S->pos) + xoff; gfx_opacity_push(k); int clip = beside && over > 0; if (clip) gfx_clip_push(PAD - 14 + xoff, ry - 40, vw + 14, h + 80); /* (more than fit beside the bar: they scroll in their own strip) */
  float cxs[8], cws[8]; int sel = -1; for (int i = 0; i < C->n; i++) { cws[i] = (text_width(C->l[i], fpx, 700, 0) + 56 * cs) * C->ap[i]; cxs[i] = x; x += cws[i] + 10 * C->ap[i]; if (C->on[i]) sel = i; }
  static Elx CE[3][8]; for (int i = 0; i < C->n; i++) { float pk = live ? press_k(cxs[i], ry, cws[i], h) : 0; elastic(&CE[slot][i], cxs[i], ry, cws[i], h, pk > 0.5f); el_push(&CE[slot][i], cxs[i] + cws[i] / 2, ry + h / 2); float a = C->ap[i]; if (a < 0.999f) { if (a < 0.01f) { el_pop(); continue; } float fw = cws[i] / a; gfx_opacity_push(a); gfx_scale_push(a, a, cxs[i] + cws[i] / 2, ry + h / 2); lglass_p(cxs[i] + cws[i] / 2 - fw / 2, ry, fw, h, h / 2, RGBA(16, 14, 22, 92), pk); gfx_scale_pop(); gfx_opacity_pop(); } else lglass_p(cxs[i], ry, cws[i], h, h / 2, RGBA(16, 14, 22, 92), pk); el_pop(); } /* (coming or going: the whole chip grows or shrinks in its place) */
  /* the chosen one: on a spring, in the row's own frame (so a row moving across carries it exactly) */
  static float sx0[3], sv[3], sw0[3]; static int seenS[3]; float tx = sel >= 0 ? cxs[sel] - xoff + scrollOff : 0, tw = sel >= 0 ? cws[sel] : 0;
  if (sel >= 0) { if (!seenS[slot] || !live) { sx0[slot] = tx; sv[slot] = 0; sw0[slot] = tw; seenS[slot] = 1; }
    float dt = phDt > 0.05f ? 0.05f : phDt; const float kk = 340, c = 2 * sqrtf(340) * 0.8f; for (int q = 0; q < 4; q++) { float h2 = dt / 4, acc = -kk * (sx0[slot] - tx) - c * sv[slot]; sv[slot] += acc * h2; sx0[slot] += sv[slot] * h2; }
    sw0[slot] += (tw - sw0[slot]) * clampf(phDt * 14, 0, 1);
    float st = tanhf(fabsf(sv[slot]) / 900), w0 = sw0[slot] * (1 + 0.28f * st), h0 = h * (1 - 0.12f * st) * C->ap[sel], x0 = sx0[slot] - scrollOff + xoff + sw0[slot] / 2 - w0 / 2, y0 = ry + h / 2 - h0 / 2;
    gfx_rrect(x0, y0, w0, h0, h0 / 2, WHITE_A(242)); }
  else seenS[slot] = 0;
  for (int i = 0; i < C->n; i++) { float mid = cxs[i] + cws[i] / 2; int under = sel >= 0 && mid > sx0[slot] - scrollOff + xoff && mid < sx0[slot] - scrollOff + xoff + sw0[slot]; /* (the chosen light where it is drawn: the row's scroll taken off) */
    float a = C->ap[i]; if (a < 0.01f) continue; if (a < 0.999f) { gfx_opacity_push(a); gfx_scale_push(a, a, mid, ry + h / 2); }
    if (!under) { float tw2 = text_width(C->l[i], fpx, 700, 0); soft_shadow(mid - tw2 / 2, ry + h / 2 - 16, tw2, 32); }
    text_draw(C->l[i], mid, ry + h / 2 - text_line_height(fpx) / 2.0f, fpx, 700, under ? RGB(14, 12, 20) : WHITE_A(240), 0, 0, ALIGN_CENTER);
    if (a < 0.999f) { gfx_scale_pop(); gfx_opacity_pop(); }
    if (live && k > 0.5f && (!clip || (cxs[i] + cws[i] > PAD && cxs[i] < PAD + vw))) hit_act(cxs[i], ry, cws[i], h, C->act, i, 0); }
  if (clip) gfx_clip_pop(); gfx_opacity_pop(); }

/* where the bar's places are: a phone, six equal places along it; a tablet, the profile (the sidebar's button left of it)
   at the left, the TV at the right, the four in the middle as wide as their names need (sign and name, the name alone
   or the sign alone: whichever fits between them) */
#define TAB_F (F_SMALL + 2)
static float SL[6], tabW; static int tabLbl;
static void tab_place(int tb, float barX, float barW, float r) {
  if (!tb) { for (int i = 0; i < 6; i++) SL[i] = barX + barW / 6.0f * (i + 0.5f); tabW = barW / 6.0f; tabLbl = 0; return; }
  SL[0] = PAD + 3 * r + 14; SL[5] = SB_W - PAD - r; const char *LB[4] = { T("Home"), T("Library"), T("Downloads"), T("Search") }; float lw = 0; for (int i = 0; i < 4; i++) lw = fmaxf(lw, text_width(LB[i], TAB_F, 700, 0));
  float room = 2 * (SB_W / 2 - (SL[0] + r + 14)), w2 = lw + 50 + 56, w1 = lw + 44, w0 = 2 * r + 38; /* (in the middle, clear of the left's two buttons) */
  if (4 * w2 + 12 <= room) { tabW = w2; tabLbl = 2; } else if (4 * w1 + 12 <= room) { tabW = w1; tabLbl = 1; } else { tabW = w0; tabLbl = 0; }
  for (int i = 0; i < 4; i++) SL[1 + i] = SB_W / 2 + (i - 1.5f) * tabW; }
/* ---- a tablet's sidebar: its button at the bar's far left slides it in from the left over the page, a panel of glass
   the screen's height: the four places (the Library's sections under it), the profiles (a tap switches), Settings and
   the TVs. A choice, a tap beside it or its button again puts it away; a screen turned narrow puts it away at once ---- */
int ph_lib_section_n(void); const char *ph_lib_section(int p, int *on, char *count, int cap); void ph_lib_section_go(int p);
int cast_tv_list(char (*nm)[96], int *idx, int *on, int max); void cast_tv_pick(int i);
static Tween sideA; static int sideOpen; static Scroll sideV, sideBlock[2]; static float sideC0, sideC1; /* sideC0..1: the list's visible part (rows outside it take no finger) */
static void side_reset(void) { if (sideOpen || sideA.v > 0) { sideOpen = 0; tween_set(&sideA, 0); } sideShown = 0; }
static void side_close(int a, int b) { (void)a; (void)b; if (!sideOpen) return; sideOpen = 0; tween_to(&sideA, 0, 0.26f, EASE_CSS_EASE); }
static void side_act(int a, int b) { (void)a; (void)b; if (sideOpen) { side_close(0, 0); return; } sideOpen = 1; if (qpOpen) qp_close(0, 0); memset(&sideV, 0, sizeof sideV); tween_to(&sideA, 1, 0.34f, EASE_WEB); pplat_haptic_k(HK_TICK, 0.4f); }
static void side_tab(int i, int b) { (void)b; side_close(0, 0); tab_act(i, 0); }
static void side_lib(int p, int b) { (void)b; side_close(0, 0); if (ph_search_on()) ph_search_close(); if (SCR != SCR_LIB) { ph_sheet_close(); app_go(SCR_LIB, NULL, 1); } ph_lib_section_go(p); }
static void side_prof(int i, int b) { (void)b; side_close(0, 0); qp_pick(i, 0); }
static void side_set(int a, int b) { (void)a; (void)b; side_close(0, 0); if (ph_search_on()) ph_search_close(); if (SCR != SCR_SET) { ph_sheet_close(); app_go(SCR_SET, NULL, 0); } }
static void side_tv(int i, int b) { (void)b; side_close(0, 0); if (ph_search_on()) ph_search_close(); if (i < 0) cast_open(); else cast_tv_pick(i); }
/* a row: its sign (icon NULL: none; "": its room kept, the caller draws in it), its name, a note at the right; the chosen one lit in the accent */
static void side_row(float x, float y, float w, float h, const char *icon, const char *label, const char *note, int on, HitFn act, int a, int fpx) {
  float pk = press_hv(x, y, w, h); if (on) gfx_rrect(x, y, w, h, h / 2, col_alpha(ACC, 0.34f)); if (pk > 0) gfx_rrect(x, y, w, h, h / 2, WHITE_A((int)(24 * pk)));
  float tx = x + 26; if (icon) { if (*icon) icon_draw(icon, x + 22, y + h / 2 - 19, 38, on ? WHITE_A(255) : WHITE_A(200)); tx = x + 78; }
  float nw = note && *note ? text_width(note, F_SMALL, 600, 0) + 16 : 0, room = x + w - tx - 20 - nw; int px = fpx; while (px > fpx - 6 && text_width(label, px, on ? 800 : 600, 0) > room) px--; /* (a longer language: a little smaller before it is cut, "Непросмотренные") */
  text_draw(label, tx, y + h / 2 - text_line_height(px) / 2.0f, px, on ? 800 : 600, on ? TXT : WHITE_A(220), 0, room, ALIGN_LEFT);
  if (nw > 0) text_draw(note, x + w - 20, y + h / 2 - text_line_height(F_SMALL) / 2.0f, F_SMALL, 600, on ? WHITE_A(200) : TXT3, 0, 0, ALIGN_RIGHT);
  float y0 = fmaxf(y, sideC0), y1 = fminf(y + h, sideC1); if (y1 > y0) hit_act(x, y0, w, y1 - y0, act, a, 0); }
static void side_head(float x, float y, float w, const char *t) { text_draw(t, x + 26, y, F_SMALL, 800, TXT3, 0.4f, w - 40, ALIGN_LEFT); } /* (never past the panel: "Αποστολή στην τηλεόραση") */
static void side_draw(float cy, float r) {
  if (sideOpen && sheet) side_close(0, 0); /* (a sheet came up: it goes) */
  tween_tick(&sideA, phDt); float k = sideA.v; sideShown = k > 0.001f; if (!sideShown) return; sideDrawing = 1;
  float W = fminf(400, SB_W * 0.4f), m = 12, top = insT0 + 12, H = SB_H - INS_B - 12 - top, x = m - (W + m + 40) * (1 - k);
  gfx_rect(0, 0, SB_W, SB_H, BLACK_A((int)(100 * k))); hit_shield(0, 0, SB_W, SB_H); hit_act(0, 0, SB_W, SB_H, side_close, 0, 0); /* beside it: a tap puts it away, nothing under it moves */
  for (int a = 0; a < 2; a++) { sideBlock[a].max = 0; sideBlock[a].pos = 0; ph_drag(0, 0, SB_W, SB_H, &sideBlock[a], a); }
  glass_band(0, SB_H); gfx_shadow(x, top + 14, W, H, 34, 50, BLACK_A((int)(110 * k))); lglass_old(x, top, W, H, 34, RGBA(20, 18, 28, 205)); hit_shield(x, top, W, H);
  { float lx = x - m + PAD + 2 * r + 20, ls = 40, lc = cy; /* the app's mark before its name: the purple disc with its play sign, no tile behind it */
    gfx_rrect_v(lx, lc - ls / 2, ls, ls, ls / 2, RGB(0x7B, 0x66, 0xFF), RGB(0x55, 0x3F, 0xE0)); icon_draw("p_play", lx + ls / 2 - ls * 0.27f, lc - ls * 0.3f, ls * 0.6f, WHITE_A(255)); lx += ls + 14;
    text_draw("Stremio Origin", lx, cy - text_line_height(F_BODY) / 2.0f, F_BODY, 800, TXT, -0.2f, x + W - lx - 10, ALIGN_LEFT); } /* (beside its button, which stays where it was) */
  float cx0 = x + 14, cw = W - 28, vy0 = cy + r + 18, vh = top + H - 14 - vy0, rh = 80; sideC0 = vy0; sideC1 = vy0 + vh;
  ph_drag(x, vy0, W, vh, &sideV, 1); scroll_tick(&sideV); gfx_clip_push(x, vy0, W, vh); float y = vy0 + 4 - sideV.pos;
  static const char *IC[4] = { "ph_home", "ph_lib", "ph_down", "ph_search" }; const char *LB[4] = { T("Home"), T("Library"), T("Downloads"), T("Search") }; int at = pill_at();
  for (int i = 0; i < 4; i++) { side_row(cx0, y, cw, rh, IC[i], LB[i], NULL, at == i, side_tab, i, F_BODY); y += rh + 4;
    if (i == 1) for (int p = 0; p < ph_lib_section_n(); p++) { int on; char cnt[16]; const char *l = ph_lib_section(p, &on, cnt, sizeof cnt); side_row(cx0 + 52, y, cw - 52, 60, NULL, l, cnt, on && SCR == SCR_LIB && !ph_search_on(), side_lib, p, F_SMALL + 2); y += 62; } } /* (the Library's sections, under it) */
  if (profiles_on() && profiles_count() > 0) { y += 22; side_head(cx0, y, cw, T("Profiles")); y += 44;
    for (int i = 0; i < profiles_count(); i++) { const Profile *p = profiles_at(i); if (!p) continue; int act = !strcmp(p->id, profiles_active()); char nm[64]; profiles_short(p->name, nm, sizeof nm);
      side_row(cx0, y, cw, rh, "", nm, NULL, act, side_prof, i, F_BODY); face_draw(p->seed, p->pal, cx0 + 41, y + rh / 2, 56, NULL, 1); if (profiles_locked(p->id)) icon_draw("pf_lock", cx0 + cw - 46, y + rh / 2 - 13, 26, WHITE_A(150)); y += rh + 4; } }
  y += 18; side_row(cx0, y, cw, rh, "ph_sliders", T("Settings"), NULL, SCR == SCR_SET && !ph_search_on(), side_set, 0, F_BODY); y += rh + 22;
  side_head(cx0, y, cw, T("Cast to TV")); y += 44;
  { char nm[8][96]; int idx[8], on[8], n = cast_tv_list(nm, idx, on, 8); for (int i = 0; i < n; i++) { side_row(cx0, y, cw, rh, on[i] ? "ph_cast_on" : "ph_tv", nm[i], on[i] ? T("Connected") : NULL, on[i], side_tv, idx[i], F_BODY); y += rh + 4; }
    if (!n) { side_row(cx0, y, cw, rh, "ph_cast", T("Cast to TV"), NULL, 0, side_tv, -1, F_BODY); y += rh + 4; } }
  sideV.max = y + sideV.pos - (vy0 + vh) + 10; gfx_clip_pop();
  circle_btn(PAD + r, cy, r, "ph_sidebar", WHITE_A(240), 0, side_act); /* its button, over it: a tap puts it away */
  sideDrawing = 0; }
static void bar_draw_in(void);
float phMiniH; static Tween miniT; /* the cast mini player: there while a title plays on the TV, on every page but Settings */
int cast_mini_want(void); void cast_mini_content(float x, float y, float w, float h); void cast_mini_fly(float x, float y, float h); void cast_mini_place(float x, float y, float w, float h); float cast_mini_fly_k(void);
static struct { const char *icon; HitFn act; float k; int seen; } TR; /* a tablet: a page's button on the bar's line, at its right (asked each frame) */
void ph_bar_trail(const char *icon, HitFn act, float k) { if (phGhost) return; TR.icon = icon; TR.act = act; TR.k = k; TR.seen = 1; }
static int barLate; /* a tablet searching: the bar drawn over the search layer, by it (it stays the way to the other places) */
void phone_bar_draw_late(void) { barLate = 1; phone_bar_draw(); barLate = 0; }
void phone_bar_draw(void) { extern int ph_search_shown(void); if (ph_tablet() && !barLate && ph_search_shown()) return; extern float ph_live_full(void); float lf = SCR == SCR_LIVE ? ph_live_full() : 0; if (lf > 0.98f) return; if (lf > 0.002f) gfx_opacity_push(1 - lf); barDrawing = 1; bar_draw_in(); barDrawing = 0; if (lf > 0.002f) gfx_opacity_pop(); } /* (All channels' preview filling the screen: the bar fades with the page) */
static void bar_draw_in(void) {
  extern int ph_search_on(void); if (SCR == SCR_LOGIN || !app_splash_done || player_shown()) { CX.seen = 0; side_reset(); return; }
  int tb = ph_tablet(); if (!tb) side_reset(); /* (a phone, or a window made narrow: no sidebar, never left out) */
  float cy = bar_cy(), r = 44; /* the bar's middle line: 88 tall, 18 above the gesture bar (a tablet: at the top) */
  float barW = bar_w(), barX = SB_W / 2 - barW / 2; /* sideways or on a tablet: the bar keeps a phone's width, in the middle */
  tab_place(tb, barX, barW, r);
#define SLOT(i) SL[i] /* six places: profile, the four in the pill (Home, Library, Downloads, Search), the TV */
  { int mw = cast_mini_want() && SCR != SCR_SET && !ph_search_on(); /* (not in Settings, not while searching: the bar is the search field then) */ tween_to(&miniT, mw, 0.32f, EASE_WEB); tween_tick(&miniT, phDt); phMiniH = 118 * miniT.v; }
  float rowR = CX.seen && CX.n && CX.show.to > 0.5f && !cx_beside(&CX) ? 24 + 72 : 0, miniY = tb ? cy + r + 12 : cy - r - 12 - 106; /* (the mini player: right over the bar; the page's row of choices over it; a tablet: under them) */
  if (tb) { barTop = 0; barBot = cy + r + rowR + phMiniH + 8; } else { barTop = cy - r - rowR - phMiniH - 8; barBot = 1e9f; } /* the bar, its row of choices and the mini player: what is under them is never pressed */
  needGm = 1; if (tb) glass_band(0, flyT.on ? SB_H : cy + r + 14 + 72 + phMiniH + 24); else glass_grab(flyT.on ? 0 : cy - r - 24 - 72 - phMiniH - 24); /* the page under the bar and its row of choices, before anything is drawn over it (a bubble flying: the whole page, for its glass all the way) */
  { void pplat_tilt(float *x, float *y); float tx, ty; pplat_tilt(&tx, &ty); static float lx, ly; float wx = tx * 35, wy = ty * 35; lx += (wx - lx) * clampf(phDt * 6, 0, 1); ly += (wy - ly) * clampf(phDt * 6, 0, 1); gfx_liquid_light(lx, ly); } /* the light moves as the phone tilts */
  if (tb) { float hb = fmaxf(cy + r + rowR + phMiniH, INS_T - 10); gfx_rrect_v(0, 0, SB_W, hb, 0, col_alpha(PAGE | 0xff000000u, 0.6f), col_alpha(PAGE | 0xff000000u, 0.38f)); gfx_rrect_v(0, hb, SB_W, 64, 0, col_alpha(PAGE | 0xff000000u, 0.38f), col_alpha(PAGE | 0xff000000u, 0)); } /* (a tablet: the shade reaches under its row of choices and the mini player too, as iPadOS's scroll edge: posters and words no longer show sharp between the pills) */ else gfx_rrect_v(0, cy - 40, SB_W, SB_H - cy + 40, 0, col_alpha(PAGE | 0xff000000u, 0), col_alpha(PAGE | 0xff000000u, 0.5f)); /* a little shade under the bar (over it at the top) */
  /* the row of choices */
  /* the row belongs to its page: swiped across, it goes with it and the next page's comes in from the other side (as
     their pages do); landing, the one there stays; a page entered otherwise brings its row up; a page with none lets
     the last one go softly */
  if (!barLate) /* (a tablet searching: the page's row stays with its page, under the search) */
  { float pdx = F.down && F.drag == 8 ? tabDx : tabT.v; static float lastPdx; static Scr cxScr = (Scr)-1; static int cxLive; static CxRow cxLast; static int nbWas;
    int landed = SCR != cxScr && (fabsf(lastPdx) > SB_W * 0.4f || nbWas); /* (arrived by a swipe: its row was already in view) */
    if (CX.seen && CX.n) { if (SCR != cxScr) { cxScr = SCR; if (landed) tween_set(&CX.show, 1); else { tween_set(&CX.show, 0); tween_to(&CX.show, 1, 0.34f, EASE_WEB); } } cxLast = CX; cxLive = 1; }
    else if (cxLive) { cxLive = 0; cxScr = (Scr)-1; if (landed || fabsf(lastPdx) > SB_W * 0.4f) tween_set(&CX.show, 0); else tween_to(&CX.show, 0, 0.22f, EASE_CSS_EASE); }
    int nb = CXN.seen && CXN.n && fabsf(pdx) > 0.5f; nbWas = nb; lastPdx = pdx;
    if (CX.seen && CX.n) { tween_tick(&CX.show, phDt); cx_draw(&CX, 0, pdx, CX.show.v, fabsf(pdx) < 1); }
    else if (CX.show.v > 0.01f && cxLast.n) { tween_tick(&CX.show, phDt); cx_draw(&cxLast, 2, 0, CX.show.v, 0); }
    if (nb) cx_draw(&CXN, 1, pdx < 0 ? pdx + SB_W : pdx - SB_W, 1, 0);
    CXN.seen = 0; }
  CX.seen = 0;
  float mX = barX, mW = barW; if (tb) { mW = fmaxf(barW, 4 * tabW + 12); mX = SB_W / 2 - mW / 2; } /* (a tablet: the mini player as wide as the tab bar over it, sideways it was narrower) */
  cast_mini_place(mX, miniY, mW, 106); float fk = cast_mini_fly_k(); if (fk >= 0) cast_mini_fly(0, 0, 0); /* (the remote shrinking into it: drawn where it lands) */
  if (miniT.v > 0.01f) { float k = fk >= 0 ? clampf((fk - 0.7f) / 0.3f, 0, 1) : miniT.v, h = 106, my = fk >= 0 ? miniY : miniY + (1 - k) * (tb ? -60 : 60), pk = press_k(mX, my, mW - 170, h), s = 1 - 0.03f * pk; /* (pressed on its picture or name: it gives a little; on a button: only the button) */ /* the cast mini player: comes up over the bar, a tap opens the remote */
    gfx_opacity_push(k); gfx_scale_push(s, s, barX + barW / 2, my + h / 2); lglass_p(barX, my, barW, h, 34, RGBA(16, 14, 22, 92), pk); cast_mini_content(barX, my, barW, h); gfx_ring(barX, my, barW, h, 34, 1, WHITE_A(44)); gfx_scale_pop(); gfx_opacity_pop(); } /* (its outline over its picture too) */
  if (ph_dl_active()) { float dx = SLOT(3) + 22, dy = cy - 26; if (tb && tabLbl) { float lw = text_width(T("Downloads"), TAB_F, 700, 0); dx = tabLbl == 2 ? SLOT(3) - (50 + lw) / 2 + 36 : SLOT(3) + lw / 2 + 12; dy = cy - 18; } gfx_circle(dx, dy, 9, ACC2 | 0xff000000u); } /* downloading: a dot on its place (a tablet: on its sign, or after its name) */
  /* left: the profile, or Back on an inner page */
  { /* the left button: Profile on the tabs, Back inside; swiping back to a tab, one turns into the other under the finger */
    extern int app_back_target(void); int to = app_back_target(); float ph_settings_back_k(void); float sk = SCR == SCR_SET ? ph_settings_back_k() : 0, bkk = fmaxf(bar_back_k(), sk); float want = is_root() ? 1 : (to == SCR_HOME || to == SCR_DISC || to == SCR_LIB) ? bkk : 0;
    static Tween rootT; static int seen; if (!seen) { seen = 1; tween_set(&rootT, want); } if (F.drag == 7 || backGoing || sk > 0.001f) tween_set(&rootT, want); else tween_to(&rootT, want, 0.34f, EASE_LINEAR); tween_tick(&rootT, phDt);
    float u = rootT.v, c0 = SLOT(0); if (tb) circle_btn(PAD + r, cy, r, "ph_sidebar", WHITE_A(240), 0, side_act); /* (a tablet: the sidebar's button at the far left) */ circle_btn(c0, cy, r, "", WHITE_A(240), 0, left_act);
    { float ba = 1 - clampf(u / 0.5f, 0, 1); if (ba > 0.01f) icon_draw_rot("ph_back", c0 - 26, cy - 26, 52, WHITE_A((int)(240 * ba)), -90 * u); } /* (the arrow turns away first) */
    if (u > 0.01f) { const Profile *pp = profiles_on() ? profiles_get(profiles_active()) : NULL; /* the one watching on the tabs (Settings with a tap, the faces held); no account: Settings' sign */
      if (pp) { float fd = 2 * r - 22, fu = clampf((u - 0.22f) / 0.78f, 0, 1), q = fu - 1, fs = 1 + 2.0f * q * q * q + 1.0f * q * q; if (fs > 0.02f) face_draw(pp->seed, pp->pal, c0, cy, fd * fs, NULL, 1); } /* (then the face grows in whole, settling softly: never see-through, its layers showing through each other) */ else icon_draw_rot("ph_sliders", c0 - 26, cy - 26, 52, WHITE_A((int)(240 * u)), 90 * (1 - u)); }
    { float fx, fy, x0, y0; int held; if (is_root() && profiles_on() && !qpOpen && ph_finger(&fx, &fy, &x0, &y0, &held) && hypotf(x0 - c0, y0 - cy) < r && hypotf(fx - x0, fy - y0) < 24) { if (!qpAt) qpAt = app_now(); else if (app_now() - qpAt > 0.45) { qpAt = 0; qpOpen = 1; qpUsed = 1; tween_to(&qpA, 1, 0.3f, EASE_OUT); pplat_haptic_k(HK_POP, 0.8f); ph_press_cancel(); } } else qpAt = 0; } }
  { extern const char *update_avail(void); if (update_avail() && is_root()) gfx_circle(SLOT(0) + 30, cy - 30, 9, RGB(0x34, 0xc7, 0x59)); }
  if (tb && TR.seen && TR.k > 0.01f && !barLate) { float tx = SB_W - SLOT(0), e = ease_apply(EASE_OUT, TR.k), sc = 0.8f + 0.2f * e; gfx_opacity_push(e); gfx_scale_push(sc, sc, tx, cy); circle_btn(tx, cy, r, TR.icon, WHITE_A(240), 0, TR.act); gfx_scale_pop(); gfx_opacity_pop(); } TR.seen = 0; /* a tablet: the page's own button on the bar's line, across from the profile (the Library scrolled: its order) */
  qpDrawAt[0] = SLOT(0); qpDrawAt[1] = cy; /* (the faces over it are drawn last, over the whole bar) */ /* a newer version out: a green dot on Settings (About installs it), as on the TV */
  /* right: Search and the TV */
  { int cs = cast_icon_state(), on = cs == 3; float ccx = SLOT(5); /* the cast button: dim with no TV around, a pulse while connecting, lit when connected */
    if (cs == 0) gfx_opacity_push(0.5f); circle_btn(ccx, cy, r, on ? "ph_cast_on" : "ph_cast", WHITE_A(240), 0, tv_act); tvBtn[0] = ccx; tvBtn[1] = cy; tvBtn[2] = r; /* (connected: the TV-connected icon, nothing else) */ if (cs == 0) gfx_opacity_pop();
    if (cs == 2) { float ph = fmodf((float)app_now(), 1.2f) / 1.2f, rr = r + 4 + 14 * ph; gfx_ring(ccx - rr, cy - rr, 2 * rr, 2 * rr, rr, 2.5f, col_alpha(ACC2 | 0xff000000u, 0.7f * (1 - ph))); }
  }
  /* the pill with the three places, between them */
  float px = 18 + 2 * r + 12, pw = SB_W - 2 * (18 + 2 * r + 12) - 2 * r - 12 + 0, ph = 2 * r; pw = (SB_W - 18 - 2 * r - 12 - 2 * r - 12) - px - 0;
  px = SLOT(1) - r; pw = SLOT(4) + r - px; /* the four places: icons alone, each as big as the round buttons, on the same steps */
  if (tb) { px = SLOT(1) - tabW / 2 - 6; pw = 4 * tabW + 12; } /* (a tablet: as wide as their names need) */
  float sideHid = tb ? sideA.v : 0; if (sideHid > 0.001f) gfx_opacity_push(1 - sideHid); /* (a tablet's sidebar out: the tab bar gives way to it, as iPadOS's does; half of it showed beside the panel) */
  static Elx TE; float tpk = press_k(px, cy - r, pw, ph), tHold = held_k(px, cy - r, pw, ph); elastic(&TE, px, cy - r, pw, ph, tpk > 0.5f && tHold < 0.05f); /* (held: the drop lifts, the bar stays) */ el_push(&TE, px + pw / 2, cy);
  /* a bubble swallowed at one of its places: the pill swells there and settles, on a spring (a breath past, then home) */
  float swq = (float)((app_now() - flyPulse) / 0.55), sw = swq >= 0 && swq < 1 ? sinf(swq * (float)M_PI * 1.6f) * expf(-swq * 3.2f) : 0; float swx = SLOT(flySlot);
  int swOn = fabsf(sw) > 0.002f && flySlot >= 1 && flySlot <= 3; if (swOn) gfx_scale_push(1 + 0.045f * sw, 1 + 0.10f * sw, swx, cy);
  { static float bl; float want = fmaxf(0.5f * tpk * (1 - tHold), 0.22f * tHold), kk = clampf(phDt * (want > bl ? 12 : 5), 0, 1); bl += (want - bl) * kk; /* (the bar's light: a tap's a moment, a hold's softer and kept while the finger slides along it, eased out after) */
    lglass_p(px, cy - r, pw, ph, r, RGBA(16, 14, 22, 92), bl); }
  if (swOn && sw > 0) { gfx_clip_push(px, cy - r, pw, ph); float gr = r * (0.6f + 1.6f * swq); gfx_glow_round(swx - gr, cy - gr, 2 * gr, 2 * gr, col_alpha(ACC2 | 0xff000000u, 0.32f * sw), px, cy - r, pw, ph, r); gfx_clip_pop(); } /* its light spreading inside the pill */
  float w = SLOT(2) - SLOT(1); int tab = pill_at();
  /* a page being swiped back to one of the places (Settings opened from Downloads, a page swiped away): the drop comes
     in there with the finger, so landing changes nothing */
  float tabA = 1; static int lastTab = -9, lensSnap; { extern int app_back_target(void); float ph_settings_back_k(void); if (tab < 0) { int to = app_back_target(); float k = fmaxf(bar_back_k(), SCR == SCR_SET ? ph_settings_back_k() : 0); for (int j = 0; j < 3; j++) if (to == TABS[j] && k > 0.001f) { tab = j; tabA = k; } } }
  if (tab >= 0 && lastTab < 0) lensSnap = 1; lastTab = tab;
  /* the place you are in: a drop of the same glass inside the pill. It rides a spring (never a jump, whatever comes
     next), follows a page being swiped across under the finger, follows a held finger; its speed stretches it the
     way it goes and thins it, smoothly (from the spring's own speed) */
  static float lx = -1, lv; static int seenTab = -2;
  if (tab >= 0) { float target = (float)tab;
    static Tween swT; int swiping = 0; { float pdx = F.down && F.drag == 8 ? tabDx : tabT.v; if (fabsf(pdx) > 0.5f) { target = clampf(tab - pdx / SB_W, 0, 3); float dt0 = phDt > 0.001f ? phDt : 0.016f; lv += ((target - lx) / dt0 - lv) * clampf(phDt * 20, 0, 1); lx = target; swiping = 1; } } /* the page as it is shown (under the finger, then settling): the drop exactly with it, never drifting; lifted as when held, stretching with its own speed */
    tween_to(&swT, swiping ? 1 : 0, 0.25f, EASE_WEB); tween_tick(&swT, phDt);
    float hk = held_k(px, cy - r, pw, ph); if (hk > 0.01f && holdOn) target = clampf((F.x - SLOT(1)) / w, 0, 3);
    if (seenTab == -2 || lx < 0 || lensSnap) { lx = target; lv = 0; } seenTab = tab; if (tabA < 0.999f) gfx_opacity_push(tabA);
    { float dt = phDt > 0.05f ? 0.05f : phDt; const float k = 300, c = 2 * sqrtf(300) * 0.8f; for (int q = 0; q < 4; q++) { float h2 = dt / 4, acc = -k * (lx - target) - c * lv; lv += acc * h2; lx += lv * h2; } }
    /* held: it lifts out of the bar, bigger, a lens over the places. Swiped across pages: no lifting; it flows like
       a drop of liquid (as the spotlight's dots do): its head with the page, its tail following on a softer spring,
       stretched between the two and a little thinner the longer it is, a round drop again when the page lands */
    static float tail = -1, tailV; if (tail < 0) tail = lx; { float dt = phDt > 0.05f ? 0.05f : phDt; const float k2 = 140, c2 = 2 * sqrtf(140) * 0.92f; for (int q = 0; q < 4; q++) { float h2 = dt / 4, acc = -k2 * (tail - lx) - c2 * tailV; tailV += acc * h2; tail += tailV * h2; } }
    if ((!swT.v && !swiping) || lensSnap) { tail = lx; tailV = 0; lensSnap = 0; }
    float lift = tHold, base = ph - 12, bw0 = tb ? tabW - 8 : base, hh = base * (1 + 0.32f * lift), hw = tb ? bw0 + (hh - base) : hh, /* (a tablet: a capsule as wide as a place) */ sp = fabsf(lv), st = tanhf(sp * 0.9f) * (1 - swT.v), sw = 1 + 0.5f * st * (1 - 0.5f * lift), sh = 1 - 0.14f * st * (1 - 0.5f * lift);
    float lc = SLOT(1) + lx * w, my = cy; hw *= sw; hh *= sh; float hx = lc - hw / 2, hy = my - hh / 2;
    if (swT.v > 0.001f) { float a0 = SLOT(1) + lx * w, a1 = SLOT(1) + tail * w, len = fabsf(a0 - a1), thin = 1 - 0.16f * tanhf(len / (w * 0.6f)) * swT.v; /* the liquid drop between head and tail */
      float x0 = fminf(a0, a1) - bw0 / 2, x1 = fmaxf(a0, a1) + bw0 / 2; float nh = base * thin; hx = hx + (x0 - hx) * swT.v; hw = hw + ((x1 - x0) - hw) * swT.v; hh = hh + (nh - hh) * swT.v; hy = my - hh / 2; }
    if (glassOk == 1 && gmOk) { float u0, v0, u1, v1; glass_uv(hx, hy, hw, hh, &u0, &v0, &u1, &v1); if (lift > 0.01f) gfx_shadow(hx, hy + 10 * lift, hw, hh, hh / 2, 30 * lift, BLACK_A((int)(90 * lift))); gfx_liquid_lens(gm[0].tex, gb[0].tex, hx, hy, hw, hh, hh / 2, (40 + 40 * lift) * 1.75f, pillLight(0.3f * tpk * (1 - fminf(lift, 1)) + 0.16f * fminf(lift, 1)), u0, v0, u1, v1); /* (its light: pressed and held blend into each other, softly; it switched between them at once) */ gfx_rrect(hx, hy, hw, hh, hh / 2, col_alpha(ACC, 0.16f * (1 - 0.6f * lift))); }
    else { gfx_rrect(hx, hy, hw, hh, hh / 2, WHITE_A(34)); gfx_ring(hx, hy, hw, hh, hh / 2, 1.5f, WHITE_A(60)); } if (tabA < 0.999f) gfx_opacity_pop(); }
  { float cx3[4], cw3[4]; for (int i = 0; i < 4; i++) { cx3[i] = SLOT(1 + i) - w / 2; cw3[i] = w; } ph_scrub(px, cy - r, pw, ph, 4, cx3, cw3, tab_set); }
  static const char *IC[4] = { "ph_home", "ph_lib", "ph_down", "ph_search" }; const char *LB[4] = { T("Home"), T("Library"), T("Downloads"), T("Search") };
  (void)LB; for (int i = 0; i < 4; i++) { float x = SLOT(1 + i) - w / 2; int at = i == tab; uint32_t c = at ? col_mix(WHITE_A(160), WHITE_A(255), tabA) : WHITE_A(160); float k = 1 - 0.12f * press_k(x, cy - r, w, ph), thv = ph_hover(x, cy - r, w, ph); /* the pointer over a place: its sign and name light up, a soft platter under them (iPadOS's) */
    if (thv > 0.002f) { c = col_mix(c, WHITE_A(255), 0.7f * thv); if (!at) gfx_rrect(x + 6, cy - r + 8, w - 12, ph - 16, (ph - 16) / 2, WHITE_A((int)(22 * thv))); }
    if (swOn && i + 1 == flySlot) k *= 1 + 0.32f * fmaxf(sw, 0); /* the place that took it: its sign pops */
    gfx_scale_push(k, k, x + w / 2, cy);
    if (tb && tabLbl) { float lw = text_width(LB[i], TAB_F, 700, 0), iw = tabLbl == 2 ? 50 : 0, gx = SLOT(1 + i) - (iw + lw) / 2, lh = text_line_height(TAB_F); /* a tablet: its sign and its name, or the name alone */
      if (iw > 0) { soft_shadow(gx, cy - 20, 40, 40); icon_draw(IC[i], gx, cy - 20, 40, c); } soft_shadow(gx + iw, cy - lh / 2, lw, lh); text_draw(LB[i], gx + iw, cy - lh / 2.0f, TAB_F, 700, c, 0, 0, ALIGN_LEFT); }
    else { soft_shadow(x + w / 2 - 26, cy - 26, 52, 52); icon_draw(IC[i], x + w / 2 - 26, cy - 26, 52, c); } gfx_scale_pop();
    hit_act(x, cy - r, w, ph, tab_act, i, 0); }
  if (swOn) gfx_scale_pop();
  el_pop(); if (sideHid > 0.001f) gfx_opacity_pop();
  /* added to the Library or downloading: a drop of the same glass, holding a round cut of the poster, flies from the finger
     along an arc to its place, smaller as it goes, stretching with its speed; near the end the poster melts into it, and
     the pill swallows it (above: it swells there, its sign pops, a click) */
  fly_wait(); if (flyT.on) { float k = timer_x(&flyT), e = ease_apply(EASE_IN_OUT, k); float tx = SLOT(flySlot), ty = cy;
    float x = flyX + (tx - flyX) * e, y = flyY + (ty - flyY) * e - sinf(e * (float)M_PI) * 200 * (1 - 0.3f * e);
    static float lx2, ly2, vs; float sp = phDt > 0 ? hypotf(x - lx2, y - ly2) / phDt : 0; lx2 = x; ly2 = y; vs += (sp - vs) * clampf(phDt * 12, 0, 1);
    float R = 86 + (r * 0.55f - 86) * e, st = tanhf(vs / 2600) * 0.16f * (1 - k), Rx = R * (1 + st), Ry = R * (1 - st * 0.7f); /* (a drop: longer the faster) */
    float a2 = k < 0.88f ? 1 : (1 - k) / 0.12f; gfx_opacity_push(a2);
    ph_liquid_bubble(x - Rx, y - Ry, 2 * Rx, 2 * Ry, Ry, 0.15f);
    { float pr2 = R * 0.66f, pa = 1 - e * e; GLuint t = flyPic[0] ? img_get_shaped(flyPic, 160, 160, 80, 2) : 0; if (t && pa > 0.02f) { gfx_opacity_push(pa); ph_picture(t, x - pr2, y - pr2, 2 * pr2, 2 * pr2, pr2, WHITE_A(255)); gfx_opacity_pop(); } } /* the poster inside, melting into the glass */
    gfx_ring(x - Rx, y - Ry, 2 * Rx, 2 * Ry, Ry, 1.4f, WHITE_A(70)); gfx_opacity_pop();
    timer_tick(&flyT, phDt); if (!flyT.on) { flyPulse = app_now(); pplat_haptic_k(HK_CLICK, 0.8f); } }
  if (qpOpen || qpA.v > 0.005f) qp_draw(qpDrawAt[0], qpDrawAt[1]); /* the faces held up over the profile button */
  if (tb) side_draw(cy, r); /* a tablet: its sidebar, over all of it */
}
static void ptr_tick(void); static void kf_tick(void); static void ptr_finger(int type, float nx, float ny, unsigned ts);
void phone_tick(float dt) { phDt = dt; frameNo++; ph_native_field_frame(); ph_island_frame(); img_near_sizes(ph_tablet_seen()); /* (a tablet, or one in a narrow window now: turned or resized, its pictures' other sizes stand in while the new ones load; never a phone) */
  { extern int player_from_preview(void); extern int player_to_preview(int anim); int pplat_held(void); static int seenSide, wasFrom; static double upAt; int from = player_from_preview();
    if (from != wasFrom) { wasFrom = from; seenSide = 0; upAt = 0; }
    if (from && !padPl && frameNo % 6 == 0) { int h = pplat_held(); if (h == 0) { seenSide = 1; upAt = 0; } else if (h == 1 && seenSide) { if (!upAt) upAt = app_now(); else if (app_now() - upAt > 0.35) { upAt = 0; player_to_preview(1); } } else upAt = 0; } } /* a channel from the page's preview, the phone turned upright again: back into the preview (an iPad plays on upright) */
  { int pplat_fullscreen_on(void); void pplat_fullscreen(int on); extern int player_shown(void); static double offAt; if (pplat_fullscreen_on() && !player_shown()) { if (!offAt) offAt = app_now(); else if (app_now() - offAt > 0.4) { fprintf(stderr, "[phone] sideways with no player: upright again\n"); pplat_fullscreen(0); offAt = 0; } } else offAt = 0; } /* (sideways belongs to the player alone: whatever asked for it, no player, the phone turns freely again) */
  { static int told; if (sb_session_lost() && !told && app_splash_done && !player_shown() && SCR != SCR_LOGIN) { told = 1; toast(ph_td("Signed out on this phone: sign in again", "Signed out on this iPad: sign in again"), 3200, NULL); app_go(SCR_LOGIN, NULL, 0); } if (!sb_session_lost()) told = 0; } /* (the account dropped this sign-in: Continue Watching and the Library stop syncing until it is back) */ { int pplat_take_open_downloads(void); static int want; if (frameNo % 4 == 0 && pplat_take_open_downloads()) want = 1; if (want && app_splash_done && !player_shown()) { want = 0; ph_sheet_close(); if (SCR != SCR_DISC) app_go(SCR_DISC, NULL, 1); } } /* (its notification tapped: straight to Downloads, as soon as the app is up) */ { void ph_leave_tick(void); ph_leave_tick(); } if (frameNo == 3) { void pplat_first_frame(void); pplat_first_frame(); } /* (two frames of its own drawn: Android's cover over them can go) */ ph_dl_tick(); back_tick(); tab_tick(); hold_tick(); { extern float app_hold_progress(void); float hp = app_hold_progress(); if (hp > 0) ph_hold_feel(hp); } /* a card held: its ticks */ cur ^= 1; nDrag[cur] = 0; dragFloor[cur] = 0; nScrub[cur] = 0;
  ptr_tick(); kf_tick();
  if (F.down && !F.drag && !F.pressed && !F.caught && app_now() - F.t0 >= HOLD_AFTER) { F.pressed = 1; if (sheet || app_overlay || (!in_bar(F.y0) && !sideShown)) app_pointer_button(1, F.x, F.y); }
  if (F.down && F.rc && F.pressed && !F.rcSkip) { extern void app_hold_skip(void); F.rcSkip = 1; F.rcFrame = (unsigned)frameNo; app_hold_skip(); } /* a right-click: the card's menu at once */
  if (PT.rcUp && (!F.down || F.drag || F.caught || (F.rcSkip && (ph_sheet_on() || (unsigned)frameNo - F.rcFrame >= 6)))) { PT.rcUp = 0; PT.btn = 0; if (F.down) { extern void app_pointer_cancel_act(void); app_pointer_cancel_act(); F.moved = 99; ptr_finger(SDL_FINGERUP, PT.nx, PT.ny, SDL_GetTicks()); } } /* (let go at once: once its menu is up; on a button, nothing) */ /* (on the bar, its row of choices or the mini player: the page under them never held) */ /* a finger that rests: OK held */
  if (app_now() - insAt < 1.5 || !(frameNo % 30)) { static int n; if (!(n++ % 6) || app_now() - insAt >= 1.5) { float t, b; pplat_insets(&t, &b); insT0 = t / pxPerUnit; INS_B = b / pxPerUnit; } } INS_T = insT0 + top_room(); /* after a turn the system bars come back a moment later */ /* (a tablet: its top bar's room under them, every frame: it follows the size, the page, the mini player) */
  keyboard_tick(); cast_pump();
}

/* ---- playing: the connected TV first ---- */
/* another app plays it (Settings > Playback > External player): a link as it is; a torrent through the engine, which
   serves its file on the phone's own address (other apps reach it too) */
int ph_ext_player_on(void) { return store_get("extPlayer", "")[0] != 0; }
static char extTitle[300]; static int extTok;
static void ext_p2p(void *ud, const char *url, const char *err, uint64_t size) { (void)size; if ((int)(intptr_t)ud != extTok) return;
  if (!url) { toast(err && *err ? err : T("No peers found for this torrent"), 2600, NULL); return; }
  const char *pk = store_get("extPlayer", ""); if (!pplat_open_external_with(url, extTitle, strcmp(pk, "ask") ? pk : "")) toast(ph_td("No video player app on this phone.", "No video player app on this iPad."), 2600, NULL); }
void ph_play_external(const Stream *s, const char *title) { const char *pk = store_get("extPlayer", ""); if (!strcmp(pk, "ask")) pk = "";
  snprintf(extTitle, sizeof extTitle, "%s", title ? title : "");
  if (s->p2p) { if (!p2p_available()) { toast(T("Torrents play in the app, not in another one."), 2600, NULL); return; } p2p_player_closed(); extTok++; p2p_resolve(s->url, ext_p2p, (void *)(intptr_t)extTok); toast(T("Finding peers\xe2\x80\xa6"), 2400, NULL); return; }
  if (strncmp(s->url, "http", 4)) { toast(T("This stream plays in the app only"), 2400, NULL); return; }
  if (!pplat_open_external_with(s->url, extTitle, pk)) toast(ph_td("No video player app on this phone.", "No video player app on this iPad."), 2600, NULL); }
static void (*tvPlay)(const Stream *s, const char *type, const char *id, const char *vid, int fromStart);
static void phone_play(const Stream *s, const char *type, const char *id, const char *vid, int fromStart) {
  if (cast_connected() && s->url[0] && cast_play(s, type, id, vid, fromStart ? 0 : -1)) return;
  if (ph_ext_player_on() && (s->p2p || !strncmp(s->url, "http", 4))) { char t[300]; const cJSON *m = sb_meta_cached(type, id); int se = 0, ep = 0; const char *c = vid ? strchr(vid, ':') : NULL; /* the External player setting: that app plays it */
    if (c && sscanf(c, ":%d:%d", &se, &ep) == 2) snprintf(t, sizeof t, "%s  S%d E%d", js_str(m, "name", ""), se, ep); else snprintf(t, sizeof t, "%s", js_str(m, "name", ""));
    sb_remember_stream(id, vid, s); ph_play_external(s, t); return; }
  if (s->p2p && !p2p_available()) { toast(T("Torrents play on a TV for now: pick one with the TV button."), 3000, NULL); return; } /* no engine in this build */
  if (tvPlay) tvPlay(s, type, id, vid, fromStart);
}
void phone_register(void) {
  app_register(SCR_LOGIN, &phLogin); app_register(SCR_HOME, &phHome); app_register(SCR_DISC, &phDl); /* (the slot Discover had: Downloads) */ app_register(SCR_LIB, &phLib);
  app_register(SCR_DETAIL, &phDetail); { extern Screen simScreen; app_register(SCR_SIM, &simScreen); } app_register(SCR_SEARCH, &phSearch); app_register(SCR_SET, &phSet); { extern Screen phLive; app_register(SCR_LIVE, &phLive); } app_card_menu_hook = ph_menu_show;
  tvPlay = app_play_hook; app_play_hook = phone_play; cast_init(); /* (previews: the same on mobile data as on Wi-Fi; Settings says they use more data) */ { extern int prev_available(void); prev_available(); } /* (the preview library looked for at start: Settings' Previews row never comes in under a page being swiped) */
}


/* the bar at the top of a page, once it has moved: the same glass as the bottom bar, from the screen's edge down, fading
   in with the scroll (k 0..1); its lower edge melts into the page */
__attribute__((weak)) int pplat_top_island(void) { return 0; }
/* Taste's marks, each its colour on a phone: Love red, Like green, Not for me orange */
uint32_t ph_mark_colour(int m) { return m == 3 ? RGB(0xF2, 0x3B, 0x55) : m == 2 ? RGB(0x2F, 0xC2, 0x6B) : m == 1 ? RGB(0xF5, 0x8C, 0x24) : WHITE_A(230); } /* (TASTE_LOVE 3, TASTE_LIKE 2, TASTE_NO 1) */
/* a mark set or taken away: "Loved", "Liked", "Not for me" or "Love removed", its sign popping in (core/app.c toast) */
void ph_mark_toast(int was, int now) { extern const char *taste_mark_name(int m); int m = now ? now : was; if (m < 1 || m > 3) return; char msg[120], key[4] = { 3, (char)('0' + m), now ? 0 : 'r', 0 };
  if (now) snprintf(msg, sizeof msg, "%s", now == 3 ? T("Loved") : now == 2 ? T("Liked") : taste_mark_name(now)); else snprintf(msg, sizeof msg, T("%s removed"), taste_mark_name(was));
  toast(msg, 1700, key); }
int ph_island_pages(void) { return 0; } /* (the user, 2026-11-24: only films' and shows' titles go in the island; Library, Downloads, Settings and the other pages keep their pill under it) */
int ph_island_title(void) { return pplat_top_island() && SB_H > SB_W && !ph_tablet(); } /* the page's name held by the Dynamic Island (upright iPhone with one); a notch or none: the glass pill */ /* the phone has a Dynamic Island (iOS answers; elsewhere: no) */
void phone_top_glass(float h, float k) {
  /* an iPhone with a Dynamic Island: nothing on top, the page runs up under it (the user's call, 2026-11-19); only what is
     under the top is grabbed, for the names' pills. Elsewhere (2026-11-20, the user's later call): no blur on top either, a faint shade behind the clock */
  if (pplat_top_island()) { if (k > 0.01f) { needGm = 1; gmLight = 1; int c = colOn; col_off(); glass_band(0, h + 104); if (c) col_on(); } return; }
  /* no blur drawn on top (the user's call, 2026-11-20): only the page under the top's pills grabbed, for their liquid
     glass, and a faint shade behind the clock so it reads on any picture */
  if (k <= 0.01f) return; needGm = 1; gmLight = 1; { int c = colOn; col_off(); glass_band(0, h + 104); if (c) col_on(); } /* (a pane: the whole screen's band, as its glass reads it) */ /* (the strip only as tall as the pills reach; its sharp backdrop light: half the pixels, two passes (the bar's full one here cost 5-8 frames a second)) */
  gfx_rrect_v(0, 0, SB_W, INS_T + 30, 0, BLACK_A((int)(60 * k)), BLACK_A(0)); }

/* ---- a mouse or a trackpad: the pointer (an iPad with a Magic Keyboard or a mouse, an iPhone with one, the Mac
   preview). Over a page it lights what it is over (a lift and a little light, never a glow: ph_hover); a click is a
   tap, held still a hold, dragged a finger's drag (sliders, the seek bar, Arrange rows); the right button (a two-finger
   click, a control-click) is a hold at once: the card's menu; the wheel and two fingers on a trackpad scroll what is
   under it with the phone's own glide. A finger on the glass puts the light away, the pointer moved brings it back.
   The TV's Magic Remote is another path (core/app.c); none of this is in a TV build ---- */
static void ptr_finger(int type, float nx, float ny, unsigned ts) { SDL_Event f; memset(&f, 0, sizeof f); f.type = type; f.tfinger.fingerId = 1; f.tfinger.x = nx; f.tfinger.y = ny; f.tfinger.timestamp = ts; finger_in(&f); }
int ph_pointer(float *x, float *y) { *x = PT.x; *y = PT.y; return PT.on; }
void phone_mouse(int type, int button, float nx, float ny, unsigned ts, int ctrl) {
  float x = (ph_rtl_mirror() ? 1 - nx : nx) * SB_W, y = ny * SB_H; double now = app_now(); int film = player_shown() && app_overlay != &sheetHost;
  if (type == 3) { void pplat_pointer_cursor(int hand); pplat_pointer_cursor(0); if (!PT.btn) PT.on = 0; return; } /* (out of the window: nothing lit) */
  if (type == 0) { float d = hypotf(x - PT.x, y - PT.y); PT.x = x; PT.y = y; PT.nx = nx; PT.ny = ny;
    if (d > 0.5f) { if (d > 3) kbRing = 0; PT.on = 1; PT.at = now; extern void app_touch(void); app_touch(); }
    if (PT.btn && !PT.rcUp) ptr_finger(SDL_FINGERMOTION, nx, ny, ts); /* dragged: a finger's drag */
    else if (!PT.btn && film && d > 0.5f) { extern void phone_player_pointer(float x, float y); phone_player_pointer(x, y); } /* the film: the controls come */
    return; }
  int right = button == SDL_BUTTON_RIGHT || (button == SDL_BUTTON_LEFT && ctrl);
  if (type == 1) { if (button != SDL_BUTTON_LEFT && button != SDL_BUTTON_RIGHT) return; if (PT.btn || F.down) return; /* (one at a time: a finger down already, or the other button) */
    PT.x = x; PT.y = y; PT.nx = nx; PT.ny = ny; PT.on = 1; PT.at = now; kbRing = 0;
    if (right && film) return; /* (a film has no menu) */
    PT.btn = right ? 3 : 1; PT.rcUp = 0; ptr_finger(SDL_FINGERDOWN, nx, ny, ts);
    if (right) { if (F.down) { F.rc = 1; F.t0 -= HOLD_AFTER; } else PT.btn = 0; } return; } /* (the right button: held already, its menu comes at once) */
  if (type == 2) { if (!PT.btn || PT.rcUp) return; if (PT.btn == 1 && button != SDL_BUTTON_LEFT) return; if (PT.btn == 3 && button != SDL_BUTTON_LEFT && button != SDL_BUTTON_RIGHT) return;
    PT.nx = nx; PT.ny = ny; if (PT.btn == 3 && F.down && F.rc) { PT.rcUp = 1; return; } /* (let go in phone_tick, once the menu is up) */
    PT.btn = 0; ptr_finger(SDL_FINGERUP, nx, ny, ts); }
}
/* what the pointer is over: the smallest box asking that holds it and is (most of) the topmost thing there, as the
   last frame left it; its light eases in, the one it left eases out */
static SbRect hovCur, hovOld, hovCand, hovHit; static float hovA, hovOldA; static int hovCandOn, hovHitOn;
static int box_same(SbRect a, float x, float y, float w, float h) { return a.w > 0 && fabsf(x - a.x) < 2 && fabsf(y - a.y) < 2 && fabsf(w - a.w) < 2 && fabsf(h - a.h) < 2; }
static int hover_live(void) { return PT.on && !PT.btn && !F.down && !kbRing && (!player_shown() || app_overlay == &sheetHost); }
float ph_hover(float x, float y, float w, float h) { if (phGhost || phOut || (hovA <= 0 && hovOldA <= 0 && !hovHitOn)) return 0; scr_rect(&x, &y, &w, &h);
  if (hover_live() && hovHitOn && inside(PT.x, PT.y, x, y, w, h) && !(sheetShown && !sheetDrawing) && !(sideShown && !sideDrawing) && !(in_bar(PT.y) && !barDrawing && !sheet && !app_overlay)) {
    float ix = fminf(x + w, hovHit.x + hovHit.w) - fmaxf(x, hovHit.x), iy = fminf(y + h, hovHit.y + hovHit.h) - fmaxf(y, hovHit.y);
    if (ix > 0 && iy > 0 && ix * iy >= 0.55f * fmaxf(w * h, hovHit.w * hovHit.h) && (!hovCandOn || w * h < hovCand.w * hovCand.h)) { hovCand = rect(x, y, w, h); hovCandOn = 1; } }
  float e; if (box_same(hovCur, x, y, w, h)) e = hovA; else if (box_same(hovOld, x, y, w, h)) e = hovOldA; else return 0; return e * e * (3 - 2 * e); }
float phHv; /* the last press_hv's pointer light (0 while pressed): a card's lift reads it */
float press_hv(float x, float y, float w, float h) { float p = press_k(x, y, w, h); if (p > 0) { phHv = 0; return p; } phHv = ph_hover(x, y, w, h); return 0.4f * phHv; }
static void ptr_tick(void) { const Hit *t = hover_live() ? hit_at(PT.x, PT.y) : NULL; hovHitOn = t && !t->shield && (t->focus || t->act) && t->act != dim_act && t->w * t->h < SB_W * SB_H * 0.6f; if (hovHitOn) hovHit = rect(t->x, t->y, t->w, t->h); /* (the last frame's: drawn whole) */
  if (hovCandOn) { int same = hovCur.w > 0 && fabsf(hovCand.w - hovCur.w) < 2 && fabsf(hovCand.h - hovCur.h) < 2 && fabsf(hovCand.x - hovCur.x) < hovCur.w * 0.3f && fabsf(hovCand.y - hovCur.y) < hovCur.h * 0.3f; /* (the same one, moved by a scroll under a still pointer) */
    if (same) hovCur = hovCand; else { hovOld = hovCur; hovOldA = hovA; hovCur = hovCand; hovA = 0; } }
  else if (hovCur.w > 0) { hovOld = hovCur; hovOldA = hovA; hovCur.w = 0; hovA = 0; }
  hovCandOn = 0; if (hovCur.w > 0) hovA = fminf(1, hovA + phDt / 0.14f); hovOldA = fmaxf(0, hovOldA - phDt / 0.22f); if (hovOldA <= 0) hovOld.w = 0;
  { void pplat_pointer_cursor(int hand); int ph = hovHitOn;
    if (player_shown() && app_overlay != &sheetHost) { extern int phone_player_hover(float x, float y); ph = phone_player_hover(PT.x, PT.y); }
    pplat_pointer_cursor(hover_live() && ph); }
  { void pplat_pointer_hide(int hide); static int was; int hide = 0; if (player_shown() && app_overlay != &sheetHost) { extern int phone_player_pointer_hidden(void); hide = phone_player_pointer_hidden(); } if (hide != was) { was = hide; pplat_pointer_hide(hide); fprintf(stderr, "[pointer] %s\n", hide ? "hidden over the film" : "shown"); } } } /* (iOS's own pointer: away only over a film playing with its controls away) */
__attribute__((weak)) void pplat_pointer_hide(int hide) { (void)hide; }
__attribute__((weak)) void pplat_pointer_cursor(int hand) { (void)hand; }
__attribute__((weak)) int pplat_wheel_precise(void) { return 0; }
__attribute__((weak)) int pplat_wheel_phase(void)   { return 0; }
__attribute__((weak)) unsigned pplat_wheel_seq(void) { return 0; }
/* the wheel, two fingers on a trackpad: what is under the pointer moves (the innermost list that goes that way; a sheet
   up, only its own), eased in; a mouse's notch a step, a trackpad's stream as it comes, its glide after it (the Mac's
   own momentum comes as more of the stream) */
#ifdef SB_IOS
#define WHEEL_PT 4.0f  /* (GameController's scroll values: points, it seems; unproven on an iPad) */
#else
#define WHEEL_PT 10.0f /* (the Mac's: a tenth of a point's scroll) */
#endif
void phone_wheel(float nx, float ny, float dx, float dy, int shift) {
  float x = (ph_rtl_mirror() ? 1 - nx : nx) * SB_W, y = ny * SB_H; double now = app_now(); PT.x = x; PT.y = y; PT.nx = nx; PT.ny = ny; PT.on = 1; PT.at = now; kbRing = 0;
  if (player_shown() && app_overlay != &sheetHost) return; if (F.down) return; /* (a finger or a drag has the page) */
  if (shift && dx == 0) { dx = -dy; dy = 0; } /* shift + the wheel: sideways (a row) */
#ifdef SB_MACOS
  int precise = pplat_wheel_precise(), phase = pplat_wheel_phase();
  unsigned seq = pplat_wheel_seq();
  static int lockAxis = -1; static double lockAt; static unsigned lastSeq = 0;
  if (!precise || phase == 1 || seq != lastSeq || now - lockAt > 0.18) { lockAxis = -1; lastSeq = seq; }
  int axis;
  if (precise && (fabsf(dx) > 1e-4f || fabsf(dy) > 1e-4f)) {
    if (lockAxis < 0) lockAxis = fabsf(dx) > fabsf(dy) * 1.15f ? 0 : 1;
    axis = lockAxis;
    lockAt = now;
  } else {
    axis = fabsf(dx) > fabsf(dy) ? 0 : 1;
  }
  static double lastAt;
  int notch = !precise && ((fabsf(dy) >= 1 && fabsf(dy - roundf(dy)) < 1e-4f && dx == 0) || (fabsf(dx) >= 1 && fabsf(dx - roundf(dx)) < 1e-4f && dy == 0));
  if (now - lastAt < 0.05) notch = 0;
  lastAt = now;
  float u = pplat_density() / (pxPerUnit > 0 ? pxPerUnit : 1), k = (notch ? 7 : 1) * WHEEL_PT * u;
  float d = axis ? -dy * k : dx * k; if (d == 0) return;
  Scroll *s = NULL; int sAxis = axis;
  for (int pass = 0; pass < 2 && !s; pass++) for (int i = nDrag[cur] - 1; i >= (sheet ? dragFloor[cur] : 0); i--) { DragR *r = &drags[cur][i]; if (r->pull || r->s->free || !inside(x, y, r->x, r->y, r->w, r->h)) continue;
    if (pass == 0 ? r->axis == axis : (axis == 1 && r->axis == 0 && r->s->max > 0)) { s = r->s; sAxis = r->axis; break; } }
  if (!s) return; if (sAxis == 0 && app_rtl()) d = -d;
  s->wRaw += d;
  float smax = s->max > 0 ? s->max : 0;
  if (precise) {
    if (phase == 1) { s->vel = 0; s->wq = 0; s->toTop = 0; s->wAt = 0; s->wn = 0; s->wv = 0; }
    if (smax <= 0) { s->wq = 0; s->vel = 0; return; }
    float to = clampf(s->pos + d, 0, smax);
    s->pos = to; s->wq = 0; s->vel = 0; s->toTop = 0; s->wAt = 0; s->wn = 0; s->wv = 0;
    return;
  }
  float to = clampf(s->pos + s->wq + d, 0, smax); d = to - s->pos - s->wq; if (fabsf(d) < 0.01f) return;
  s->wq += d; s->vel = 0; s->toTop = 0;
#else
  static double lastAt; int notch = (fabsf(dy) >= 1 && fabsf(dy - roundf(dy)) < 1e-4f && dx == 0) || (fabsf(dx) >= 1 && fabsf(dx - roundf(dx)) < 1e-4f && dy == 0); if (now - lastAt < 0.05) notch = 0; lastAt = now; /* (a mouse's click of the wheel: whole steps, apart) */
  float u = pplat_density() / (pxPerUnit > 0 ? pxPerUnit : 1), k = (notch ? 7 : 1) * WHEEL_PT * u; /* (points into units) */
  int axis = fabsf(dx) > fabsf(dy) ? 0 : 1; float d = axis ? -dy * k : dx * k; if (d == 0) return;
  Scroll *s = NULL; int sAxis = axis;
  for (int pass = 0; pass < 2 && !s; pass++) for (int i = nDrag[cur] - 1; i >= (sheet ? dragFloor[cur] : 0); i--) { DragR *r = &drags[cur][i]; if (r->pull || r->s->free || !inside(x, y, r->x, r->y, r->w, r->h)) continue;
    if (pass == 0 ? r->axis == axis : (axis == 1 && r->axis == 0 && r->s->max > 0)) { s = r->s; sAxis = r->axis; break; } } /* (a plain wheel over a list that only goes sideways: it moves that) */
  if (!s) return; if (sAxis == 0 && app_rtl()) d = -d;
  s->wRaw += d;
  float smax = s->max > 0 ? s->max : 0;
  float to = clampf(s->pos + s->wq + d, 0, smax); d = to - s->pos - s->wq; if (fabsf(d) < 0.01f) return;
  double gap = s->wAt > 0 ? now - s->wAt : 1; s->wn = gap < 0.07 ? s->wn + 1 : 1; float v = gap > 0.002 && gap < 0.07 ? (float)(d / gap) : 0; s->wv = s->wn > 1 ? s->wv * 0.5f + v * 0.5f : 0; s->wAt = now;
  s->wq += d; s->vel = 0; s->toTop = 0;
#endif
}

/* ---- a hardware keyboard (an iPad's, the Mac preview's): the app's shortcuts (⌘F search, ⌘1-4 the places, ⌘,
   Settings, ⌘W closes, Esc goes back), the player's own keys (player_phone.c), and a focus ring the arrows and Tab
   move through what can be tapped (rows, posters, buttons), as the TV's: hidden until a key is used, gone with a
   touch or the pointer; Return or Space opens what it is on, the page scrolling it into sight ---- */
extern int app_can_back(void);
static struct { Hit h; int on, pend; SbRect r, g; float ga; double seenAt, pendAt; unsigned selfAt; } KF; /* g: where the ring is drawn (gliding to r) */
static int kf_ok(const Hit *h) { if (h->shield || (!h->focus && !h->act) || h->act == dim_act || h->act == side_close) return 0; if (h->w < 16 || h->h < 16 || h->w * h->h > SB_W * SB_H * 0.5f) return 0;
  float cx = h->x + h->w / 2, cy = h->y + h->h / 2; if (cx < 0 || cx > SB_W || cy < 0 || cy > SB_H) return 0;
  const float fx[5] = { 0.5f, 0.2f, 0.8f, 0.2f, 0.8f }, fy[5] = { 0.5f, 0.25f, 0.25f, 0.75f, 0.75f }; /* (seen: the topmost thing at its middle or near a corner) */
  for (int i = 0; i < 5; i++) { float px = h->x + h->w * fx[i], py = h->y + h->h * fy[i]; if (px < 0 || px >= SB_W || py < 0 || py >= SB_H) continue; if (hit_at(px, py) == h) return 1; } return 0; }
static int kf_list(const Hit **out, int max) { int n = 0; for (int i = 0; i < hit_count() && n < max; i++) { const Hit *h = hit_get(i); if (kf_ok(h)) out[n++] = h; } return n; }
static int kf_same_place(const Hit *h) { return fabsf(h->x - KF.r.x) < 4 && fabsf(h->y - KF.r.y) < 4 && fabsf(h->w - KF.r.w) < 4 && fabsf(h->h - KF.r.h) < 4; } /* (the same place: a spotlight that moved on to its next title is still the one focused) */
static int kf_find(const Hit **c, int n) { int best = -1; float bd = 1e9f; if (!KF.on) return -1; for (int i = 0; i < n; i++) if (hit_same(c[i], &KF.h)) { float d = fabsf(c[i]->x - KF.r.x) + fabsf(c[i]->y - KF.r.y); if (d < bd) { bd = d; best = i; } }
  if (best < 0) for (int i = 0; i < n; i++) if (kf_same_place(c[i])) { KF.h = *c[i]; return i; } return best; }
static void kf_reveal(SbRect r) { float cx = r.x + r.w / 2, cy = r.y + r.h / 2; int done[2] = { 0, 0 }; /* the lists it is in scroll it into sight */
  for (int i = nDrag[cur] - 1; i >= (sheet ? dragFloor[cur] : 0); i--) { DragR *d = &drags[cur][i]; int ax = d->axis; if (done[ax] || d->pull || d->s->free || !inside(cx, cy, d->x, d->y, d->w, d->h)) continue; done[ax] = 1; if (d->s->max <= 0) continue;
    float lo, hi, a0, a1, m; if (ax) { lo = fmaxf(d->y, ph_tablet() ? barBot : INS_T + 70); hi = fminf(d->y + d->h, ph_tablet() ? SB_H - INS_B : barTop); a0 = r.y; a1 = r.y + r.h; m = 24; } else { lo = d->x + PAD; hi = d->x + d->w - PAD; a0 = r.x; a1 = r.x + r.w; m = 0; }
    float dd = 0; if (a1 - a0 > hi - lo || a0 < lo) dd = a0 - lo - m; else if (a1 > hi) dd = a1 - hi + m; if (fabsf(dd) < 1) continue; if (!ax && app_rtl()) dd = -dd;
    scroll_to(d->s, clampf(d->s->pos + dd, 0, d->s->max)); } }
static void kf_set(const Hit *h) { KF.h = *h; KF.r = rect(h->x, h->y, h->w, h->h); KF.on = 1; KF.seenAt = app_now(); kbRing = 1; PT.on = 0; kf_reveal(KF.r); if (h->focus) h->focus(h->a, h->b); }
static float kf_score(SbRect a, const Hit *b, int dir) { float ax = a.x + a.w / 2, ay = a.y + a.h / 2, bx = b->x + b->w / 2, by = b->y + b->h / 2, gap, side, ov; /* (how far that way, and how far off the line: -1 not that way) */
  if (dir < 2) { if ((dir == 1 ? bx - ax : ax - bx) < 4) return -1; gap = dir == 1 ? b->x - (a.x + a.w) : a.x - (b->x + b->w); ov = fminf(a.y + a.h, b->y + b->h) - fmaxf(a.y, b->y); side = fabsf(by - ay); return fmaxf(gap, 0) + (ov > 0 ? side * 0.3f : side * 2.5f + 400); }
  if ((dir == 3 ? by - ay : ay - by) < 4) return -1; gap = dir == 3 ? b->y - (a.y + a.h) : a.y - (b->y + b->h); ov = fminf(a.x + a.w, b->x + b->w) - fmaxf(a.x, b->x); side = fabsf(bx - ax); return fmaxf(gap, 0) + (ov > 0 ? side * 0.3f : side * 1.2f + 200); }
static int kf_nudge(int dir) { int axis = dir < 2 ? 0 : 1; float cx = KF.r.x + KF.r.w / 2, cy = KF.r.y + KF.r.h / 2; /* nothing more that way on screen: the list it is in moves on, and the ring follows once more shows */
  for (int i = nDrag[cur] - 1; i >= (sheet ? dragFloor[cur] : 0); i--) { DragR *d = &drags[cur][i]; if (d->axis != axis || d->pull || d->s->free || !inside(cx, cy, d->x, d->y, d->w, d->h)) continue;
    float sg = dir == 1 || dir == 3 ? 1 : -1; if (!axis && app_rtl()) sg = -sg; float to = clampf(d->s->pos + sg * (axis ? d->h : d->w) * 0.6f, 0, d->s->max); if (fabsf(to - d->s->pos) < 1) return 0;
    scroll_to(d->s, to); KF.pend = dir + 1; KF.pendAt = app_now(); return 1; } return 0; }
static int kf_move(int dir, int quiet) { /* dir 0 left, 1 right, 2 up, 3 down, 4 Tab, 5 Shift-Tab */
  const Hit *c[256]; int n = kf_list(c, 256); if (!n) return 0; int at = kf_find(c, n);
  if (at < 0 || !kbRing) { if (quiet) return 0; if (at >= 0) { kbRing = 1; PT.on = 0; return 1; } /* (the first key shows where it is) */
    float top = ph_tablet() ? barBot : INS_T + 40, bot = ph_tablet() ? SB_H : barTop; int b = -1; float bs = 1e9f; /* none yet: the first thing of the page (under the bar), else the first of all */
    for (int pass = 0; pass < 2 && b < 0; pass++) for (int i = 0; i < n; i++) { float cy = c[i]->y + c[i]->h / 2; if (pass == 0 && (cy < top || cy > bot)) continue; float sc = c[i]->y * 3 + c[i]->x; if (sc < bs) { bs = sc; b = i; } }
    if (b >= 0) kf_set(c[b]); return 1; }
  if (ph_rtl_mirror() && dir < 2) dir ^= 1;
  if (dir >= 4) { /* Tab: in reading order, round again at the end */
    int o[256]; for (int i = 0; i < n; i++) o[i] = i; for (int i = 1; i < n; i++) for (int j = i; j > 0; j--) { const Hit *p = c[o[j - 1]], *q = c[o[j]]; int bp = (int)((p->y + p->h / 2) / 60), bq = (int)((q->y + q->h / 2) / 60); if (bq < bp || (bq == bp && q->x < p->x)) { int t = o[j]; o[j] = o[j - 1]; o[j - 1] = t; } else break; }
    int k = 0; for (int i = 0; i < n; i++) if (o[i] == at) k = i; kf_set(c[o[(k + (dir == 4 ? 1 : n - 1)) % n]]); return 1; }
  int b = -1; float bs = 1e9f; for (int i = 0; i < n; i++) { if (i == at) continue; float sc = kf_score(KF.r, c[i], dir); if (sc >= 0 && sc < bs) { bs = sc; b = i; } }
  if (b >= 0 && bs < 900) { KF.pend = 0; kf_set(c[b]); return 1; }
  if (!quiet && kf_nudge(dir)) return 1; if (b >= 0 && !quiet) { kf_set(c[b]); return 1; } return 0; }
static void kf_tick(void) { if (KF.pend && kbRing && app_now() - KF.pendAt > 0.1) { if (kf_move(KF.pend - 1, 1) || app_now() - KF.pendAt > 0.7) KF.pend = 0; } } /* (scrolled for more: the next one once it shows) */
static int kf_activate(void) { const Hit *c[256]; int n = kf_list(c, 256), at = kf_find(c, n); if (at < 0) return 0; Hit h = *c[at]; /* (a copy: what it does may change the list) */
  if (h.act) h.act(h.a, h.b); else if (h.focus) { h.focus(h.a, h.b); app_key(K_OK, 1, 0); app_key(K_OK, 0, 0); } return 1; }
int ph_kb_focus(float x, float y, float w, float h) { if (!kbRing || !KF.on || phGhost || phOut) return 0; scr_rect(&x, &y, &w, &h);
  if (fabsf(w - KF.r.w) < 3 && fabsf(h - KF.r.h) < 3 && fabsf(x - KF.r.x) < w * 0.4f && fabsf(y - KF.r.y) < h * 0.4f) { KF.selfAt = (unsigned)frameNo; return 1; } return 0; }
void phone_ring_draw(void) {
  if (!kbRing || !KF.on || player_shown()) { KF.ga = 0; return; }
  const Hit *best = NULL; float bd = 1e9f; for (int i = 0; i < hit_count(); i++) { const Hit *h = hit_get(i); if (!hit_same(h, &KF.h)) continue; float d = fabsf(h->x - KF.r.x) + fabsf(h->y - KF.r.y) + fabsf(h->w - KF.r.w) + fabsf(h->h - KF.r.h); if (d < bd) { bd = d; best = h; } }
  if (!best) for (int i = 0; i < hit_count(); i++) { const Hit *h = hit_get(i); if (!h->shield && kf_same_place(h)) { KF.h = *h; best = h; break; } }
  if (!best) { if (app_now() - KF.seenAt > 0.6) KF.on = 0; return; } /* (gone from the page: the next key starts again on the new one) */
  KF.seenAt = app_now(); KF.r = rect(best->x, best->y, best->w, best->h);
  if (KF.ga <= 0) KF.g = KF.r; else { float k = clampf(phDt * 18, 0, 1); KF.g.x += (KF.r.x - KF.g.x) * k; KF.g.y += (KF.r.y - KF.g.y) * k; KF.g.w += (KF.r.w - KF.g.w) * k; KF.g.h += (KF.r.h - KF.g.h) * k; } /* (it glides to the next one) */
  KF.ga = fminf(1, KF.ga + phDt * 8); if (KF.selfAt == (unsigned)frameNo) return; /* (a card: its own lift and ring, as on the TV) */
  float x = KF.g.x, y = KF.g.y, w = KF.g.w, h = KF.g.h, rr = fabsf(w - h) < 6 ? fminf(w, h) / 2 : h <= 110 && w <= h * 2.8f ? h / 2 : 18, o = 5;
  gfx_ring(x - o, y - o, w + 2 * o, h + 2 * o, rr + o, 3, col_alpha(col_mix(ACC2 | 0xff000000u, 0xffffffffu, 0.5f), 0.95f * KF.ga)); }
static void key_back(void) { /* Esc: what is open closes, else one step back (Home: to its top, never the exit question) */
  if (sideOpen) { side_close(0, 0); return; } if (qpOpen) { qp_close(0, 0); return; }
  if (!app_overlay && !sheet && SCR == SCR_HOME && !app_can_back()) {
#ifdef SB_MACOS
    extern int macos_is_native_fullscreen(void);
    extern void macos_toggle_fullscreen(void);
    if (macos_is_native_fullscreen()) { macos_toggle_fullscreen(); return; }
#endif
    if (screens[SCR] && screens[SCR]->key) screens[SCR]->key(K_BACK);
    return;
  }
  app_key(K_BACK, 1, 0); app_key(K_BACK, 0, 0); }
static int key_down(SDL_Keycode sy, int cmd, int sh, int other, int rep) {
  extern Screen searchLayer; int film = player_shown() && app_overlay != &sheetHost, edit = ph_editing(), app = SCR != SCR_LOGIN && app_splash_done && (!app_overlay || app_overlay == &sheetHost || app_overlay == &searchLayer); /* (Who's watching, the sign-in: no places to go to) */
#ifdef SB_MACOS
  if (cmd && sy == SDLK_q && !rep) { app_quit(); return 1; }
  if (cmd && other && sy == SDLK_f && !rep) { extern void macos_toggle_fullscreen(void); macos_toggle_fullscreen(); return 1; }
#endif
  if (cmd && edit && (sy == SDLK_a || sy == SDLK_c || sy == SDLK_x || sy == SDLK_v)) { extern int ted_cmd(SDL_Keycode); if (ted_cmd(sy)) return 1; }
  if (cmd) { if (sy == SDLK_w) { if (rep) return 1; if (film) { extern void player_back(void); extern void phone_player_panel_close(void); phone_player_panel_close(); player_back(); return 1; } /* ⌘W: the film, the sheet, the search, the page closes */
      if (sideOpen) side_close(0, 0); else if (qpOpen) qp_close(0, 0); else if (sheet) ph_sheet_close(); else if (ph_search_on()) ph_search_close(); else if (app_overlay || app_can_back()) key_back(); return 1; }
    if (film || !app || rep) return sy == SDLK_f || sy == SDLK_COMMA || (sy >= SDLK_1 && sy <= SDLK_4); /* (the film first: the places wait) */
    if (sy == SDLK_f) { if (sideOpen) side_close(0, 0); tab_act(3, 0); return 1; } /* search: its field, typing */
    if (sy >= SDLK_1 && sy <= SDLK_4) { if (sideOpen) side_close(0, 0); tab_set((int)(sy - SDLK_1), 0); return 1; }
    if (sy == SDLK_COMMA) { if (sideOpen) side_close(0, 0); if (ph_search_on()) ph_search_close(); if (SCR != SCR_SET) { ph_sheet_close(); app_go(SCR_SET, NULL, 0); } return 1; }
    if (sy == SDLK_LEFTBRACKET) { key_back(); return 1; } return 0; }
  if (film) { extern int phone_player_hwkey(int sym, int shift);
    if (sy == SDLK_ESCAPE) {
      if (!rep) {
#ifdef SB_MACOS
        extern int phone_player_back(void);
        extern int macos_is_native_fullscreen(void);
        extern int macos_fs_transitioning(void);
        extern void macos_toggle_fullscreen(void);
        if (phone_player_back()) return 1;
        if (macos_is_native_fullscreen() || macos_fs_transitioning()) { macos_toggle_fullscreen(); return 1; }
#endif
        app_key(K_BACK, 1, 0); app_key(K_BACK, 0, 0);
      }
      return 1;
    }
    return phone_player_hwkey((int)sy, sh); } /* (Esc: a panel, then the film) */
  if (edit || other) return 0; /* typing in a field: its own keys (the arrows its caret, Return, Esc) */
  if (sy == SDLK_ESCAPE) {
#if defined(SB_MAC) && !defined(SB_MACOS)
    if (SCR == SCR_LOGIN) return 0; /* (the preview: Esc on the sign-in ends it, as before) */
#endif
    if (!rep) key_back(); return 1; }
  if (sy == SDLK_TAB) { kf_move(sh ? 5 : 4, 0); return 1; }
  if (sy == SDLK_LEFT || sy == SDLK_RIGHT || sy == SDLK_UP || sy == SDLK_DOWN) { kf_move(sy == SDLK_LEFT ? 0 : sy == SDLK_RIGHT ? 1 : sy == SDLK_UP ? 2 : 3, 0); return 1; }
  if (sy == SDLK_RETURN || sy == SDLK_KP_ENTER || sy == SDLK_SPACE) { if (rep) return 1; if (kbRing && kf_activate()) return 1; kf_move(3, 0); return 1; } /* (no ring yet: it shows) */
  return 0; }
int phone_key_event(const SDL_KeyboardEvent *e) {
  static unsigned char ate[SDL_NUM_SCANCODES]; SDL_Scancode sc = e->keysym.scancode; SDL_Keycode sy = e->keysym.sym; int m = e->keysym.mod; if ((int)sc < 0 || sc >= SDL_NUM_SCANCODES) return 0;
  if (e->type == SDL_KEYUP) { if (ate[sc]) { ate[sc] = 0; return 1; } return 0; } /* (a key taken: its letting go too) */
  if (sy == SDLK_LGUI || sy == SDLK_RGUI || sy == SDLK_LSHIFT || sy == SDLK_RSHIFT || sy == SDLK_LALT || sy == SDLK_RALT || sy == SDLK_LCTRL || sy == SDLK_RCTRL || sy == SDLK_AC_BACK || sy == SDLK_BACKSPACE) return 0;
  int r = key_down(sy, (m & KMOD_GUI) != 0, (m & KMOD_SHIFT) != 0, (m & (KMOD_ALT | KMOD_CTRL)) != 0, e->repeat); if (r) ate[sc] = 1; return r; }
/* where the bar's profile face sits (Who's watching flies the one chosen there) */
void ph_bar_face(float *x, float *y, float *d) { int tb = ph_tablet(); float r = 44, barW = bar_w(); tab_place(tb, SB_W / 2 - barW / 2, barW, r); *x = SL[0]; *y = bar_cy(); *d = 2 * r - 22; }
