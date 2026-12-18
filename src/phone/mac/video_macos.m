/* Native macOS video engine for Stremio Origin.
 *
 * Primary backend: libmpv (loaded dynamically via dlopen from the app bundle or Homebrew),
 * rendering hardware-decoded VideoToolbox frames directly into an OpenGL FBO texture so the
 * app's UI, rounded previews, liquid glass, styled ASS/SSA and PGS/VobSub/DVB subtitles all
 * compose seamlessly at 60/120 Hz. Supports every container and codec (MKV, MP4, MOV, WebM,
 * HLS, Live TV, local files, torrents, H.264, HEVC 10-bit/HDR, AV1, VP9, DTS, TrueHD, Atmos,
 * AC3, E-AC3, AAC, FLAC, Opus).
 *
 * Fallback backend: macOS AVFoundation (AVPlayer + AVPlayerItemVideoOutput), always built in
 * with zero external runtime dependencies, plus optional local ffmpeg HLS remux for MKV when
 * libmpv is not available.
 */
#define GL_SILENCE_DEPRECATION 1
#import <AVFoundation/AVFoundation.h>
#import <CoreVideo/CoreVideo.h>
#import <QuartzCore/QuartzCore.h>
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <pthread.h>
#include <math.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "core/video.h"
#include "core/store.h"
#include "ui/gfx.h"
#include "phone/phone.h"

extern char **environ;
extern void macos_now_playing(const char *title, const char *sub, int playing, double pos, double dur);
extern int macos_edr_available(void);
extern float macos_edr_headroom(void);
extern void macos_edr_set(int on);
extern void gfx_state_reset(void);
extern float sb_layout_w, sb_layout_h;

/* Shared placement & transform state (used by both backends) */
float ph_vid_rect[4];
static float wx = 0, wy = 0, ww = 1920, wh = 1080;
static int gCrop = 0, gCx = 0, gCy = 0, gCw = 0, gCh = 0;
static float gRad = 0;
static char gSizeMode[16] = "fit";
static float gDragTx = 0, gDragTy = 0, gDragK = 1.0f;
static float gPinchK = -1.0f, gPinchFrom = 1.0f;
static int gSurfW = 1280, gSurfH = 800;
static int gLiveSrc = 0;
static int gStartSilent = 0;
static float gRate = 1.0f;
static int gVolPct = 100;
static char gLastUrl[4096];

/* Snapshot buffer for player liquid glass */
static pthread_mutex_t gSnapMu = PTHREAD_MUTEX_INITIALIZER;
static unsigned char *gSnapBuf = NULL;
static int gSnapW = 0, gSnapH = 0, gSnapAskW = 0, gSnapAskH = 0, gSnapPending = 0;
static double gSnapAt = 0;

static void snap_publish(unsigned char *px, int w, int h) {
  pthread_mutex_lock(&gSnapMu);
  free(gSnapBuf);
  gSnapBuf = px;
  gSnapW = w;
  gSnapH = h;
  pthread_mutex_unlock(&gSnapMu);
}

/* Compute destination rect in layout units applying fit/fill/zoom, pinch, and drag */
static void compute_draw_rect(int vw, int vh, float *ox, float *oy, float *ow, float *oh) {
  float bx = wx, by = wy, bw = ww > 0 ? ww : sb_layout_w, bh = wh > 0 ? wh : sb_layout_h;
  int full = fabsf(bw - sb_layout_w) <= 2.0f && fabsf(bh - sb_layout_h) <= 2.0f && fabsf(bx) <= 2.0f && fabsf(by) <= 2.0f;
  if (!full || vw <= 0 || vh <= 0) {
    *ox = bx; *oy = by; *ow = bw; *oh = bh;
    return;
  }
  float va = (float)vw / (float)vh;
  float sa = sb_layout_w / sb_layout_h;
  float pw = va > sa ? sb_layout_w : sb_layout_h * va;
  float ph = va > sa ? sb_layout_w / va : sb_layout_h;
  float fillK = fmaxf(va / sa, sa / va);
  float modeK = !strcmp(gSizeMode, "zoom") ? fillK * 1.25f : !strcmp(gSizeMode, "fill") ? fillK : 1.0f;
  float k = (gPinchK > 0 ? gPinchK : modeK) * gDragK;
  float dw = pw * k, dh = ph * k;
  float cx = sb_layout_w * 0.5f + gDragTx * sb_layout_w;
  float cy = sb_layout_h * 0.5f + gDragTy * sb_layout_h;
  *ox = cx - dw * 0.5f;
  *oy = cy - dh * 0.5f;
  *ow = dw;
  *oh = dh;
}

/* ============================================================================
 * BACKEND 1: libmpv (dynamic dlopen + OpenGL FBO render API + VideoToolbox)
 * ============================================================================ */
typedef struct mpv_handle mpv_handle;
typedef struct mpv_render_context mpv_render_context;

typedef enum {
  SB_MPV_FMT_NONE = 0, SB_MPV_FMT_STRING = 1, SB_MPV_FMT_FLAG = 3,
  SB_MPV_FMT_INT64 = 4, SB_MPV_FMT_DOUBLE = 5, SB_MPV_FMT_NODE = 6,
  SB_MPV_FMT_NODE_ARRAY = 7, SB_MPV_FMT_NODE_MAP = 8
} sb_mpv_fmt;

typedef struct sb_mpv_node sb_mpv_node;
typedef struct sb_mpv_node_list { int num; sb_mpv_node *values; char **keys; } sb_mpv_node_list;
struct sb_mpv_node {
  union { char *string; int flag; int64_t int64; double double_; sb_mpv_node_list *list; void *ba; } u;
  sb_mpv_fmt format;
};

typedef struct { int event_id; int error; uint64_t reply_userdata; void *data; } sb_mpv_event;
typedef struct { int reason; int error; int64_t playlist_entry_id; int64_t playlist_insert_id; int playlist_insert_num_entries; } sb_mpv_end_file;
typedef struct { int type; void *data; } sb_mpv_rparam;
typedef struct { void *(*get_proc_address)(void *ctx, const char *name); void *get_proc_address_ctx; } sb_mpv_gl_init;
typedef struct { int fbo; int w, h; int internal_format; } sb_mpv_gl_fbo;

static struct {
  void *dl;
  int tried, ok;
  mpv_handle *(*create)(void);
  int (*initialize)(mpv_handle *);
  void (*terminate_destroy)(mpv_handle *);
  int (*set_option_string)(mpv_handle *, const char *, const char *);
  int (*set_property_string)(mpv_handle *, const char *, const char *);
  int (*set_property)(mpv_handle *, const char *, int, void *);
  int (*get_property)(mpv_handle *, const char *, int, void *);
  char *(*get_property_string)(mpv_handle *, const char *);
  void (*free_node_contents)(sb_mpv_node *);
  void (*free_)(void *);
  int (*command)(mpv_handle *, const char **);
  int (*command_async)(mpv_handle *, uint64_t, const char **);
  sb_mpv_event *(*wait_event)(mpv_handle *, double);
  int (*render_create)(mpv_render_context **, mpv_handle *, sb_mpv_rparam *);
  uint64_t (*render_update)(mpv_render_context *);
  int (*render_render)(mpv_render_context *, sb_mpv_rparam *);
  void (*render_free)(mpv_render_context *);
  void (*render_set_update_cb)(mpv_render_context *, void (*)(void *), void *);
  const char *(*error_string)(int);
} M;

static mpv_handle *gMpv;
static mpv_render_context *gMpvGl;
static volatile int gMpvNeedDraw;
static GfxTarget gMpvFbo;
static int gMpvFboHdr, gMpvEdrOn;
static float gMpvPeakNits;
static VidState gMpvState = VID_IDLE;
static int gMpvLive, gMpvHasMedia, gMpvPaused, gMpvEnded, gMpvSettling;
static double gMpvPos, gMpvDur, gMpvBuf, gMpvFps, gMpvSeekAt, gMpvPollAt, gMpvNpAt;
static int gMpvW, gMpvH, gMpvAudCur = -1, gMpvHasPic;
static char gMpvErr[160], gMpvHdr[32];
static uint32_t gMpvEdges[4]; static int gMpvEdgesOk;

static void *mpv_gl_proc(void *ctx, const char *name) {
  (void)ctx;
  void *p = SDL_GL_GetProcAddress(name);
  if (p) return p;
  static void *glLib;
  if (!glLib) glLib = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY);
  return glLib ? dlsym(glLib, name) : NULL;
}

static void mpv_on_update(void *ctx) {
  (void)ctx;
  __atomic_store_n(&gMpvNeedDraw, 1, __ATOMIC_RELEASE);
}

static int mpv_try_load(void) {
  if (M.tried) return M.ok;
  M.tried = 1;
  const char *force = getenv("SB_VIDEO_BACKEND");
  if (force && !strcmp(force, "av")) return 0;

  char bundlePath[1024] = "";
  char *base = SDL_GetBasePath();
  if (base) {
    snprintf(bundlePath, sizeof bundlePath, "%s../Frameworks/libmpv.2.dylib", base);
    SDL_free(base);
  }
  const char *cands[] = {
    bundlePath[0] ? bundlePath : NULL,
    "/opt/homebrew/lib/libmpv.2.dylib",
    "/opt/homebrew/opt/mpv/lib/libmpv.2.dylib",
    "/usr/local/lib/libmpv.2.dylib",
    "libmpv.2.dylib",
    "libmpv.dylib",
  };
  for (int i = 0; i < (int)(sizeof cands / sizeof cands[0]); i++) {
    if (!cands[i]) continue;
    M.dl = dlopen(cands[i], RTLD_NOW | RTLD_LOCAL);
    if (M.dl) {
      fprintf(stderr, "[video] macOS: loaded libmpv from %s\n", cands[i]);
      break;
    }
  }
  if (!M.dl) {
    fprintf(stderr, "[video] macOS: libmpv not found, using AVFoundation backend\n");
    return 0;
  }

  #define SYM(f, n) do { *(void **)&M.f = dlsym(M.dl, n); if (!M.f) { fprintf(stderr, "[video] libmpv missing %s\n", n); dlclose(M.dl); M.dl = NULL; return 0; } } while (0)
  SYM(create, "mpv_create");
  SYM(initialize, "mpv_initialize");
  SYM(terminate_destroy, "mpv_terminate_destroy");
  SYM(set_option_string, "mpv_set_option_string");
  SYM(set_property_string, "mpv_set_property_string");
  SYM(set_property, "mpv_set_property");
  SYM(get_property, "mpv_get_property");
  SYM(get_property_string, "mpv_get_property_string");
  SYM(free_node_contents, "mpv_free_node_contents");
  SYM(free_, "mpv_free");
  SYM(command, "mpv_command");
  SYM(command_async, "mpv_command_async");
  SYM(wait_event, "mpv_wait_event");
  SYM(render_create, "mpv_render_context_create");
  SYM(render_update, "mpv_render_context_update");
  SYM(render_render, "mpv_render_context_render");
  SYM(render_free, "mpv_render_context_free");
  SYM(render_set_update_cb, "mpv_render_context_set_update_callback");
  SYM(error_string, "mpv_error_string");
  #undef SYM

  M.ok = 1;
  return 1;
}

static int mpv_ensure(void) {
  if (gMpv && gMpvGl) return 1;
  if (!mpv_try_load()) return 0;

  /* libmpv requires LC_NUMERIC="C" (already set in main.c) */
  gMpv = M.create();
  if (!gMpv) return 0;

  M.set_option_string(gMpv, "vo", "libmpv");
  M.set_option_string(gMpv, "hwdec", "auto-safe");
  M.set_option_string(gMpv, "audio-pitch-correction", "yes");
  M.set_option_string(gMpv, "sub-auto", "no");
  M.set_option_string(gMpv, "sid", "no");
  M.set_option_string(gMpv, "osd-level", "0");
  M.set_option_string(gMpv, "osc", "no");
  M.set_option_string(gMpv, "input-default-bindings", "no");
  M.set_option_string(gMpv, "input-vo-keyboard", "no");
  M.set_option_string(gMpv, "idle", "yes");
  M.set_option_string(gMpv, "keep-open", "no");
  M.set_option_string(gMpv, "ytdl", "no");
  M.set_option_string(gMpv, "cache", "yes");
  M.set_option_string(gMpv, "demuxer-max-bytes", "150MiB");
  M.set_option_string(gMpv, "demuxer-max-back-bytes", "50MiB");
  M.set_option_string(gMpv, "network-timeout", "30");
  M.set_option_string(gMpv, "user-agent", "StremioOrigin/1.2 (macOS)");
  M.set_option_string(gMpv, "volume-max", "200");
  if (getenv("SB_MAC_MUTE")) M.set_option_string(gMpv, "mute", "yes");

  if (M.initialize(gMpv) < 0) {
    fprintf(stderr, "[video] libmpv initialize failed\n");
    M.terminate_destroy(gMpv);
    gMpv = NULL;
    return 0;
  }

  sb_mpv_gl_init glInit = { mpv_gl_proc, NULL };
  char apiType[] = "opengl";
  sb_mpv_rparam params[] = {
    { 1 /* MPV_RENDER_PARAM_API_TYPE */, apiType },
    { 2 /* MPV_RENDER_PARAM_OPENGL_INIT_PARAMS */, &glInit },
    { 0, NULL }
  };
  int r = M.render_create(&gMpvGl, gMpv, params);
  if (r < 0) {
    fprintf(stderr, "[video] libmpv OpenGL render context failed: %s\n", M.error_string(r));
    M.terminate_destroy(gMpv);
    gMpv = NULL;
    return 0;
  }
  M.render_set_update_cb(gMpvGl, mpv_on_update, NULL);
  fprintf(stderr, "[video] macOS: libmpv OpenGL + VideoToolbox ready\n");
  return 1;
}

static void mpv_load_url(const char *u) {
  if (!mpv_ensure()) return;
  gMpvState = VID_LOADING;
  gMpvLive = 0; gMpvHasMedia = 1; gMpvPaused = 0; gMpvEnded = 0; gMpvSettling = 0;
  gMpvPos = 0; gMpvDur = 0; gMpvBuf = 0; gMpvW = 0; gMpvH = 0; gMpvFps = 0; gMpvHasPic = 0;
  gMpvErr[0] = 0; gMpvHdr[0] = 0; gMpvEdgesOk = 0; gMpvAudCur = -1;

  int flagNo = 0;
  M.set_property(gMpv, "pause", SB_MPV_FMT_FLAG, &flagNo);
  double spd = gRate > 0 ? gRate : 1.0;
  M.set_property(gMpv, "speed", SB_MPV_FMT_DOUBLE, &spd);
  double vol = gStartSilent ? 0.0 : (double)gVolPct;
  M.set_property(gMpv, "volume", SB_MPV_FMT_DOUBLE, &vol);
  M.set_property_string(gMpv, "sid", "no");

  const char *cmd[] = { "loadfile", u, "replace", NULL };
  M.command_async(gMpv, 0, cmd);
  fprintf(stderr, "[video] mpv load %.160s\n", u);
}

static void mpv_update_hdr(void);
static void mpv_unload(void) {
  if (!gMpv) return;
  const char *cmd[] = { "stop", NULL };
  M.command_async(gMpv, 0, cmd);
  gMpvState = VID_IDLE;
  gMpvLive = 0; gMpvHasMedia = 0; gMpvPaused = 0; gMpvEnded = 0; gMpvHasPic = 0;
  gMpvPos = 0; gMpvDur = 0; gMpvBuf = 0; gMpvW = 0; gMpvH = 0; gMpvEdgesOk = 0;
  gMpvErr[0] = 0; gMpvHdr[0] = 0;
  if (gMpvEdrOn) {
    gMpvEdrOn = 0;
    gMpvPeakNits = 0;
    M.set_property_string(gMpv, "target-peak", "auto");
    macos_edr_set(0);
  }
  macos_now_playing(NULL, NULL, 0, 0, 0);
}

static void mpv_update_hdr(void) {
  gMpvHdr[0] = 0;
  if (!gMpv) return;
  int isHdr = 0;
  char *gamma = M.get_property_string(gMpv, "video-params/gamma");
  if (gamma) {
    if (!strcmp(gamma, "pq")) { snprintf(gMpvHdr, sizeof gMpvHdr, "HDR10"); isHdr = 1; }
    else if (!strcmp(gamma, "hlg")) { snprintf(gMpvHdr, sizeof gMpvHdr, "HLG"); isHdr = 1; }
    M.free_(gamma);
  }
  if (!isHdr) {
    double sigPeak = 0;
    if (M.get_property(gMpv, "video-params/sig-peak", SB_MPV_FMT_DOUBLE, &sigPeak) >= 0 && sigPeak > 1.1) {
      snprintf(gMpvHdr, sizeof gMpvHdr, "HDR");
      isHdr = 1;
    }
  }
  int wantEdr = isHdr && store_bool("macHdrEdr", 1) && macos_edr_available();
  if (wantEdr) {
    float hr = macos_edr_headroom();
    float peak = 203.0f * hr;
    if (peak < 300.0f) peak = 300.0f;
    if (peak > 1600.0f) peak = 1600.0f;
    char pbuf[24];
    snprintf(pbuf, sizeof pbuf, "%.0f", peak);
    M.set_property_string(gMpv, "target-prim", "bt.709");
    M.set_property_string(gMpv, "target-trc", "srgb");
    M.set_property_string(gMpv, "target-peak", pbuf);
    M.set_property_string(gMpv, "hdr-compute-peak", "yes");
    M.set_property_string(gMpv, "tone-mapping", "bt.2446a");
    if (!gMpvEdrOn || fabsf(gMpvPeakNits - peak) > 10.0f) {
      gMpvEdrOn = 1;
      gMpvPeakNits = peak;
      macos_edr_set(1);
      fprintf(stderr, "[video] HDR/XDR active: %s headroom=%.2fx target-peak=%.0f nits\n", gMpvHdr, hr, peak);
    }
  } else {
    if (gMpvEdrOn) {
      gMpvEdrOn = 0;
      gMpvPeakNits = 0;
      M.set_property_string(gMpv, "target-peak", "auto");
      macos_edr_set(0);
    }
    if (isHdr) fprintf(stderr, "[video] HDR detected (%s); EDR/XDR off\n", gMpvHdr);
  }
}

static void mpv_capture_snap_from_fbo(void) {
  if (!gSnapPending || !gMpvFbo.fbo || !gMpvFbo.w || !gMpvFbo.h) return;
  double now = CACurrentMediaTime();
  if (now - gSnapAt < 0.08) return;
  gSnapPending = 0;
  gSnapAt = now;

  int sw = gSnapAskW > 4 ? gSnapAskW : 160;
  int sh = gSnapAskH > 4 ? gSnapAskH : 90;
  if (sw > 320) sw = 320;
  if (sh > 240) sh = 240;

  /* Downscale video FBO to a tiny offscreen target and read back quickly */
  static GfxTarget smallTgt;
  if (smallTgt.w != sw || smallTgt.h != sh) {
    if (smallTgt.fbo) gfx_target_free(&smallTgt);
    if (!gfx_target_create(&smallTgt, sw, sh)) return;
  }
  GLint prevFbo = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, gMpvFbo.fbo);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, smallTgt.fbo);
  glBlitFramebuffer(0, 0, gMpvFbo.w, gMpvFbo.h, 0, 0, sw, sh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  glBindFramebuffer(GL_FRAMEBUFFER, smallTgt.fbo);
  unsigned char *px = malloc((size_t)sw * sh * 4);
  if (px) {
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, sw, sh, GL_RGBA, GL_UNSIGNED_BYTE, px);
    for (int i = 0; i < sw * sh; i++) px[i * 4 + 3] = 255;
    snap_publish(px, sw, sh);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
}

static void mpv_pump(void) {
  if (!gMpv || !gMpvGl) return;

  /* Drain mpv events */
  for (;;) {
    sb_mpv_event *ev = M.wait_event(gMpv, 0);
    if (!ev || ev->event_id == 0 /* MPV_EVENT_NONE */) break;
    switch (ev->event_id) {
      case 6: /* START_FILE */
        gMpvState = VID_LOADING;
        gMpvEnded = 0;
        break;
      case 8: /* FILE_LOADED */
        gMpvHasMedia = 1;
        mpv_update_hdr();
        break;
      case 17: /* VIDEO_RECONFIG */
        mpv_update_hdr();
        break;
      case 7: /* END_FILE */ {
        sb_mpv_end_file *ef = (sb_mpv_end_file *)ev->data;
        if (ef && ef->reason == 0 /* EOF */) {
          gMpvEnded = 1;
          gMpvState = VID_ENDED;
        } else if (ef && ef->reason == 4 /* ERROR */) {
          gMpvState = VID_ERROR;
          snprintf(gMpvErr, sizeof gMpvErr, "%s", M.error_string(ef->error));
          fprintf(stderr, "[video] mpv error: %s\n", gMpvErr);
        }
        break;
      }
      default: break;
    }
  }

  /* Poll properties ~20 times/sec */
  double now = CACurrentMediaTime();
  if (gMpvHasMedia && now - gMpvPollAt > 0.04) {
    gMpvPollAt = now;
    double d = 0;
    if (M.get_property(gMpv, "time-pos", SB_MPV_FMT_DOUBLE, &d) >= 0 && d >= 0) gMpvPos = d;
    if (M.get_property(gMpv, "duration", SB_MPV_FMT_DOUBLE, &d) >= 0 && d > 0) gMpvDur = d;
    if (M.get_property(gMpv, "demuxer-cache-time", SB_MPV_FMT_DOUBLE, &d) >= 0 && d > 0) gMpvBuf = d;
    if (M.get_property(gMpv, "container-fps", SB_MPV_FMT_DOUBLE, &d) >= 0 && d > 0) gMpvFps = d;
    int64_t iw = 0, ih = 0, aid = -1;
    if (M.get_property(gMpv, "video-params/dw", SB_MPV_FMT_INT64, &iw) >= 0 && iw > 0) gMpvW = (int)iw;
    else if (M.get_property(gMpv, "width", SB_MPV_FMT_INT64, &iw) >= 0 && iw > 0) gMpvW = (int)iw;
    if (M.get_property(gMpv, "video-params/dh", SB_MPV_FMT_INT64, &ih) >= 0 && ih > 0) gMpvH = (int)ih;
    else if (M.get_property(gMpv, "height", SB_MPV_FMT_INT64, &ih) >= 0 && ih > 0) gMpvH = (int)ih;
    if (gMpvW > 0 && gMpvH > 0) gMpvHasPic = 1;
    if (M.get_property(gMpv, "aid", SB_MPV_FMT_INT64, &aid) >= 0) gMpvAudCur = (int)aid;

    int pauseF = 0, bufF = 0, seekF = 0;
    M.get_property(gMpv, "pause", SB_MPV_FMT_FLAG, &pauseF);
    M.get_property(gMpv, "paused-for-cache", SB_MPV_FMT_FLAG, &bufF);
    M.get_property(gMpv, "seeking", SB_MPV_FMT_FLAG, &seekF);
    gMpvPaused = pauseF;
    gMpvSettling = seekF || (now - gMpvSeekAt < 0.25);

    if (gMpvState != VID_ERROR && !gMpvEnded) {
      if (bufF) gMpvState = gMpvLive ? VID_BUFFERING : VID_LOADING;
      else if (gMpvPaused) gMpvState = VID_PAUSED;
      else if (gMpvLive) gMpvState = VID_PLAYING;
      else gMpvState = VID_LOADING;
    }

    if (gMpvLive && now - gMpvNpAt > 2.0) {
      gMpvNpAt = now;
      extern const char *player_name(void);
      const char *nm = player_name();
      if (nm && *nm) macos_now_playing(nm, NULL, gMpvState == VID_PLAYING, gMpvPos, gMpvDur);
    }
  }

  /* Render new frame into FBO if mpv signals update */
  int want = __atomic_exchange_n(&gMpvNeedDraw, 0, __ATOMIC_ACQ_REL);
  if (want || (gMpvHasMedia && (M.render_update(gMpvGl) & 1))) {
    uint64_t flags = want ? M.render_update(gMpvGl) : 1;
    if (flags & 1) {
      int fw = gMpvW > 0 ? gMpvW : gSurfW;
      int fh = gMpvH > 0 ? gMpvH : gSurfH;
      /* Cap FBO size to display/4K for performance */
      int maxW = gSurfW > 1920 ? gSurfW : 1920;
      int maxH = gSurfH > 1080 ? gSurfH : 1080;
      if (maxW > 3840) maxW = 3840;
      if (maxH > 2160) maxH = 2160;
      if (fw > maxW || fh > maxH) {
        double s = fmin((double)maxW / fw, (double)maxH / fh);
        fw = (int)(fw * s); fh = (int)(fh * s);
      }
      if (fw < 16) fw = 1280;
      if (fh < 16) fh = 720;

      int wantHdrFbo = gMpvEdrOn != 0;
      if (!gMpvFbo.fbo || gMpvFbo.w != fw || gMpvFbo.h != fh || gMpvFboHdr != wantHdrFbo) {
        if (gMpvFbo.fbo) gfx_target_free(&gMpvFbo);
        int ok = wantHdrFbo ? gfx_target_create_hdr(&gMpvFbo, fw, fh) : gfx_target_create(&gMpvFbo, fw, fh);
        if (!ok) return;
        gMpvFboHdr = wantHdrFbo;
        if (wantHdrFbo) fprintf(stderr, "[video] allocated HDR GL_RGBA16F FBO %dx%d\n", fw, fh);
      }

      gfx_flush();
      GLint prevFbo = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      GLint prevVp[4]; glGetIntegerv(GL_VIEWPORT, prevVp);

      sb_mpv_gl_fbo fbo = { (int)gMpvFbo.fbo, gMpvFbo.w, gMpvFbo.h, gMpvFboHdr ? 0x881A /* GL_RGBA16F */ : 0 };
      int flipY = 0; /* 0 = top at v=0, matching gfx_image(tex, ..., 0, 0, 1, 1) */
      sb_mpv_rparam rp[] = {
        { 3 /* MPV_RENDER_PARAM_OPENGL_FBO */, &fbo },
        { 4 /* MPV_RENDER_PARAM_FLIP_Y */, &flipY },
        { 0, NULL }
      };
      M.render_render(gMpvGl, rp);

      if (gSnapPending) mpv_capture_snap_from_fbo();

      /* Restore OpenGL state cleanly for gfx.c */
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
      glDisable(GL_DEPTH_TEST);
      glDisable(GL_CULL_FACE);
      glDisable(GL_SCISSOR_TEST);
      glEnable(GL_BLEND);
      glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      glActiveTexture(GL_TEXTURE0);
      gfx_state_reset();

      if (!gMpvLive && gMpvHasMedia && (gMpvW > 0 || gMpvPos > 0.001)) {
        gMpvLive = 1;
        gMpvHasPic = 1;
        if (!gMpvPaused) gMpvState = VID_PLAYING;
        fprintf(stderr, "[video] mpv: first picture %dx%d (FBO %dx%d)\n", gMpvW, gMpvH, gMpvFbo.w, gMpvFbo.h);
      }
    }
  }
}

static int mpv_tracks(const char *kind, VidTrack *out, int max) {
  if (!gMpv || max <= 0) return 0;
  sb_mpv_node list;
  memset(&list, 0, sizeof list);
  if (M.get_property(gMpv, "track-list", SB_MPV_FMT_NODE, &list) < 0 || list.format != SB_MPV_FMT_NODE_ARRAY || !list.u.list)
    return 0;

  int n = 0;
  for (int i = 0; i < list.u.list->num && n < max; i++) {
    sb_mpv_node *m = &list.u.list->values[i];
    if (m->format != SB_MPV_FMT_NODE_MAP || !m->u.list) continue;
    const char *type = NULL, *lang = NULL, *title = NULL, *codec = NULL;
    int64_t id = -1, ch = 0;
    int forced = 0;
    for (int j = 0; j < m->u.list->num; j++) {
      const char *k = m->u.list->keys[j];
      sb_mpv_node *v = &m->u.list->values[j];
      if (!strcmp(k, "type") && v->format == SB_MPV_FMT_STRING) type = v->u.string;
      else if (!strcmp(k, "id") && v->format == SB_MPV_FMT_INT64) id = v->u.int64;
      else if (!strcmp(k, "lang") && v->format == SB_MPV_FMT_STRING) lang = v->u.string;
      else if (!strcmp(k, "title") && v->format == SB_MPV_FMT_STRING) title = v->u.string;
      else if (!strcmp(k, "codec") && v->format == SB_MPV_FMT_STRING) codec = v->u.string;
      else if (!strcmp(k, "demux-channel-count") && v->format == SB_MPV_FMT_INT64) ch = v->u.int64;
      else if (!strcmp(k, "forced") && v->format == SB_MPV_FMT_FLAG) forced = v->u.flag;
    }
    if (!type || strcmp(type, kind) || id < 0) continue;
    VidTrack *t = &out[n++];
    memset(t, 0, sizeof *t);
    t->idx = (int)id;
    t->forced = forced;
    t->channels = (int)ch;
    if (lang) snprintf(t->lang, sizeof t->lang, "%s", lang);
    if (codec) snprintf(t->codec, sizeof t->codec, "%s", codec);
    if (title && *title) snprintf(t->name, sizeof t->name, "%s", title);
    else if (lang && *lang) snprintf(t->name, sizeof t->name, "%s", lang);
    else snprintf(t->name, sizeof t->name, "Track %d", (int)id);
  }
  M.free_node_contents(&list);
  return n;
}

/* ============================================================================
 * BACKEND 2: AVFoundation fallback (built into every Mac, zero external deps)
 * ============================================================================ */
static AVPlayer *avPl;
static AVPlayerItem *avItem;
static AVPlayerItemVideoOutput *avOut;
static VidState avSt = VID_IDLE;
static int avShown, avPaused, avHasMedia, avEnded;
static char avErr[256];
static GLuint avTex;
static int avTw, avTh;
static float avVol = 1.0f, avVolTo = 1.0f, avVolStep = 0;
static double avLastPump;
static uint32_t avEdges[4];
static int avEdgesOk;

/* Optional ffmpeg HLS remux for MKV when using AVFoundation */
static int rxOn, rxGen, rxPort = -1;
static pid_t rxPid;
static double rxOff, rxDur, rxT0;
static int rxStarted;
static char rxSrc[4096], rxRoot[512], rxVc[32];
static pthread_mutex_t rxMu = PTHREAD_MUTEX_INITIALIZER;

static double cm_secs(CMTime t) { return CMTIME_IS_NUMERIC(t) ? CMTimeGetSeconds(t) : 0; }

static void av_drop(void) {
  if (avPl) [avPl pause];
  if (avItem && avOut) [avItem removeOutput:avOut];
  avPl = nil; avItem = nil; avOut = nil;
  avEdgesOk = 0; avSt = VID_IDLE; avShown = avPaused = avHasMedia = avEnded = 0; avErr[0] = 0;
}

static const char *ffbin(const char *name) {
  static char p[2][300]; int k = name[2] == 'p';
  const char *e = getenv("SB_FFMPEG_DIR");
  const char *dirs[] = { e ? e : "", "/opt/homebrew/bin", "/usr/local/bin", "/usr/bin" };
  for (int i = 0; i < 4; i++) {
    if (!dirs[i][0]) continue;
    snprintf(p[k], sizeof p[k], "%s/%s", dirs[i], name);
    if (!access(p[k], X_OK)) return p[k];
  }
  return NULL;
}

static int av_native_url(const char *u) {
  if (!strncmp(u, "file:", 5)) {
    const char *dot = strrchr(u, '.');
    if (dot && (!strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mov"))) return 1;
    return 0;
  }
  char path[1024]; size_t n = strcspn(u, "?#"); if (n >= sizeof path) n = sizeof path - 1;
  for (size_t i = 0; i < n; i++) path[i] = (char)tolower((unsigned char)u[i]); path[n] = 0;
  const char *ext[] = { ".mp4", ".m4v", ".mov", ".m3u8", ".m3u", ".mp3", ".m4a", ".aac" };
  for (int i = 0; i < 8; i++) { size_t l = strlen(ext[i]); if (n >= l && !strcmp(path + n - l, ext[i])) return 1; }
  return strstr(path, "m3u8") || strstr(path, "/hls/") || strstr(path, "manifest") || strncmp(path, "http", 4);
}

static void rm_dir(const char *d) {
  DIR *dd = opendir(d); if (!dd) return; struct dirent *e; char f[1024];
  while ((e = readdir(dd))) {
    if (e->d_name[0] == '.') continue;
    snprintf(f, sizeof f, "%s/%s", d, e->d_name);
    struct stat st2;
    if (!stat(f, &st2) && S_ISDIR(st2.st_mode)) rm_dir(f); else unlink(f);
  }
  closedir(dd); rmdir(d);
}
static void rx_kill(void) { pthread_mutex_lock(&rxMu); if (rxPid > 0) { kill(-rxPid, SIGKILL); waitpid(rxPid, NULL, WNOHANG); } rxPid = 0; pthread_mutex_unlock(&rxMu); }
static void rx_exit(void) { rx_kill(); if (rxRoot[0]) rm_dir(rxRoot); }
static void gen_dir(int g, char *o, size_t cap) { snprintf(o, cap, "%s/g%d", rxRoot, g); }

static void *rx_conn(void *a) {
  int c = (int)(intptr_t)a; char req[4096]; ssize_t n = recv(c, req, sizeof req - 1, 0);
  if (n <= 0) { close(c); return NULL; } req[n] = 0;
  char path[512] = ""; sscanf(req, "GET %511s", path); char *q = strchr(path, '?'); if (q) *q = 0;
  char f[1100]; FILE *fp = NULL; const char *ct = "application/octet-stream";
  if (path[0] == '/' && !strstr(path, "..")) { snprintf(f, sizeof f, "%s%s", rxRoot, path); fp = fopen(f, "rb"); }
  if (strstr(path, ".m3u8")) ct = "application/vnd.apple.mpegurl"; else if (strstr(path, ".m4s") || strstr(path, ".mp4")) ct = "video/mp4";
  if (!fp) { const char *r = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"; send(c, r, strlen(r), 0); close(c); return NULL; }
  fseek(fp, 0, SEEK_END); long len = ftell(fp); long a0 = 0, a1 = len - 1; int part = 0;
  char *rg = strcasestr(req, "\nRange: bytes=");
  if (rg) { long x = -1, y = -1; if (sscanf(rg + 14, "%ld-%ld", &x, &y) >= 1 && x >= 0 && x < len) { a0 = x; if (y >= x && y < len) a1 = y; part = 1; } }
  char h[512]; int hl = part
    ? snprintf(h, sizeof h, "HTTP/1.1 206 Partial Content\r\nContent-Type: %s\r\nContent-Length: %ld\r\nContent-Range: bytes %ld-%ld/%ld\r\nAccept-Ranges: bytes\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n", ct, a1 - a0 + 1, a0, a1, len)
    : snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\nAccept-Ranges: bytes\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n", ct, len);
  send(c, h, (size_t)hl, 0); fseek(fp, a0, SEEK_SET); char buf[65536]; long left = a1 - a0 + 1;
  while (left > 0) { size_t k = fread(buf, 1, left < (long)sizeof buf ? (size_t)left : sizeof buf, fp); if (!k || send(c, buf, k, 0) <= 0) break; left -= (long)k; }
  fclose(fp); close(c); return NULL;
}

static void *rx_serve(void *a) {
  int s = (int)(intptr_t)a;
  for (;;) {
    int c = accept(s, NULL, NULL); if (c < 0) continue;
    int one = 1; setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
    pthread_t t; if (pthread_create(&t, NULL, rx_conn, (void *)(intptr_t)c)) close(c); else pthread_detach(t);
  }
  return NULL;
}

static int rx_server(void) {
  if (rxPort >= 0) return rxPort; rxPort = 0;
  snprintf(rxRoot, sizeof rxRoot, "%s/sbmac-%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
  mkdir(rxRoot, 0700); atexit(rx_exit);
  int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in ad = { 0 }; ad.sin_family = AF_INET; ad.sin_addr.s_addr = htonl(INADDR_LOOPBACK); socklen_t al = sizeof ad;
  if (s < 0 || bind(s, (struct sockaddr *)&ad, sizeof ad) || listen(s, 16) || getsockname(s, (struct sockaddr *)&ad, &al)) { if (s >= 0) close(s); return 0; }
  pthread_t t; if (pthread_create(&t, NULL, rx_serve, (void *)(intptr_t)s)) { close(s); return 0; } pthread_detach(t);
  rxPort = ntohs(ad.sin_port); return rxPort;
}

typedef struct { int gen, probe; double ss; char src[4096], dir[600]; } RxJob;
static int rx_capture(char *const argv[], char *out, size_t cap) {
  int fd[2]; if (pipe(fd)) return -1;
  posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_adddup2(&fa, fd[1], 1); posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0); posix_spawn_file_actions_addclose(&fa, fd[0]);
  pid_t p; int r = posix_spawn(&p, argv[0], &fa, NULL, argv, environ); posix_spawn_file_actions_destroy(&fa); close(fd[1]);
  size_t k = 0; ssize_t m; while (r == 0 && k + 1 < cap && (m = read(fd[0], out + k, cap - 1 - k)) > 0) k += (size_t)m;
  out[k] = 0; close(fd[0]); if (r == 0) waitpid(p, NULL, 0); return r;
}

static void *rx_job(void *a) {
  RxJob *j = a; char vc[32] = ""; double dur = 0;
  if (j->probe) {
    const char *fp = ffbin("ffprobe"); char o[2048] = "";
    if (fp) { char *av[] = { (char *)fp, "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=codec_name:format=duration", "-of", "default=nw=1", j->src, NULL }; rx_capture(av, o, sizeof o); }
    char *x = strstr(o, "codec_name="); if (x) sscanf(x + 11, "%31[^\n]", vc); x = strstr(o, "duration="); if (x) dur = atof(x + 9);
  }
  pthread_mutex_lock(&rxMu);
  if (j->gen == rxGen) {
    if (j->probe) { snprintf(rxVc, sizeof rxVc, "%s", vc); rxDur = dur; }
    mkdir(j->dir, 0700); char ss[32], seg[700], pl8[700], ppid[16];
    snprintf(ss, sizeof ss, "%.3f", j->ss); snprintf(seg, sizeof seg, "%s/s%%05d.m4s", j->dir); snprintf(pl8, sizeof pl8, "%s/index.m3u8", j->dir); snprintf(ppid, sizeof ppid, "%d", (int)getpid());
    int hevc = !strcmp(rxVc, "hevc"); const char *ff = ffbin("ffmpeg");
    char *av[64]; int n = 0;
    av[n++] = "/bin/sh"; av[n++] = "-c"; av[n++] = "P=$1; shift; \"$@\" & C=$!; while kill -0 $P 2>/dev/null && kill -0 $C 2>/dev/null; do sleep 1; done; kill -9 $C 2>/dev/null"; av[n++] = "sh"; av[n++] = ppid;
    av[n++] = (char *)ff; av[n++] = "-nostdin"; av[n++] = "-loglevel"; av[n++] = "error"; av[n++] = "-y";
    if (!strncmp(j->src, "http", 4)) { av[n++] = "-reconnect"; av[n++] = "1"; av[n++] = "-reconnect_streamed"; av[n++] = "1"; av[n++] = "-reconnect_delay_max"; av[n++] = "5"; }
    if (j->ss > 0) { av[n++] = "-ss"; av[n++] = ss; }
    av[n++] = "-i"; av[n++] = j->src; av[n++] = "-map"; av[n++] = "0:v:0"; av[n++] = "-map"; av[n++] = "0:a:0?"; av[n++] = "-c:v"; av[n++] = "copy";
    if (hevc) { av[n++] = "-tag:v"; av[n++] = "hvc1"; }
    av[n++] = "-c:a"; av[n++] = "aac"; av[n++] = "-ac"; av[n++] = "2"; av[n++] = "-b:a"; av[n++] = "192k";
    av[n++] = "-f"; av[n++] = "hls"; av[n++] = "-hls_time"; av[n++] = "4"; av[n++] = "-hls_list_size"; av[n++] = "0"; av[n++] = "-hls_playlist_type"; av[n++] = "event";
    av[n++] = "-hls_segment_type"; av[n++] = "fmp4"; av[n++] = "-hls_flags"; av[n++] = "independent_segments+temp_file"; av[n++] = "-hls_segment_filename"; av[n++] = seg; av[n++] = pl8; av[n] = NULL;
    posix_spawnattr_t at; posix_spawnattr_init(&at); posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP); posix_spawnattr_setpgroup(&at, 0);
    pid_t p = 0; if (ff && posix_spawn(&p, "/bin/sh", NULL, &at, av, environ) == 0) rxPid = p; posix_spawnattr_destroy(&at);
  }
  pthread_mutex_unlock(&rxMu); free(j); return NULL;
}

static void rx_begin(double ss, int probe) {
  rx_kill(); pthread_mutex_lock(&rxMu); rxGen++; rxOff = ss; rxStarted = 0; rxT0 = CACurrentMediaTime(); pthread_mutex_unlock(&rxMu);
  RxJob *j = calloc(1, sizeof *j); j->gen = rxGen; j->probe = probe; j->ss = ss; snprintf(j->src, sizeof j->src, "%s", rxSrc); gen_dir(rxGen, j->dir, sizeof j->dir);
  pthread_t t; if (pthread_create(&t, NULL, rx_job, j)) free(j); else pthread_detach(t);
}
static void rx_stop(void) { if (!rxOn) return; rxOn = 0; rx_kill(); rxGen++; if (rxRoot[0]) { rm_dir(rxRoot); mkdir(rxRoot, 0700); } }

static void av_start_item(NSURL *url) {
  avItem = [AVPlayerItem playerItemWithURL:url];
  avItem.audioTimePitchAlgorithm = AVAudioTimePitchAlgorithmSpectral;
  avOut = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:@{ (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA) }];
  [avItem addOutput:avOut];
  avPl = [AVPlayer playerWithPlayerItem:avItem];
  avPl.volume = gStartSilent ? 0.0f : avVol;
  if (getenv("SB_MAC_MUTE")) avPl.muted = YES;
  [avPl play];
  if (gRate != 1.0f) avPl.rate = gRate;
}

static void rx_pump(void) {
  if (avItem) return;
  char d[600], f[700]; gen_dir(rxGen, d, sizeof d); snprintf(f, sizeof f, "%s/index.m3u8", d);
  FILE *fp = fopen(f, "rb"); int segs = 0;
  if (fp) { char ln[512]; while (fgets(ln, sizeof ln, fp)) if (!strncmp(ln, "#EXTINF", 7)) segs++; fclose(fp); }
  int ended = 0; pthread_mutex_lock(&rxMu); if (rxPid > 0) { int stt; if (waitpid(rxPid, &stt, WNOHANG) == rxPid) { rxPid = -1; ended = 1; } } pthread_mutex_unlock(&rxMu);
  if (segs >= 2 || (ended && segs >= 1)) { char u[128]; snprintf(u, sizeof u, "http://127.0.0.1:%d/g%d/index.m3u8", rxPort, rxGen); av_start_item([NSURL URLWithString:@(u)]); return; }
  if (ended || CACurrentMediaTime() - rxT0 > 60) { avSt = VID_ERROR; snprintf(avErr, sizeof avErr, "ffmpeg could not read stream"); rx_kill(); }
}

static void av_load_url(const char *u) {
  av_drop(); rx_stop(); if (!u || !*u) return;
  if (!av_native_url(u) && ffbin("ffmpeg") && rx_server() > 0) {
    snprintf(rxSrc, sizeof rxSrc, "%s", u); rxOn = 1; rxDur = 0; rxVc[0] = 0; rx_begin(0, 1); avSt = VID_LOADING;
    fprintf(stderr, "[video] AVFoundation + ffmpeg HLS: %.160s\n", u); return;
  }
  NSURL *url = !strncmp(u, "file://", 7) ? [NSURL fileURLWithPath:@(u + 7)] : [NSURL URLWithString:@(u)];
  if (!url) url = [NSURL URLWithString:[@(u) stringByAddingPercentEncodingWithAllowedCharacters:[NSCharacterSet URLQueryAllowedCharacterSet]]];
  if (!url) { avSt = VID_ERROR; snprintf(avErr, sizeof avErr, "invalid URL"); return; }
  av_start_item(url);
  avSt = VID_LOADING;
  fprintf(stderr, "[video] AVFoundation: %.160s\n", u);
}

static void av_pump_frame(void) {
  if (rxOn && !avItem && avSt != VID_ERROR) rx_pump();
  if (!avItem) return;
  double now = CACurrentMediaTime(), dt = avLastPump > 0 ? now - avLastPump : 0; avLastPump = now;
  if (avVolStep != 0) {
    avVol += avVolStep * (float)dt;
    if ((avVolStep > 0 && avVol >= avVolTo) || (avVolStep < 0 && avVol <= avVolTo)) { avVol = avVolTo; avVolStep = 0; }
    if (avPl) avPl.volume = avVol;
  }
  if (avItem.status == AVPlayerItemStatusFailed) {
    if (avSt != VID_ERROR) snprintf(avErr, sizeof avErr, "%s", (avItem.error.localizedDescription ?: @"failed").UTF8String);
    avSt = VID_ERROR; return;
  }
  if (avItem.status == AVPlayerItemStatusReadyToPlay) {
    avHasMedia = 1;
    if (rxOn && !rxStarted) { rxStarted = 1; [avPl seekToTime:kCMTimeZero]; if (avPaused) [avPl pause]; }
  }
  double dur = rxOn ? rxDur : cm_secs(avItem.duration);
  double cur = rxOn ? rxOff + cm_secs(avItem.currentTime) : cm_secs(avItem.currentTime);
  if (dur > 0 && dur < 1e7 && cur >= dur - 0.25 && avHasMedia && !avPaused) { avSt = VID_ENDED; avEnded = 1; }
  else if (avPaused) avSt = VID_PAUSED;
  else if (avPl.timeControlStatus == AVPlayerTimeControlStatusPlaying) avSt = avShown ? VID_PLAYING : VID_LOADING;
  else avSt = avShown ? VID_BUFFERING : VID_LOADING;

  CMTime t = [avOut itemTimeForHostTime:now];
  if (![avOut hasNewPixelBufferForItemTime:t]) return;
  CVPixelBufferRef pb = [avOut copyPixelBufferForItemTime:t itemTimeForDisplay:NULL];
  if (!pb) return;
  CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
  int w = (int)CVPixelBufferGetWidth(pb), h = (int)CVPixelBufferGetHeight(pb), stride = (int)CVPixelBufferGetBytesPerRow(pb);
  const unsigned char *px = (const unsigned char *)CVPixelBufferGetBaseAddress(pb);
  if (!avTex || w != avTw || h != avTh) { if (avTex) gfx_tex_free(avTex); avTex = gfx_tex_create(NULL, w, h, 4, 1); avTw = w; avTh = h; }
  gfx_flush();
  glBindTexture(GL_TEXTURE_2D, avTex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, stride / 4);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, px);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);

  /* Optional snapshot for player liquid glass */
  if (gSnapPending && now - gSnapAt >= 0.08) {
    gSnapPending = 0; gSnapAt = now;
    int sw = gSnapAskW > 4 ? gSnapAskW : 160, sh = gSnapAskH > 4 ? gSnapAskH : 90;
    if (sw > 320) sw = 320; if (sh > 240) sh = 240;
    unsigned char *out = malloc((size_t)sw * sh * 4);
    if (out) {
      for (int y = 0; y < sh; y++) {
        int sy = y * h / sh;
        const unsigned char *row = px + (size_t)sy * stride;
        for (int x = 0; x < sw; x++) {
          int sx = x * w / sw;
          const unsigned char *sp = row + (size_t)sx * 4;
          unsigned char *dp = out + ((size_t)y * sw + x) * 4;
          dp[0] = sp[2]; dp[1] = sp[1]; dp[2] = sp[0]; dp[3] = 255;
        }
      }
      snap_publish(out, sw, sh);
    }
  }

  /* Edge colors for preview glow */
  int bw = w / 8, bh = h / 8; unsigned acc[4][3] = { { 0 } }, cnt[4] = { 0 };
  for (int j = 0; j < 12; j++) for (int i = 0; i < 6; i++) {
    int sy = h * (j * 2 + 1) / 24, sx = bw * (i * 2 + 1) / 12;
    const unsigned char *p0 = px + (size_t)sy * stride + (size_t)sx * 4;
    const unsigned char *p1 = px + (size_t)sy * stride + (size_t)(w - 1 - sx) * 4;
    acc[0][0] += p0[2]; acc[0][1] += p0[1]; acc[0][2] += p0[0]; cnt[0]++;
    acc[2][0] += p1[2]; acc[2][1] += p1[1]; acc[2][2] += p1[0]; cnt[2]++;
  }
  for (int j = 0; j < 6; j++) for (int i = 0; i < 12; i++) {
    int sx = w * (i * 2 + 1) / 24, sy = bh * (j * 2 + 1) / 12;
    const unsigned char *p0 = px + (size_t)sy * stride + (size_t)sx * 4;
    const unsigned char *p1 = px + (size_t)(h - 1 - sy) * stride + (size_t)sx * 4;
    acc[1][0] += p0[2]; acc[1][1] += p0[1]; acc[1][2] += p0[0]; cnt[1]++;
    acc[3][0] += p1[2]; acc[3][1] += p1[1]; acc[3][2] += p1[0]; cnt[3]++;
  }
  for (int e = 0; e < 4; e++) avEdges[e] = 0xff000000u | ((acc[e][0] / cnt[e]) << 16) | ((acc[e][1] / cnt[e]) << 8) | (acc[e][2] / cnt[e]);
  avEdgesOk = 1;

  CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
  CVPixelBufferRelease(pb);
  if (!avShown) { avShown = 1; fprintf(stderr, "[video] AVFoundation: first picture %dx%d\n", w, h); }
}

/* ============================================================================
 * Public video.h + phone/mac video hooks
 * ============================================================================ */
static int use_mpv(void) { return M.ok && gMpv != NULL; }

int video_init(const char *appId) { (void)appId; mpv_try_load(); return 1; }
void video_set_live(int on) { gLiveSrc = on != 0; }
void video_start_silent(int on) { gStartSilent = on != 0; }

void video_load(const char *u) {
  if (!u || !*u) return;
  snprintf(gLastUrl, sizeof gLastUrl, "%s", u);
  gPinchK = -1.0f; gDragTx = 0; gDragTy = 0; gDragK = 1.0f;
  if (mpv_ensure()) {
    av_drop(); rx_stop();
    mpv_load_url(u);
  } else {
    av_load_url(u);
  }
}

void video_load_timed(const char *base, double durSec) {
  (void)durSec;
  char u[4200]; snprintf(u, sizeof u, "%s?t=0", base);
  video_load(u);
}

void video_unload(void) {
  gLastUrl[0] = 0;
  if (use_mpv()) mpv_unload();
  av_drop(); rx_stop();
  snap_publish(NULL, 0, 0);
}

void video_play(void) {
  if (use_mpv()) { int no = 0; M.set_property(gMpv, "pause", SB_MPV_FMT_FLAG, &no); gMpvPaused = 0; return; }
  if (avPl) { [avPl play]; if (gRate != 1.0f) avPl.rate = gRate; avPaused = 0; }
}

void video_pause(void) {
  if (use_mpv()) { int yes = 1; M.set_property(gMpv, "pause", SB_MPV_FMT_FLAG, &yes); gMpvPaused = 1; gMpvState = VID_PAUSED; return; }
  if (avPl) { [avPl pause]; avPaused = 1; avSt = VID_PAUSED; }
}

void video_live_rejoin(void) {
  if (use_mpv()) { if (gLastUrl[0]) mpv_load_url(gLastUrl); return; }
  if (!avItem) return;
  NSValue *v = avItem.seekableTimeRanges.lastObject;
  if (v) { CMTimeRange r = v.CMTimeRangeValue; [avPl seekToTime:CMTimeRangeGetEnd(r)]; }
  [avPl play]; avPaused = 0;
}

void video_seek(double s) {
  if (s < 0) s = 0;
  if (use_mpv()) {
    char buf[32]; snprintf(buf, sizeof buf, "%.3f", s);
    const char *cmd[] = { "seek", buf, "absolute", NULL };
    M.command_async(gMpv, 0, cmd);
    gMpvPos = s; gMpvEnded = 0; gMpvSeekAt = CACurrentMediaTime(); gMpvSettling = 1;
    return;
  }
  if (rxOn) {
    double have = 0;
    if (avItem) for (NSValue *v in avItem.seekableTimeRanges) { double x = cm_secs(CMTimeRangeGetEnd(v.CMTimeRangeValue)); if (x > have) have = x; }
    if (avItem && s >= rxOff && s <= rxOff + have) { [avPl seekToTime:CMTimeMakeWithSeconds(s - rxOff, 600)]; return; }
    int was = avPaused; av_drop(); avPaused = was; avSt = VID_LOADING; rx_begin(rxDur > 0 && s > rxDur ? rxDur : s, 0); return;
  }
  if (avPl) [avPl seekToTime:CMTimeMakeWithSeconds(s, 600)];
}

void video_set_rate(float r) {
  gRate = r > 0 ? r : 1.0f;
  if (use_mpv()) { double d = gRate; M.set_property(gMpv, "speed", SB_MPV_FMT_DOUBLE, &d); return; }
  if (avPl && !avPaused) avPl.rate = gRate;
}
int video_rate_refused(void) { return 0; }

void video_set_volume(int pct, int easeMs) {
  gVolPct = pct < 0 ? 0 : pct > 200 ? 200 : pct;
  if (use_mpv()) { double d = (double)gVolPct; M.set_property(gMpv, "volume", SB_MPV_FMT_DOUBLE, &d); return; }
  avVolTo = (pct > 100 ? 100 : pct) / 100.0f;
  if (easeMs <= 0) { avVol = avVolTo; avVolStep = 0; if (avPl) avPl.volume = avVol; }
  else avVolStep = (avVolTo - avVol) / (easeMs / 1000.0f);
}

double video_time(void) {
  if (use_mpv()) return gMpvPos;
  if (rxOn) return rxOff + (avItem ? cm_secs(avItem.currentTime) : 0);
  return avItem ? cm_secs(avItem.currentTime) : 0;
}

double video_duration(void) {
  if (use_mpv()) return gMpvDur;
  if (rxOn) return rxDur;
  if (!avItem) return 0;
  double d = cm_secs(avItem.duration);
  return d > 0 && d < 1e7 ? d : 0;
}

double video_buffered_end(void) {
  if (use_mpv()) return gMpvBuf > gMpvPos ? gMpvBuf : gMpvPos;
  if (!avItem) return rxOn ? rxOff : 0;
  double e = rxOn ? rxOff : 0;
  for (NSValue *v in avItem.loadedTimeRanges) { double x = (rxOn ? rxOff : 0) + cm_secs(CMTimeRangeGetEnd(v.CMTimeRangeValue)); if (x > e) e = x; }
  return e;
}

VidState video_state(void) { return use_mpv() ? gMpvState : avSt; }
const char *video_error(void) { return use_mpv() ? gMpvErr : avErr; }
int video_live(void) { return use_mpv() ? gMpvLive : avShown; }
int video_has_media(void) { return use_mpv() ? gMpvHasMedia : avHasMedia; }
int video_settling(void) { return use_mpv() ? gMpvSettling : 0; }
int video_width(void) { return use_mpv() ? (gMpvLive ? gMpvW : 0) : (avItem && avShown ? (int)avItem.presentationSize.width : 0); }
int video_height(void) { return use_mpv() ? (gMpvLive ? gMpvH : 0) : (avItem && avShown ? (int)avItem.presentationSize.height : 0); }
int video_has_picture(void) { return use_mpv() ? (gMpvHasPic || gMpvLive) : (avShown != 0); }

double video_fps(void) {
  if (use_mpv()) return gMpvFps;
  if (!avItem) return 0;
  for (AVPlayerItemTrack *t in avItem.tracks)
    if ([t.assetTrack.mediaType isEqualToString:AVMediaTypeVideo]) return t.assetTrack.nominalFrameRate;
  return 0;
}

int video_hdr(char *out, int cap) {
  if (cap <= 0) return 0;
  out[0] = 0;
  if (use_mpv() && gMpvHdr[0]) {
    if (gMpvEdrOn) snprintf(out, (size_t)cap, "%s \xc2\xb7 XDR", gMpvHdr);
    else snprintf(out, (size_t)cap, "%s", gMpvHdr);
    return 1;
  }
  return 0;
}

static AVMediaSelectionGroup *av_group(NSString *kind) {
  if (!avItem) return nil;
  AVAsset *a = avItem.asset;
  if ([a statusOfValueForKey:@"availableMediaCharacteristicsWithMediaSelectionOptions" error:nil] != AVKeyValueStatusLoaded) return nil;
  return [a mediaSelectionGroupForMediaCharacteristic:kind];
}

int video_audio_tracks(VidTrack *out, int max) {
  if (use_mpv()) return mpv_tracks("audio", out, max);
  AVMediaSelectionGroup *g = av_group(AVMediaCharacteristicAudible); int n = 0;
  for (AVMediaSelectionOption *op in g.options) {
    if (n >= max) break;
    VidTrack *t = &out[n]; memset(t, 0, sizeof *t);
    NSString *lg = op.extendedLanguageTag ?: op.locale.languageCode ?: @"";
    snprintf(t->lang, sizeof t->lang, "%s", lg.UTF8String);
    snprintf(t->name, sizeof t->name, "%s", (op.displayName ?: @"").UTF8String);
    t->idx = n++; t->channels = 2;
  }
  return n;
}

int video_audio_current(void) {
  if (use_mpv()) return gMpvAudCur;
  AVMediaSelectionGroup *g = av_group(AVMediaCharacteristicAudible); if (!g) return 0;
  AVMediaSelectionOption *s = [avItem.currentMediaSelection selectedMediaOptionInMediaSelectionGroup:g];
  NSUInteger i = s ? [g.options indexOfObject:s] : 0;
  return i == NSNotFound ? 0 : (int)i;
}

void video_select_audio(int idx) {
  if (use_mpv()) { int64_t v = idx; M.set_property(gMpv, "aid", SB_MPV_FMT_INT64, &v); gMpvAudCur = idx; return; }
  AVMediaSelectionGroup *g = av_group(AVMediaCharacteristicAudible);
  if (g && idx >= 0 && idx < (int)g.options.count) [avItem selectMediaOption:g.options[(NSUInteger)idx] inMediaSelectionGroup:g];
}

int video_text_tracks(VidTrack *out, int max) {
  if (use_mpv()) return mpv_tracks("sub", out, max);
  return 0;
}

void video_select_text(int idx) {
  if (use_mpv()) {
    if (idx < 0) M.set_property_string(gMpv, "sid", "no");
    else { int64_t v = idx; M.set_property(gMpv, "sid", SB_MPV_FMT_INT64, &v); }
  }
}

double video_decoder_busy_left(void) { return 0; }
int video_load_completed(void) { return video_live() || video_state() >= VID_PLAYING; }
VidPlaneCaps video_plane_caps(void) { VidPlaneCaps c = { 1, 0, 0, 0 }; return c; }
int video_partial_plane(void) { return 1; }
int video_audio_unsupported(void) { return 0; }
void video_ss_tick(void) {}

void video_set_surface(int w, int h) { gSurfW = w > 0 ? w : 1; gSurfH = h > 0 ? h : 1; }

void video_set_window(float x, float y, float w, float h) {
  wx = x; wy = y; ww = w; wh = h; gCrop = 0;
  ph_vid_rect[0] = x; ph_vid_rect[1] = y; ph_vid_rect[2] = w; ph_vid_rect[3] = h;
}

int video_set_crop(int sx, int sy, int sw, int sh, float dx, float dy, float dw, float dh) {
  video_set_window(dx, dy, dw, dh);
  gCrop = 1; gCx = sx; gCy = sy; gCw = sw; gCh = sh;
  return 1;
}

void video_size_mode(const char *mode) {
  snprintf(gSizeMode, sizeof gSizeMode, "%s", mode && *mode ? mode : "fit");
}

void video_drag(float tx, float ty, float k) { gDragTx = tx; gDragTy = ty; gDragK = k > 0 ? k : 1.0f; }

void video_pinch(float k) {
  if (gPinchK < 0) gPinchFrom = 1.0f;
  gPinchK = gPinchFrom * k;
}

void video_pinch_end(float k, char *out, size_t cap) {
  gPinchK = -1.0f;
  snprintf(out, cap, "%s", k > 1.25f ? "zoom" : k > 1.08f ? "fill" : "fit");
}

void video_snap_ask(int w, int h) { gSnapAskW = w; gSnapAskH = h; gSnapPending = 1; }

int video_snap_take(unsigned char *rgba, int cap, int *w, int *h) {
  pthread_mutex_lock(&gSnapMu);
  if (!gSnapBuf) { pthread_mutex_unlock(&gSnapMu); return 0; }
  int ok = 0;
  if (gSnapW * gSnapH * 4 <= cap) {
    memcpy(rgba, gSnapBuf, (size_t)gSnapW * gSnapH * 4);
    *w = gSnapW; *h = gSnapH;
    ok = 1;
  }
  free(gSnapBuf); gSnapBuf = NULL;
  pthread_mutex_unlock(&gSnapMu);
  return ok;
}

int video_edge_colors(uint32_t *out4) {
  if (use_mpv()) {
    if (!gMpvEdgesOk) return 0;
    for (int i = 0; i < 4; i++) out4[i] = gMpvEdges[i];
    return 1;
  }
  if (!avEdgesOk) return 0;
  for (int i = 0; i < 4; i++) out4[i] = avEdges[i];
  return 1;
}

void video_pump(void) {
  if (use_mpv()) mpv_pump();
  else av_pump_frame();
}

void video_mac_radius(float r) { gRad = r; }
int video_mac_real(void) { return use_mpv() ? gMpvHasMedia : (avItem != nil); }

static GLuint active_tex(int *tw, int *th) {
  if (use_mpv()) {
    if (!gMpvLive || !gMpvFbo.tex) return 0;
    *tw = gMpvW > 0 ? gMpvW : gMpvFbo.w;
    *th = gMpvH > 0 ? gMpvH : gMpvFbo.h;
    return gMpvFbo.tex;
  }
  if (!avItem || !avShown || !avTex) return 0;
  *tw = avTw; *th = avTh;
  return avTex;
}

static void frame_uv(int tw, int th, float *u0, float *v0, float *u1, float *v1) {
  *u0 = 0; *v0 = 0; *u1 = 1; *v1 = 1;
  if (gCrop && tw > 0 && th > 0) {
    *u0 = (float)gCx / tw; *v0 = (float)gCy / th;
    *u1 = (float)(gCx + gCw) / tw; *v1 = (float)(gCy + gCh) / th;
  }
}

void video_mac_underlay(void) {
  int tw = 0, th = 0;
  GLuint t = active_tex(&tw, &th);
  if (!t) return;
  float u0, v0, u1, v1, dx, dy, dw, dh;
  frame_uv(tw, th, &u0, &v0, &u1, &v1);
  compute_draw_rect(tw, th, &dx, &dy, &dw, &dh);
  ph_vid_rect[0] = dx; ph_vid_rect[1] = dy; ph_vid_rect[2] = dw; ph_vid_rect[3] = dh;
  gfx_rect(0, 0, sb_layout_w, sb_layout_h, 0xff000000u);
  gfx_image(t, dx, dy, dw, dh, gRad, 0xffffffffu, u0, v0, u1, v1);
}

void video_mac_hole(float x, float y, float w, float h, float r, float a) {
  int tw = 0, th = 0;
  GLuint t = active_tex(&tw, &th);
  if (!t || ww <= 0 || wh <= 0) return;
  float u0, v0, u1, v1;
  frame_uv(tw, th, &u0, &v0, &u1, &v1);
  float fu = (x - wx) / ww, fv = (y - wy) / wh, gu = (x + w - wx) / ww, gv = (y + h - wy) / wh;
  unsigned alpha = (unsigned)(255 * (a > 1 ? 1 : a < 0 ? 0 : a));
  gfx_image(t, x, y, w, h, r, (alpha << 24) | 0xffffffu,
    u0 + (u1 - u0) * fu, v0 + (v1 - v0) * fv, u0 + (u1 - u0) * gu, v0 + (v1 - v0) * gv);
}
