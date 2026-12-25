/* Post one test picture through QNX Screen: four colour quadrants, white border. */
#include <screen/screen.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define CHECK(call) do { if ((call) == -1) { perror(#call); return 1; } } while (0)
enum { W = 1024, H = 480 };

int main(int argc, char **argv)
{
    int pipeline = argc > 1 ? atoi(argv[1]) : 2;
    screen_context_t ctx;
    screen_window_t win;
    screen_display_t displays[8], display = NULL;
    screen_buffer_t buffers[2];
    int count = 0, size[2] = { W, H }, rect[4] = { 0, 0, W, H }, visible = 1, stride;
    int format = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_OVERLAY;
    int transparency = SCREEN_TRANSPARENCY_NONE;
    static const uint32_t colors[4] = { 0xff3162c1, 0xffd59443, 0xff452d98, 0xff26a95c };
    uint8_t *pixels;

    CHECK(screen_create_context(&ctx, SCREEN_APPLICATION_CONTEXT));
    CHECK(screen_get_context_property_iv(ctx, SCREEN_PROPERTY_DISPLAY_COUNT, &count));
    printf("SCREEN displays=%d\n", count);
    if (count < 1 || count > 8) return 1;
    CHECK(screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DISPLAYS, (void **)displays));
    for (int i = 0; i < count; i++) {
        int id = 0, res[2] = { 0, 0 };
        CHECK(screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_ID, &id));
        CHECK(screen_get_display_property_iv(displays[i], SCREEN_PROPERTY_SIZE, res));
        printf("SCREEN display %d: %dx%d\n", id, res[0], res[1]);
        if (id == 4) display = displays[i];
    }
    if (!display) { puts("SCREEN no display 4"); return 1; }

    CHECK(screen_create_window(&win, ctx));
    CHECK(screen_set_window_property_pv(win, SCREEN_PROPERTY_DISPLAY, (void **)&display));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &format));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_PIPELINE, &pipeline));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, size));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, size));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_TRANSPARENCY, &transparency));
    CHECK(screen_set_window_property_iv(win, SCREEN_PROPERTY_VISIBLE, &visible));
    CHECK(screen_create_window_buffers(win, 2));
    CHECK(screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)buffers));
    CHECK(screen_get_buffer_property_pv(buffers[0], SCREEN_PROPERTY_POINTER, (void **)&pixels));
    CHECK(screen_get_buffer_property_iv(buffers[0], SCREEN_PROPERTY_STRIDE, &stride));
    printf("SCREEN buffer=%p stride=%d\n", (void *)pixels, stride);
    if (!pixels || stride < W * 4) return 1;
    for (int y = 0; y < H; y++) {
        uint32_t *row = (uint32_t *)(pixels + y * stride);
        for (int x = 0; x < W; x++)
            row[x] = x < 8 || y < 8 || x >= W - 8 || y >= H - 8 ? 0xffffffff
                     : colors[2 * (y >= H / 2) + (x >= W / 2)];
    }
    CHECK(screen_post_window(win, buffers[0], 1, rect, 0));
    CHECK(screen_flush_context(ctx, SCREEN_WAIT_IDLE));
    puts("SCREEN posted");
    fflush(stdout);
    pause();
    return 0;
}
