/* See LICENSE file for copyright and license details. */
#include "common.h"


uint32_t window_background = 0x000000u;
uint32_t key_inactive = 0x404040u;
uint32_t key_inactive_hover = 0x606060u;
uint32_t key_active = 0xC0C0C0u;
uint32_t key_active_hover = 0xFFFFFFu;
uint32_t key_text_active = 0x000000u;
uint32_t key_text_active_hover = 0x000000u;
uint32_t key_text_inactive = 0xFFFFFFu;
uint32_t key_text_inactive_hover = 0xFFFFFFu;

xcb_window_t window;
xcb_window_t menu;
int window_mapped;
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
draw_window(void)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	xcb_rectangle_t background = {0, 0, window_width, window_height};
	uint32_t values[] = {window_background};
	size_t i;

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, values);
	xcb_poly_fill_rectangle(connection, window, fill_gc, 1u, &background);
	for (i = 0; i < arrangement->nkeys; i++)
		draw_key(&keys[i]);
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
	}
}
