/* See LICENSE file for copyright and license details. */
#include "common.h"


#define MENUITEM_HORIZONTAL_PADDING 8
#define MENUITEM_VERTICAL_PADDING 4

#define MENU_MIN_WIDTH 100


uint16_t menu_width;
uint16_t menu_height;
uint16_t menuitem_height;
int16_t menu_x;
int16_t menu_y;

int8_t menu_visible = 0;

static size_t menu_hover = NONE;
static size_t submenu_hover[255];
static size_t submenu_open_level = 0u;


static struct menuitem *
get_submenu(size_t level)
{
	struct menuitem *submenu = conf.menuitems;
	size_t i, n = conf.nmenuitems;
	if (menu_hover >= n)
		return NULL;
	submenu = &submenu[menu_hover];
	for (i = 0u; i < level; i++) {
		if (submenu_hover[i] >= n)
			return NULL;
		submenu = &submenu[submenu_hover[i]];
		n = submenu->nsubmenus;
		if (!n)
			return NULL;
		submenu = &conf.menuitems[submenu->subitem_index];
	}
	return submenu;
}


static void
geometry_join(int16_t *widestp, int16_t *tallestp, const struct text_metrics *mtx)
{
	*widestp = MAX(*widestp, mtx->width);
	*tallestp = MAX(*tallestp, (int16_t)(mtx->ascent + mtx->descent));
}


static void
calculate_root_menu_geometry(void)
{
	int16_t widest = 0, tallest = 0;
	int16_t preferred_width, preferred_height;
	struct text_metrics metrics;
	size_t i;

	geometry_join(&widest, &tallest, &reload_metrics);
	geometry_join(&widest, &tallest, &exit_metrics);
	for (i = 0u; i < conf.nmenuitems; i++) {
		measure_text_line(&metrics, &conf.text[conf.menuitems[i].name_off]);
		geometry_join(&widest, &tallest, &metrics);
	}

	preferred_width = (int16_t)(2 * MENUITEM_HORIZONTAL_PADDING + widest);
	preferred_height = (int16_t)(2 * MENUITEM_VERTICAL_PADDING + tallest);

	menuitem_height = (uint16_t)MAX(preferred_height, 1);
	menu_width = (uint16_t)MAX(preferred_width, MENU_MIN_WIDTH);
	menu_height = (uint16_t)((conf.nmenuitems + 2u) * menuitem_height + 3u);
}


static void
set_up_submenu(struct menuitem *menuitem)
{
	struct menuitem *submenu;
	int16_t widest = 0, tallest = 0;
	int16_t preferred_width, preferred_height;
	struct text_metrics metrics;
	size_t i;

	menuitem->selected = 0u;

	for (i = 0u; i < menuitem->nsubmenus; i++) {
		submenu = &conf.menuitems[menuitem->subitem_index + i];
		set_up_submenu(submenu);
		measure_text_line(&metrics, &conf.text[submenu->name_off]);
		geometry_join(&widest, &tallest, &metrics);
		menuitem->selected |= submenu->selected;
	}

	preferred_width = (int16_t)(2 * MENUITEM_HORIZONTAL_PADDING + widest);
	preferred_height = (int16_t)(2 * MENUITEM_VERTICAL_PADDING + tallest);

	menuitem->menuitem_height = (uint16_t)MAX(preferred_height, 1);
	menuitem->width = (uint16_t)MAX(preferred_width, (uint16_t)MENU_MIN_WIDTH);
	menuitem->height = (uint16_t)(menuitem->nsubmenus * menuitem->menuitem_height + 2u);

	if (arrangement && !menuitem->nsubmenus)
		if (menuitem->subitem_index == (size_t)(arrangement - conf.arrangements))
			menuitem->selected = 1u;
}


void
set_up_menu(void)
{
	size_t i;

	for (i = 0u; i < conf.nmenuitems; i++)
		set_up_submenu(&conf.menuitems[i]);

	calculate_root_menu_geometry();

	create_missing_submenus();
}


static void
hide_submenu(size_t level)
{
	submenu_hover[level] = NONE;
	xcb_unmap_window(connection, submenus[level]);
}


void
hide_menu(void)
{
	size_t i;
	if (!menu_visible)
		return;
	menu_visible = 0;
	menu_hover = NONE;
	for (i = 0; i < ELEMSOF(submenu_hover); i++)
		submenu_hover[i] = NONE;
	while (submenu_open_level)
		hide_submenu(--submenu_open_level);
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
	size_t i;

	keyboard_leave();
	monitor_at(&monitor, root_x, root_y);
	root_x -= monitor.x;
	root_y -= monitor.y;

	x = MIN((uint16_t)MAX(root_x, 0), satminus_u16(monitor.width, menu_width));
	y = MIN((uint16_t)MAX(root_y, 0), satminus_u16(monitor.height, menu_height));
	x += (uint16_t)monitor.x;
	y += (uint16_t)monitor.y;

	menu_x = (int16_t)x;
	menu_y = (int16_t)y;

	submenu_open_level = 0u;
	menu_hover = NONE;
	for (i = 0; i < ELEMSOF(submenu_hover); i++)
		submenu_hover[i] = NONE;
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


static int
show_submenu(size_t level)
{
	struct menuitem *submenu, *supermenu = NULL;
	xcb_rectangle_t monitor;
	uint16_t x, y, supermenu_width;
	int16_t root_x, root_y;

	submenu = get_submenu(level);
	if (!submenu)
		return 0;

	if (level) {
		supermenu = get_submenu(level - 1u);
		if (!supermenu)
			return 0;
	}

	if (supermenu) {
		root_x = supermenu->x;
		root_y = supermenu->y;
		root_y = (int16_t)((size_t)root_y + submenu_hover[level - 1u] * supermenu->menuitem_height);
		supermenu_width = supermenu->width;
	} else {
		root_x = menu_x;
		root_y = menu_y;
		root_y = (int16_t)((size_t)root_y + menu_hover * menuitem_height);
		supermenu_width = menu_width;
	}

	monitor_at(&monitor, root_x, root_y);
	root_x -= monitor.x;
	root_y -= monitor.y;

	if ((unsigned)(uint16_t)root_x + supermenu_width + submenu->width - 1u > monitor.width) {
		root_x -= (int16_t)(submenu->width - 1u);
	} else {
		root_x += (int16_t)(supermenu_width - 1u);
	}

	x = MIN((uint16_t)MAX(root_x, 0), satminus_u16(monitor.width, submenu->width));
	y = MIN((uint16_t)MAX(root_y, 0), satminus_u16(monitor.height, submenu->height));
	x += (uint16_t)monitor.x;
	y += (uint16_t)monitor.y;

	submenu->x = (int16_t)x;
	submenu->y = (int16_t)y;

	draw_submenu(level);

	xcb_configure_window(connection, submenus[level],
		             XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
	                     (uint32_t[]){(uint32_t)x, (uint32_t)y, (uint32_t)submenu->width, (uint32_t)submenu->height});
	xcb_map_window(connection, submenus[level]);
	xcb_configure_window(connection, submenus[level], XCB_CONFIG_WINDOW_STACK_MODE,
	                     (uint32_t[]){XCB_STACK_MODE_ABOVE});

	return 1;
}


size_t
menuitem_at(int16_t x, int16_t y)
{
	size_t arrangement_height = conf.nmenuitems * menuitem_height;

	/* Inside menu but not on top or bottom border */
	if (x < 0 || (uint16_t)x + 1u > menu_width)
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
	return ((size_t)y - arrangement_height - 2u) / menuitem_height + conf.nmenuitems;
}


static void
draw_menuitem(size_t index)
{
	int hovered = menu_hover == index;
	xcb_rectangle_t item = {1, 0, (uint16_t)(menu_width - 2u), menuitem_height};
	const char *text;
	const struct text_metrics *metrics;
	struct text_metrics arrangement_metrics;
	uint32_t foreground, background;
	uint16_t maxwidth;

	if (index < conf.nmenuitems) {
		text = &conf.text[conf.menuitems[index].name_off];
		measure_text_line(&arrangement_metrics, text);
		metrics = &arrangement_metrics;
		item.y = (int16_t)(index * menuitem_height + 1u);
	} else if (index == conf.nmenuitems + 0u) {
		text = "Reload";
		metrics = &reload_metrics;
		item.y = (int16_t)(index * menuitem_height + 2u);
	} else if (index == conf.nmenuitems + 1u) {
		text = "Exit";
		metrics = &exit_metrics;
		item.y = (int16_t)(index * menuitem_height + 2u);
	} else {
		return;
	}

	if (index < conf.nmenuitems && conf.menuitems[index].selected) {
		background = hovered ? conf.menuitem_active_hover : conf.menuitem_active;
		foreground = hovered ? conf.menuitem_text_active_hover : conf.menuitem_text_active;
	} else {
		background = hovered ? conf.menuitem_inactive_hover : conf.menuitem_inactive;
		foreground = hovered ? conf.menuitem_text_inactive_hover : conf.menuitem_text_inactive;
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
		{1, (int16_t)(1u + conf.nmenuitems * menuitem_height), hwidth, 1u} /* separator */
	};
	size_t i;

	for (i = 0u; i < conf.nmenuitems + 2u; i++)
		draw_menuitem(i);

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &conf.menu_border);
	xcb_poly_fill_rectangle(connection, menu, fill_gc, ELEMSOF(lines), lines);
}


static int
set_menu_focus(struct menuitem *current, int16_t root_x, int16_t root_y)
{
	struct menuitem *submenu;
	size_t i, n, best;
	xcb_window_t window_id;

	if (current) {
		if (current->x <= root_x && (uint16_t)(root_x - current->x) < current->width)
			if (current->y <= root_y && (uint16_t)(root_y - current->y) < current->height)
				return 0;
	} else {
		if (menu_x <= root_x && (uint16_t)(root_x - menu_x) < menu_width)
			if (menu_y <= root_y && (uint16_t)(root_y - menu_y) < menu_height)
				return 0;
	}

	best = NONE;

	submenu = conf.menuitems;
	n = conf.nmenuitems;
	if (menu_hover >= n)
		goto focus;
	if (submenu_open_level) {
		submenu = &submenu[menu_hover];
		n = submenu->nsubmenus;
		if (!n)
			goto focus;
	}
	for (i = 0u; i < submenu_open_level; i++) {
		if (submenu->x <= root_x && (uint16_t)(root_x - submenu->x) < submenu->width)
			if (submenu->y <= root_y && (uint16_t)(root_y - submenu->y) < submenu->height)
				best = i;

		if (submenu_hover[i] == NONE)
			break;

		submenu = &submenu[submenu_hover[i]];
		n = submenu->nsubmenus;
		if (!n)
			break;
		submenu = &conf.menuitems[submenu->subitem_index];
	}

focus:
	if (best == NONE) {
		window_id = menu;
		if (menu_x <= root_x && (uint16_t)(root_x - menu_x) < menu_width)
			if (menu_y <= root_y && (uint16_t)(root_y - menu_y) < menu_height)
				goto grab;
		return 0;
	} else {
		window_id = submenus[best];
	}

grab:
	xcb_grab_pointer(connection, 0, window_id, XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_POINTER_MOTION,
	                 XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, XCB_NONE, XCB_NONE, XCB_CURRENT_TIME);
	return 1;
}


void
menu_motion(int16_t x, int16_t y, int16_t root_x, int16_t root_y)
{
	size_t hover, previous;

	if (set_menu_focus(NULL, root_x, root_y))
		return;

	hover = menuitem_at(x, y);
	previous = menu_hover;
	if (hover != menu_hover) {
		menu_hover = hover;
		draw_menuitem(previous);
		draw_menuitem(hover);

		if (previous != NONE) {
			while (submenu_open_level) {
				submenu_open_level -= 1u;
				submenu_hover[submenu_open_level] = NONE;
				hide_submenu(submenu_open_level);
			}
		}
		if (hover != NONE && conf.menuitems[hover].nsubmenus)
			if (show_submenu(0u))
				submenu_open_level = 1u;
	}
}


void
menu_leave(void)
{
	size_t previous;

	if (submenu_open_level != 0u)
		return;

	if (menu_hover != NONE) {
		previous = menu_hover;
		menu_hover = NONE;
		draw_menuitem(previous);
	}
}


static void
unselect_arrangement(void)
{
	size_t i, n = conf.nmenuitems;
	struct menuitem *items = conf.menuitems;

decend:
	for (i = 0u; i < n; i++) {
		if (items[i].selected) {
			items[i].selected = 0u;
			n = items[i].nsubmenus;
			if (!n)
				break;
			items = &conf.menuitems[items[i].subitem_index];
			goto decend;
		}
	}
}


static void
unselect_hovered(size_t levels)
{
	size_t i;
	struct menuitem *items = conf.menuitems;

	items[menu_hover].selected = 1u;
	items = &conf.menuitems[items[menu_hover].subitem_index];
	levels--;

	for (i = 0u; i < levels; i++) {
		if (submenu_hover[i] == NONE)
			continue;
		items[submenu_hover[i]].selected = 1u;
		if (!items[submenu_hover[i]].nsubmenus)
			break;
		items = &conf.menuitems[items[submenu_hover[i]].subitem_index];
	}
}


int
menu_click(int16_t x, int16_t y)
{
	size_t menuitem = menuitem_at(x, y);
	if (menuitem < conf.nmenuitems) {
		if (conf.menuitems[menuitem].nsubmenus)
			return 0;
		if (conf.menuitems[menuitem].subitem_index != (size_t)(arrangement - conf.arrangements)) {
			unselect_arrangement();
			conf.menuitems[menuitem].selected = 1u;
			menuitem = conf.menuitems[menuitem].subitem_index;
			transfer_key_states(&conf, menuitem);
			arrangement = &conf.arrangements[menuitem];
			key_hover = NONE;
			led_hover = NONE;
			resize_window_for_arrangement();
		}
	} else if (menuitem == conf.nmenuitems + 0u) {
		if (!reload_configurations(NULL))
			return 1;
		set_up_keyboard();
		set_up_menu();
		xcb_configure_window(connection, menu,
				     XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
				     (uint32_t[]){menu_width, menu_height});
		resize_window_for_arrangement();
	} else if (menuitem == conf.nmenuitems + 1u) {
		running = 0;
	}
	return 1;
}


static size_t
submenuitem_at(struct menuitem *submenu, int16_t x, int16_t y)
{
	size_t arrangement_height = submenu->nsubmenus * submenu->menuitem_height;

	if (x < 0 || (uint16_t)x + 1u > submenu->width)
		return NONE;
	if (y < 1 || (uint16_t)y + 1u >= submenu->height)
		return NONE;

	if ((size_t)y <= arrangement_height)
		return ((size_t)y - 1u) / submenu->menuitem_height;

	return NONE;
}


static void
draw_submenuitem(struct menuitem *submenu, size_t level, size_t index)
{
	int hovered = submenu_hover[level] == index;
	xcb_rectangle_t item = {1, 0, (uint16_t)(submenu->width - 2u), submenu->menuitem_height};
	const char *text;
	const struct text_metrics *metrics;
	struct text_metrics arrangement_metrics;
	uint32_t foreground, background;
	uint16_t maxwidth;

	if (index < submenu->nsubmenus) {
		text = &conf.text[conf.menuitems[submenu->subitem_index + index].name_off];
		measure_text_line(&arrangement_metrics, text);
		metrics = &arrangement_metrics;
		item.y = (int16_t)(index * submenu->menuitem_height + 1u);
	} else {
		return;
	}

	if (index < submenu->nsubmenus && conf.menuitems[submenu->subitem_index + index].selected) {
		background = hovered ? conf.menuitem_active_hover : conf.menuitem_active;
		foreground = hovered ? conf.menuitem_text_active_hover : conf.menuitem_text_active;
	} else {
		background = hovered ? conf.menuitem_inactive_hover : conf.menuitem_inactive;
		foreground = hovered ? conf.menuitem_text_inactive_hover : conf.menuitem_text_inactive;
	}

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &background);
	xcb_poly_fill_rectangle(connection, submenus[level], fill_gc, 1, &item);

	maxwidth = (uint16_t)(submenu->width - 2u * (uint16_t)MENUITEM_HORIZONTAL_PADDING);
	draw_text(submenus[level], MENUITEM_HORIZONTAL_PADDING, item.y, maxwidth, submenu->menuitem_height,
	          text, metrics, foreground, background, 0, 1);
}


void
draw_submenu(size_t level)
{
	struct menuitem *submenu;
	uint16_t hwidth;
	xcb_rectangle_t lines[4];
	size_t i;

	submenu = get_submenu(level);
	if (!submenu)
		return;

	hwidth = (uint16_t)(submenu->width - 2u);

	lines[0u] = (xcb_rectangle_t){1, 0, hwidth, 1u}; /* top border */
	lines[1u] = (xcb_rectangle_t){0, 0, 1u, submenu->height}; /* left border */
	lines[2u] = (xcb_rectangle_t){1, (int16_t)(submenu->height - 1u), hwidth, 1u}; /* bottom border */
	lines[3u] = (xcb_rectangle_t){(int16_t)(submenu->width - 1u), 0, 1u, submenu->height}; /* rigth border */

	for (i = 0u; i < submenu->nsubmenus; i++)
		draw_submenuitem(submenu, level, i);

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &conf.menu_border);
	xcb_poly_fill_rectangle(connection, submenus[level], fill_gc, ELEMSOF(lines), lines);
}


void
submenu_motion(size_t level, int16_t x, int16_t y, int16_t root_x, int16_t root_y)
{
	struct menuitem *submenu;
	size_t hover, previous;

	submenu = get_submenu(level);
	if (!submenu)
		return;

	if (set_menu_focus(submenu, root_x, root_y))
		hover = NONE;
	else
		hover = submenuitem_at(submenu, x, y);
	previous = submenu_hover[level];
	if (hover != submenu_hover[level]) {
		submenu_hover[level] = hover;
		draw_submenuitem(submenu, level, previous);
		draw_submenuitem(submenu, level, hover);

		if (previous != NONE) {
			while (submenu_open_level > level + 1u) {
				submenu_open_level -= 1u;
				hide_submenu(submenu_open_level);
			}
		}
		if (hover != NONE && conf.menuitems[submenu->subitem_index + hover].nsubmenus)
			if (show_submenu(level + 1u))
				submenu_open_level = level + 2u;
	}
}


void
submenu_leave(size_t level, int16_t root_x, int16_t root_y)
{
	struct menuitem *submenu;
	size_t previous;

	if (submenu_open_level != level + 1u)
		return;

	submenu = get_submenu(level);
	if (!submenu)
		return;

	if (submenu_hover[level] != NONE) {
		previous = submenu_hover[level];
		submenu_hover[level] = NONE;
		draw_submenuitem(submenu, level, previous);
		fprintf(stderr, "subleave 4\n");
	}

	if (set_menu_focus(submenu, root_x, root_y))
		return;
}


int
submenu_click(size_t level, int16_t x, int16_t y)
{
	struct menuitem *submenu;
	size_t menuitem;

	submenu = get_submenu(level);
	if (!submenu)
		return 1;

	menuitem = submenuitem_at(submenu, x, y);
	if (menuitem >= conf.nmenuitems)
		return 1;
	menuitem += submenu->subitem_index;
	if (conf.menuitems[menuitem].nsubmenus)
		return 0;
	if (conf.menuitems[menuitem].subitem_index != (size_t)(arrangement - conf.arrangements)) {
		unselect_arrangement();
		unselect_hovered(level);
		conf.menuitems[menuitem].selected = 1u;
		menuitem = conf.menuitems[menuitem].subitem_index;
		transfer_key_states(&conf, menuitem);
		arrangement = &conf.arrangements[menuitem];
		key_hover = NONE;
		led_hover = NONE;
		resize_window_for_arrangement();
	}
	return 1;
}
