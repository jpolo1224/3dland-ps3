// What the software renderer asks of the rest of 3DNewLand: nothing of it is wanted here.
#define ZERO(n) long n(void) { return 0; }
ZERO(fi_draw_post) ZERO(fi_draw_pre) ZERO(fi_frame_hud) ZERO(fi_frame_menu) ZERO(fi_jump_bytes) ZERO(fi_note_jump) ZERO(gsp_eye_of) ZERO(k_game_thread) ZERO(nl_course_hud_on_top) ZERO(nl_hud_in_course) ZERO(nl_hud_place) ZERO(nl_map_shown)
ZERO(nl_overlay_draw_seen) ZERO(nl_overlay_focus_box) ZERO(nl_overlay_focus_ring) ZERO(nl_overlay_frame_begin) ZERO(nl_overlay_frame_end) ZERO(nl_overlay_hidden_texture) ZERO(nl_overlay_menu_set) ZERO(nl_overlay_menu_texture) ZERO(nl_overlay_place) ZERO(nl_overlay_textures) ZERO(nl_overlay_wanted)
ZERO(nl_rumble_lens) ZERO(nl_single) ZERO(nl_wide_culling) ZERO(pica_buffers_copy) ZERO(pica_vk_draw) ZERO(pica_vk_enabled) ZERO(pica_vk_flush) ZERO(pica_vk_gpu_vs) ZERO(pica_vk_vs_ready) ZERO(pica_vsgen_key) ZERO(prof_ns) ZERO(sb_put) ZERO(sr_get) ZERO(video_stereo)
unsigned fi_remap_reg(unsigned id, unsigned v) { return v; } unsigned fi_remap_va(unsigned v) { return v; }
int nl_fog(void) { return 1; } float nl_view_floor(void) { return 0; } void nl_ui_scale(float *x, float *y) { *x = *y = 1; } void nl_ui_edges(float *x, float *y) { *x = *y = 1; }
int g_fi_replaying; unsigned g_gsp_top_swaps; unsigned long long g_prof_list_ns;
