/* See LICENSE file for copyright and license details. */
#include "common.h"


#define MENUITEM_HORIZONTAL_PADDING 8
#define MENUITEM_VERTICAL_PADDING 4

#define MENU_MIN_WIDTH 100


uint32_t menu_border = GREY(0x60);
uint32_t menuitem_inactive = GREY(0x20);
uint32_t menuitem_inactive_hover = GREY(0x60);
uint32_t menuitem_active = GREY(0x50);
uint32_t menuitem_active_hover = GREY(0x80);
uint32_t menuitem_text_inactive = GREY(0xFF);
uint32_t menuitem_text_inactive_hover = GREY(0xFF);
uint32_t menuitem_text_active = GREY(0xFF);
uint32_t menuitem_text_active_hover = GREY(0xFF);

uint16_t menu_width;
uint16_t menu_height;
uint16_t menuitem_height;

size_t menu_hover = NONE;
int8_t menu_visible = 0;


static void
geometry_join(int16_t *widestp, int16_t *tallestp, const struct text_metrics *mtx)
{
	*widestp = MAX(*widestp, mtx->width);
	*tallestp = MAX(*tallestp, (int16_t)(mtx->ascent + mtx->descent));
}


void
calculate_menu_geometry(void)
{
	int16_t widest = 0, tallest = 0;
	int16_t preferred_width, preferred_height;
	struct text_metrics metrics;
	size_t i;

	geometry_join(&widest, &tallest, &reload_metrics);
	geometry_join(&widest, &tallest, &exit_metrics);
	for (i = 0u; i < conf.narrangements; i++) {
		measure_text(&metrics, &conf.text[conf.arrangements[i].name_off]);
		geometry_join(&widest, &tallest, &metrics);
	}

	preferred_width = (int16_t)(2 * MENUITEM_HORIZONTAL_PADDING + widest);
	preferred_height = (int16_t)(2 * MENUITEM_VERTICAL_PADDING + tallest);

	menuitem_height = (uint16_t)MAX(preferred_height, 1);
	menu_width = (uint16_t)MAX(preferred_width, MENU_MIN_WIDTH);
	menu_height = (uint16_t)((conf.narrangements + 2u) * menuitem_height + 3u);
}


void
hide_menu(void)
{
	if (!menu_visible)
		return;
	menu_visible = 0;
	menu_hover = NONE;
	xcb_ungrab_pointer(connection, XCB_CURRENT_TIME);
	xcb_unmap_window(connection, menu);
	update_keyboard_hover(1);
}


static uint16_t
satminus_u16(uint16_t a, uint16_t b)
{
	return a < b ? (uint16_t)0u : (uint16_t)(a - b);
}


void
show_menu(int16_t root_x, int16_t root_y)
{
	xcb_rectangle_t monitor;
	uint16_t x, y;

	monitor_at(&monitor, root_x, root_y);
	root_x -= monitor.x;
	root_y -= monitor.y;

	x = MIN((uint16_t)MAX(root_x, 0), satminus_u16(monitor.width, menu_width));
	y = MIN((uint16_t)MAX(root_y, 0), satminus_u16(monitor.height, menu_height));
	x += (uint16_t)monitor.x;
	y += (uint16_t)monitor.y;

	menu_hover = NONE;
	draw_menu();

	xcb_configure_window(connection, menu, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y,
	                     (uint32_t[]){(uint32_t)x, (uint32_t)y});
	xcb_map_window(connection, menu);
	xcb_configure_window(connection, menu, XCB_CONFIG_WINDOW_STACK_MODE,
	                     (uint32_t[]){XCB_STACK_MODE_ABOVE});
	xcb_grab_pointer(connection, 0, menu, XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_POINTER_MOTION,
	                 XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, XCB_NONE, XCB_NONE, XCB_CURRENT_TIME);

	menu_visible = 1;
}


size_t
menuitem_at(int16_t x, int16_t y)
{
	size_t arrangement_height = conf.narrangements * menuitem_height;

	/* Inside menu but not on border */
	if (x < 1 || (uint16_t)x + 1u >= menu_width)
		return NONE;
	if (y < 1 || (uint16_t)y + 1u >= menu_height)
		return NONE;

	/* Arrangement menuitems */
	if ((size_t)y <= arrangement_height)
		return ((size_t)y - 1u) / menuitem_height;

	/* Separator */
	if ((size_t)y == arrangement_height + 1u)
		return NONE;

	/* Static menuitems */
	return ((size_t)y - arrangement_height - 2u) / menuitem_height + conf.narrangements;
}


void
draw_menuitem(size_t index)
{
	size_t current_arrangement = (size_t)(arrangement - conf.arrangements);
	int hovered = menu_hover == index;
	xcb_rectangle_t item = {1, 0, menu_width - 2, menuitem_height};
	const char *text;
	const struct text_metrics *metrics;
	struct text_metrics arrangement_metrics;
	uint32_t foreground, background;
	uint16_t maxwidth;

	if (index < conf.narrangements) {
		text = &conf.text[conf.arrangements[index].name_off];
		measure_text(&arrangement_metrics, text);
		metrics = &arrangement_metrics;
		item.y = (int16_t)(index * menuitem_height + 1u);
	} else if (index == conf.narrangements + 0u) {
		text = "Reload";
		metrics = &reload_metrics;
		item.y = (int16_t)(index * menuitem_height + 2u);
	} else if (index == conf.narrangements + 1u) {
		text = "Exit";
		metrics = &exit_metrics;
		item.y = (int16_t)(index * menuitem_height + 2u);
	} else {
		return;
	}

	if (index == current_arrangement) {
		background = hovered ? menuitem_active_hover : menuitem_active;
		foreground = hovered ? menuitem_text_active_hover : menuitem_text_active;
	} else {
		background = hovered ? menuitem_inactive_hover : menuitem_inactive;
		foreground = hovered ? menuitem_text_inactive_hover : menuitem_text_inactive;
	}

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &background);
	xcb_poly_fill_rectangle(connection, menu, fill_gc, 1, &item);

	maxwidth = (uint16_t)(menu_width - 2u * (uint16_t)MENUITEM_HORIZONTAL_PADDING);
	draw_text(menu, MENUITEM_HORIZONTAL_PADDING, item.y, maxwidth, menuitem_height,
	          text, metrics, foreground, background, 0, 1);
}


void
draw_menu(void)
{
	uint16_t hwidth = (uint16_t)(menu_width - 2u);
	xcb_rectangle_t lines[] = {
		{1, 0, hwidth, 1u}, /* top border */
		{0, 0, 1u, menu_height}, /* left border */
		{1, (int16_t)(menu_height - 1u), hwidth, 1u}, /* bottom border */
		{(int16_t)(menu_width - 1u), 0, 1u, menu_height}, /* rigth border */
		{1, (int16_t)(1u + conf.narrangements * menuitem_height), hwidth, 1u} /* separator */
	};
	size_t i;

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &menuitem_inactive);
	for (i = 0u; i < conf.narrangements + 2u; i++)
		draw_menuitem(i);

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &menu_border);
	xcb_poly_fill_rectangle(connection, menu, fill_gc, ELEMSOF(lines), lines);
}


void
menu_motion(int16_t x, int16_t y)
{
	size_t hover = menuitem_at(x, y);
	size_t previous = menu_hover;
	if (hover != menu_hover) {
		menu_hover = hover;
		draw_menuitem(previous);
		draw_menuitem(hover);
	}
}


void
menu_leave(void)
{
	size_t previous;
	if (menu_hover != NONE) {
		previous = menu_hover;
		menu_hover = NONE;
		draw_menuitem(previous);
	}
}


void
menu_click(int16_t x, int16_t y)
{
	size_t menuitem = menuitem_at(x, y);
	if (menuitem < conf.narrangements) {
		if (menuitem != (size_t)(arrangement - conf.arrangements)) {
			transfer_key_states(&conf, menuitem);
			arrangement = &conf.arrangements[menuitem];
			kbd_hover = NONE;
			resize_window_for_arrangement();
		}
	} else if (menuitem == conf.narrangements + 0u) {
		if (!reload_configurations(NULL))
			return;
		calculate_menu_geometry();
		xcb_configure_window(connection, menu,
				     XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
				     (uint32_t[]){menu_width, menu_height});
		resize_window_for_arrangement();
	} else if (menuitem == conf.narrangements + 1u) {
		running = 0;
	}
}
