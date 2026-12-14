/* Native macOS platform layer for Stremio Origin (AppKit, IOKit, VideoToolbox, MediaPlayer, UserNotifications). */
#import <Cocoa/Cocoa.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#import <VideoToolbox/VideoToolbox.h>
#import <MediaPlayer/MediaPlayer.h>
#import <UserNotifications/UserNotifications.h>
#import <Network/Network.h>
#import <CommonCrypto/CommonDigest.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "platform/plat.h"
#include "platform/mem.h"
#include "core/keys.h"
#include "core/applog.h"
#include "core/store.h"
#include "core/video.h"
#include "phone/phone.h"

/* ---- Globals ---- */
static char assetDir[1024], dataDir[1024], moviesDir[1024];
static SDL_Window *gSdlWin;
static __weak NSWindow *gNsWin;
static int gPlayerOpen;
static int gNativeFull;
static float gAppVol = 1.0f;
static float gAppBright = 0.8f;
static IOPMAssertionID gSleepAssertion = 0;
static int gSleepHeld = 0;
static int gOpenDownloadsFlag = 0;
static int gMacWheelPrecise = 1;
static int gMacWheelPhase = 0; /* 0 none, 1 began/mayBegin, 2 changed/momentum, 3 ended/cancelled */
static unsigned gMacWheelSeq = 0;
static id gScrollMon = nil;

/* ---- Helper: Sleep prevention while a film plays ---- */
void macos_sleep_prevent(int on) {
  on = on != 0;
  if (on == gSleepHeld) return;
  if (on) {
    IOReturn r = IOPMAssertionCreateWithName(
      kIOPMAssertionTypePreventUserIdleDisplaySleep,
      kIOPMAssertionLevelOn,
      CFSTR("Stremio Origin video playback"),
      &gSleepAssertion);
    if (r == kIOReturnSuccess) {
      gSleepHeld = 1;
      fprintf(stderr, "[mac] display sleep prevented\n");
    }
  } else {
    if (gSleepAssertion) IOPMAssertionRelease(gSleepAssertion);
    gSleepAssertion = 0;
    gSleepHeld = 0;
    fprintf(stderr, "[mac] display sleep allowed\n");
  }
}

/* ---- Native macOS Fullscreen toggle ---- */
void macos_toggle_fullscreen(void) {
  @autoreleasepool {
    NSWindow *w = gNsWin ?: NSApp.mainWindow;
    if (w) [w toggleFullScreen:nil];
  }
}

int macos_is_native_fullscreen(void) {
  @autoreleasepool {
    NSWindow *w = gNsWin ?: NSApp.mainWindow;
    if (!w) return 0;
    return (w.styleMask & NSWindowStyleMaskFullScreen) != 0;
  }
}

/* ---- Window & Menu delegate helpers ---- */
@interface SBMacMenuTarget : NSObject
@end

static void push_cmd_key(SDL_Keycode sym) {
  SDL_Event e;
  memset(&e, 0, sizeof e);
  e.type = SDL_KEYDOWN;
  e.key.state = SDL_PRESSED;
  e.key.keysym.sym = sym;
  e.key.keysym.scancode = SDL_GetScancodeFromKey(sym);
  e.key.keysym.mod = KMOD_LGUI;
  SDL_PushEvent(&e);
  e.type = SDL_KEYUP;
  e.key.state = SDL_RELEASED;
  SDL_PushEvent(&e);
}

@implementation SBMacMenuTarget
- (void)openSettings:(id)sender { (void)sender; push_cmd_key(SDLK_COMMA); }
- (void)openSearch:(id)sender   { (void)sender; push_cmd_key(SDLK_f); }
- (void)goHome:(id)sender       { (void)sender; push_cmd_key(SDLK_1); }
- (void)goLib:(id)sender        { (void)sender; push_cmd_key(SDLK_2); }
- (void)goDl:(id)sender         { (void)sender; push_cmd_key(SDLK_3); }
- (void)closeTop:(id)sender     { (void)sender; push_cmd_key(SDLK_w); }
- (void)toggleFull:(id)sender   { (void)sender; macos_toggle_fullscreen(); }
- (void)doCut:(id)sender        { (void)sender; push_cmd_key(SDLK_x); }
- (void)doCopy:(id)sender       { (void)sender; push_cmd_key(SDLK_c); }
- (void)doPaste:(id)sender      { (void)sender; push_cmd_key(SDLK_v); }
- (void)doSelectAll:(id)sender  { (void)sender; push_cmd_key(SDLK_a); }
- (void)doQuit:(id)sender       { (void)sender; SDL_Event e; memset(&e, 0, sizeof e); e.type = SDL_QUIT; SDL_PushEvent(&e); }
- (void)onWinFullscreenEnter:(NSNotification *)n { (void)n; gNativeFull = 1; }
- (void)onWinFullscreenExit:(NSNotification *)n  { (void)n; gNativeFull = 0; }
- (void)onWinResize:(NSNotification *)n {
  NSWindow *w = n.object;
  if (!w || (w.styleMask & NSWindowStyleMaskFullScreen)) return;
  NSSize sz = w.contentLayoutRect.size;
  if (sz.width >= 600 && sz.height >= 400) {
    char buf[32];
    snprintf(buf, sizeof buf, "%dx%d", (int)sz.width, (int)sz.height);
    store_set("macWinSize", buf);
  }
}
@end

static SBMacMenuTarget *gMenuTarget;

static void macos_setup_menu(void) {
  if (!NSApp) return;
  if (!gMenuTarget) gMenuTarget = [SBMacMenuTarget new];

  NSMenu *bar = [[NSMenu alloc] initWithTitle:@""];

  /* App menu */
  NSMenuItem *appItem = [[NSMenuItem alloc] initWithTitle:@"" action:nil keyEquivalent:@""];
  NSMenu *appMenu = [[NSMenu alloc] initWithTitle:@"Stremio Origin"];
  [appMenu addItemWithTitle:@"About Stremio Origin" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
  [appMenu addItem:[NSMenuItem separatorItem]];
  NSMenuItem *setItem = [[NSMenuItem alloc] initWithTitle:@"Settings…" action:@selector(openSettings:) keyEquivalent:@","];
  setItem.target = gMenuTarget;
  [appMenu addItem:setItem];
  [appMenu addItem:[NSMenuItem separatorItem]];
  [appMenu addItemWithTitle:@"Hide Stremio Origin" action:@selector(hide:) keyEquivalent:@"h"];
  NSMenuItem *hideOthers = [[NSMenuItem alloc] initWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"];
  hideOthers.keyEquivalentModifierMask = NSEventModifierFlagOption | NSEventModifierFlagCommand;
  [appMenu addItem:hideOthers];
  [appMenu addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""];
  [appMenu addItem:[NSMenuItem separatorItem]];
  NSMenuItem *quitItem = [[NSMenuItem alloc] initWithTitle:@"Quit Stremio Origin" action:@selector(doQuit:) keyEquivalent:@"q"];
  quitItem.target = gMenuTarget;
  [appMenu addItem:quitItem];
  appItem.submenu = appMenu;
  [bar addItem:appItem];

  /* File menu */
  NSMenuItem *fileItem = [[NSMenuItem alloc] initWithTitle:@"File" action:nil keyEquivalent:@""];
  NSMenu *fileMenu = [[NSMenu alloc] initWithTitle:@"File"];
  NSMenuItem *closeItem = [[NSMenuItem alloc] initWithTitle:@"Close / Back" action:@selector(closeTop:) keyEquivalent:@"w"];
  closeItem.target = gMenuTarget;
  [fileMenu addItem:closeItem];
  fileItem.submenu = fileMenu;
  [bar addItem:fileItem];

  /* Edit menu */
  NSMenuItem *editItem = [[NSMenuItem alloc] initWithTitle:@"Edit" action:nil keyEquivalent:@""];
  NSMenu *editMenu = [[NSMenu alloc] initWithTitle:@"Edit"];
  NSMenuItem *cutI = [[NSMenuItem alloc] initWithTitle:@"Cut" action:@selector(doCut:) keyEquivalent:@"x"]; cutI.target = gMenuTarget; [editMenu addItem:cutI];
  NSMenuItem *cpyI = [[NSMenuItem alloc] initWithTitle:@"Copy" action:@selector(doCopy:) keyEquivalent:@"c"]; cpyI.target = gMenuTarget; [editMenu addItem:cpyI];
  NSMenuItem *pstI = [[NSMenuItem alloc] initWithTitle:@"Paste" action:@selector(doPaste:) keyEquivalent:@"v"]; pstI.target = gMenuTarget; [editMenu addItem:pstI];
  NSMenuItem *allI = [[NSMenuItem alloc] initWithTitle:@"Select All" action:@selector(doSelectAll:) keyEquivalent:@"a"]; allI.target = gMenuTarget; [editMenu addItem:allI];
  editItem.submenu = editMenu;
  [bar addItem:editItem];

  /* View / Navigate menu */
  NSMenuItem *viewItem = [[NSMenuItem alloc] initWithTitle:@"View" action:nil keyEquivalent:@""];
  NSMenu *viewMenu = [[NSMenu alloc] initWithTitle:@"View"];
  NSMenuItem *homeI = [[NSMenuItem alloc] initWithTitle:@"Home" action:@selector(goHome:) keyEquivalent:@"1"]; homeI.target = gMenuTarget; [viewMenu addItem:homeI];
  NSMenuItem *libI  = [[NSMenuItem alloc] initWithTitle:@"Library" action:@selector(goLib:) keyEquivalent:@"2"]; libI.target = gMenuTarget; [viewMenu addItem:libI];
  NSMenuItem *dlI   = [[NSMenuItem alloc] initWithTitle:@"Downloads" action:@selector(goDl:) keyEquivalent:@"3"]; dlI.target = gMenuTarget; [viewMenu addItem:dlI];
  NSMenuItem *srchI = [[NSMenuItem alloc] initWithTitle:@"Search" action:@selector(openSearch:) keyEquivalent:@"f"]; srchI.target = gMenuTarget; [viewMenu addItem:srchI];
  [viewMenu addItem:[NSMenuItem separatorItem]];
  NSMenuItem *fsItem = [[NSMenuItem alloc] initWithTitle:@"Toggle Full Screen" action:@selector(toggleFull:) keyEquivalent:@"f"];
  fsItem.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
  fsItem.target = gMenuTarget;
  [viewMenu addItem:fsItem];
  viewItem.submenu = viewMenu;
  [bar addItem:viewItem];

  /* Window menu */
  NSMenuItem *winItem = [[NSMenuItem alloc] initWithTitle:@"Window" action:nil keyEquivalent:@""];
  NSMenu *winMenu = [[NSMenu alloc] initWithTitle:@"Window"];
  [winMenu addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
  [winMenu addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
  winItem.submenu = winMenu;
  [bar addItem:winItem];

  NSApp.mainMenu = bar;
  NSApp.windowsMenu = winMenu;
}

/* ---- macOS Now Playing & Media Keys ---- */
static struct { int kind; double val; } castQ[16];
static int castQH, castQT;
static pthread_mutex_t castQMu = PTHREAD_MUTEX_INITIALIZER;
static int remoteSetup;

static void push_cast_cmd(int kind, double val) {
  pthread_mutex_lock(&castQMu);
  int next = (castQT + 1) % 16;
  if (next != castQH) { castQ[castQT].kind = kind; castQ[castQT].val = val; castQT = next; }
  pthread_mutex_unlock(&castQMu);
}

static void macos_setup_media_keys(void) {
  if (remoteSetup) return;
  remoteSetup = 1;
  MPRemoteCommandCenter *cc = [MPRemoteCommandCenter sharedCommandCenter];
  cc.playCommand.enabled = YES;
  [cc.playCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    (void)e;
    if (video_has_media()) video_play();
    else push_cast_cmd(1, 0);
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  cc.pauseCommand.enabled = YES;
  [cc.pauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    (void)e;
    if (video_has_media()) video_pause();
    else push_cast_cmd(2, 0);
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  cc.togglePlayPauseCommand.enabled = YES;
  [cc.togglePlayPauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    (void)e;
    if (video_has_media()) {
      if (video_state() == VID_PAUSED) video_play(); else video_pause();
    } else push_cast_cmd(3, 0);
    return MPRemoteCommandHandlerStatusSuccess;
  }];
  cc.changePlaybackPositionCommand.enabled = YES;
  [cc.changePlaybackPositionCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *e) {
    MPChangePlaybackPositionCommandEvent *pe = (MPChangePlaybackPositionCommandEvent *)e;
    if (video_has_media()) video_seek(pe.positionTime);
    else push_cast_cmd(4, pe.positionTime);
    return MPRemoteCommandHandlerStatusSuccess;
  }];
}

void macos_now_playing(const char *title, const char *sub, int playing, double pos, double dur) {
  @autoreleasepool {
    MPNowPlayingInfoCenter *ic = [MPNowPlayingInfoCenter defaultCenter];
    if (!title || !*title) {
      ic.nowPlayingInfo = nil;
      ic.playbackState = MPNowPlayingPlaybackStateStopped;
      return;
    }
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    d[MPMediaItemPropertyTitle] = @(title);
    if (sub && *sub) d[MPMediaItemPropertyArtist] = @(sub);
    if (dur > 0) d[MPMediaItemPropertyPlaybackDuration] = @(dur);
    d[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(pos > 0 ? pos : 0);
    d[MPNowPlayingInfoPropertyPlaybackRate] = @(playing ? 1.0 : 0.0);
    ic.nowPlayingInfo = d;
    ic.playbackState = playing ? MPNowPlayingPlaybackStatePlaying : MPNowPlayingPlaybackStatePaused;
  }
}

/* ---- Network reachability (Wi-Fi / Wired) ---- */
static volatile int gNetWifi = 1;
static nw_path_monitor_t gPathMon;

static void net_watch_start(void) {
  if (gPathMon) return;
  gPathMon = nw_path_monitor_create();
  if (!gPathMon) return;
  nw_path_monitor_set_update_handler(gPathMon, ^(nw_path_t path) {
    BOOL expensive = nw_path_is_expensive(path);
    BOOL ok = nw_path_get_status(path) == nw_path_status_satisfied;
    gNetWifi = ok && !expensive ? 1 : 0;
  });
  nw_path_monitor_set_queue(gPathMon, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
  nw_path_monitor_start(gPathMon);
}

/* ---- plat.h ---- */
void plat_pre_init(const char *appId) {
  (void)appId;
  @autoreleasepool {
    const char *envA = getenv("SB_ASSETS");
    if (envA && *envA) {
      snprintf(assetDir, sizeof assetDir, "%s", envA);
    } else {
      NSString *resAssets = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"assets"];
      if (resAssets && [NSFileManager.defaultManager fileExistsAtPath:resAssets]) {
        snprintf(assetDir, sizeof assetDir, "%s", resAssets.fileSystemRepresentation);
      } else {
        snprintf(assetDir, sizeof assetDir, "assets");
      }
    }

    NSArray<NSString *> *appSup = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
    NSString *base = appSup.firstObject ?: NSHomeDirectory();
    NSString *dir = [base stringByAppendingPathComponent:@"StremioOrigin"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    snprintf(dataDir, sizeof dataDir, "%s", dir.fileSystemRepresentation);

    NSArray<NSString *> *mov = NSSearchPathForDirectoriesInDomains(NSMoviesDirectory, NSUserDomainMask, YES);
    NSString *mBase = mov.firstObject ?: [NSHomeDirectory() stringByAppendingPathComponent:@"Movies"];
    NSString *mDir = [mBase stringByAppendingPathComponent:@"Stremio Origin"];
    snprintf(moviesDir, sizeof moviesDir, "%s", mDir.fileSystemRepresentation);

    applog_start(dataDir);
    net_watch_start();
  }
}

void plat_window_size(int *w, int *h, Uint32 *flags) {
  @autoreleasepool {
    int ww = 1280, hh = 800;
    const char *envS = getenv("SB_WINDOW");
    const char *saved = store_get("macWinSize", "");
    if (envS && sscanf(envS, "%dx%d", &ww, &hh) == 2 && ww >= 320 && hh >= 320) {
    } else if (saved && *saved && sscanf(saved, "%dx%d", &ww, &hh) == 2 && ww >= 600 && hh >= 400) {
    } else {
      NSScreen *scr = NSScreen.mainScreen;
      if (scr) {
        NSRect vf = scr.visibleFrame;
        int maxW = (int)(vf.size.width * 0.86);
        int maxH = (int)(vf.size.height * 0.86);
        if (ww > maxW) ww = maxW;
        if (hh > maxH) hh = maxH;
      }
    }
    *w = ww;
    *h = hh;
    *flags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE;
    if (getenv("SB_HEADLESS")) *flags |= SDL_WINDOW_HIDDEN;
  }
}

void plat_post_window(SDL_Window *w) {
  gSdlWin = w;
  SDL_SetWindowMinimumSize(w, 720, 540);
  @autoreleasepool {
    NSWindow *nsw = nil;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(w, &info) && info.subsystem == SDL_SYSWM_COCOA) {
      nsw = info.info.cocoa.window;
    }
    if (!nsw) nsw = NSApp.mainWindow ?: NSApp.windows.firstObject;
    gNsWin = nsw;

    if (nsw) {
      nsw.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
      nsw.backgroundColor = [NSColor colorWithRed:0x0C/255.0 green:0x0B/255.0 blue:0x11/255.0 alpha:1.0];
      nsw.styleMask |= NSWindowStyleMaskFullSizeContentView;
      nsw.titlebarAppearsTransparent = YES;
      nsw.titleVisibility = NSWindowTitleHidden;
      nsw.collectionBehavior |= NSWindowCollectionBehaviorFullScreenPrimary;
      nsw.movableByWindowBackground = NO;
      gNativeFull = (nsw.styleMask & NSWindowStyleMaskFullScreen) != 0;

      if (!gMenuTarget) gMenuTarget = [SBMacMenuTarget new];
      [NSNotificationCenter.defaultCenter addObserver:gMenuTarget selector:@selector(onWinFullscreenEnter:) name:NSWindowDidEnterFullScreenNotification object:nsw];
      [NSNotificationCenter.defaultCenter addObserver:gMenuTarget selector:@selector(onWinFullscreenExit:) name:NSWindowDidExitFullScreenNotification object:nsw];
      [NSNotificationCenter.defaultCenter addObserver:gMenuTarget selector:@selector(onWinResize:) name:NSWindowDidResizeNotification object:nsw];
    }

    if (!gScrollMon) {
      [[NSUserDefaults standardUserDefaults] registerDefaults:@{ @"AppleMomentumScrollSupported": @YES }];
      [[NSUserDefaults standardUserDefaults] setBool:YES forKey:@"AppleMomentumScrollSupported"];
      gScrollMon = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskScrollWheel handler:^NSEvent *(NSEvent *ev) {
        gMacWheelPrecise = ev.hasPreciseScrollingDeltas ? 1 : 0;
        NSEventPhase ph = ev.phase;
        NSEventPhase mp = ev.momentumPhase;
        if (ph == NSEventPhaseMayBegin || ph == NSEventPhaseBegan) { gMacWheelPhase = 1; gMacWheelSeq++; }
        else if (ph == NSEventPhaseEnded || ph == NSEventPhaseCancelled) gMacWheelPhase = (mp == NSEventPhaseBegan || mp == NSEventPhaseChanged) ? 2 : 3;
        else if (mp == NSEventPhaseEnded || mp == NSEventPhaseCancelled) gMacWheelPhase = 3;
        else if (ph == NSEventPhaseChanged || mp == NSEventPhaseBegan || mp == NSEventPhaseChanged) gMacWheelPhase = 2;
        else gMacWheelPhase = 0;
        return ev;
      }];
    }

    if (!getenv("SB_HEADLESS")) {
      [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
      macos_setup_menu();
      macos_setup_media_keys();
      [NSApp activateIgnoringOtherApps:YES];
    }
  }
}

const char *plat_asset_dir(void) { return assetDir; }
const char *plat_data_dir(void)  { return dataDir; }

int plat_map_key(const SDL_KeyboardEvent *e) {
  switch (e->keysym.sym) {
    case SDLK_LEFT: return K_LEFT;
    case SDLK_RIGHT: return K_RIGHT;
    case SDLK_UP: return K_UP;
    case SDLK_DOWN: return K_DOWN;
    case SDLK_RETURN: case SDLK_KP_ENTER: return K_OK;
    case SDLK_ESCAPE: return K_BACK;
    case SDLK_SPACE: return K_PLAYPAUSE;
    case SDLK_COMMA: return K_REW;
    case SDLK_PERIOD: return K_FF;
    case SDLK_PAGEUP: return K_CH_UP;
    case SDLK_PAGEDOWN: return K_CH_DOWN;
    default: return K_NONE;
  }
}

int plat_text_input(void) { return 1; }

static void hw_model(char *out, size_t cap) {
  size_t len = cap - 1;
  if (sysctlbyname("hw.model", out, &len, NULL, 0) == 0 && len > 0) {
    out[len] = 0;
  } else {
    snprintf(out, cap, "Mac");
  }
}

const char *plat_device_name(void) {
  static char name[160];
  if (!name[0]) {
    @autoreleasepool {
      char m[64]; hw_model(m, sizeof m);
      NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
      snprintf(name, sizeof name, "%s (macOS %ld.%ld.%ld)", m, (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion);
    }
  }
  return name;
}

const char *pplat_hello_name(void) {
  static char hn[32];
  if (!hn[0]) {
    char m[64]; hw_model(m, sizeof m);
    if (strstr(m, "MacBookPro")) snprintf(hn, sizeof hn, "MacBook Pro");
    else if (strstr(m, "MacBookAir")) snprintf(hn, sizeof hn, "MacBook Air");
    else if (strstr(m, "MacBook")) snprintf(hn, sizeof hn, "MacBook");
    else if (strstr(m, "iMac")) snprintf(hn, sizeof hn, "iMac");
    else if (strstr(m, "Macmini")) snprintf(hn, sizeof hn, "Mac mini");
    else if (strstr(m, "MacStudio")) snprintf(hn, sizeof hn, "Mac Studio");
    else if (strstr(m, "MacPro")) snprintf(hn, sizeof hn, "Mac Pro");
    else snprintf(hn, sizeof hn, "Mac");
  }
  return hn;
}

int plat_mem_total_mb(void) {
  if (getenv("SB_MEMMB")) return atoi(getenv("SB_MEMMB"));
  return (int)(NSProcessInfo.processInfo.physicalMemory >> 20);
}

int plat_mem_free_mb(void) {
  if (getenv("SB_MEMFREE")) return atoi(getenv("SB_MEMFREE"));
  vm_size_t ps = 0;
  host_page_size(mach_host_self(), &ps);
  vm_statistics64_data_t vm;
  mach_msg_type_number_t cnt = HOST_VM_INFO64_COUNT;
  if (host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &cnt) == KERN_SUCCESS) {
    uint64_t avail = ((uint64_t)vm.free_count + (uint64_t)vm.inactive_count + (uint64_t)vm.purgeable_count) * ps;
    return (int)(avail >> 20);
  }
  return 4096;
}

void plat_mem_self(int *rssMb, int *swapMb) {
  task_vm_info_data_t vi;
  mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vi, &n) == KERN_SUCCESS) {
    *rssMb = (int)(vi.phys_footprint >> 20);
  } else {
    *rssMb = -1;
  }
  *swapMb = 0;
}

void plat_thread_background(int nice) {
  (void)nice;
  pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
}

int plat_lifecycle(const SDL_Event *e) {
  if (e->type == SDL_APP_DIDENTERFOREGROUND) return 1;
  if (e->type == SDL_APP_DIDENTERBACKGROUND) return -1;
  if (e->type == SDL_WINDOWEVENT) {
    if (e->window.event == SDL_WINDOWEVENT_RESTORED) return 1;
    if (e->window.event == SDL_WINDOWEVENT_MINIMIZED) return -1;
  }
  return 0;
}

const char *plat_ui_locale(void) {
  static char loc[32];
  if (!loc[0]) {
    @autoreleasepool {
      NSString *l = NSLocale.preferredLanguages.firstObject;
      if (l) snprintf(loc, sizeof loc, "%s", l.UTF8String);
    }
  }
  return loc[0] ? loc : NULL;
}

int plat_panel_lines(void) {
  @autoreleasepool {
    NSScreen *s = gNsWin.screen ?: NSScreen.mainScreen;
    if (!s) return 1440;
    return (int)(s.frame.size.height * s.backingScaleFactor + 0.5);
  }
}

int plat_display_hz(void) {
  if (!gSdlWin) return 60;
  int idx = SDL_GetWindowDisplayIndex(gSdlWin);
  SDL_DisplayMode dm;
  if (idx >= 0 && SDL_GetCurrentDisplayMode(idx, &dm) == 0 && dm.refresh_rate >= 30 && dm.refresh_rate <= 240)
    return dm.refresh_rate;
  return 60;
}

void plat_pointer_visible(int on) { (void)on; }
int plat_pointer_can_hide(void) { return 0; }

/* webOS Luna stubs */
char *plat_luna_call(const char *uri, const char *payload, int timeoutMs) { (void)uri; (void)payload; (void)timeoutMs; return NULL; }
unsigned long plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb, void *ud) { (void)uri; (void)payload; (void)cb; (void)ud; return 0; }
unsigned long plat_luna_subscribe_app(const char *uri, const char *payload, PlatLunaCb cb, void *ud) { (void)uri; (void)payload; (void)cb; (void)ud; return 0; }
int plat_luna_send_app(const char *uri, const char *payload) { (void)uri; (void)payload; return 0; }
void plat_luna_cancel(unsigned long handle) { (void)handle; }
void plat_luna_pump(void) {}
int plat_luna_send(const char *uri, const char *payload) { (void)uri; (void)payload; return 0; }

/* ---- pplat_* (Phone/Tablet/Desktop Shell hooks) ---- */
float pplat_density(void) {
  const char *envD = getenv("SB_DENSITY");
  if (envD && atof(envD) > 0) return (float)atof(envD);
  @autoreleasepool {
    NSWindow *w = gNsWin ?: NSApp.mainWindow;
    if (w && w.backingScaleFactor > 0) return (float)w.backingScaleFactor;
    NSScreen *s = NSScreen.mainScreen;
    if (s && s.backingScaleFactor > 0) return (float)s.backingScaleFactor;
  }
  return 2.0f;
}

void pplat_insets(float *top, float *bottom) {
  float sc = pplat_density();
  /* Leave subtle room for the window traffic lights when windowed */
  *top = (gNativeFull || getenv("SB_HEADLESS")) ? 0.0f : 26.0f * sc;
  *bottom = 0.0f;
}

void pplat_insets_lr(float *left, float *right) { *left = 0; *right = 0; }
int pplat_hw_keyboard(void) { return 1; }
float pplat_keyboard(void) { return 0; }
int pplat_tablet_device(void) { const char *e = getenv("SB_PAD"); return e ? atoi(e) : 1; }
int pplat_wheel_precise(void) { return gMacWheelPrecise; }
int pplat_wheel_phase(void)   { return gMacWheelPhase; }
unsigned pplat_wheel_seq(void) { return gMacWheelSeq; }
int pplat_ipad(void) { return 0; }
int pplat_top_island(void) { return 0; }
int pplat_held(void) { return -1; }
void pplat_tilt(float *x, float *y) { *x = 0; *y = 0; }
void pplat_first_frame(void) {}
void pplat_pointer_cursor(int hand) {
  static int curHand = -1;
  hand = hand != 0;
  if (hand == curHand) return;
  curHand = hand;
  @autoreleasepool {
    if (hand) [[NSCursor pointingHandCursor] set];
    else [[NSCursor arrowCursor] set];
  }
}

void pplat_pointer_hide(int hide) {
  if (!hide) pplat_pointer_cursor(0);
  SDL_ShowCursor(hide ? SDL_DISABLE : SDL_ENABLE);
}

void pplat_fullscreen(int on) {
  gPlayerOpen = on != 0;
  macos_sleep_prevent(gPlayerOpen);
  if (gPlayerOpen) {
    pplat_pointer_cursor(0);
  } else {
    SDL_ShowCursor(SDL_ENABLE);
    macos_now_playing(NULL, NULL, 0, 0, 0);
  }
}
int pplat_fullscreen_on(void) { return gPlayerOpen; }

/* ---- Volume, brightness, playback rate, haptics ---- */
float pplat_brightness(float set) {
  if (set >= 0) gAppBright = set < 0 ? 0 : set > 1 ? 1 : set;
  return gAppBright;
}

float pplat_volume(float set) {
  if (set >= 0) {
    gAppVol = set < 0 ? 0 : set > 1 ? 1 : set;
    video_set_volume((int)(gAppVol * 100.0f + 0.5f), 0);
  }
  return gAppVol;
}

void pplat_rate(float r) { video_set_rate(r > 0 ? r : 1.0f); }

void pplat_haptic(void) {
  @autoreleasepool {
    [[NSHapticFeedbackManager defaultPerformer] performFeedbackPattern:NSHapticFeedbackPatternGeneric
                                                       performanceTime:NSHapticFeedbackPerformanceTimeNow];
  }
}

void pplat_haptic_k(int kind, float s) {
  (void)s;
  @autoreleasepool {
    NSHapticFeedbackPattern pat = NSHapticFeedbackPatternGeneric;
    if (kind == HK_CLICK || kind == HK_POP) pat = NSHapticFeedbackPatternAlignment;
    else if (kind == HK_THUD) pat = NSHapticFeedbackPatternLevelChange;
    [[NSHapticFeedbackManager defaultPerformer] performFeedbackPattern:pat
                                                       performanceTime:NSHapticFeedbackPerformanceTimeNow];
  }
}

/* ---- URL & External macOS Video Players ---- */
int pplat_open_url(const char *url) {
  if (!url || !*url) return 0;
  @autoreleasepool {
    NSURL *u = [NSURL URLWithString:@(url)];
    if (!u) return 0;
    return [NSWorkspace.sharedWorkspace openURL:u] ? 1 : 0;
  }
}

typedef struct { const char *label, *key, *bundleId, *schemeFmt; int enc; } MacPlayer;
static const MacPlayer MAC_PLAYERS[] = {
  { "IINA",            "iina",      "com.colliderli.iina",         "iina://weblink?url=%@", 1 },
  { "VLC",             "vlc",       "org.videolan.vlc",            NULL, 0 },
  { "Infuse",          "infuse",    "com.firecore.infuse",         "infuse://x-callback-url/play?url=%@", 1 },
  { "mpv",             "mpv",       "io.mpv",                      NULL, 0 },
  { "Movist Pro",      "movist",    "com.movist.MovistPro",        NULL, 0 },
  { "Elmedia Player",  "elmedia",   "com.eltima.elmedia6",         NULL, 0 },
  { "QuickTime Player","quicktime", "com.apple.QuickTimePlayerX",  NULL, 0 },
};
#define NMACP ((int)(sizeof MAC_PLAYERS / sizeof MAC_PLAYERS[0]))

static NSURL *mac_player_app_url(int i) {
  NSURL *u = [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:@(MAC_PLAYERS[i].bundleId)];
  return u;
}

static const char *cli_mpv_bin(void) {
  const char *paths[] = { "/opt/homebrew/bin/mpv", "/usr/local/bin/mpv" };
  for (int i = 0; i < 2; i++) if (access(paths[i], X_OK) == 0) return paths[i];
  return NULL;
}

static int mac_player_installed(int i) {
  if (mac_player_app_url(i) != nil) return 1;
  if (!strcmp(MAC_PLAYERS[i].key, "mpv") && cli_mpv_bin() != NULL) return 1;
  return 0;
}

int pplat_video_players(char *out, int cap) {
  @autoreleasepool {
    out[0] = 0;
    int n = 0;
    for (int i = 0; i < NMACP; i++) {
      if (mac_player_installed(i)) {
        n += snprintf(out + n, n < cap ? (size_t)(cap - n) : 0, "%s\t%s\n", MAC_PLAYERS[i].label, MAC_PLAYERS[i].key);
      }
    }
    return out[0] != 0;
  }
}

static int launch_mac_player(int i, const char *urlStr, const char *title) {
  @autoreleasepool {
    NSString *s = @(urlStr);
    if (MAC_PLAYERS[i].schemeFmt && mac_player_app_url(i)) {
      NSString *arg = s;
      if (MAC_PLAYERS[i].enc) {
        NSMutableCharacterSet *ok = [NSCharacterSet.alphanumericCharacterSet mutableCopy];
        [ok addCharactersInString:@"-._~"];
        arg = [s stringByAddingPercentEncodingWithAllowedCharacters:ok];
      }
      NSURL *su = [NSURL URLWithString:[NSString stringWithFormat:@(MAC_PLAYERS[i].schemeFmt), arg]];
      if (su && [NSWorkspace.sharedWorkspace openURL:su]) return 1;
    }

    NSURL *appUrl = mac_player_app_url(i);
    if (appUrl) {
      NSURL *mediaUrl = [NSURL URLWithString:s];
      if (!mediaUrl && [s hasPrefix:@"/"]) mediaUrl = [NSURL fileURLWithPath:s];
      if (mediaUrl) {
        NSWorkspaceOpenConfiguration *cfg = [NSWorkspaceOpenConfiguration configuration];
        [NSWorkspace.sharedWorkspace openURLs:@[mediaUrl] withApplicationAtURL:appUrl configuration:cfg completionHandler:^(NSRunningApplication *app, NSError *err) {
          if (err) fprintf(stderr, "[open] %s error: %s\n", MAC_PLAYERS[i].label, err.localizedDescription.UTF8String);
          (void)app;
        }];
        return 1;
      }
    }

    if (!strcmp(MAC_PLAYERS[i].key, "mpv")) {
      const char *bin = cli_mpv_bin();
      if (bin) {
        NSTask *t = [NSTask new];
        t.executableURL = [NSURL fileURLWithPath:@(bin)];
        NSMutableArray *args = [NSMutableArray arrayWithObject:s];
        if (title && *title) [args addObject:[NSString stringWithFormat:@"--force-media-title=%@", @(title)]];
        t.arguments = args;
        NSError *err = nil;
        if ([t launchAndReturnError:&err]) return 1;
      }
    }
    return 0;
  }
}

int pplat_open_external_with(const char *url, const char *title, const char *pkg) {
  if (!url || !*url) return 0;
  @autoreleasepool {
    if (pkg && *pkg) {
      for (int i = 0; i < NMACP; i++) {
        if (!strcmp(MAC_PLAYERS[i].key, pkg) && mac_player_installed(i)) {
          return launch_mac_player(i, url, title);
        }
      }
    }
    for (int i = 0; i < NMACP; i++) {
      if (mac_player_installed(i)) return launch_mac_player(i, url, title);
    }
    return pplat_open_url(url);
  }
}

int pplat_open_external(const char *url, const char *title) {
  return pplat_open_external_with(url, title, "");
}

int pplat_open_player(const char *url, const char *title, const char *headers, double startSec, const char *key) {
  (void)headers; (void)startSec; (void)key;
  return pplat_open_external(url, title);
}

/* ---- Downloads folder & native NSOpenPanel ---- */
int pplat_on_wifi(void) { return gNetWifi; }

static long long free_bytes(const char *path) {
  struct statvfs v;
  if (statvfs(path, &v) == 0) return (long long)v.f_bavail * (long long)v.f_frsize;
  return 0;
}

void pplat_dl_dirs(char *out, size_t cap) {
  @autoreleasepool {
    [NSFileManager.defaultManager createDirectoryAtPath:@(moviesDir) withIntermediateDirectories:YES attributes:nil error:nil];
  }
  snprintf(out, cap, "phone\t%s\t%lld\n", moviesDir, free_bytes(moviesDir));
}

static volatile int gPickState; /* 0 idle, 1 picking, 2 picked, 3 failed/cancelled */
static char gPickedDir[1024];

void pplat_pick_folder(void) {
  if (gPickState == 1) return;
  gPickState = 1;
  gPickedDir[0] = 0;
  dispatch_async(dispatch_get_main_queue(), ^{
    @autoreleasepool {
      NSOpenPanel *p = [NSOpenPanel openPanel];
      p.canChooseFiles = NO;
      p.canChooseDirectories = YES;
      p.canCreateDirectories = YES;
      p.allowsMultipleSelection = NO;
      p.prompt = @"Choose";
      p.message = @"Choose a folder for Stremio Origin downloads";
      if ([NSFileManager.defaultManager fileExistsAtPath:@(moviesDir)]) {
        p.directoryURL = [NSURL fileURLWithPath:@(moviesDir)];
      }
      NSWindow *w = gNsWin ?: NSApp.mainWindow;
      void (^done)(NSModalResponse) = ^(NSModalResponse r) {
        if (r == NSModalResponseOK && p.URL) {
          const char *fs = p.URL.fileSystemRepresentation;
          if (access(fs, W_OK) == 0) {
            snprintf(gPickedDir, sizeof gPickedDir, "%s", fs);
            gPickState = 2;
          } else {
            gPickState = 3;
          }
        } else {
          gPickState = 0;
        }
      };
      if (w) [p beginSheetModalForWindow:w completionHandler:done];
      else done([p runModal]);
    }
  });
}

int pplat_folder_take(char *out, size_t cap) {
  if (gPickState == 2) {
    gPickState = 0;
    snprintf(out, cap, "%s", gPickedDir);
    return 1;
  }
  if (gPickState == 3) {
    gPickState = 0;
    return -1;
  }
  return 0;
}

/* ---- Hardware media capabilities (best.c) ---- */
int pplat_media_caps(void) {
  static int caps = -1;
  if (caps < 0) {
    @autoreleasepool {
      caps = 128; /* HEVC software/general */
      NSScreen *s = NSScreen.mainScreen;
      if (s && s.maximumPotentialExtendedDynamicRangeColorComponentValue > 1.01) caps |= 1; /* HDR10/EDR display */
      if (VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC)) caps |= 32; /* 10-bit HEVC HW decode */
      int cores = (int)NSProcessInfo.processInfo.activeProcessorCount;
      if (VTIsHardwareDecodeSupported('av01') || cores >= 6) caps |= 64; /* AV1 HW or fast multi-core SW */
      fprintf(stderr, "[mac] decoders: HDR screen %s, HEVC%s, AV1 %s (%d cores)\n",
        (caps & 1) ? "yes" : "no",
        (caps & 32) ? " 10-bit HW" : " SW",
        (caps & 64) ? "yes" : "no", cores);
    }
  }
  return caps;
}

/* ---- macOS Notifications (when running inside an .app bundle) ---- */
static int in_bundle(void) {
  static int b = -1;
  if (b < 0) b = [NSBundle.mainBundle.bundlePath hasSuffix:@".app"] ? 1 : 0;
  return b;
}

void pplat_ask_notifications(void) {
  if (!in_bundle()) return;
  @autoreleasepool {
    UNUserNotificationCenter *c = [UNUserNotificationCenter currentNotificationCenter];
    [c requestAuthorizationWithOptions:(UNAuthorizationOptionAlert | UNAuthorizationOptionSound) completionHandler:^(BOOL granted, NSError *err) {
      (void)granted; (void)err;
    }];
  }
}

int pplat_take_open_downloads(void) {
  int v = gOpenDownloadsFlag;
  gOpenDownloadsFlag = 0;
  return v;
}

void pplat_dl_notify(const char *title, const char *text, int pct) { (void)title; (void)text; (void)pct; }
void pplat_dl_notify2(const char *title, const char *text, int pct, const char *sub, const char *lines, const char *art) {
  (void)title; (void)text; (void)pct; (void)sub; (void)lines; (void)art;
}

void pplat_dl_finished2(const char *title, const char *text, const char *art) {
  (void)art;
  if (!in_bundle() || !title || !*title) return;
  @autoreleasepool {
    UNMutableNotificationContent *c = [UNMutableNotificationContent new];
    c.title = @(title);
    if (text && *text) c.body = @(text);
    c.sound = [UNNotificationSound defaultSound];
    UNNotificationRequest *req = [UNNotificationRequest requestWithIdentifier:@"sb.dl.done" content:c trigger:nil];
    [[UNUserNotificationCenter currentNotificationCenter] addNotificationRequest:req withCompletionHandler:nil];
  }
}
void pplat_dl_finished(const char *title, const char *text) { pplat_dl_finished2(title, text, NULL); }

/* ---- Cast / Remote / AirPlay / PiP / Misc ---- */
void pplat_multicast(int on) { (void)on; }
void pplat_cast_notify(const char *title, const char *sub, const char *art, int playing, double pos, double dur) {
  (void)art;
  macos_now_playing(title, sub, playing, pos, dur);
}
int pplat_cast_take(int *kind, double *val) {
  pthread_mutex_lock(&castQMu);
  int got = castQH != castQT;
  if (got) { *kind = castQ[castQH].kind; *val = castQ[castQH].val; castQH = (castQH + 1) % 16; }
  pthread_mutex_unlock(&castQMu);
  return got;
}
int pplat_progress(char *key, int cap, double *pos, double *dur, int *state) { (void)key; (void)cap; (void)pos; (void)dur; (void)state; return 0; }
int pplat_atv_open(const char *ip, const char *link) { (void)ip; (void)link; return -1; }
int pplat_atv_pair_start(const char *ip, const char *name) { (void)ip; (void)name; return -1; }
int pplat_atv_pair_finish(const char *code) { (void)code; return -1; }
void pplat_atv_pair_close(void) {}
int pplat_pip(void) { return 0; }
void pplat_pip_sub(const char *t) { (void)t; }
int pplat_air_button(void) { return 0; }
void pplat_air_pick(float x, float y, float w, float h) { (void)x; (void)y; (void)w; (void)h; }
int pplat_ext_film(char *name, int cap, int controlsUp) { (void)controlsUp; if (cap > 0) name[0] = 0; return 0; }
int pplat_film_window_can(void) { return 0; }
void pplat_film_window_open(const char *title) { (void)title; }
void pplat_app_ended(void) { macos_sleep_prevent(0); macos_now_playing(NULL, NULL, 0, 0, 0); }

/* ---- Self-updating installer for GitHub Releases (.zip / .dmg via Terminal) ---- */
static pthread_mutex_t gUpdMu = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int running, done, pct;
  char url[600], ver[64], sha[72], status[128], err[160];
} gUpd;

static int sha256_file(NSString *path, char hexOut[65]) {
  NSInputStream *in = [NSInputStream inputStreamWithFileAtPath:path];
  if (!in) return 0;
  [in open];
  CC_SHA256_CTX ctx;
  CC_SHA256_Init(&ctx);
  uint8_t buf[32768];
  NSInteger n;
  while ((n = [in read:buf maxLength:sizeof buf]) > 0) {
    CC_SHA256_Update(&ctx, buf, (CC_LONG)n);
  }
  [in close];
  if (n < 0) return 0;
  uint8_t dig[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256_Final(dig, &ctx);
  for (int i = 0; i < CC_SHA256_DIGEST_LENGTH; i++) snprintf(hexOut + i * 2, 3, "%02x", dig[i]);
  hexOut[64] = 0;
  return 1;
}

static void upd_set_status(const char *s, int pct, int done, const char *err) {
  pthread_mutex_lock(&gUpdMu);
  if (s) snprintf(gUpd.status, sizeof gUpd.status, "%s", s);
  gUpd.pct = pct;
  if (done) gUpd.done = done;
  if (err) snprintf(gUpd.err, sizeof gUpd.err, "%s", err);
  if (done) gUpd.running = 0;
  pthread_mutex_unlock(&gUpdMu);
}

static void *upd_thread(void *arg) {
  (void)arg;
  @autoreleasepool {
    char urlStr[600], verStr[64], shaStr[72];
    pthread_mutex_lock(&gUpdMu);
    snprintf(urlStr, sizeof urlStr, "%s", gUpd.url);
    snprintf(verStr, sizeof verStr, "%s", gUpd.ver);
    snprintf(shaStr, sizeof shaStr, "%s", gUpd.sha);
    pthread_mutex_unlock(&gUpdMu);

    NSURL *url = [NSURL URLWithString:@(urlStr)];
    if (!url) { upd_set_status("", -1, -1, "Invalid release URL"); return NULL; }

    NSArray<NSString *> *caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
    NSString *cacheDir = [(caches.firstObject ?: NSTemporaryDirectory()) stringByAppendingPathComponent:@"StremioOrigin/Update"];
    [NSFileManager.defaultManager createDirectoryAtPath:cacheDir withIntermediateDirectories:YES attributes:nil error:nil];

    BOOL isZip = [[url.path lowercaseString] hasSuffix:@".zip"];
    NSString *ext = isZip ? @"zip" : @"dmg";
    NSString *pkgPath = [cacheDir stringByAppendingPathComponent:[NSString stringWithFormat:@"Stremio-Origin-%s.%@", verStr, ext]];
    [NSFileManager.defaultManager removeItemAtPath:pkgPath error:nil];

    __block NSURL *tmpLoc = nil;
    __block NSError *dlErr = nil;
    __block NSInteger statusCode = 0;
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);

    NSURLSession *sess = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration];
    NSURLSessionDownloadTask *task = [sess downloadTaskWithURL:url completionHandler:^(NSURL *loc, NSURLResponse *resp, NSError *err) {
      if ([resp isKindOfClass:[NSHTTPURLResponse class]]) statusCode = ((NSHTTPURLResponse *)resp).statusCode;
      if (loc && !err) {
        NSError *mvErr = nil;
        [NSFileManager.defaultManager moveItemAtURL:loc toURL:[NSURL fileURLWithPath:pkgPath] error:&mvErr];
        if (!mvErr) tmpLoc = [NSURL fileURLWithPath:pkgPath];
        else dlErr = mvErr;
      } else {
        dlErr = err;
      }
      dispatch_semaphore_signal(sem);
    }];
    [task resume];

    while (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC)) != 0) {
      int64_t got = task.countOfBytesReceived, tot = task.countOfBytesExpectedToReceive;
      int pct = tot > 0 ? (int)((got * 100) / tot) : -1;
      if (pct > 100) pct = 100;
      upd_set_status("Downloading…", pct, 0, NULL);
    }
    [sess finishTasksAndInvalidate];

    if (!tmpLoc || (statusCode && statusCode >= 400)) {
      upd_set_status("", -1, -1, dlErr ? dlErr.localizedDescription.UTF8String : "Download failed");
      return NULL;
    }

    if (strlen(shaStr) == 64) {
      upd_set_status("Verifying checksum…", -1, 0, NULL);
      char gotSha[65] = "";
      if (!sha256_file(pkgPath, gotSha) || strcasecmp(gotSha, shaStr) != 0) {
        [NSFileManager.defaultManager removeItemAtPath:pkgPath error:nil];
        upd_set_status("", -1, -1, "Checksum mismatch");
        return NULL;
      }
    }

    NSString *targetApp = @"/Applications/Stremio Origin.app";
    NSString *bundlePath = NSBundle.mainBundle.bundlePath;
    if (bundlePath && [[bundlePath pathExtension] isEqualToString:@"app"]) targetApp = bundlePath;
    NSString *cmdPath = [cacheDir stringByAppendingPathComponent:@"install-update.command"];
    pid_t pid = getpid();

    NSString *sq = [NSString stringWithFormat:
      @"#!/bin/bash\n"
      @"set -euo pipefail\n"
      @"PKG='%@'\n"
      @"TARGET='%@'\n"
      @"APP_PID=%d\n"
      @"STAGE=$(mktemp -d /tmp/stremio-origin-upd.XXXXXX)\n"
      @"MNT=''\n"
      @"cleanup() {\n"
      @"  if [ -n \"$MNT\" ]; then hdiutil detach \"$MNT\" -quiet 2>/dev/null || true; fi\n"
      @"  rm -rf \"$STAGE\" 2>/dev/null || true\n"
      @"}\n"
      @"trap cleanup EXIT\n"
      @"echo ''\n"
      @"echo '=== Updating Stremio Origin to v%s ==='\n"
      @"echo 'Staging new app bundle...'\n"
      @"if [[ \"$PKG\" == *.zip ]]; then\n"
      @"  ditto -xk \"$PKG\" \"$STAGE\"\n"
      @"else\n"
      @"  MNT=\"$STAGE/mnt\"\n"
      @"  mkdir -p \"$MNT\"\n"
      @"  hdiutil attach -nobrowse -readonly -mountpoint \"$MNT\" \"$PKG\" >/dev/null\n"
      @"  cp -R \"$MNT/Stremio Origin.app\" \"$STAGE/Stremio Origin.app\"\n"
      @"fi\n"
      @"NEW_APP=$(find \"$STAGE\" -maxdepth 2 -name 'Stremio Origin.app' -print -quit)\n"
      @"if [ -z \"$NEW_APP\" ]; then\n"
      @"  echo 'Error: Stremio Origin.app not found in update archive.'\n"
      @"  exit 1\n"
      @"fi\n"
      @"echo 'Closing running Stremio Origin...'\n"
      @"kill \"$APP_PID\" 2>/dev/null || true\n"
      @"for _ in $(seq 1 25); do\n"
      @"  kill -0 \"$APP_PID\" 2>/dev/null || break\n"
      @"  sleep 0.2\n"
      @"done\n"
      @"DEST_DIR=$(dirname \"$TARGET\")\n"
      @"echo \"Installing to: $TARGET\"\n"
      @"if [ -w \"$DEST_DIR\" ] && { [ ! -e \"$TARGET\" ] || [ -w \"$TARGET\" ]; }; then\n"
      @"  rm -rf \"$TARGET\"\n"
      @"  ditto \"$NEW_APP\" \"$TARGET\"\n"
      @"  xattr -cr \"$TARGET\" 2>/dev/null || true\n"
      @"else\n"
      @"  echo 'Administrator password required to replace the app bundle:'\n"
      @"  sudo rm -rf \"$TARGET\"\n"
      @"  sudo ditto \"$NEW_APP\" \"$TARGET\"\n"
      @"  sudo xattr -cr \"$TARGET\" 2>/dev/null || true\n"
      @"fi\n"
      @"rm -f \"$PKG\" 2>/dev/null || true\n"
      @"echo 'Relaunching Stremio Origin...'\n"
      @"open -n \"$TARGET\"\n"
      @"echo 'Update complete! You can close this Terminal window.'\n",
      [pkgPath stringByReplacingOccurrencesOfString:@"'" withString:@"'\\''"],
      [targetApp stringByReplacingOccurrencesOfString:@"'" withString:@"'\\''"],
      (int)pid,
      verStr];

    NSError *wErr = nil;
    if (![sq writeToFile:cmdPath atomically:YES encoding:NSUTF8StringEncoding error:&wErr]) {
      upd_set_status("", -1, -1, wErr ? wErr.localizedDescription.UTF8String : "Could not write installer script");
      return NULL;
    }
    chmod(cmdPath.fileSystemRepresentation, 0755);

    upd_set_status("Opening Terminal to finish update…", -1, 1, NULL);
    dispatch_async(dispatch_get_main_queue(), ^{
      NSTask *t = [NSTask new];
      t.executableURL = [NSURL fileURLWithPath:@"/usr/bin/open"];
      t.arguments = @[ @"-a", @"Terminal", cmdPath ];
      [t launchAndReturnError:nil];
    });
    return NULL;
  }
}

int macos_update_install(const char *url, const char *ver, const char *sha) {
  if (!url || !*url || !ver || !*ver) return 0;
  pthread_mutex_lock(&gUpdMu);
  if (gUpd.running) { pthread_mutex_unlock(&gUpdMu); return 1; }
  memset(&gUpd, 0, sizeof gUpd);
  gUpd.running = 1;
  gUpd.pct = -1;
  snprintf(gUpd.url, sizeof gUpd.url, "%s", url);
  snprintf(gUpd.ver, sizeof gUpd.ver, "%s", ver);
  if (sha) snprintf(gUpd.sha, sizeof gUpd.sha, "%s", sha);
  snprintf(gUpd.status, sizeof gUpd.status, "Downloading…");
  pthread_mutex_unlock(&gUpdMu);
  pthread_t th;
  if (pthread_create(&th, NULL, upd_thread, NULL) != 0) {
    pthread_mutex_lock(&gUpdMu); gUpd.running = 0; pthread_mutex_unlock(&gUpdMu);
    return 0;
  }
  pthread_detach(th);
  return 1;
}

int macos_update_poll(char *status, size_t cap, int *pct, int *done, char *err, size_t ecap) {
  pthread_mutex_lock(&gUpdMu);
  int active = gUpd.running || gUpd.done != 0;
  if (status && cap) snprintf(status, cap, "%s", gUpd.status);
  if (pct) *pct = gUpd.pct;
  if (done) *done = gUpd.done;
  if (err && ecap) snprintf(err, ecap, "%s", gUpd.err);
  if (gUpd.done != 0) gUpd.done = 0;
  pthread_mutex_unlock(&gUpdMu);
  return active;
}
