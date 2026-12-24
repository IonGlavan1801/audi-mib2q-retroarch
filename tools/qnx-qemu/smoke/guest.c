/*
 * Bare-metal smoke test for the MIB2Q QEMU devices. It needs neither QNX nor
 * any firmware file: it probes virt-keypad and the sysbus OHCI controller,
 * echoes one keypad event, and renders a frame through the virt-gpu ring.
 */
#include <stdint.h>
#include "../vendor/qemu/glpass/protocol.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define UART    0x09000000u
#define KEYPAD  0x090c0000u
#define USB     0x090d0000u
#define GPU     0x0b000000u

/* Layout of shm_region in glpass/shm.h, spelled out to avoid libc here. */
#define SHM_MAGIC 0x47534852u
#define RING      (1u << 22)
enum { MAGIC, VERSION, HOST_READY, GUEST_READY, C2H_HEAD, C2H_TAIL, H2C_HEAD, H2C_TAIL };
#define SHM(i)  REG(GPU + 4u * (i))
#define C2H     ((volatile uint8_t *)(uintptr_t)(GPU + 64u))
#define H2C     ((volatile uint8_t *)(uintptr_t)(GPU + 64u + RING))

static void barrier(void) { __asm__ volatile("dmb sy" ::: "memory"); }
static void putch(char c) { REG(UART) = (uint8_t)c; }
static void print(const char *s) { while (*s) putch(*s++); }
static void hex(uint32_t v)
{
    for (int i = 28; i >= 0; i -= 4) putch("0123456789abcdef"[(v >> i) & 15]);
}
static void result(const char *name, int ok, uint32_t value)
{
    print("SMOKE "); print(name); print(ok ? " ok " : " FAIL "); hex(value); print("\n");
}

void *memcpy(void *d, const void *s, unsigned n)
{
    uint8_t *a = d; const uint8_t *b = s;
    while (n--) *a++ = *b++;
    return d;
}

static void put(const void *data, uint32_t n)
{
    const uint8_t *p = data;
    uint32_t head = SHM(C2H_HEAD);
    while (n--) {
        while (head - SHM(C2H_TAIL) >= RING) { }
        C2H[head++ & (RING - 1)] = *p++;
        barrier();
        SHM(C2H_HEAD) = head;
    }
}
static void send(uint16_t op, const void *a, uint32_t an, const void *b, uint32_t bn)
{
    uint32_t n = an + bn;
    uint8_t h[6] = { op, op >> 8, n, n >> 8, n >> 16, n >> 24 };
    put(h, 6); put(a, an); put(b, bn);
}
static uint8_t get(void)
{
    uint32_t tail = SHM(H2C_TAIL);
    while (SHM(H2C_HEAD) == tail) { }
    barrier();
    uint8_t v = H2C[tail & (RING - 1)];
    SHM(H2C_TAIL) = tail + 1;
    return v;
}
static uint32_t reply(void)
{
    uint32_t len = 0, v = 0;
    get(); get();
    for (int i = 0; i < 4; i++) len |= (uint32_t)get() << (8 * i);
    for (uint32_t i = 0; i < len; i++) { uint8_t c = get(); if (i < 4) v |= (uint32_t)c << (8 * i); }
    return v;
}
static uint32_t slen(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }

static uint32_t shader(uint32_t type, const char *src)
{
    send(OP_glCreateShader, &type, 4, 0, 0);
    uint32_t name = reply(), head[2] = { name, slen(src) + 1 };
    send(OP_glShaderSource, head, 8, src, head[1]);
    send(OP_glCompileShader, &name, 4, 0, 0);
    uint32_t query[2] = { name, 0x8b81 };                /* GL_COMPILE_STATUS */
    send(OP_glGetShaderiv, query, 8, 0, 0);
    result(type == 0x8b31 ? "vertex-shader" : "fragment-shader", reply() == 1, name);
    return name;
}

int main(void)
{
    static const float left_half[] = { -1,-1,  0,-1,  -1,1,   -1,1,  0,-1,  0,1 };
    const glp_viewport_t vp = { 0, 0, 1024, 480 };
    const glp_clearcolor_t cc = { 0.0f, 0.0f, 1.0f, 1.0f };
    const glp_clear_t cl = { 0x4000 };                   /* GL_COLOR_BUFFER_BIT */

    result("keypad-id", REG(KEYPAD + 8) == 0x4b505144u, REG(KEYPAD + 8));
    result("ohci-revision", (REG(USB) & 0xff) == 0x10, REG(USB));

    SHM(GUEST_READY) = 1;
    SHM(VERSION) = 1;
    barrier();
    SHM(MAGIC) = SHM_MAGIC;                              /* published last */
    while (!SHM(HOST_READY)) { }
    result("gpu-host-ready", 1, SHM(HOST_READY));

    send(OP_glViewport, &vp, sizeof vp, 0, 0);
    send(OP_glClearColor, &cc, sizeof cc, 0, 0);
    send(OP_glClear, &cl, sizeof cl, 0, 0);

    uint32_t vs = shader(0x8b31, "attribute vec4 p; void main(){ gl_Position = p; }");
    uint32_t fs = shader(0x8b30, "precision mediump float;\nvoid main(){ gl_FragColor = vec4(1.0,0.0,0.0,1.0); }");
    send(OP_glCreateProgram, 0, 0, 0, 0);
    uint32_t prog = reply();
    uint32_t a1[2] = { prog, vs }, a2[2] = { prog, fs }, bind[2] = { prog, 0 };
    send(OP_glAttachShader, a1, 8, 0, 0);
    send(OP_glAttachShader, a2, 8, 0, 0);
    send(OP_glBindAttribLocation, bind, 8, "p", 2);
    send(OP_glLinkProgram, &prog, 4, 0, 0);
    uint32_t query[2] = { prog, 0x8b82 };                /* GL_LINK_STATUS */
    send(OP_glGetProgramiv, query, 8, 0, 0);
    result("program-link", reply() == 1, prog);

    glp_vap_t vap = { 0, 2, 0x1406, 0, { 0 }, 0, sizeof left_half };
    glp_drawarrays_t draw = { 4, 0, 6 };                 /* GL_TRIANGLES */
    uint32_t zero = 0;
    send(OP_glUseProgram, &prog, 4, 0, 0);
    send(OP_glEnableVertexAttribArray, &zero, 4, 0, 0);
    send(OP_glVertexAttribPointer, &vap, sizeof vap, left_half, sizeof left_half);
    send(OP_glDrawArrays, &draw, sizeof draw, 0, 0);
    send(OP_eglSwapBuffers, 0, 0, 0, 0);
    /* A round trip after the swap means the frame has been presented. */
    send(OP_glGetProgramiv, query, 8, 0, 0);
    reply();
    print("SMOKE frame-presented\n");

    while (!(REG(KEYPAD) & 1)) { }
    result("keypad-event", 1, REG(KEYPAD + 4));
    print("SMOKE done\n");
    for (;;) __asm__ volatile("wfi");
}

__asm__(".section .text.start\n.global _start\n_start:\n"
        " mrc p15, 0, r0, c0, c0, 5\n ands r0, r0, #3\n1: wfine\n bne 1b\n"
        " ldr sp, =0x40400000\n bl main\n.ltorg\n");
