/* See LICENSE file for copyright and license details. */
#include "common.h"


uint32_t window_background = GREY(0x00);
uint32_t key_inactive = GREY(0x40);
uint32_t key_inactive_hover = GREY(0x60);
uint32_t key_active = GREY(0xC0);
uint32_t key_active_hover = GREY(0xFF);
uint32_t key_text_inactive = GREY(0xFF);
uint32_t key_text_inactive_hover = GREY(0xFF);
uint32_t key_text_active = GREY(0x00);
uint32_t key_text_active_hover = GREY(0x00);

xcb_window_t window;
xcb_window_t menu;
xcb_dbe_back_buffer_t window_buffer;
int window_double_buffered;
int window_mapped;
int window_resize_pending;
struct text_metrics reload_metrics;
struct text_metrics exit_metrics;
uint16_t window_width;
uint16_t window_height;


void
initial_position(int16_t *x, int16_t *y)
{
	xcb_rectangle_t monitor;
	primary_monitor(&monitor);
	*x = (int16_t)((monitor.width - window_width) / 2u);
	*y = (int16_t)(monitor.height / 4u * 3u - window_height / 2u);
	*x = (int16_t)(monitor.x + *x);
	*y = (int16_t)(monitor.y + *y);
}


void
window_margins(uint16_t *width, uint16_t *height)
{
	*width = (uint16_t)(arrangement->geometry.margin_left + arrangement->geometry.margin_right);
	*height = (uint16_t)(arrangement->geometry.margin_top + arrangement->geometry.margin_bottom);
}


void
calculate_window_geometry(void)
{
	struct xcb_rectangle_t rectangle;
	uint16_t hmargins, vmargins;
	keyboard_rectangle(&rectangle);
	window_margins(&hmargins, &vmargins);
	window_width = (uint16_t)(rectangle.width + hmargins);
	window_height = (uint16_t)(rectangle.height + vmargins);
}


void
init_ui_elements(void)
{
	measure_text(&reload_metrics, "Reload");
	measure_text(&exit_metrics, "Exit");
}


void
present_window(void)
{
	if (window_resize_pending)
		return;

	if (window_double_buffered) {
		xcb_dbe_swap_info_t action = {0};
		action.window = window;
		action.swap_action = XCB_DBE_SWAP_ACTION_COPIED;
		xcb_dbe_swap_buffers(connection, 1u, &action);
	} else {
		xcb_copy_area(connection, window_buffer, window, fill_gc, 0, 0, 0, 0, window_width, window_height);
	}
}


void
draw_window(void)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	xcb_rectangle_t background = {0, 0, window_width, window_height};
	uint32_t values[] = {window_background};
	size_t i;

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, values);
	xcb_poly_fill_rectangle(connection, window_buffer, fill_gc, 1u, &background);
	for (i = 0; i < arrangement->nkeys; i++)
		draw_key(&keys[i]);
	present_window();
}


void
window_leave(void)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	size_t previous;
	if (kbd_hover != NONE) {
		previous = kbd_hover;
		kbd_hover = NONE;
		draw_key(&keys[previous]);
		present_window();
	}
}
