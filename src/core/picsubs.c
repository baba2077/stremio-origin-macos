/* Picture subtitles drawn by the app: see picsubs.h.
   Light: only the chosen track, only while it is on; one decoder; one picture decoded at a time (the showing one), at
   most 16 rectangles and 8 MB of RGBA (libsbdts refuses more); nothing kept between films.
   Predictable: the picture showing at t is the one in the latest packet starting at or before t, decoded from the last
   packet that holds everything it builds on (PGS: an epoch start or acquisition point; DVB: a mode change or
   acquisition point; VobSub: each packet alone), with a fresh decoder each time, so what shows never depends on what
   was shown before; it shows from its start to its own end (the file's block duration, else the codec's) or the next
   packet's start, whichever comes first. A seek, a track change or a reload makes a new generation: a picture of an
   older one is never shown.
   Bulletproof: a bad packet is skipped and said once ("[subs] picture: ..."); three in a row and the track gives up
   (picsubs_failed); the decoder's input was fuzzed (tests/picsubs). */
#include "core/picsubs.h"
#include "core/sbdts.h"
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---- the library ---- */
static const sbd_sub_api *api; static volatile int apiKnown;
static void load_once(void) {
  void *h = NULL; const sbd_sub_api *(*get)(void) = NULL;
  char *base = SDL_GetBasePath(), p[1200];
#ifdef __APPLE__
  if (base) {
    static const char *const rels[] = { "../MacOS/libsbdts.dylib", "../Frameworks/libsbdts.dylib", "libsbdts.dylib" };
    for (int i = 0; i < 3 && !h; i++) { snprintf(p, sizeof p, "%s%s", base, rels[i]); h = dlopen(p, RTLD_NOW | RTLD_LOCAL); }
  }
  if (!h) h = dlopen("@executable_path/libsbdts.dylib", RTLD_NOW | RTLD_LOCAL);
  SDL_free(base);
#else
  snprintf(p, sizeof p, "%slibsbdts.so", base ? base : "");
  SDL_free(base);
#ifdef __ANDROID__
  { static const char *const L[] = { "libsbprev.so", "libsbdts.so" }; /* (the first that has the decoders: a phone's previews library may, Android TV's converter does) */
    for (int i = 0; i < 2 && !get; i++) { void *x = dlopen(L[i], RTLD_NOW | RTLD_LOCAL); if (!x) continue; get = (const sbd_sub_api *(*)(void))dlsym(x, "sbd_sub_get"); if (get) h = x; else dlclose(x); } }
#endif
  if (!h) h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
#endif
  if (!h) { fprintf(stderr, "[subs] picture: no decoder library\n"); return; }
  if (!get) get = (const sbd_sub_api *(*)(void))dlsym(h, "sbd_sub_get"); const sbd_sub_api *a = get ? get() : NULL;
  if (!a || a->api() != SBD_SUB_VERSION) { fprintf(stderr, "[subs] picture: the library has no subtitle decoders\n"); return; }
  api = a; fprintf(stderr, "[subs] picture: decoders ready (PGS, VobSub, DVB)\n"); }
static void *load_bg(void *x) { (void)x; { const char *d = getenv("SB_PICSUBS_DELAY"); if (d) SDL_Delay((unsigned)atoi(d)); } /* (development: a slow TV's load, in ms) */ static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, load_once); apiKnown = 1; return NULL; }
int picsubs_available(void) { static int asked; if (!asked) { asked = 1; pthread_t t; if (!pthread_create(&t, NULL, load_bg, NULL)) pthread_detach(t); } return apiKnown && api; }
int picsubs_known(void) { picsubs_available(); return apiKnown; }
int picsubs_codec_ok(const char *c) { return c && (!strcmp(c, "S_HDMV/PGS") || !strcmp(c, "S_VOBSUB") || !strcmp(c, "S_DVBSUB")); }

/* ---- where a chain starts ---- */
enum { K_PGS = 1, K_VOB, K_DVB };
static int pgs_start(const unsigned char *b, long n) { /* the presentation segment's state: epoch start (0x80) or acquisition point (0x40) */
  for (long i = 0; i + 3 <= n; ) { long sz = (long)(b[i + 1] << 8 | b[i + 2]); if (b[i] == 0x16) return sz >= 11 && i + 3 + 11 <= n && (b[i + 3 + 7] & 0xC0) != 0; i += 3 + sz; } return 0; }
static int dvb_start(const unsigned char *b, long n) { /* a page composition whose state is acquisition point (1) or mode change (2) */
  long i = n > 2 && b[0] == 0x20 && b[1] == 0x00 ? 2 : 0;
  while (i + 6 <= n && b[i] == 0x0F) { int ty = b[i + 1]; long len = (long)(b[i + 4] << 8 | b[i + 5]); if (ty == 0x10 && len >= 2 && i + 6 + 2 <= n) { int st = (b[i + 7] >> 2) & 3; return st == 1 || st == 2; } i += 6 + len; }
  return 0; }
static int starts(int kind, const unsigned char *b, long n) { return kind == K_VOB ? 1 : kind == K_PGS ? pgs_start(b, n) : dvb_start(b, n); }

/* ---- the one running ---- */
typedef struct Run {
  pthread_mutex_t mu; pthread_cond_t cv; int stop, refs;
  PicSrc src; void *ud; MkvSession *m; int n, kind; char codec[16]; unsigned char *priv; long privLen;
  double t; unsigned gen; int wake;                 /* the main thread's: the time, the generation (a seek), a nudge */
  PicFrame *pend; int failed, failSaid;             /* the thread's: the newest picture (taken by the main thread) */
} Run;
static Run *cur; static PicFrame *shown; static unsigned genMain, lastId; static double lastT = -1;
static void frame_free(PicFrame *f) { if (!f) return; for (int i = 0; i < f->n; i++) free(f->r[i].rgba); free(f); }
static void run_drop(Run *r) { pthread_mutex_lock(&r->mu); int last = --r->refs == 0; pthread_mutex_unlock(&r->mu); if (!last) return;
  if (r->m) mkv_release(r->m); frame_free(r->pend); free(r->priv); pthread_mutex_destroy(&r->mu); pthread_cond_destroy(&r->cv); free(r); }
static int mkv_src(void *ud, double t, MkvPic *out, int max, double *next, unsigned *ser) { Run *r = ud; return mkv_pic_at(r->m, r->n, t, out, max, next, ser); }

#define CHAIN 32
static void *run_thread(void *x) {
  Run *r = x; void *dec = NULL; unsigned curSer = 0, curGen = ~0u; int bad = 0; double curNext = -2; PicFrame *mine = NULL; /* (mine: the showing picture's description, its end updated as the next packet becomes known) */
  for (int i = 0; i < 50 && !apiKnown; i++) SDL_Delay(100);
  if (api) dec = api->open(r->codec, r->priv, (int)r->privLen);
  if (!dec) { fprintf(stderr, "[subs] picture: no decoder for %s\n", r->codec); pthread_mutex_lock(&r->mu); r->failed = 1; pthread_mutex_unlock(&r->mu); goto out; }
  for (;;) {
    pthread_mutex_lock(&r->mu);
    if (!r->stop && !r->wake) { struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 250 * 1000000L; if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; } pthread_cond_timedwait(&r->cv, &r->mu, &ts); } /* (four looks a second: a packet read meanwhile shows) */
    int stop = r->stop; double t = r->t; unsigned gen = r->gen; r->wake = 0; pthread_mutex_unlock(&r->mu);
    if (stop) break;
    if (bad >= 3) continue;
    double next = -1; unsigned ser = 0; r->src(r->ud, t, NULL, 0, &next, &ser);
    if (ser == curSer && gen == curGen) { /* the same picture: only its end may be known now */
      if (next != curNext && mine) { curNext = next; double e = mine->e; if (next > 0 && next < e) e = next; if (e != mine->e) { mine->e = e; PicFrame *c = calloc(1, sizeof *c); if (c) { c->id = mine->id; c->gen = mine->gen; c->s = mine->s; c->e = e; c->n = -1; /* (an end-only update: n -1 marks it) */ pthread_mutex_lock(&r->mu); frame_free(r->pend); r->pend = c; pthread_mutex_unlock(&r->mu); } } }
      continue; }
    curSer = ser; curGen = gen; curNext = next; free(mine); mine = NULL;
    PicFrame *f = calloc(1, sizeof *f); if (!f) continue; f->id = __atomic_add_fetch(&lastId, 1, __ATOMIC_RELAXED); f->gen = gen; f->s = 1e18; f->e = 1e18; /* (nothing showing: an empty picture of this generation) */
    if (ser) {
      MkvPic pk[CHAIN]; int k = r->src(r->ud, t, pk, CHAIN, &next, &ser), from = 0;
      for (int i = k - 1; i >= 0; i--) if (starts(r->kind, pk[i].d, pk[i].len)) { from = i; break; }
      api->flush(dec); sbd_sub_frame out; int got = 0, okLast = 0; memset(&out, 0, sizeof out);
      for (int i = from; i < k; i++) { sbd_sub_frame o; int rr = api->decode(dec, pk[i].d, (int)pk[i].len, &o);
        if (i == k - 1) okLast = rr > 0; /* (every block is a whole display set: one that leaves no picture, not even a clear, is bad) */
        if (rr > 0) { api->free_frame(&out); out = o; got = i == k - 1; } }
      if (k > 0) {
        if (!okLast) { bad++; if (!r->failSaid) { r->failSaid = 1; fprintf(stderr, "[subs] picture: a %s packet of %ld bytes at %.2f s could not be decoded (skipped)\n", r->codec, pk[k - 1].len, pk[k - 1].s); }
          if (bad >= 3) { fprintf(stderr, "[subs] picture: three packets in a row could not be decoded: the track gives up\n"); pthread_mutex_lock(&r->mu); r->failed = 1; pthread_mutex_unlock(&r->mu); } }
        else bad = 0;
        const MkvPic *p = &pk[k - 1]; f->s = p->s + (got ? out.start : 0);
        double e = p->e > p->s ? p->e : got && out.end > 0 ? p->s + out.end : 1e18; if (next > 0 && next < e) e = next; f->e = e;
        if (got) { f->cw = out.cw; f->ch = out.ch; for (int i = 0; i < out.n && i < PIC_MAXR; i++) { f->r[i].x = out.r[i].x; f->r[i].y = out.r[i].y; f->r[i].w = out.r[i].w; f->r[i].h = out.r[i].h; f->r[i].rgba = out.r[i].rgba; out.r[i].rgba = NULL; f->n++; } } }
      api->free_frame(&out); for (int i = 0; i < k; i++) free(pk[i].d); }
    mine = calloc(1, sizeof *mine); if (mine) { mine->id = f->id; mine->gen = f->gen; mine->s = f->s; mine->e = f->e; }
    pthread_mutex_lock(&r->mu); frame_free(r->pend); r->pend = f; /* (an older picture never taken: dropped, never stacked) */ pthread_mutex_unlock(&r->mu); }
out:
  free(mine); if (dec) api->close(dec); run_drop(r); return NULL; }

static void start_run(Run *r, const char *codec, const unsigned char *priv, long privLen) {
  picsubs_close(); snprintf(r->codec, sizeof r->codec, "%s", codec); r->kind = !strcmp(codec, "S_HDMV/PGS") ? K_PGS : !strcmp(codec, "S_VOBSUB") ? K_VOB : K_DVB;
  if (priv && privLen > 0 && privLen < (1 << 20) && (r->priv = malloc((size_t)privLen))) { memcpy(r->priv, priv, (size_t)privLen); r->privLen = privLen; }
  pthread_mutex_init(&r->mu, NULL); pthread_cond_init(&r->cv, NULL); r->refs = 2; r->gen = ++genMain; r->t = lastT >= 0 ? lastT : 0;
  pthread_t th; if (pthread_create(&th, NULL, run_thread, r)) { r->refs = 1; run_drop(r); return; } pthread_detach(th); cur = r;
  fprintf(stderr, "[subs] picture: %s drawn here\n", codec); }
void picsubs_open(MkvSession *m, int n, const char *codec, const unsigned char *priv, long privLen) {
  if (!m || !picsubs_codec_ok(codec)) return; Run *r = calloc(1, sizeof *r); if (!r) return; r->m = m; mkv_retain(m); r->n = n; r->src = mkv_src; r->ud = r; start_run(r, codec, priv, privLen); }
void picsubs_open_src(PicSrc src, void *ud, const char *codec, const unsigned char *priv, long privLen) {
  if (!src || !picsubs_codec_ok(codec)) return; Run *r = calloc(1, sizeof *r); if (!r) return; r->src = src; r->ud = ud; start_run(r, codec, priv, privLen); }
void picsubs_close(void) { frame_free(shown); shown = NULL; Run *r = cur; cur = NULL; if (!r) return; pthread_mutex_lock(&r->mu); r->stop = 1; pthread_cond_signal(&r->cv); pthread_mutex_unlock(&r->mu); run_drop(r); }
int picsubs_on(void) { return cur != NULL; }
static void bump(Run *r, double t) { pthread_mutex_lock(&r->mu); r->t = t; r->gen = genMain; r->wake = 1; pthread_cond_signal(&r->cv); pthread_mutex_unlock(&r->mu); }
void picsubs_reset(void) { genMain++; frame_free(shown); shown = NULL; if (cur) bump(cur, lastT >= 0 ? lastT : 0); }
void picsubs_tick(double t) {
  Run *r = cur; if (!r || !(t >= 0)) return; int jump = lastT >= 0 && (t < lastT - 0.3 || t > lastT + 1.5); lastT = t; /* (a seek: back at all, or ahead more than a frame's worth) */
  if (jump) { genMain++; frame_free(shown); shown = NULL; }
  pthread_mutex_lock(&r->mu); int moved = r->t != t || r->gen != genMain; r->t = t; r->gen = genMain; if (moved && (jump || !shown || t >= shown->e || t < shown->s)) { r->wake = 1; pthread_cond_signal(&r->cv); } pthread_mutex_unlock(&r->mu); }
const PicFrame *picsubs_frame(double t) {
  Run *r = cur; if (!r) return NULL;
  pthread_mutex_lock(&r->mu); PicFrame *p = r->pend; r->pend = NULL; pthread_mutex_unlock(&r->mu);
  if (p && p->gen != genMain) { if (p->n < 0) free(p); else frame_free(p); p = NULL; } /* (made before a seek or a reset: never shown) */
  if (p) { if (p->n < 0) { if (shown && shown->id == p->id) shown->e = p->e; free(p); } else { frame_free(shown); shown = p; } }
  return shown && shown->n > 0 && t >= shown->s && t < shown->e ? shown : NULL; }
int picsubs_failed(void) { Run *r = cur; if (!r) return 0; pthread_mutex_lock(&r->mu); int f = r->failed == 1; if (f) r->failed = 2; pthread_mutex_unlock(&r->mu); return f; }
