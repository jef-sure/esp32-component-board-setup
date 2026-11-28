/* The setup on the display: a title, the QR code, and the state under it. */
#include "board_setup_priv.h"

#include <math.h>
#include <stdbool.h>

#include "dgx_draw.h"
#include "dgx_hw_font.h"
#include "dgx_lut.h"
#include "dgx_screen.h"
#include "dgx_vscreen.h"
#include "fonts/font0ss.h"
#include "qrcodegen/qrcodegen.h"
#include "sdkconfig.h"

/* the text is handwritten; a pen of one pixel is too thin a black line on the white */
#define TEXT_PEN_CELLS 9.0f
enum {
    TEXT_PEN_LEAST = 2,
    TEXT_MARGIN    = 8,
    QUIET          = 2, /* the white modules at each side of the code, beside the white of the screen */
};

/* The heights of the title above the code and of the state under it. */
static int title_strip(const dgx_screen_t *screen)
{
    return screen->height / 6;
}

static int state_strip(const dgx_screen_t *screen)
{
    return screen->height / 7;
}

static int at_most(int a, int b)
{
    return a < b ? a : b;
}

#if CONFIG_DGX_ENABLE_VSCREEN
/* The line by a pen with a soft edge: written into a screen of the amounts of ink, then given the colors of the display. */
static bool draw_soft(dgx_screen_t *screen, int y, int height, const dgx_hw_context_t *hw, int x, int base, const char *text)
{
    static uint16_t lut[256];
    if (screen->color_bits != 16) return false;
    dgx_screen_t *strip = dgx_vscreen_init(screen->width, height, 8, DgxScreenRGB);
    if (!strip) return false;
    dgx_hw_context_t soft = *hw;
    soft.scr              = strip;
    soft.width            = DGX_PEN_SOFT | hw->width;
    soft.color            = 255;
    dgx_lut_gradient(lut, 0, 256, 0xffffff, 0x000000);
    dgx_hw_draw(&soft, x, base, text);
    dgx_vscreen8_to_screen16(screen, 0, y, strip, lut, 0);
    dgx_screen_destroy(&strip);
    return true;
}
#endif

/* A line in the middle of a strip of the screen, as large as the strip lets. */
static void draw_line(dgx_screen_t *screen, int y, int height, const char *text)
{
    const dgx_font_t *font  = &font0ss;
    const uint32_t    white = dgx_screen_rgb(screen, 255, 255, 255);
    int               left, top, right, bottom, painted_left, painted_width;
    if (!dgx_hw_text_box(font, text, &left, &top, &right, &bottom)) {
        dgx_fill_rectangle(screen, 0, y, screen->width, height, white);
        return;
    }
    const float by_width  = (float)(screen->width - 2 * TEXT_MARGIN) / (right - left + 1);
    const float by_height = (float)(height - 4) / font->hw->symbol_size_y;
    const float scale     = by_width < by_height ? by_width : by_height;
    const int   pen       = (int)lroundf(scale * TEXT_PEN_CELLS);

    const dgx_hw_context_t hw = {
        .scr     = screen,
        .font    = font,
        .scale_x = scale,
        .width   = pen > TEXT_PEN_LEAST ? pen : TEXT_PEN_LEAST,
        .color   = dgx_screen_rgb(screen, 0, 0, 0),
        .joined  = true,
    };
    if (!dgx_hw_bounds(&hw, text, &painted_left, NULL, &painted_width, NULL)) return;
    /* the line of the font is in the strip, whatever letters the text has; across, the painted pixels are in the middle */
    const int x    = (screen->width - painted_width) / 2 - painted_left;
    const int base = (int)lroundf((height - font->hw->symbol_size_y * scale) / 2 + font->hw->base_line * scale);
#if CONFIG_DGX_ENABLE_VSCREEN
    if (draw_soft(screen, y, height, &hw, x, base, text)) return;
#endif
    dgx_fill_rectangle(screen, 0, y, screen->width, height, white);
    dgx_hw_draw(&hw, x, y + base, text);
}

void board_setup_screen_state(dgx_screen_t *screen, const char *state)
{
    if (!screen) return;
    const int height = state_strip(screen);
    dgx_screen_batch_begin(screen);
    draw_line(screen, screen->height - height, height, state);
    dgx_screen_batch_end(screen);
}

void board_setup_screen_draw(dgx_screen_t *screen, const char *title, const uint8_t *modules, const char *state)
{
    if (!screen) return;
    const int top = title_strip(screen), bottom = screen->height - state_strip(screen);
    /* one batch: the modules are hundreds of rectangles */
    dgx_screen_batch_begin(screen);
    dgx_fill_rectangle(screen, 0, 0, screen->width, screen->height, dgx_screen_rgb(screen, 255, 255, 255));
    draw_line(screen, 0, top, title);
    board_setup_screen_state(screen, state);
    if (modules) {
        const uint32_t black = dgx_screen_rgb(screen, 0, 0, 0);
        const int      size  = qrcodegen_getSize(modules);
        const int      fits  = at_most(bottom - top, screen->width) / (size + 2 * QUIET);
        const int      side  = fits > 0 ? fits : 1;
        const int      x0    = (screen->width - size * side) / 2;
        const int      y0    = top + (bottom - top - size * side) / 2;
        for (int x = 0; x < size; ++x) {
            for (int y = 0; y < size; ++y) {
                if (qrcodegen_getModule(modules, x, y)) dgx_fill_rectangle(screen, x0 + x * side, y0 + y * side, side, side, black);
            }
        }
    }
    dgx_screen_batch_end(screen);
}
