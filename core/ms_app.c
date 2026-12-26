#include "ms/ms_app.h"
#include "ms_hal.h"
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#define MS_BARRIER() __asm__ volatile("" ::: "memory")
#else
#define MS_BARRIER() do {} while (0)
#endif

typedef struct {
    uint32_t base;
    uint32_t slot_size;
} ms_part_t;

static const ms_part_t k_parts[MS_SLOT_COUNT] = {
    { MS_FL_TRAP_BASE, MS_FL_TRAP_SLOT },
    { MS_FL_HOP_BASE, MS_FL_HOP_SLOT },
    { MS_FL_DUB_BASE, MS_FL_DUB_SLOT },
    { MS_FL_AMBIENT_BASE, MS_FL_AMBIENT_SLOT }
};

static bool part_read(ms_slot_id_t s, uint32_t slot, uint32_t off, void *dst, size_t len)
{
    if (slot >= 2u || !dst || off + len > k_parts[s].slot_size) return false;
    return ms_hal_flash_read(k_parts[s].base + slot * k_parts[s].slot_size + off, dst, len);
}

static bool part_erase(ms_slot_id_t s, uint32_t slot)
{
    if (slot >= 2u) return false;
    uint32_t addr = k_parts[s].base + slot * k_parts[s].slot_size;
    for (uint32_t off = 0u; off < k_parts[s].slot_size; off += 4096u) {
        if (!ms_hal_flash_erase4k(addr + off)) return false;
    }
    return true;
}

static bool part_write(ms_slot_id_t s, uint32_t slot, uint32_t off, const void *src, size_t len)
{
    if (slot >= 2u || !src || off + len > k_parts[s].slot_size) return false;
    return ms_hal_flash_write(k_parts[s].base + slot * k_parts[s].slot_size + off, src, len);
}

#define DEFINE_SLOT_IO(NAME, SLOT_ENUM) \
    static bool NAME##_read(uint32_t slot, uint32_t off, void *dst, size_t len) \
        { return part_read((SLOT_ENUM), slot, off, dst, len); } \
    static bool NAME##_erase(uint32_t slot) \
        { return part_erase((SLOT_ENUM), slot); } \
    static bool NAME##_write(uint32_t slot, uint32_t off, const void *src, size_t len) \
        { return part_write((SLOT_ENUM), slot, off, src, len); }

DEFINE_SLOT_IO(io_trap, MS_SLOT_TRAP)
DEFINE_SLOT_IO(io_hop, MS_SLOT_HOP)
DEFINE_SLOT_IO(io_dub, MS_SLOT_DUB)
DEFINE_SLOT_IO(io_ambient, MS_SLOT_AMBIENT)

static uint32_t meta_crc(const ms_meta_t *m)
{
    return mtr_crc32(m, offsetof(ms_meta_t, crc32));
}

bool ms_app_meta_load(ms_meta_t *out_meta)
{
    if (!out_meta) return false;
    ms_meta_t m;
    if (!ms_hal_flash_read(MS_FL_META_BASE, &m, sizeof(m))) return false;
    if (m.magic != MS_META_MAGIC || m.version != MS_META_VERSION) return false;
    if (m.last_instrument >= MS_SLOT_COUNT) return false;
    if (m.crc32 != meta_crc(&m)) return false;
    *out_meta = m;
    return true;
}

bool ms_app_meta_save(const ms_meta_t *meta)
{
    if (!meta) return false;
    ms_meta_t m = *meta;
    m.magic = MS_META_MAGIC;
    m.version = MS_META_VERSION;
    if (m.last_instrument >= MS_SLOT_COUNT) m.last_instrument = 0u;
    m.crc32 = meta_crc(&m);
    if (!ms_hal_flash_erase4k(MS_FL_META_BASE)) return false;
    return ms_hal_flash_write(MS_FL_META_BASE, &m, sizeof(m));
}

static uint32_t active_dirty_token(const ms_app_t *app)
{
    switch (app->active_slot) {
    case MS_SLOT_TRAP: return app->eng.trap.dirty_gen;
    case MS_SLOT_HOP: return app->eng.hop.dirty_gen;
    case MS_SLOT_DUB: return app->eng.dub.dirty_gen;
    case MS_SLOT_AMBIENT: return app->eng.ambient.dirty_gen;
    default: return 0u;
    }
}

static bool active_is_playing(const ms_app_t *app)
{
    switch (app->active_slot) {
    case MS_SLOT_TRAP: return app->eng.trap.seq.playing;
    case MS_SLOT_HOP: return app->eng.hop.seq.playing;
    case MS_SLOT_DUB: return app->eng.dub.seq.playing;
    case MS_SLOT_AMBIENT: return app->eng.ambient.seq.playing;
    default: return false;
    }
}

static bool active_manual_save_req(ms_app_t *app)
{
    switch (app->active_slot) {
    case MS_SLOT_TRAP: return app->ui.trap.manual_save_req;
    case MS_SLOT_HOP: return app->ui.hop.manual_save_req;
    case MS_SLOT_DUB: return app->ui.dub.manual_save_req;
    case MS_SLOT_AMBIENT: return app->ui.ambient.manual_save_req;
    default: return false;
    }
}

static void clear_manual_save_req(ms_app_t *app)
{
    switch (app->active_slot) {
    case MS_SLOT_TRAP: app->ui.trap.manual_save_req = false; app->ui.trap.needs_full_redraw = true; break;
    case MS_SLOT_HOP: app->ui.hop.manual_save_req = false; app->ui.hop.needs_full_redraw = true; break;
    case MS_SLOT_DUB: app->ui.dub.manual_save_req = false; app->ui.dub.needs_full_redraw = true; break;
    case MS_SLOT_AMBIENT: app->ui.ambient.manual_save_req = false; app->ui.ambient.needs_full_redraw = true; break;
    default: break;
    }
}

bool ms_app_save_active(ms_app_t *app)
{
    if (!app || app->mode != MS_MODE_APP) return false;
    bool ok = false;
    switch (app->active_slot) {
    case MS_SLOT_TRAP: {
        mtr_storage_io_t io = { io_trap_read, io_trap_erase, io_trap_write, 2u };
        mtr_storage_result_t r = mtr_storage_save_ex(&io, &app->eng.trap.project);
        ok = (r == MTR_STORE_OK || r == MTR_STORE_ERR_FOREIGN);
        break;
    }
    case MS_SLOT_HOP: {
        mhp_storage_io_t io = { io_hop_read, io_hop_erase, io_hop_write, 2u };
        mhp_storage_result_t r = mhp_storage_save_ex(&io, &app->eng.hop.project);
        ok = (r == MHP_STORE_OK || r == MHP_STORE_ERR_FOREIGN);
        break;
    }
    case MS_SLOT_DUB: {
        mdb_storage_io_t io = { io_dub_read, io_dub_erase, io_dub_write, 2u };
        mdb_storage_result_t r = mdb_storage_save_ex(&io, &app->eng.dub.project);
        ok = (r == MDB_STORE_OK || r == MDB_STORE_ERR_FOREIGN);
        break;
    }
    case MS_SLOT_AMBIENT: {
        mab_storage_io_t io = { io_ambient_read, io_ambient_erase, io_ambient_write, 2u };
        mab_storage_result_t r = mab_storage_save_ex(&io, &app->eng.ambient.project);
        ok = (r == MAB_STORE_OK || r == MAB_STORE_ERR_FOREIGN);
        break;
    }
    default: break;
    }
    clear_manual_save_req(app);
    if (ok) app->saved_gen = active_dirty_token(app);
    return ok;
}

void ms_app_enter_launcher(ms_app_t *app)
{
    if (!app) return;
    ms_hal_audio_set_muted(true);
    MS_BARRIER();
    if (app->mode == MS_MODE_APP && active_dirty_token(app) != app->saved_gen) {
        (void)ms_app_save_active(app);
    }
    app->mode = MS_MODE_LAUNCHER;
    app->btn_home_down = false;
    app->btn_glo_down = false;
    app->combo_hold_ms = 0u;
    ms_launcher_init(&app->launcher, app->fb, (uint8_t)app->active_slot);
}

void ms_app_launch_slot(ms_app_t *app, ms_slot_id_t slot)
{
    if (!app || slot >= MS_SLOT_COUNT) return;
    ms_hal_audio_set_muted(true);
    MS_BARRIER();
    if (app->mode == MS_MODE_APP && active_dirty_token(app) != app->saved_gen) {
        (void)ms_app_save_active(app);
    }
    app->active_slot = slot;
    if (!app->meta_valid || app->meta.last_instrument != (uint8_t)slot) {
        app->meta.last_instrument = (uint8_t)slot;
        app->meta.boot_to_launcher = 1u;
        app->meta.seq_gen++;
        app->meta_valid = ms_app_meta_save(&app->meta);
    }
    memset(&app->eng, 0, sizeof(app->eng));
    memset(&app->ui, 0, sizeof(app->ui));

    switch (slot) {
    case MS_SLOT_TRAP: {
        mtr_engine_init(&app->eng.trap, app->sample_rate);
        mtr_storage_io_t io = { io_trap_read, io_trap_erase, io_trap_write, 2u };
        if (mtr_storage_load(&io, &app->eng.trap.project, NULL)) {
            mtr_analyze_harmony(&app->eng.trap.project, &app->eng.trap.harmony);
            mtr_engine_sync_params(&app->eng.trap);
        }
        mtr_ui_init(&app->ui.trap, app->fb);
        app->ui.trap.page = MTR_PAGE_MIXER;
        app->ui.trap.needs_full_redraw = true;
        break;
    }
    case MS_SLOT_HOP: {
        mhp_engine_init(&app->eng.hop, app->sample_rate);
        mhp_storage_io_t io = { io_hop_read, io_hop_erase, io_hop_write, 2u };
        if (mhp_storage_load(&io, &app->eng.hop.project, NULL)) {
            mhp_analyze_harmony(&app->eng.hop.project, &app->eng.hop.harmony);
            mhp_engine_sync_params(&app->eng.hop);
        }
        mhp_ui_init(&app->ui.hop, app->fb);
        app->ui.hop.page = MHP_PAGE_MIXER;
        app->ui.hop.needs_full_redraw = true;
        break;
    }
    case MS_SLOT_DUB: {
        mdb_engine_init(&app->eng.dub, app->sample_rate);
        mdb_storage_io_t io = { io_dub_read, io_dub_erase, io_dub_write, 2u };
        if (mdb_storage_load(&io, &app->eng.dub.project, NULL)) {
            mdb_analyze_harmony(&app->eng.dub.project, &app->eng.dub.harmony);
            mdb_engine_sync_params(&app->eng.dub);
        }
        mdb_ui_init(&app->ui.dub, app->fb);
        app->ui.dub.page = MDB_PAGE_MIXER;
        app->ui.dub.needs_full_redraw = true;
        break;
    }
    case MS_SLOT_AMBIENT: {
        mab_engine_init(&app->eng.ambient, app->sample_rate);
        mab_storage_io_t io = { io_ambient_read, io_ambient_erase, io_ambient_write, 2u };
        if (mab_storage_load(&io, &app->eng.ambient.project, NULL)) {
            mab_analyze_harmony(&app->eng.ambient.project, &app->eng.ambient.harmony);
            mab_engine_sync_params(&app->eng.ambient);
        }
        mab_ui_init(&app->ui.ambient, app->fb);
        app->ui.ambient.page = MAB_PAGE_MIXER;
        app->ui.ambient.needs_full_redraw = true;
        break;
    }
    default: break;
    }

    app->saved_gen = active_dirty_token(app);
    app->last_edit_us = ms_hal_time_us();
    app->btn_home_down = false;
    app->btn_glo_down = false;
    app->combo_hold_ms = 0u;
    app->combo_fired = false;
    app->launcher.active = false;
    app->mode = MS_MODE_APP;
    MS_BARRIER();
    ms_hal_audio_set_muted(false);
}

void ms_app_init(ms_app_t *app, uint16_t *fb, uint32_t sample_rate)
{
    memset(app, 0, sizeof(*app));
    app->fb = fb;
    app->sample_rate = sample_rate;
    app->active_slot = (ms_slot_id_t)0;
    if (ms_app_meta_load(&app->meta)) {
        app->meta_valid = true;
        app->active_slot = (ms_slot_id_t)app->meta.last_instrument;
    } else {
        app->meta.magic = MS_META_MAGIC;
        app->meta.version = MS_META_VERSION;
        app->meta.last_instrument = 0u;
        app->meta.boot_to_launcher = 1u;
        app->meta.seq_gen = 1u;
        app->meta_valid = false;
    }
    ms_app_enter_launcher(app);
}

void ms_app_audio_process(ms_app_t *app, float *out_lr, uint32_t frames)
{
    if (!app || app->mode != MS_MODE_APP) {
        memset(out_lr, 0, (size_t)frames * 2u * sizeof(float));
        return;
    }
    switch (app->active_slot) {
    case MS_SLOT_TRAP: mtr_engine_process(&app->eng.trap, out_lr, frames); break;
    case MS_SLOT_HOP: mhp_engine_process(&app->eng.hop, out_lr, frames); break;
    case MS_SLOT_DUB: mdb_engine_process(&app->eng.dub, out_lr, frames); break;
    case MS_SLOT_AMBIENT: mab_engine_process(&app->eng.ambient, out_lr, frames); break;
    default: memset(out_lr, 0, (size_t)frames * 2u * sizeof(float)); break;
    }
}

void ms_app_service(ms_app_t *app, uint32_t dt_ms, uint32_t now_us)
{
    if (!app) return;
    if (app->mode == MS_MODE_LAUNCHER) {
        ms_launcher_service(&app->launcher, dt_ms);
        return;
    }
    if (app->btn_home_down && app->btn_glo_down && !app->combo_fired) {
        app->combo_hold_ms += dt_ms;
        if (app->combo_hold_ms >= 500u) {
            app->combo_fired = true;
            ms_app_enter_launcher(app);
            return;
        }
    }
    switch (app->active_slot) {
    case MS_SLOT_TRAP: mtr_ui_service(&app->ui.trap, &app->eng.trap, dt_ms); break;
    case MS_SLOT_HOP: mhp_ui_service(&app->ui.hop, &app->eng.hop, dt_ms); break;
    case MS_SLOT_DUB: mdb_ui_service(&app->ui.dub, &app->eng.dub, dt_ms); break;
    case MS_SLOT_AMBIENT: mab_ui_service(&app->ui.ambient, &app->eng.ambient, dt_ms); break;
    default: break;
    }
    uint32_t cur_gen = active_dirty_token(app);
    if (cur_gen != app->saved_gen && app->last_edit_us == 0u) app->last_edit_us = now_us;
    if (active_manual_save_req(app) ||
        (!active_is_playing(app) && cur_gen != app->saved_gen && (now_us - app->last_edit_us >= 2000000u))) {
        (void)ms_app_save_active(app);
        app->last_edit_us = now_us;
    }
}

void ms_app_on_button(ms_app_t *app, uint16_t btn_id, bool pressed)
{
    if (!app) return;
    if (btn_id == 8u) {
        app->btn_home_down = pressed;
        if (!pressed) { app->combo_hold_ms = 0u; app->combo_fired = false; }
    } else if (btn_id == 7u) {
        app->btn_glo_down = pressed;
        if (!pressed) { app->combo_hold_ms = 0u; app->combo_fired = false; }
    }
    if (app->btn_home_down && app->btn_glo_down && pressed) {
        app->combo_hold_ms = 0u;
        app->combo_fired = false;
    }
    if (app->mode == MS_MODE_LAUNCHER) {
        if (!pressed) return;
        if (btn_id == 12u || btn_id == 8u || btn_id == 1u || btn_id == 13u) {
            ms_app_launch_slot(app, (ms_slot_id_t)app->launcher.selected);
            return;
        }
        if (btn_id >= 3u && btn_id <= 6u) {
            uint8_t idx = (uint8_t)(btn_id - 3u);
            if (idx < MS_SLOT_COUNT) {
                if (app->launcher.selected == idx) ms_app_launch_slot(app, (ms_slot_id_t)idx);
                else { app->launcher.selected = idx; app->launcher.needs_redraw = true; }
            }
        }
        return;
    }
    switch (app->active_slot) {
    case MS_SLOT_TRAP: mtr_ui_on_button(&app->ui.trap, &app->eng.trap, btn_id, pressed); break;
    case MS_SLOT_HOP: mhp_ui_on_button(&app->ui.hop, &app->eng.hop, btn_id, pressed); break;
    case MS_SLOT_DUB: mdb_ui_on_button(&app->ui.dub, &app->eng.dub, btn_id, pressed); break;
    case MS_SLOT_AMBIENT: mab_ui_on_button(&app->ui.ambient, &app->eng.ambient, btn_id, pressed); break;
    default: break;
    }
    app->last_edit_us = ms_hal_time_us();
}

void ms_app_on_key(ms_app_t *app, uint16_t key_id, bool pressed)
{
    if (!app) return;
    if (app->mode == MS_MODE_LAUNCHER) {
        if (pressed && key_id < MS_SLOT_COUNT) ms_app_launch_slot(app, (ms_slot_id_t)key_id);
        return;
    }
    switch (app->active_slot) {
    case MS_SLOT_TRAP: mtr_ui_on_key(&app->ui.trap, &app->eng.trap, key_id, pressed); break;
    case MS_SLOT_HOP: mhp_ui_on_key(&app->ui.hop, &app->eng.hop, key_id, pressed); break;
    case MS_SLOT_DUB: mdb_ui_on_key(&app->ui.dub, &app->eng.dub, key_id, pressed); break;
    case MS_SLOT_AMBIENT: mab_ui_on_key(&app->ui.ambient, &app->eng.ambient, key_id, pressed); break;
    default: break;
    }
    app->last_edit_us = ms_hal_time_us();
}

void ms_app_on_encoder(ms_app_t *app, uint16_t enc_id, int16_t delta)
{
    if (!app || delta == 0) return;
    if (app->mode == MS_MODE_LAUNCHER) {
        int32_t s = (int32_t)app->launcher.selected + ((delta > 0) ? 1 : -1);
        while (s < 0) s += (int32_t)MS_SLOT_COUNT;
        app->launcher.selected = (uint8_t)(s % (int32_t)MS_SLOT_COUNT);
        app->launcher.needs_redraw = true;
        return;
    }
    switch (app->active_slot) {
    case MS_SLOT_TRAP: mtr_ui_on_encoder(&app->ui.trap, &app->eng.trap, enc_id, delta); break;
    case MS_SLOT_HOP: mhp_ui_on_encoder(&app->ui.hop, &app->eng.hop, enc_id, delta); break;
    case MS_SLOT_DUB: mdb_ui_on_encoder(&app->ui.dub, &app->eng.dub, enc_id, delta); break;
    case MS_SLOT_AMBIENT: mab_ui_on_encoder(&app->ui.ambient, &app->eng.ambient, enc_id, delta); break;
    default: break;
    }
    app->last_edit_us = ms_hal_time_us();
}

void ms_app_on_midi_byte(ms_app_t *app, uint8_t byte)
{
    if (!app || app->mode != MS_MODE_APP) return;
    switch (app->active_slot) {
    case MS_SLOT_TRAP: (void)mtr_engine_post_midi_byte(&app->eng.trap, byte); break;
    case MS_SLOT_HOP: (void)mhp_engine_post_midi_byte(&app->eng.hop, byte); break;
    case MS_SLOT_DUB: (void)mdb_engine_post_midi_byte(&app->eng.dub, byte); break;
    case MS_SLOT_AMBIENT: (void)mab_engine_post_midi_byte(&app->eng.ambient, byte); break;
    default: break;
    }
}

void ms_app_on_midi_panic(ms_app_t *app)
{
    if (!app || app->mode != MS_MODE_APP) return;
    switch (app->active_slot) {
    case MS_SLOT_TRAP: (void)mtr_engine_post_panic(&app->eng.trap); break;
    case MS_SLOT_HOP: (void)mhp_engine_post_panic(&app->eng.hop); break;
    case MS_SLOT_DUB: (void)mdb_engine_post_panic(&app->eng.dub); break;
    case MS_SLOT_AMBIENT: (void)mab_engine_post_panic(&app->eng.ambient); break;
    default: break;
    }
}

size_t ms_app_pop_midi_tx(ms_app_t *app, uint8_t *buf, size_t cap)
{
    if (!app || app->mode != MS_MODE_APP) return 0u;
    switch (app->active_slot) {
    case MS_SLOT_TRAP: return mtr_engine_pop_midi_tx(&app->eng.trap, buf, cap);
    case MS_SLOT_HOP: return mhp_engine_pop_midi_tx(&app->eng.hop, buf, cap);
    case MS_SLOT_DUB: return mdb_engine_pop_midi_tx(&app->eng.dub, buf, cap);
    case MS_SLOT_AMBIENT: return mab_engine_pop_midi_tx(&app->eng.ambient, buf, cap);
    default: return 0u;
    }
}

void ms_app_update_leds(const ms_app_t *app)
{
    if (!app) return;
    if (app->mode == MS_MODE_LAUNCHER) {
        for (uint16_t b = 0u; b < 14u; ++b) {
            uint8_t lvl = (b == 12u || b == 8u) ? 3u : 1u;
            ms_hal_led_set_level(b, lvl);
        }
        for (uint16_t k = 0u; k < 27u; ++k) {
            uint8_t lvl = (k < MS_SLOT_COUNT) ? ((k == app->launcher.selected) ? 3u : 1u) : 0u;
            ms_hal_led_set_level((uint16_t)(14u + k), lvl);
        }
        return;
    }
    switch (app->active_slot) {
    case MS_SLOT_TRAP:
        for (uint16_t b = 0u; b < 14u; ++b) ms_hal_led_set_level(b, mtr_ui_btn_led(&app->ui.trap, &app->eng.trap, b));
        for (uint16_t k = 0u; k < 27u; ++k) ms_hal_led_set_level((uint16_t)(14u + k), mtr_ui_key_led(&app->ui.trap, &app->eng.trap, k));
        break;
    case MS_SLOT_HOP:
        for (uint16_t b = 0u; b < 14u; ++b) ms_hal_led_set_level(b, mhp_ui_btn_led(&app->ui.hop, &app->eng.hop, b));
        for (uint16_t k = 0u; k < 27u; ++k) ms_hal_led_set_level((uint16_t)(14u + k), mhp_ui_key_led(&app->ui.hop, &app->eng.hop, k));
        break;
    case MS_SLOT_DUB:
        for (uint16_t b = 0u; b < 14u; ++b) ms_hal_led_set_level(b, mdb_ui_btn_led(&app->ui.dub, &app->eng.dub, b));
        for (uint16_t k = 0u; k < 27u; ++k) ms_hal_led_set_level((uint16_t)(14u + k), mdb_ui_key_led(&app->ui.dub, &app->eng.dub, k));
        break;
    case MS_SLOT_AMBIENT:
        for (uint16_t b = 0u; b < 14u; ++b) ms_hal_led_set_level(b, mab_ui_btn_led(&app->ui.ambient, &app->eng.ambient, b));
        for (uint16_t k = 0u; k < 27u; ++k) ms_hal_led_set_level((uint16_t)(14u + k), mab_ui_key_led(&app->ui.ambient, &app->eng.ambient, k));
        break;
    default: break;
    }
}

bool ms_app_render(ms_app_t *app, uint16_t *dx0, uint16_t *dy0, uint16_t *dw, uint16_t *dh)
{
    if (!app) return false;
    if (app->mode == MS_MODE_LAUNCHER) {
        ms_launcher_render(&app->launcher, &app->meta);
        if (!app->launcher.dirty) return false;
        *dx0 = 0u; *dy0 = 0u; *dw = MS_DISP_W; *dh = MS_DISP_H;
        app->launcher.dirty = false;
        return true;
    }
    switch (app->active_slot) {
    case MS_SLOT_TRAP:
        mtr_ui_render(&app->ui.trap, &app->eng.trap);
        if (!app->ui.trap.gfx.dirty) return false;
        *dx0 = app->ui.trap.gfx.dx0; *dy0 = app->ui.trap.gfx.dy0;
        *dw = (uint16_t)(app->ui.trap.gfx.dx1 - app->ui.trap.gfx.dx0);
        *dh = (uint16_t)(app->ui.trap.gfx.dy1 - app->ui.trap.gfx.dy0);
        mtr_gfx_clear_dirty(&app->ui.trap.gfx);
        return true;
    case MS_SLOT_HOP:
        mhp_ui_render(&app->ui.hop, &app->eng.hop);
        if (!app->ui.hop.gfx.dirty) return false;
        *dx0 = app->ui.hop.gfx.dx0; *dy0 = app->ui.hop.gfx.dy0;
        *dw = (uint16_t)(app->ui.hop.gfx.dx1 - app->ui.hop.gfx.dx0);
        *dh = (uint16_t)(app->ui.hop.gfx.dy1 - app->ui.hop.gfx.dy0);
        mhp_gfx_clear_dirty(&app->ui.hop.gfx);
        return true;
    case MS_SLOT_DUB:
        mdb_ui_render(&app->ui.dub, &app->eng.dub);
        if (!app->ui.dub.gfx.dirty) return false;
        *dx0 = app->ui.dub.gfx.dx0; *dy0 = app->ui.dub.gfx.dy0;
        *dw = (uint16_t)(app->ui.dub.gfx.dx1 - app->ui.dub.gfx.dx0);
        *dh = (uint16_t)(app->ui.dub.gfx.dy1 - app->ui.dub.gfx.dy0);
        mdb_gfx_clear_dirty(&app->ui.dub.gfx);
        return true;
    case MS_SLOT_AMBIENT:
        mab_ui_render(&app->ui.ambient, &app->eng.ambient);
        if (!app->ui.ambient.gfx.dirty) return false;
        *dx0 = app->ui.ambient.gfx.dx0; *dy0 = app->ui.ambient.gfx.dy0;
        *dw = (uint16_t)(app->ui.ambient.gfx.dx1 - app->ui.ambient.gfx.dx0);
        *dh = (uint16_t)(app->ui.ambient.gfx.dy1 - app->ui.ambient.gfx.dy0);
        mab_gfx_clear_dirty(&app->ui.ambient.gfx);
        return true;
    default: return false;
    }
}

bool ms_app_is_screensaver(const ms_app_t *app)
{
    if (!app || app->mode != MS_MODE_APP) return false;
    switch (app->active_slot) {
    case MS_SLOT_TRAP: return app->ui.trap.page == MTR_PAGE_SCREENSAVER;
    case MS_SLOT_HOP: return app->ui.hop.page == MHP_PAGE_SCREENSAVER;
    case MS_SLOT_DUB: return app->ui.dub.page == MDB_PAGE_SCREENSAVER;
    case MS_SLOT_AMBIENT: return app->ui.ambient.page == MAB_PAGE_SCREENSAVER;
    default: return false;
    }
}
