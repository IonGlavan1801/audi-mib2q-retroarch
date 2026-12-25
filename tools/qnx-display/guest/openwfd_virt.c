/*
 * Stand-in for the unit's libopenwfd.so on the QEMU "virt" machine.
 *
 * QNX Screen drives displays through OpenWF Display: the stock libWFD.so.1
 * loads the driver named by "wfd-dlls" in graphics.conf. The stock driver
 * programs the APQ8064 display controller, which QEMU does not model. This one
 * keeps the port and pipeline layout of graphics_MMX2.conf in memory and copies
 * committed frames for display 4 to the scanout plane of the MU1316 QEMU engine.
 *
 * The WFDEGLImage layout and the scanout protocol follow engine/wfd-ports.patch
 * in luka-dev/mib2q-carplay-rgi (GPL-3.0); the rest is written from the OpenWF
 * Display 1.0 API. SPDX-License-Identifier: GPL-3.0-only
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <unistd.h>

#define API __attribute__((visibility("default")))
typedef int32_t WFDint;
typedef float WFDfloat;
typedef uint32_t WFDhandle;
typedef uint32_t WFDbitfield;

enum {
    WFD_ERROR_NONE = 0, WFD_ERROR_OUT_OF_MEMORY = 0x7510, WFD_ERROR_ILLEGAL_ARGUMENT = 0x7511,
    WFD_ERROR_BAD_HANDLE = 0x7517,
    WFD_DEVICE_ID = 0x7530,
    WFD_COMMIT_ENTIRE_DEVICE = 0x7550, WFD_COMMIT_ENTIRE_PORT, WFD_COMMIT_PIPELINE,
    WFD_EVENT_NONE = 0x7581,
    WFD_PORT_MODE_WIDTH = 0x7600, WFD_PORT_MODE_HEIGHT, WFD_PORT_MODE_REFRESH_RATE,
    WFD_PORT_ID = 0x7620, WFD_PORT_TYPE, WFD_PORT_DETACHABLE, WFD_PORT_ATTACHED,
    WFD_PORT_NATIVE_RESOLUTION, WFD_PORT_PHYSICAL_SIZE, WFD_PORT_FILL_PORT_AREA,
    WFD_PORT_POWER_MODE = 0x762B, WFD_PORT_GAMMA_RANGE = 0x762C, WFD_PORT_GAMMA = 0x762D,
    WFD_PORT_PIPELINE_ID_COUNT = 0x7632, WFD_PORT_BINDABLE_PIPELINE_IDS = 0x7633,
    WFD_PORT_TYPE_INTERNAL = 0x7660, WFD_POWER_MODE_ON = 0x7683,
    WFD_PIPELINE_ID = 0x7720, WFD_PIPELINE_PORTID, WFD_PIPELINE_LAYER,
    WFD_PIPELINE_MAX_SOURCE_SIZE = 0x7725, WFD_PIPELINE_SCALE_RANGE = 0x772B,
};

/* Screen reads this structure directly; offsets are part of the ABI. */
#define IMAGE_MAGIC 0x57494d47u
struct image {
    WFDint w, h, format, usage, flags;   /* 0x00 .. 0x10 */
    WFDint fd;                           /* 0x14 */
    WFDint r18, r1c;
    WFDint bytes;                        /* 0x20 */
    WFDint r24, r28, r2c;
    WFDint stride;                       /* 0x30 */
    WFDint r34;
    WFDint offset;                       /* 0x38 */
    /* private */
    void *pixels;
    uint32_t magic;
};

struct port { WFDint id, w, h; };
struct pipe { WFDint id, port, layer; WFDhandle bound_port, source; };
struct source { struct image *image; int used; };

static const struct port ports[] = { { 1, 1440, 542 }, { 4, 1024, 480 } };
static struct pipe pipes[] = {
    { 1, 1, 0, 0, 0 }, { 2, 4, 1, 0, 0 }, { 6, 4, 2, 0, 0 }, { 7, 4, 3, 0, 0 },
};
#define COUNT(a) ((WFDint)(sizeof(a) / sizeof((a)[0])))
static struct source sources[64];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static WFDint last_error;
static int verbose = -1;

static void trace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void trace(const char *fmt, ...)
{
    va_list ap;
    if (verbose < 0) verbose = getenv("OPENWFD_VIRT_TRACE") != NULL;
    if (!verbose) return;
    va_start(ap, fmt);
    fputs("[wfd] ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static const struct port *find_port(WFDhandle id)
{
    for (WFDint i = 0; i < COUNT(ports); i++) if ((WFDhandle)ports[i].id == id) return &ports[i];
    return NULL;
}
static struct pipe *find_pipe(WFDhandle id)
{
    for (WFDint i = 0; i < COUNT(pipes); i++) if ((WFDhandle)pipes[i].id == id) return &pipes[i];
    return NULL;
}

/* ---- scanout plane (virt_gpu.c in the MU1316 engine) ---- */
#define SCANOUT_CTRL   0x0bb00000u
#define SCANOUT_PIXELS 0x0b900000u
#define SCANOUT_MAGIC  0x57464434u
#define GL_RING        0x0b000000u
#define GL_RING_MAGIC  0x47534852u
static volatile uint32_t *scan_ctrl, *gl_ring;
static uint8_t *scan_pixels;
static int scan_state, scan_visible;

static void scanout_open(void)
{
    void *p;
    if (scan_state) return;
    scan_state = -1;
    if (ThreadCtl(_NTO_TCTL_IO, 0) == -1) trace("no I/O privilege: %s", strerror(errno));
    p = mmap_device_memory(NULL, 4096, PROT_READ | PROT_WRITE | PROT_NOCACHE, 0, SCANOUT_CTRL);
    if (p == MAP_FAILED) { trace("scanout control: %s", strerror(errno)); return; }
    if (*(volatile uint32_t *)p != SCANOUT_MAGIC) {
        trace("no scanout plane (magic %08x)", (unsigned)*(volatile uint32_t *)p);
        munmap(p, 4096);
        return;
    }
    scan_ctrl = p;
    p = mmap_device_memory(NULL, 1024 * 480 * 4, PROT_READ | PROT_WRITE, 0, SCANOUT_PIXELS);
    if (p == MAP_FAILED) { trace("scanout pixels: %s", strerror(errno)); return; }
    scan_pixels = p;
    p = mmap_device_memory(NULL, 4096, PROT_READ | PROT_NOCACHE, 0, GL_RING);
    if (p != MAP_FAILED) gl_ring = p;
    scan_state = 1;
    trace("scanout plane ready");
}

static int packed_rgb(WFDint format) { return format == 8 || format == 9; } /* RGBA8888, RGBX8888 */

static void present(const struct port *port)
{
    struct pipe *top = NULL;
    struct image *img = NULL;
    if (port->id != 4) return;
    scanout_open();
    if (scan_state != 1) return;
    for (WFDint i = 0; i < COUNT(pipes); i++) {
        struct pipe *p = &pipes[i];
        if (p->bound_port != (WFDhandle)port->id || !p->source || p->source > (WFDhandle)COUNT(sources)) continue;
        struct source *s = &sources[p->source - 1];
        if (!s->used || !s->image || s->image->w != port->w || s->image->h != port->h ||
            !packed_rgb(s->image->format)) continue;
        /* Once the HMI renders through the GL ring, only the media plane may cover it. */
        if (p->id == 2 && gl_ring && *gl_ring == GL_RING_MAGIC) continue;
        if (!top || p->layer > top->layer) { top = p; img = s->image; }
    }
    if (img) {
        for (WFDint y = 0; y < port->h; y++)
            memcpy(scan_pixels + y * port->w * 4, (uint8_t *)img->pixels + y * img->stride, port->w * 4);
        __sync_synchronize();
        scan_ctrl[1] = 1;
        scan_visible = 1;
    } else if (scan_visible) {
        scan_ctrl[1] = 0;
        scan_visible = 0;
    }
    trace("present port %d from pipeline %d", port->id, top ? top->id : 0);
}

/* ---- device ---- */
API WFDint wfdGetError(WFDhandle d) { WFDint e = last_error; (void)d; last_error = 0; return e; }
API WFDint wfdEnumerateDevices(WFDint *ids, WFDint n, const WFDint *filter)
{
    (void)filter;
    if (ids && n > 0) ids[0] = 1;
    return 1;
}
API WFDhandle wfdCreateDevice(WFDint id, const WFDint *attribs) { (void)attribs; trace("create device %d", id); return 1; }
API WFDint wfdDestroyDevice(WFDhandle d) { (void)d; if (scan_visible) scan_ctrl[1] = 0; scan_visible = 0; return 0; }
API WFDint wfdGetDeviceAttribi(WFDhandle d, WFDint a) { (void)d; return a == WFD_DEVICE_ID; }
API void wfdSetDeviceAttribi(WFDhandle d, WFDint a, WFDint v) { (void)d; (void)a; (void)v; }
API WFDint wfdGetStrings(WFDhandle d, WFDint name, const char **out, WFDint n)
{
    static const char *const names[] = { "virt", "openwfd_virt", "1.0", "WFD_QNX_egl_images", "WFD_QNX_vsync" };
    (void)d;
    if (name == 0x7503) { /* extensions */
        for (WFDint i = 0; out && i < n && i < 2; i++) out[i] = names[3 + i];
        return 2;
    }
    if (name < 0x7500 || name > 0x7502) return 0;
    if (out && n > 0) out[0] = names[name - 0x7500];
    return 1;
}
API WFDint wfdIsExtensionSupported(WFDhandle d, const char *s) { 
    int yes = s && (!strcmp(s, "WFD_QNX_egl_images") || !strcmp(s, "WFD_QNX_vsync"));
    (void)d;
    trace("extension %s: %s", s ? s : "?", yes ? "yes" : "no");
    return yes;
}

API void wfdDeviceCommit(WFDhandle d, WFDint type, WFDhandle h)
{
    struct pipe *p = type == WFD_COMMIT_PIPELINE ? find_pipe(h) : NULL;
    (void)d;
    pthread_mutex_lock(&lock);
    for (WFDint i = 0; i < COUNT(ports); i++)
        if (type == WFD_COMMIT_ENTIRE_DEVICE || (type == WFD_COMMIT_ENTIRE_PORT && h == (WFDhandle)ports[i].id) ||
            (p && p->port == ports[i].id)) present(&ports[i]);
    pthread_mutex_unlock(&lock);
}

/* ---- events: displays never detach ---- */
API WFDhandle wfdCreateEvent(WFDhandle d, const WFDint *a) { (void)d; (void)a; return 1; }
API void wfdDestroyEvent(WFDhandle d, WFDhandle e) { (void)d; (void)e; }
API WFDint wfdGetEventAttribi(WFDhandle d, WFDhandle e, WFDint a) { (void)d; (void)e; (void)a; return WFD_EVENT_NONE; }
API WFDint wfdDeviceEventAsync(WFDhandle d, WFDhandle e, void *dpy, void *sync) { (void)d; (void)e; (void)dpy; (void)sync; return 0; }
API WFDint wfdDeviceEventWait(WFDhandle d, WFDhandle e, uint64_t ns)
{
    (void)d; (void)e;
    trace("event wait");
    if (ns == UINT64_MAX) for (;;) pause();
    delay((unsigned)(ns / 1000000u));
    return WFD_EVENT_NONE;
}
API void wfdDeviceEventFilter(WFDhandle d, WFDhandle e, const WFDint *f) { (void)d; (void)e; (void)f; }

/* ---- ports ---- */
API WFDint wfdEnumeratePorts(WFDhandle d, WFDint *ids, WFDint n, const WFDint *f)
{
    (void)d; (void)f;
    if (!ids) return COUNT(ports);
    WFDint i;
    for (i = 0; i < n && i < COUNT(ports); i++) ids[i] = ports[i].id;
    return i;
}
API WFDhandle wfdCreatePort(WFDhandle d, WFDint id, const WFDint *a) { (void)d; (void)a; trace("create port %d", id); return find_port(id) ? id : 0; }
API void wfdDestroyPort(WFDhandle d, WFDhandle p) { (void)d; (void)p; }
API WFDint wfdGetPortModes(WFDhandle d, WFDhandle p, WFDhandle *modes, WFDint n)
{
    (void)d;
    if (!find_port(p)) return 0;
    if (modes && n > 0) modes[0] = p;
    return 1;
}
API WFDint wfdGetPortModeAttribi(WFDhandle d, WFDhandle port, WFDhandle m, WFDint a)
{
    const struct port *p = find_port(port);
    (void)d; (void)m;
    if (!p) return 0;
    if (a == WFD_PORT_MODE_WIDTH) return p->w;
    if (a == WFD_PORT_MODE_HEIGHT) return p->h;
    if (a == WFD_PORT_MODE_REFRESH_RATE) return 60;
    trace("port mode attribute %04x -> 0", a);
    return 0;
}
API WFDfloat wfdGetPortModeAttribf(WFDhandle d, WFDhandle p, WFDhandle m, WFDint a) { return (WFDfloat)wfdGetPortModeAttribi(d, p, m, a); }
API void wfdSetPortMode(WFDhandle d, WFDhandle p, WFDhandle m) { (void)d; (void)m; trace("set mode on port %u", (unsigned)p); }
API WFDhandle wfdGetCurrentPortMode(WFDhandle d, WFDhandle p) { (void)d; return p; }

static WFDint bindable(WFDhandle port, WFDint *ids, WFDint n)
{
    WFDint found = 0;
    for (WFDint i = 0; i < COUNT(pipes); i++) {
        if ((WFDhandle)pipes[i].port != port) continue;
        if (ids && found < n) ids[found] = pipes[i].id;
        found++;
    }
    return found;
}
API WFDint wfdGetPortAttribi(WFDhandle d, WFDhandle port, WFDint a)
{
    (void)d;
    switch (a) {
    case WFD_PORT_ID: return find_port(port) ? (WFDint)port : 0;
    case WFD_PORT_TYPE: return WFD_PORT_TYPE_INTERNAL;
    case WFD_PORT_DETACHABLE: return 0;
    case WFD_PORT_ATTACHED: case WFD_PORT_FILL_PORT_AREA: return 1;
    case WFD_PORT_POWER_MODE: return WFD_POWER_MODE_ON;
    case WFD_PORT_PIPELINE_ID_COUNT: return bindable(port, NULL, 0);
    }
    trace("port attribute %04x -> 0", a);
    return 0;
}
API void wfdGetPortAttribiv(WFDhandle d, WFDhandle port, WFDint a, WFDint n, WFDint *v)
{
    const struct port *p = find_port(port);
    (void)d;
    if (!v || n <= 0) return;
    memset(v, 0, n * sizeof *v);
    if (a == WFD_PORT_NATIVE_RESOLUTION && n >= 2 && p) { v[0] = p->w; v[1] = p->h; }
    else if (a == WFD_PORT_BINDABLE_PIPELINE_IDS) bindable(port, v, n);
    else if (n == 1) v[0] = wfdGetPortAttribi(d, port, a);
    else trace("port attribute %04x[%d] -> 0", a, n);
}
API WFDfloat wfdGetPortAttribf(WFDhandle d, WFDhandle p, WFDint a) { return a == WFD_PORT_GAMMA ? 1.0f : (WFDfloat)wfdGetPortAttribi(d, p, a); }
API void wfdGetPortAttribfv(WFDhandle d, WFDhandle p, WFDint a, WFDint n, WFDfloat *v)
{
    (void)d; (void)p;
    for (WFDint i = 0; v && i < n; i++) v[i] = a == WFD_PORT_GAMMA_RANGE ? 1.0f : a == WFD_PORT_PHYSICAL_SIZE ? 100.0f : 0.0f;
}
API void wfdSetPortAttribi(WFDhandle d, WFDhandle p, WFDint a, WFDint v) { (void)d; (void)p; (void)a; (void)v; }
API void wfdSetPortAttribf(WFDhandle d, WFDhandle p, WFDint a, WFDfloat v) { (void)d; (void)p; (void)a; (void)v; }
API void wfdSetPortAttribiv(WFDhandle d, WFDhandle p, WFDint a, WFDint n, const WFDint *v) { (void)d; (void)p; (void)a; (void)n; (void)v; }
API void wfdSetPortAttribfv(WFDhandle d, WFDhandle p, WFDint a, WFDint n, const WFDfloat *v) { (void)d; (void)p; (void)a; (void)n; (void)v; }
API void wfdBindPipelineToPort(WFDhandle d, WFDhandle port, WFDhandle pipe)
{
    struct pipe *p = find_pipe(pipe);
    (void)d;
    pthread_mutex_lock(&lock);
    if (p && (!port || (WFDhandle)p->port == port)) p->bound_port = port;
    pthread_mutex_unlock(&lock);
    trace("bind pipeline %u to port %u", (unsigned)pipe, (unsigned)port);
}
API WFDint wfdGetDisplayDataFormats(WFDhandle d, WFDhandle p, WFDint *f, WFDint n) { (void)d; (void)p; (void)f; (void)n; return 0; }
API WFDint wfdGetDisplayData(WFDhandle d, WFDhandle p, WFDint f, uint8_t *b, WFDint n) { (void)d; (void)p; (void)f; (void)b; (void)n; return 0; }
API WFDint wfdWaitForVSyncQNX(WFDhandle d, WFDhandle p) { (void)d; (void)p; delay(16); return 0; }

/* ---- pipelines ---- */
API WFDint wfdEnumeratePipelines(WFDhandle d, WFDint *ids, WFDint n, const WFDint *f)
{
    (void)d; (void)f;
    if (!ids) return COUNT(pipes);
    WFDint i;
    for (i = 0; i < n && i < COUNT(pipes); i++) ids[i] = pipes[i].id;
    return i;
}
API WFDhandle wfdCreatePipeline(WFDhandle d, WFDint id, const WFDint *a) { (void)d; (void)a; trace("create pipeline %d", id); return find_pipe(id) ? id : 0; }
API void wfdDestroyPipeline(WFDhandle d, WFDhandle p) { (void)d; (void)p; }
API WFDint wfdGetPipelineAttribi(WFDhandle d, WFDhandle pipe, WFDint a)
{
    struct pipe *p = find_pipe(pipe);
    (void)d;
    if (!p) return 0;
    if (a == WFD_PIPELINE_ID) return p->id;
    if (a == WFD_PIPELINE_PORTID) return (WFDint)p->bound_port;
    if (a == WFD_PIPELINE_LAYER) return p->layer;
    trace("pipeline attribute %04x -> 0", a);
    return 0;
}
API void wfdGetPipelineAttribiv(WFDhandle d, WFDhandle pipe, WFDint a, WFDint n, WFDint *v)
{
    if (!v || n <= 0) return;
    memset(v, 0, n * sizeof *v);
    if (a == WFD_PIPELINE_MAX_SOURCE_SIZE && n >= 2) { v[0] = 2048; v[1] = 2048; }
    else if (n == 1) v[0] = wfdGetPipelineAttribi(d, pipe, a);
    else trace("pipeline attribute %04x[%d] -> 0", a, n);
}
API WFDfloat wfdGetPipelineAttribf(WFDhandle d, WFDhandle p, WFDint a) { return (WFDfloat)wfdGetPipelineAttribi(d, p, a); }
API void wfdGetPipelineAttribfv(WFDhandle d, WFDhandle p, WFDint a, WFDint n, WFDfloat *v)
{
    (void)d; (void)p;
    for (WFDint i = 0; v && i < n; i++) v[i] = a == WFD_PIPELINE_SCALE_RANGE ? 1.0f : 0.0f;
}
API void wfdSetPipelineAttribi(WFDhandle d, WFDhandle p, WFDint a, WFDint v) { (void)d; (void)p; (void)a; (void)v; }
API void wfdSetPipelineAttribf(WFDhandle d, WFDhandle p, WFDint a, WFDfloat v) { (void)d; (void)p; (void)a; (void)v; }
API void wfdSetPipelineAttribiv(WFDhandle d, WFDhandle p, WFDint a, WFDint n, const WFDint *v) { (void)d; (void)p; (void)a; (void)n; (void)v; }
API void wfdSetPipelineAttribfv(WFDhandle d, WFDhandle p, WFDint a, WFDint n, const WFDfloat *v) { (void)d; (void)p; (void)a; (void)n; (void)v; }
API WFDint wfdGetPipelineTransparency(WFDhandle d, WFDhandle p, WFDbitfield *t, WFDint n)
{
    static const WFDbitfield modes[] = { 0, 1u << 1, 1u << 2 }; /* none, global alpha, non-premultiplied source alpha */
    (void)d; (void)p;
    if (!t) return COUNT(modes);
    WFDint i;
    for (i = 0; i < n && i < COUNT(modes); i++) t[i] = modes[i];
    return i;
}
API void wfdSetPipelineTSColor(WFDhandle d, WFDhandle p, WFDint f, WFDint n, const void *c) { (void)d; (void)p; (void)f; (void)n; (void)c; }
API WFDint wfdGetPipelineLayerOrder(WFDhandle d, WFDhandle port, WFDhandle pipe) { struct pipe *p = find_pipe(pipe); (void)d; (void)port; return p ? p->layer : 0; }

/* ---- sources ---- */
API WFDhandle wfdCreateSourceFromImage(WFDhandle d, WFDhandle pipe, struct image *img, const WFDint *a)
{
    WFDhandle h = 0;
    (void)d; (void)a; (void)pipe;
    if (!img || img->magic != IMAGE_MAGIC) { last_error = WFD_ERROR_ILLEGAL_ARGUMENT; return 0; }
    pthread_mutex_lock(&lock);
    for (WFDint i = 0; i < COUNT(sources) && !h; i++)
        if (!sources[i].used) { sources[i].used = 1; sources[i].image = img; h = i + 1; }
    pthread_mutex_unlock(&lock);
    if (!h) last_error = WFD_ERROR_OUT_OF_MEMORY;
    return h;
}
API WFDhandle wfdCreateSourceFromStream(WFDhandle d, WFDhandle p, void *s, const WFDint *a) { (void)d; (void)p; (void)s; (void)a; return 0; }
API void wfdDestroySource(WFDhandle d, WFDhandle s)
{
    (void)d;
    pthread_mutex_lock(&lock);
    if (s && s <= (WFDhandle)COUNT(sources)) memset(&sources[s - 1], 0, sizeof sources[0]);
    pthread_mutex_unlock(&lock);
}
API void wfdBindSourceToPipeline(WFDhandle d, WFDhandle pipe, WFDhandle source, WFDint transition, const WFDint *region)
{
    struct pipe *p = find_pipe(pipe);
    (void)d; (void)transition; (void)region;
    pthread_mutex_lock(&lock);
    if (p) p->source = source;
    pthread_mutex_unlock(&lock);
}
API WFDhandle wfdCreateMaskFromImage(WFDhandle d, WFDhandle p, void *i, const WFDint *a) { (void)d; (void)p; (void)i; (void)a; return 0; }
API WFDhandle wfdCreateMaskFromStream(WFDhandle d, WFDhandle p, void *s, const WFDint *a) { (void)d; (void)p; (void)s; (void)a; return 0; }
API void wfdDestroyMask(WFDhandle d, WFDhandle m) { (void)d; (void)m; }
API void wfdBindMaskToPipeline(WFDhandle d, WFDhandle p, WFDhandle m, WFDint t) { (void)d; (void)p; (void)m; (void)t; }
API WFDhandle wfdCreateDestinationFromImageQNX(WFDhandle d, WFDhandle p, void *i, const WFDint *a) { (void)d; (void)p; (void)i; (void)a; return 0; }
API WFDhandle wfdCreateDestinationFromStreamQNX(WFDhandle d, WFDhandle p, void *s, const WFDint *a) { (void)d; (void)p; (void)s; (void)a; return 0; }
API void wfdDestroyDestinationQNX(WFDhandle d, WFDhandle x) { (void)d; (void)x; }
API void wfdBindDestinationToPortQNX(WFDhandle d, WFDhandle p, WFDhandle x, WFDint t, const WFDint *r) { (void)d; (void)p; (void)x; (void)t; (void)r; }

/* ---- images: Screen shares these buffers with its clients by descriptor ---- */
API WFDint wfdDestroyWFDEGLImagesQNX(WFDhandle d, WFDint n, struct image **images)
{
    (void)d;
    pthread_mutex_lock(&lock);
    for (WFDint i = 0; images && i < n; i++) {
        struct image *img = images[i];
        if (!img || img->magic != IMAGE_MAGIC) continue;
        for (WFDint s = 0; s < COUNT(sources); s++) if (sources[s].image == img) sources[s].image = NULL;
        munmap(img->pixels, img->bytes);
        if (img->fd >= 0) close(img->fd);
        img->magic = 0;
        free(img);
        images[i] = NULL;
    }
    pthread_mutex_unlock(&lock);
    return 0;
}
API WFDint wfdCreateWFDEGLImagesQNX(WFDhandle d, WFDint w, WFDint h, WFDint format, WFDint usage, WFDint n, struct image **images)
{
    static unsigned serial;
    if (!images || w <= 0 || h <= 0 || w > 4096 || h > 4096 || n <= 0) return WFD_ERROR_ILLEGAL_ARGUMENT;
    memset(images, 0, n * sizeof *images);
    for (WFDint i = 0; i < n; i++) {
        struct image *img = calloc(1, sizeof *img);
        char name[48];
        if (!img) goto fail;
        img->w = w; img->h = h; img->format = format; img->usage = usage;
        img->stride = w * 4;
        img->bytes = (img->stride * h + 4095) & ~4095;
        snprintf(name, sizeof name, "/wfd-%d-%u", getpid(), __sync_add_and_fetch(&serial, 1));
        img->fd = shm_open(name, O_RDWR | O_CREAT, 0666);
        if (img->fd < 0) { trace("shm_open: %s", strerror(errno)); free(img); goto fail; }
        shm_unlink(name);
        img->pixels = ftruncate(img->fd, img->bytes) ? MAP_FAILED
            : mmap(NULL, img->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, img->fd, 0);
        if (img->pixels == MAP_FAILED) { trace("image memory: %s", strerror(errno)); close(img->fd); free(img); goto fail; }
        img->magic = IMAGE_MAGIC;
        images[i] = img;
    }
    trace("created %d image(s) %dx%d format %d usage %x", n, w, h, format, usage);
    return 0;
fail:
    wfdDestroyWFDEGLImagesQNX(d, n, images);
    return WFD_ERROR_OUT_OF_MEMORY;
}
