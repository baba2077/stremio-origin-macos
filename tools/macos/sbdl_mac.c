/* Native macOS multi-connection HTTP(S) download engine implementing src/phone/sbdl.h.
 * Uses macOS system libcurl + pthreads + pwrite() for up to 8 parallel Range workers,
 * pause/resume with chunk persistence in <storageDir>/sbdl_tasks.json, and zero extra deps.
 */
#include "phone/sbdl.h"
#include "cJSON.h"
#include <curl/curl.h>
#include <pthread.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define MAX_TASKS 64
#define MAX_CONNS 8
#define CHUNK_BYTES (2LL * 1024LL * 1024LL)

typedef struct {
  int used;
  char id[48];
  char url[4096];
  char finalUrl[4096];
  char dir[1024];
  char name[256];
  char path[1024];
  char headers[2048];
  char err[200];

  int state;          /* SBDL_* */
  int stop;           /* signal workers to stop */
  int deleteOnStop;
  int maxConns;
  int rangeOk;
  int fd;

  int64_t total;
  int64_t done;
  int64_t speed;
  int activeWorkers;
  int coordRunning;

  /* Chunk tracking for Range downloads */
  int64_t chunkSize;
  int nChunks;
  uint8_t *chunkDone; /* 0 = pending, 1 = in-flight, 2 = complete */
  int64_t *chunkGot;  /* bytes written in this chunk so far */

  /* Speed tracking */
  double lastSpdAt;
  int64_t lastSpdBytes;
  double emaSpeed;

  /* Retry/persist throttling */
  double lastSaveAt;
  int hadErr;
  char lastErr[200];
} Task;

static pthread_mutex_t gMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gCond = PTHREAD_COND_INITIALIZER;
static Task gTasks[MAX_TASKS];
static char gStoreDir[1024];
static int gDefaultConns = 8;
static int gStarted;
static unsigned gNextId = 1;

static double now_sec(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (double)tv.tv_sec + (double)tv.tv_usec / 1e6;
}

static void mkdir_p(const char *path) {
  if (!path || !*path) return;
  char tmp[1024];
  snprintf(tmp, sizeof tmp, "%s", path);
  size_t len = strlen(tmp);
  if (len == 0) return;
  if (len > 1 && tmp[len - 1] == '/') tmp[len - 1] = 0;
  for (char *p = tmp + 1; *p; p++) {
    if (*p == '/') {
      *p = 0;
      mkdir(tmp, 0755);
      *p = '/';
    }
  }
  mkdir(tmp, 0755);
}

static void save_tasks_locked(void) {
  if (!gStoreDir[0]) return;
  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < MAX_TASKS; i++) {
    Task *t = &gTasks[i];
    if (!t->used) continue;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", t->id);
    cJSON_AddStringToObject(o, "url", t->url);
    cJSON_AddStringToObject(o, "finalUrl", t->finalUrl);
    cJSON_AddStringToObject(o, "dir", t->dir);
    cJSON_AddStringToObject(o, "name", t->name);
    cJSON_AddStringToObject(o, "path", t->path);
    cJSON_AddStringToObject(o, "headers", t->headers);
    cJSON_AddNumberToObject(o, "state", t->state == SBDL_RUNNING ? SBDL_PAUSED : t->state);
    cJSON_AddNumberToObject(o, "total", (double)t->total);
    cJSON_AddNumberToObject(o, "done", (double)t->done);
    cJSON_AddNumberToObject(o, "rangeOk", t->rangeOk);
    cJSON_AddNumberToObject(o, "maxConns", t->maxConns);
    cJSON_AddNumberToObject(o, "chunkSize", (double)t->chunkSize);
    cJSON_AddNumberToObject(o, "nChunks", t->nChunks);
    if (t->nChunks > 0 && t->chunkDone) {
      cJSON *cd = cJSON_AddArrayToObject(o, "chunks");
      for (int c = 0; c < t->nChunks; c++) {
        if (t->chunkDone[c] == 2) cJSON_AddItemToArray(cd, cJSON_CreateNumber(c));
      }
    }
    cJSON_AddItemToArray(arr, o);
  }
  char *json = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  if (!json) return;
  char tmp[1100], dst[1100];
  snprintf(dst, sizeof dst, "%s/sbdl_tasks.json", gStoreDir);
  snprintf(tmp, sizeof tmp, "%s.tmp", dst);
  FILE *f = fopen(tmp, "wb");
  if (f) {
    fwrite(json, 1, strlen(json), f);
    fclose(f);
    rename(tmp, dst);
  }
  free(json);
}

static void load_tasks_locked(void) {
  if (!gStoreDir[0]) return;
  char src[1100];
  snprintf(src, sizeof src, "%s/sbdl_tasks.json", gStoreDir);
  FILE *f = fopen(src, "rb");
  if (!f) return;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz <= 0 || sz > 8 * 1024 * 1024) { fclose(f); return; }
  char *buf = malloc((size_t)sz + 1);
  if (!buf) { fclose(f); return; }
  size_t r = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  buf[r] = 0;

  cJSON *arr = cJSON_Parse(buf);
  free(buf);
  if (!cJSON_IsArray(arr)) { cJSON_Delete(arr); return; }

  const cJSON *o;
  cJSON_ArrayForEach(o, arr) {
    int slot = -1;
    for (int i = 0; i < MAX_TASKS; i++) if (!gTasks[i].used) { slot = i; break; }
    if (slot < 0) break;
    Task *t = &gTasks[slot];
    memset(t, 0, sizeof *t);
    t->used = 1;
    t->fd = -1;
    const cJSON *v;
    if ((v = cJSON_GetObjectItem(o, "id")) && cJSON_IsString(v)) snprintf(t->id, sizeof t->id, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(o, "url")) && cJSON_IsString(v)) snprintf(t->url, sizeof t->url, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(o, "finalUrl")) && cJSON_IsString(v)) snprintf(t->finalUrl, sizeof t->finalUrl, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(o, "dir")) && cJSON_IsString(v)) snprintf(t->dir, sizeof t->dir, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(o, "name")) && cJSON_IsString(v)) snprintf(t->name, sizeof t->name, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(o, "path")) && cJSON_IsString(v)) snprintf(t->path, sizeof t->path, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(o, "headers")) && cJSON_IsString(v)) snprintf(t->headers, sizeof t->headers, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(o, "state")) && cJSON_IsNumber(v)) t->state = (int)v->valuedouble;
    if ((v = cJSON_GetObjectItem(o, "total")) && cJSON_IsNumber(v)) t->total = (int64_t)v->valuedouble;
    if ((v = cJSON_GetObjectItem(o, "rangeOk")) && cJSON_IsNumber(v)) t->rangeOk = (int)v->valuedouble;
    if ((v = cJSON_GetObjectItem(o, "maxConns")) && cJSON_IsNumber(v)) t->maxConns = (int)v->valuedouble;
    if ((v = cJSON_GetObjectItem(o, "chunkSize")) && cJSON_IsNumber(v)) t->chunkSize = (int64_t)v->valuedouble;
    if ((v = cJSON_GetObjectItem(o, "nChunks")) && cJSON_IsNumber(v)) t->nChunks = (int)v->valuedouble;
    if (t->nChunks > 0 && t->nChunks < 200000 && t->chunkSize > 0) {
      t->chunkDone = calloc((size_t)t->nChunks, 1);
      t->chunkGot = calloc((size_t)t->nChunks, sizeof(int64_t));
      const cJSON *cd = cJSON_GetObjectItem(o, "chunks");
      int64_t done = 0;
      const cJSON *ci;
      cJSON_ArrayForEach(ci, cd) {
        if (!cJSON_IsNumber(ci)) continue;
        int idx = (int)ci->valuedouble;
        if (idx >= 0 && idx < t->nChunks && t->chunkDone) {
          t->chunkDone[idx] = 2;
          int64_t start = (int64_t)idx * t->chunkSize;
          int64_t end = start + t->chunkSize;
          if (t->total > 0 && end > t->total) end = t->total;
          t->chunkGot[idx] = end - start;
          done += end - start;
        }
      }
      t->done = done;
    } else if ((v = cJSON_GetObjectItem(o, "done")) && cJSON_IsNumber(v)) {
      t->done = (int64_t)v->valuedouble;
    }
    if (t->state == SBDL_DONE && t->total > 0) t->done = t->total;
  }
  cJSON_Delete(arr);
}

static struct curl_slist *make_headers(const char *raw) {
  if (!raw || !*raw) return NULL;
  struct curl_slist *list = NULL;
  char copy[2048];
  snprintf(copy, sizeof copy, "%s", raw);
  char *save = NULL;
  for (char *ln = strtok_r(copy, "\r\n", &save); ln; ln = strtok_r(NULL, "\r\n", &save)) {
    while (*ln == ' ' || *ln == '\t') ln++;
    if (*ln) list = curl_slist_append(list, ln);
  }
  return list;
}

static void sanitize_name(const char *in, char *out, size_t cap) {
  size_t k = 0;
  for (const char *p = in; p && *p && k + 1 < cap; p++) {
    unsigned char c = (unsigned char)*p;
    if (c == '/' || c == '\\' || c == ':' || c < 32) out[k++] = '_';
    else out[k++] = (char)c;
  }
  while (k > 0 && (out[k - 1] == ' ' || out[k - 1] == '.')) k--;
  out[k] = 0;
  if (!out[0]) snprintf(out, cap, "download.bin");
}

static void parse_basename(const char *url, char *out, size_t cap) {
  const char *p = strstr(url, "://");
  p = p ? strchr(p + 3, '/') : url;
  if (!p) { snprintf(out, cap, "download.bin"); return; }
  const char *q = strpbrk(p, "?#");
  size_t len = q ? (size_t)(q - p) : strlen(p);
  char path[1024];
  if (len >= sizeof path) len = sizeof path - 1;
  memcpy(path, p, len);
  path[len] = 0;
  char *sl = strrchr(path, '/');
  const char *base = sl ? sl + 1 : path;
  if (!*base) base = "download.bin";
  char dec[512];
  size_t j = 0;
  for (size_t i = 0; base[i] && j + 1 < sizeof dec; i++) {
    if (base[i] == '%' && isxdigit((unsigned char)base[i + 1]) && isxdigit((unsigned char)base[i + 2])) {
      char h[3] = { base[i + 1], base[i + 2], 0 };
      dec[j++] = (char)strtol(h, NULL, 16);
      i += 2;
    } else {
      dec[j++] = base[i];
    }
  }
  dec[j] = 0;
  sanitize_name(dec, out, cap);
}

typedef struct {
  int rangeOk;
  int64_t total;
  char dispName[256];
} ProbeInfo;

static size_t probe_hdr_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
  size_t n = size * nmemb;
  ProbeInfo *pi = (ProbeInfo *)ud;
  if (n > 15 && !strncasecmp(ptr, "Accept-Ranges:", 14)) {
    if (strcasestr(ptr + 14, "bytes")) pi->rangeOk = 1;
  } else if (n > 15 && !strncasecmp(ptr, "Content-Range:", 14)) {
    const char *sl = memchr(ptr + 14, '/', n - 14);
    if (sl) {
      int64_t tot = atoll(sl + 1);
      if (tot > 0) { pi->total = tot; pi->rangeOk = 1; }
    }
  } else if (n > 20 && !strncasecmp(ptr, "Content-Disposition:", 20)) {
    char ln[512];
    size_t l = n < sizeof ln - 1 ? n : sizeof ln - 1;
    memcpy(ln, ptr, l); ln[l] = 0;
    const char *fn = strcasestr(ln, "filename=");
    if (fn) {
      fn += 9;
      while (*fn == ' ' || *fn == '"') fn++;
      char raw[256]; size_t k = 0;
      while (*fn && *fn != '"' && *fn != ';' && *fn != '\r' && *fn != '\n' && k + 1 < sizeof raw) raw[k++] = *fn++;
      raw[k] = 0;
      if (raw[0]) sanitize_name(raw, pi->dispName, sizeof pi->dispName);
    }
  }
  return n;
}

static size_t probe_discard_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
  (void)ptr; (void)ud;
  return 0; /* stop body immediately */
}

static void probe_url(const char *url, const char *headers, ProbeInfo *pi, char *finalUrl, size_t finalCap) {
  memset(pi, 0, sizeof *pi);
  if (finalUrl && finalCap) snprintf(finalUrl, finalCap, "%s", url);
  CURL *c = curl_easy_init();
  if (!c) return;
  struct curl_slist *hdrs = make_headers(headers);
  curl_easy_setopt(c, CURLOPT_URL, url);
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 12L);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
  curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(c, CURLOPT_RANGE, "0-0");
  if (hdrs) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
  curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, probe_hdr_cb);
  curl_easy_setopt(c, CURLOPT_HEADERDATA, pi);
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, probe_discard_cb);
  curl_easy_perform(c);

  long code = 0;
  curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  if (code == 206) pi->rangeOk = 1;
  if (pi->total <= 0) {
    curl_off_t cl = -1;
    if (curl_easy_getinfo(c, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl) == CURLE_OK && cl > 1) {
      pi->total = (int64_t)cl;
    }
  }
  char *eff = NULL;
  if (curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff) == CURLE_OK && eff && *eff && finalUrl) {
    snprintf(finalUrl, finalCap, "%s", eff);
  }
  if (hdrs) curl_slist_free_all(hdrs);
  curl_easy_cleanup(c);
}

typedef struct {
  Task *t;
  int chunkIdx;
  int64_t start;
  int64_t end;
  int64_t offset;
  int fd;
} WorkerCtx;

static size_t range_write_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
  WorkerCtx *wc = (WorkerCtx *)ud;
  Task *t = wc->t;
  size_t n = size * nmemb;
  if (n == 0) return 0;

  pthread_mutex_lock(&gMu);
  int stop = t->stop;
  pthread_mutex_unlock(&gMu);
  if (stop) return 0;

  int64_t pos = wc->offset;
  size_t written = 0;
  while (written < n) {
    ssize_t w = pwrite(wc->fd, ptr + written, n - written, (off_t)(pos + (int64_t)written));
    if (w < 0) {
      if (errno == EINTR) continue;
      return 0;
    }
    written += (size_t)w;
  }
  wc->offset += (int64_t)written;

  pthread_mutex_lock(&gMu);
  t->done += (int64_t)written;
  if (wc->chunkIdx >= 0 && t->chunkGot) t->chunkGot[wc->chunkIdx] += (int64_t)written;
  double now = now_sec();
  if (t->lastSpdAt <= 0) {
    t->lastSpdAt = now;
    t->lastSpdBytes = t->done;
  } else if (now - t->lastSpdAt >= 0.25) {
    double dt = now - t->lastSpdAt;
    double inst = (double)(t->done - t->lastSpdBytes) / dt;
    if (inst < 0) inst = 0;
    t->emaSpeed = t->emaSpeed <= 0 ? inst : (t->emaSpeed * 0.65 + inst * 0.35);
    t->speed = (int64_t)t->emaSpeed;
    t->lastSpdAt = now;
    t->lastSpdBytes = t->done;
  }
  pthread_mutex_unlock(&gMu);
  return n;
}

static int range_xfer_cb(void *ud, curl_off_t dlt, curl_off_t dln, curl_off_t ult, curl_off_t uln) {
  (void)dlt; (void)dln; (void)ult; (void)uln;
  WorkerCtx *wc = (WorkerCtx *)ud;
  pthread_mutex_lock(&gMu);
  int stop = wc->t->stop;
  pthread_mutex_unlock(&gMu);
  return stop ? 1 : 0;
}

static void *range_worker_fn(void *arg) {
  Task *t = (Task *)arg;
  for (;;) {
    int cidx = -1;
    int64_t cStart = 0, cEnd = 0, cGot = 0;
    char url[4096], hdrsRaw[2048];
    int fd = -1;

    pthread_mutex_lock(&gMu);
    if (t->stop || t->hadErr) { pthread_mutex_unlock(&gMu); break; }
    for (int i = 0; i < t->nChunks; i++) {
      if (t->chunkDone[i] == 0) {
        t->chunkDone[i] = 1;
        cidx = i;
        cStart = (int64_t)i * t->chunkSize;
        cEnd = cStart + t->chunkSize - 1;
        if (t->total > 0 && cEnd >= t->total) cEnd = t->total - 1;
        cGot = t->chunkGot[i];
        break;
      }
    }
    fd = t->fd;
    snprintf(url, sizeof url, "%s", t->finalUrl[0] ? t->finalUrl : t->url);
    snprintf(hdrsRaw, sizeof hdrsRaw, "%s", t->headers);
    pthread_mutex_unlock(&gMu);

    if (cidx < 0) break;

    int64_t reqStart = cStart + cGot;
    if (reqStart > cEnd) {
      pthread_mutex_lock(&gMu);
      t->chunkDone[cidx] = 2;
      pthread_mutex_unlock(&gMu);
      continue;
    }

    CURL *c = curl_easy_init();
    if (!c) {
      pthread_mutex_lock(&gMu);
      t->chunkDone[cidx] = 0;
      t->hadErr = 1;
      snprintf(t->lastErr, sizeof t->lastErr, "curl init failed");
      pthread_mutex_unlock(&gMu);
      break;
    }

    char rangeStr[64];
    snprintf(rangeStr, sizeof rangeStr, "%lld-%lld", (long long)reqStart, (long long)cEnd);
    WorkerCtx wc = { t, cidx, cStart, cEnd, reqStart, fd };
    struct curl_slist *hdrs = make_headers(hdrsRaw);

    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_RANGE, rangeStr);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    if (hdrs) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, range_write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &wc);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, range_xfer_cb);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &wc);

    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    if (hdrs) curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);

    pthread_mutex_lock(&gMu);
    if (t->stop) {
      t->chunkDone[cidx] = 0;
      pthread_mutex_unlock(&gMu);
      break;
    }
    if (rc == CURLE_OK && (code == 200 || code == 206) && wc.offset > cEnd) {
      t->chunkDone[cidx] = 2;
      double now = now_sec();
      if (now - t->lastSaveAt > 2.0) {
        t->lastSaveAt = now;
        save_tasks_locked();
      }
    } else {
      /* Reset partial chunk progress cleanly */
      int64_t expected = wc.offset - reqStart;
      if (expected > 0) {
        t->done -= expected;
        if (t->done < 0) t->done = 0;
        t->chunkGot[cidx] -= expected;
        if (t->chunkGot[cidx] < 0) t->chunkGot[cidx] = 0;
      }
      t->chunkDone[cidx] = 0;
      t->hadErr = 1;
      snprintf(t->lastErr, sizeof t->lastErr, "HTTP %ld (%s)", code, curl_easy_strerror(rc));
      pthread_mutex_unlock(&gMu);
      break;
    }
    pthread_mutex_unlock(&gMu);
  }

  pthread_mutex_lock(&gMu);
  t->activeWorkers--;
  pthread_cond_broadcast(&gCond);
  pthread_mutex_unlock(&gMu);
  return NULL;
}

static size_t stream_write_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
  WorkerCtx *wc = (WorkerCtx *)ud;
  return range_write_cb(ptr, size, nmemb, wc);
}

static void *coord_fn(void *arg) {
  Task *t = (Task *)arg;

  char url[4096], hdrsRaw[2048], dir[1024], name[256], path[1024];
  int maxConns = 8, needProbe = 0;
  pthread_mutex_lock(&gMu);
  snprintf(url, sizeof url, "%s", t->finalUrl[0] ? t->finalUrl : t->url);
  snprintf(hdrsRaw, sizeof hdrsRaw, "%s", t->headers);
  snprintf(dir, sizeof dir, "%s", t->dir);
  snprintf(name, sizeof name, "%s", t->name);
  snprintf(path, sizeof path, "%s", t->path);
  maxConns = t->maxConns > 0 ? t->maxConns : gDefaultConns;
  if (maxConns < 1) maxConns = 1;
  if (maxConns > MAX_CONNS) maxConns = MAX_CONNS;
  needProbe = (t->total <= 0 || !t->path[0]);
  t->state = SBDL_RUNNING;
  t->hadErr = 0;
  t->err[0] = 0;
  t->lastSpdAt = now_sec();
  t->lastSpdBytes = t->done;
  t->emaSpeed = 0;
  t->speed = 0;
  pthread_mutex_unlock(&gMu);

  if (needProbe) {
    ProbeInfo pi;
    char eff[4096];
    probe_url(url, hdrsRaw, &pi, eff, sizeof eff);
    pthread_mutex_lock(&gMu);
    if (t->stop) {
      t->coordRunning = 0;
      pthread_cond_broadcast(&gCond);
      pthread_mutex_unlock(&gMu);
      return NULL;
    }
    snprintf(t->finalUrl, sizeof t->finalUrl, "%s", eff);
    snprintf(url, sizeof url, "%s", eff);
    if (!t->name[0]) {
      if (pi.dispName[0]) snprintf(t->name, sizeof t->name, "%s", pi.dispName);
      else parse_basename(eff, t->name, sizeof t->name);
    }
    mkdir_p(t->dir);
    snprintf(t->path, sizeof t->path, "%s/%s", t->dir, t->name);
    snprintf(path, sizeof path, "%s", t->path);
    t->total = pi.total;
    t->rangeOk = pi.rangeOk && pi.total > 0;
    if (t->rangeOk) {
      t->chunkSize = CHUNK_BYTES;
      while ((t->total + t->chunkSize - 1) / t->chunkSize > 32768) t->chunkSize *= 2;
      t->nChunks = (int)((t->total + t->chunkSize - 1) / t->chunkSize);
      free(t->chunkDone); free(t->chunkGot);
      t->chunkDone = calloc((size_t)t->nChunks, 1);
      t->chunkGot = calloc((size_t)t->nChunks, sizeof(int64_t));
    }
    save_tasks_locked();
    pthread_mutex_unlock(&gMu);
  }

  int fd = open(path, O_CREAT | O_RDWR, 0644);
  if (fd < 0) {
    pthread_mutex_lock(&gMu);
    snprintf(t->err, sizeof t->err, "cannot open file: %s", strerror(errno));
    t->state = SBDL_ERROR;
    t->coordRunning = 0;
    save_tasks_locked();
    pthread_cond_broadcast(&gCond);
    pthread_mutex_unlock(&gMu);
    return NULL;
  }

  pthread_mutex_lock(&gMu);
  t->fd = fd;
  int nChunks = t->nChunks;
  int rangeOk = t->rangeOk && nChunks > 0 && maxConns > 1;
  pthread_mutex_unlock(&gMu);

  if (rangeOk) {
    int nWorkers = maxConns;
    if (nWorkers > nChunks) nWorkers = nChunks;
    pthread_t th[MAX_CONNS];
    int spawned = 0;
    pthread_mutex_lock(&gMu);
    for (int i = 0; i < nWorkers; i++) {
      t->activeWorkers++;
      if (pthread_create(&th[i], NULL, range_worker_fn, t) == 0) {
        spawned++;
      } else {
        t->activeWorkers--;
      }
    }
    pthread_mutex_unlock(&gMu);
    for (int i = 0; i < spawned; i++) pthread_join(th[i], NULL);
  } else {
    /* Single-connection sequential streaming fallback */
    pthread_mutex_lock(&gMu);
    t->activeWorkers = 1;
    t->done = 0;
    pthread_mutex_unlock(&gMu);
    ftruncate(fd, 0);

    CURL *c = curl_easy_init();
    if (!c) {
      pthread_mutex_lock(&gMu);
      t->activeWorkers = 0;
      t->hadErr = 1;
      snprintf(t->lastErr, sizeof t->lastErr, "curl init failed");
      pthread_mutex_unlock(&gMu);
    } else {
      WorkerCtx wc = { t, -1, 0, -1, 0, fd };
      struct curl_slist *hdrs = make_headers(hdrsRaw);
      curl_easy_setopt(c, CURLOPT_URL, url);
      curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
      curl_easy_setopt(c, CURLOPT_MAXREDIRS, 10L);
      curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
      curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);
      curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
      curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
      if (hdrs) curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
      curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, stream_write_cb);
      curl_easy_setopt(c, CURLOPT_WRITEDATA, &wc);
      curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
      curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, range_xfer_cb);
      curl_easy_setopt(c, CURLOPT_XFERINFODATA, &wc);
      CURLcode rc = curl_easy_perform(c);
      long code = 0;
      curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
      if (hdrs) curl_slist_free_all(hdrs);
      curl_easy_cleanup(c);

      pthread_mutex_lock(&gMu);
      t->activeWorkers = 0;
      if (!t->stop && (rc != CURLE_OK || code >= 400)) {
        t->hadErr = 1;
        snprintf(t->lastErr, sizeof t->lastErr, "HTTP %ld (%s)", code, curl_easy_strerror(rc));
      } else if (!t->stop && t->total <= 0) {
        t->total = wc.offset;
      }
      pthread_mutex_unlock(&gMu);
    }
  }

  close(fd);
  pthread_mutex_lock(&gMu);
  t->fd = -1;
  t->speed = 0;
  if (t->stop) {
    if (!t->deleteOnStop) t->state = SBDL_PAUSED;
  } else if (t->hadErr) {
    t->state = SBDL_ERROR;
    snprintf(t->err, sizeof t->err, "%s", t->lastErr);
  } else {
    int allDone = 1;
    if (t->rangeOk && t->nChunks > 0 && t->chunkDone) {
      for (int i = 0; i < t->nChunks; i++) if (t->chunkDone[i] != 2) { allDone = 0; break; }
    }
    if (allDone) {
      if (t->total > 0) t->done = t->total;
      t->state = SBDL_DONE;
    } else {
      t->state = SBDL_PAUSED;
    }
  }
  t->coordRunning = 0;
  if (!t->deleteOnStop) save_tasks_locked();
  pthread_cond_broadcast(&gCond);
  pthread_mutex_unlock(&gMu);
  return NULL;
}

static Task *find_task_locked(const char *id) {
  if (!id || !*id) return NULL;
  for (int i = 0; i < MAX_TASKS; i++) {
    if (gTasks[i].used && !strcmp(gTasks[i].id, id)) return &gTasks[i];
  }
  return NULL;
}

static int api_ver(void) { return SBDL_API_VERSION; }
static const char *api_version(void) { return "sbdl-mac/1.0"; }

static int api_start(const char *storageDir, int connections) {
  pthread_mutex_lock(&gMu);
  if (connections >= 1 && connections <= MAX_CONNS) gDefaultConns = connections;
  if (storageDir && *storageDir) {
    snprintf(gStoreDir, sizeof gStoreDir, "%s", storageDir);
    mkdir_p(gStoreDir);
  }
  if (!gStarted) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    load_tasks_locked();
    gStarted = 1;
  }
  pthread_mutex_unlock(&gMu);
  return 0;
}

static int api_add(const char *url, const char *dir, const char *name, const char *headers, char *idOut, int idCap) {
  if (!url || !*url || !dir || !*dir || !idOut || idCap < 8) return -1;
  pthread_mutex_lock(&gMu);
  int slot = -1;
  for (int i = 0; i < MAX_TASKS; i++) if (!gTasks[i].used) { slot = i; break; }
  if (slot < 0) { pthread_mutex_unlock(&gMu); return -1; }
  Task *t = &gTasks[slot];
  memset(t, 0, sizeof *t);
  t->used = 1;
  t->fd = -1;
  snprintf(t->id, sizeof t->id, "mac-%u-%ld", gNextId++, (long)time(NULL));
  snprintf(t->url, sizeof t->url, "%s", url);
  snprintf(t->dir, sizeof t->dir, "%s", dir);
  if (name && *name) sanitize_name(name, t->name, sizeof t->name);
  if (headers && *headers) snprintf(t->headers, sizeof t->headers, "%s", headers);
  t->maxConns = gDefaultConns;
  t->state = SBDL_WAIT;
  t->coordRunning = 1;
  snprintf(idOut, (size_t)idCap, "%s", t->id);
  save_tasks_locked();
  pthread_t th;
  if (pthread_create(&th, NULL, coord_fn, t) == 0) {
    pthread_detach(th);
  } else {
    t->used = 0;
    t->coordRunning = 0;
    pthread_mutex_unlock(&gMu);
    return -1;
  }
  pthread_mutex_unlock(&gMu);
  return 0;
}

static int api_pause(const char *id) {
  pthread_mutex_lock(&gMu);
  Task *t = find_task_locked(id);
  if (!t) { pthread_mutex_unlock(&gMu); return -1; }
  if (t->state == SBDL_DONE) { pthread_mutex_unlock(&gMu); return 0; }
  t->stop = 1;
  if (!t->coordRunning) {
    t->state = SBDL_PAUSED;
    t->speed = 0;
    save_tasks_locked();
  }
  pthread_mutex_unlock(&gMu);
  return 0;
}

static int api_resume(const char *id) {
  pthread_mutex_lock(&gMu);
  Task *t = find_task_locked(id);
  if (!t) { pthread_mutex_unlock(&gMu); return -1; }
  if (t->state == SBDL_DONE) { pthread_mutex_unlock(&gMu); return 0; }
  char wantId[48];
  snprintf(wantId, sizeof wantId, "%s", t->id);
  if (t->coordRunning) {
    t->stop = 1;
    while (t->used && !strcmp(t->id, wantId) && (t->coordRunning || t->activeWorkers > 0)) {
      pthread_cond_wait(&gCond, &gMu);
    }
    if (!t->used || strcmp(t->id, wantId) || t->state == SBDL_DONE) { pthread_mutex_unlock(&gMu); return 0; }
  }
  t->stop = 0;
  t->hadErr = 0;
  t->err[0] = 0;
  t->maxConns = gDefaultConns;
  t->state = SBDL_WAIT;
  t->coordRunning = 1;
  pthread_t th;
  if (pthread_create(&th, NULL, coord_fn, t) == 0) {
    pthread_detach(th);
  } else {
    t->coordRunning = 0;
    t->state = SBDL_ERROR;
    pthread_mutex_unlock(&gMu);
    return -1;
  }
  pthread_mutex_unlock(&gMu);
  return 0;
}

static int api_remove(const char *id, int deleteFile) {
  pthread_mutex_lock(&gMu);
  Task *t = find_task_locked(id);
  if (!t) { pthread_mutex_unlock(&gMu); return -1; }
  char wantId[48];
  snprintf(wantId, sizeof wantId, "%s", t->id);
  t->stop = 1;
  t->deleteOnStop = 1;
  while (t->used && !strcmp(t->id, wantId) && (t->coordRunning || t->activeWorkers > 0)) {
    pthread_cond_wait(&gCond, &gMu);
  }
  if (!t->used || strcmp(t->id, wantId)) { pthread_mutex_unlock(&gMu); return 0; }
  char p[1024];
  snprintf(p, sizeof p, "%s", t->path);
  free(t->chunkDone);
  free(t->chunkGot);
  memset(t, 0, sizeof *t);
  t->fd = -1;
  save_tasks_locked();
  pthread_mutex_unlock(&gMu);
  if (deleteFile && p[0]) unlink(p);
  return 0;
}

static int api_stat(const char *id, sbdl_stat *out) {
  if (!out) return -1;
  memset(out, 0, sizeof *out);
  pthread_mutex_lock(&gMu);
  Task *t = find_task_locked(id);
  if (!t) { pthread_mutex_unlock(&gMu); return -1; }
  out->state = t->state;
  out->total = t->total;
  out->done = t->done;
  out->speed = t->state == SBDL_RUNNING ? t->speed : 0;
  out->connections = t->state == SBDL_RUNNING ? t->activeWorkers : 0;
  snprintf(out->name, sizeof out->name, "%s", t->name);
  snprintf(out->path, sizeof out->path, "%s", t->path);
  snprintf(out->err, sizeof out->err, "%s", t->err);
  pthread_mutex_unlock(&gMu);
  return 0;
}

static const sbdl_api gApi = {
  api_ver, api_version, api_start, api_add, api_pause, api_resume, api_remove, api_stat
};

__attribute__((visibility("default")))
const sbdl_api *sbdl_get(void) { return &gApi; }
