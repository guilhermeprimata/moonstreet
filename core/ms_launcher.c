#include "ms/ms_app.h"
#include "ms_hal.h"
#include "mtr/ui.h"

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))
#define COL_BG      RGB565(8, 10, 20)
#define COL_HEADER  RGB565(18, 22, 42)
#define COL_CARD    RGB565(16, 20, 34)
#define COL_CARD_HI RGB565(26, 34, 56)
#define COL_DIM     RGB565(120, 132, 160)
#define COL_WHITE   0xFFFFu

typedef struct {
    const char *title;
    const char *sub;
    uint16_t    accent;
} ms_card_info_t;

static const ms_card_info_t k_cards[MS_SLOT_COUNT] = {
    { "1 TRAP", "808 DRILL", RGB565(64, 255, 96) },
    { "2 HOP", "BOOM-BAP", RGB565(255, 224, 64) },
    { "3 DUB", "RAGGA SOUND", RGB565(255, 200, 32) },
    { "4 AMBIENT", "SPACE DRONE", RGB565(40, 240, 220) }
};

void ms_launcher_init(ms_launcher_t *l, uint16_t *fb, uint8_t initial_sel)
{
    l->active = true;
    l->selected = (initial_sel < MS_SLOT_COUNT) ? initial_sel : 0u;
    l->anim_ms = 0u;
    l->anim_frame = 0u;
    l->needs_redraw = true;
    l->dirty = true;
    l->fb = fb;
}

void ms_launcher_service(ms_launcher_t *l, uint32_t dt_ms)
{
    if (!l || !l->active) return;
    l->anim_ms += dt_ms;
    if (l->anim_ms >= 200u) {
        l->anim_ms = 0u;
        l->anim_frame++;
        l->needs_redraw = true;
    }
}

void ms_launcher_render(ms_launcher_t *l, const ms_meta_t *meta)
{
    (void)meta;
    if (!l || !l->active || !l->fb || !l->needs_redraw) return;

    mtr_gfx_t g;
    mtr_gfx_init(&g, l->fb);
    mtr_gfx_fill_rect(&g, 0u, 0u, MS_DISP_W, MS_DISP_H, COL_BG);

    mtr_gfx_fill_rect(&g, 0u, 0u, MS_DISP_W, 21u, COL_HEADER);
    mtr_gfx_draw_text(&g, 8u, 6u, "MOON STREET", COL_WHITE, COL_HEADER, 1u);
    mtr_gfx_draw_text(&g, 174u, 6u, "4-IN-1", k_cards[0].accent, COL_HEADER, 1u);

    for (uint8_t i = 0u; i < MS_SLOT_COUNT; ++i) {
        uint16_t col = (uint16_t)(i & 1u);
        uint16_t row = (uint16_t)(i >> 1u);
        uint16_t x = (uint16_t)(6u + col * 116u);
        uint16_t y = (uint16_t)(28u + row * 94u);
        uint16_t w = 112u;
        uint16_t h = 88u;
        bool sel = (i == l->selected);
        uint16_t bg = sel ? COL_CARD_HI : COL_CARD;
        uint16_t bd = sel ? k_cards[i].accent : RGB565(48, 56, 80);

        mtr_gfx_fill_rect(&g, x, y, w, h, bg);
        mtr_gfx_draw_rect(&g, x, y, w, h, bd);
        if (sel) {
            mtr_gfx_draw_rect(&g, (uint16_t)(x + 1u), (uint16_t)(y + 1u), (uint16_t)(w - 2u), (uint16_t)(h - 2u), bd);
        }
        mtr_gfx_draw_text(&g, (uint16_t)(x + 6u), (uint16_t)(y + 6u),
                                k_cards[i].title, sel ? COL_WHITE : k_cards[i].accent, bg, 1u);
        int dy = sel ? ((l->anim_frame & 2u) ? -2 : 0) : 0;
        uint16_t hi = (sel && (l->anim_frame & 1u)) ? COL_WHITE : k_cards[i].accent;
        uint16_t cx = (uint16_t)(x + w / 2u);
        uint16_t cy = (uint16_t)(y + 42u + dy);
        mtr_gfx_fill_rect(&g, (uint16_t)(cx - 12u), (uint16_t)(cy - 9u), 24u, 18u, k_cards[i].accent);
        mtr_gfx_fill_rect(&g, (uint16_t)(cx - 8u), (uint16_t)(cy - 5u), 16u, 10u, bg);
        mtr_gfx_fill_rect(&g, (uint16_t)(cx - 4u), (uint16_t)(cy - 2u), 8u, 4u, hi);
        mtr_gfx_draw_text(&g, (uint16_t)(x + 8u), (uint16_t)(y + 72u),
                                k_cards[i].sub, sel ? k_cards[i].accent : COL_DIM, bg, 1u);
    }

    mtr_gfx_fill_rect(&g, 0u, 218u, MS_DISP_W, 22u, COL_HEADER);
    mtr_gfx_draw_text(&g, 6u, 225u, "PLAY/K1-4:OPEN  HOME+GLO:EXIT", COL_DIM, COL_HEADER, 1u);

    l->needs_redraw = false;
    l->dirty = true;
}
