/* See LICENSE file for copyright and license details. */
#include "common.h"

#define MIN_TIMEGAP_NSEC (ONE_SECOND_NSEC / 20L)


static struct xlayout layout;
static uint32_t active_mods;

struct arrangement *arrangement;
int key_depressed = 0;
size_t key_hover = NONE;
size_t led_hover = NONE;


static int
contains(const xcb_rectangle_t *rects, size_t nrects, int16_t x, int16_t y)
{
	size_t i;
	for (i = 0u; i < nrects; i++)
		if (in_rectangle(&rects[i], x, y))
			return 1;
	return 0;
}


int
key_contains(const struct key *key, int16_t x, int16_t y)
{
	return contains(&conf.displayed_rectangles[key->rectangles_off], key->nrectangles, x, y);
}


int
led_contains(const struct led *led, int16_t x, int16_t y)
{
	return contains(&conf.displayed_rectangles[led->rectangles_off], led->nrectangles, x, y);
}


struct key *
key_at(int16_t x, int16_t y)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	size_t i;
	for (i = 0u; i < arrangement->nkeys; i++)
		if (key_contains(&keys[i], x, y))
			return &keys[i];
	return NULL;
}


struct led *
led_at(int16_t x, int16_t y)
{
	struct led *leds = &conf.leds[arrangement->leds_off];
	size_t i;
	for (i = 0u; i < arrangement->nleds; i++)
		if (led_contains(&leds[i], x, y))
			return &leds[i];
	return NULL;
}


static int
compare_keycodes(const uint16_t *a, const uint16_t *b, size_t n)
{
	size_t i;
	for (i = 0u; i < n; i++)
		if (a[i] != b[i])
			goto diff;
	return 0;

diff:
	return a[i] < b[i] ? -1 : +1;
}


int
key_order_compare(const struct key *a, const struct configurations *a_config,
                  const struct key *b, const struct configurations *b_config)
{
	int r;

	if (a->nkeycodes < b->nkeycodes) return -1;
	if (a->nkeycodes > b->nkeycodes) return +1;

	r = compare_keycodes(&a_config->keycodes[a->pressed_keycodes_off],
	                     &b_config->keycodes[b->pressed_keycodes_off], a->nkeycodes);
	if (r)
		return r;

	r = compare_keycodes(&a_config->keycodes[a->released_keycodes_off],
	                     &b_config->keycodes[b->released_keycodes_off], a->nkeycodes);
	return r;
}


static void
release_key(struct key *key)
{
	if (!key->active)
		return;
	key->active = 0u;
	emit_key_transition(key);
}


void
transfer_key_states(struct configurations *new_config, size_t arrangement_index)
{
	struct arrangement *old_arrangement = arrangement;
	struct arrangement *new_arrangement = &new_config->arrangements[arrangement_index];
	struct key *old_keys = &conf.keys[old_arrangement->keys_off];
	struct key *new_keys = &new_config->keys[new_arrangement->keys_off];
	size_t old_index = 0u;
	size_t new_index = 0u;
	int comparison;

	while (old_index < old_arrangement->nkeys && new_index < new_arrangement->nkeys) {
		comparison = key_order_compare(&old_keys[old_index], &conf, &new_keys[new_index], new_config);
		if (comparison < 0) {
			release_key(&old_keys[old_index++]);
		} else if (comparison > 0) {
			new_index++;
		} else {
			new_keys[new_index++].active = old_keys[old_index].active;
			old_keys[old_index++].active = 0u;
		}
	}

	while (old_index < old_arrangement->nkeys)
		release_key(&old_keys[old_index++]);
}


PURE static int
is_u32_in_array(const uint32_t *array, size_t n, uint32_t value)
{
	size_t i;
	for (i = 0u; i < n; i++)
		if (array[i] == value)
			return 1;
	return 0;
}


PURE static size_t
find_level(size_t key, uint32_t mods)
{
	size_t i, n, off;
	uint8_t keytype;

	keytype = layout.keys_data[key].type;
	mods &= layout.keytypes[keytype].modifiers;
	off = layout.keytypes[keytype].levels_off;
	n = layout.keytypes[keytype].nlevels;

	for (i = 0u; i < n; i++)
		if (is_u32_in_array(&layout.values[layout.levels[off + i].off], layout.levels[off + i].n, mods))
			return i;

	return 0u;
}


PURE static size_t
get_layout_index(const struct key *key)
{
	size_t i;
	uint8_t keycode;

	if (key->nkeycodes != 1u)
		return NONE;
	if (conf.keycodes[key->pressed_keycodes_off] > UINT8_MAX)
		return NONE;
	keycode = (uint8_t)conf.keycodes[key->pressed_keycodes_off];

	i = 0u;
	while (i < layout.nkeys && layout.keys_keycode[i] < keycode)
		i++;
	if (i == layout.nkeys)
		return NONE;
	if (layout.keys_keycode[i] != keycode)
		return NONE;

	return i;
}


int
get_current_keysyms(const uint32_t **syms_out, size_t *nsyms_out, const struct key *key)
{
	size_t index = get_layout_index(key);
	size_t level;
	const struct xlayout_level *lvl;

	if (index == NONE)
		return 0;

	level = find_level(index, active_mods);
	lvl = &layout.levels[layout.keys_levels_off[index] + level];
	*syms_out = &layout.values[lvl->off];
	*nsyms_out = lvl->n;
	return 1;
}


static void
draw_key_with_text(struct key *key, const char *text_opt, const struct text_metrics *metrics)
{
	static struct timespec last_activate_time;

	struct timespec timegap;
	int hovered = (size_t)(key - &conf.keys[arrangement->keys_off]) == key_hover;
	uint32_t key_colour, text_colour;
	int16_t x, y;
	uint16_t w, h;
	size_t i;

	if (key->active) {
		key_colour = (hovered ? conf.key_active_hover : conf.key_active)[key->mode];
		text_colour = (hovered ? conf.key_text_active_hover : conf.key_text_active)[key->mode];
		clock_gettime(CLOCK_MONOTONIC, &last_activate_time);
	} else {
		key_colour = (hovered ? conf.key_inactive_hover : conf.key_inactive)[key->mode];
		text_colour = (hovered ? conf.key_text_inactive_hover : conf.key_text_inactive)[key->mode];
		if (!clock_gettime(CLOCK_MONOTONIC, &timegap)) {
			timegap.tv_sec -= last_activate_time.tv_sec;
			timegap.tv_nsec -= last_activate_time.tv_nsec;
			last_activate_time.tv_sec = 0;
			if (timegap.tv_nsec < 0) {
				timegap.tv_sec -= 1;
				timegap.tv_nsec += ONE_SECOND_NSEC;
			}
			if (timegap.tv_sec == 0 && timegap.tv_nsec < MIN_TIMEGAP_NSEC) {
				timegap.tv_nsec = MIN_TIMEGAP_NSEC - timegap.tv_nsec;
				clock_nanosleep(CLOCK_MONOTONIC, 0, &timegap, NULL);
			}
		}
	}

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &key_colour);
	xcb_poly_fill_rectangle(connection, window_buffer, fill_gc, (uint32_t)key->nrectangles,
	                        &conf.displayed_rectangles[key->rectangles_off]);

	if (!text_opt)
		return;

	i = key->rectangles_off;
	if (key->nrectangles > 1u)
		i += key->nrectangles;
	x = conf.scaled_rectangles[i].x;
	y = conf.scaled_rectangles[i].y;
	w = conf.scaled_rectangles[i].width;
	h = conf.scaled_rectangles[i].height;
	x = (int16_t)(x + (int16_t)arrangement->geometry.kill_left);
	y = (int16_t)(y + (int16_t)arrangement->geometry.kill_top);
	w = (uint16_t)(w - arrangement->geometry.kill_left - arrangement->geometry.kill_right);
	h = (uint16_t)(h - arrangement->geometry.kill_top - arrangement->geometry.kill_bottom);

	draw_text(window_buffer, x, y, w, h, text_opt, metrics, text_colour, key_colour, 1, 0);
}


static void
draw_key_level(struct key *key, size_t layout_index, size_t level)
{
	const struct xlayout_level *lvl = &layout.levels[layout.keys_levels_off[layout_index] + level];

	if (lvl->n > 1u) {
		static int measured = 0;
		static struct text_metrics mtx;
		if (!measured) {
			measured = 1;
			measure_text_line(&mtx, "...");
		}
		draw_key_with_text(key, "...", &mtx);

	} else if (lvl->n == 0u) {
		static int measured = 0;
		static struct text_metrics mtx;
		if (!measured) {
			measured = 1;
			measure_text_line(&mtx, "NoSymbol");
		}
		draw_key_with_text(key, "NoSymbol", &mtx);

	} else {
		const struct measured_text *text = get_keysym_text(layout.values[lvl->off]);
		draw_key_with_text(key, text->text, &text->metrics);
	}
}


void
draw_key(struct key *key)
{
	size_t index;

	if (!display_x_layout) {
	no_x_layout:
		draw_key_with_text(key, hide_keycodes ? NULL : &conf.text[key->text_off], &key->metrics);
		return;
	}

	index = get_layout_index(key);
	if (index == NONE)
		goto no_x_layout;

	draw_key_level(key, index, find_level(index, active_mods));
}


void
draw_all_keys(void)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	uint8_t keycode = 0u;
	size_t i, j;

	if (!display_x_layout) {
		for (i = 0u; i < arrangement->nkeys; i++)
		no_x_layout_loop:
			draw_key_with_text(&keys[i], hide_keycodes ? NULL : &conf.text[keys[i].text_off], &keys[i].metrics);
		return;
	}

	for (i = 0u, j = 0u; i < arrangement->nkeys; i++) {
		if (keys[i].nkeycodes != 1u)
			goto no_x_layout;
		if (conf.keycodes[keys[i].pressed_keycodes_off] > UINT8_MAX)
			goto no_x_layout_loop;
		if ((uint8_t)conf.keycodes[keys[i].pressed_keycodes_off] < keycode)
			abort();
		keycode = (uint8_t)conf.keycodes[keys[i].pressed_keycodes_off];

		while (j < layout.nkeys && layout.keys_keycode[j] < keycode)
			j++;
		if (j == layout.nkeys)
			goto no_x_layout_loop;
		if (layout.keys_keycode[j] > keycode)
			goto no_x_layout;

		draw_key_level(&keys[i], j, find_level(j, active_mods));
		continue;

	no_x_layout:
		draw_key_with_text(&keys[i], hide_keycodes ? NULL : &conf.text[keys[i].text_off], &keys[i].metrics);
	}
}


void
draw_led(struct led *led)
{
	uint32_t led_colour = is_led_active(led->code) ? conf.led_active : conf.led_inactive;
	uint32_t text_colour = is_led_active(led->code) ? conf.led_text_active : conf.led_text_inactive;
	int16_t x, y;
	uint16_t w, h;
	size_t i;

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &led_colour);
	xcb_poly_fill_rectangle(connection, window_buffer, fill_gc, (uint32_t)led->nrectangles,
	                        &conf.displayed_rectangles[led->rectangles_off]);

	i = led->rectangles_off;
	if (led->nrectangles > 1u)
		i += led->nrectangles;
	x = conf.scaled_rectangles[i].x;
	y = conf.scaled_rectangles[i].y;
	w = conf.scaled_rectangles[i].width;
	h = conf.scaled_rectangles[i].height;
	x = (int16_t)(x + (int16_t)arrangement->geometry.kill_left);
	y = (int16_t)(y + (int16_t)arrangement->geometry.kill_top);
	w = (uint16_t)(w - arrangement->geometry.kill_left - arrangement->geometry.kill_right);
	h = (uint16_t)(h - arrangement->geometry.kill_top - arrangement->geometry.kill_bottom);

	draw_text(window_buffer, x, y, w, h, &conf.text[led->text_off], &led->metrics, text_colour, led_colour, 1, 0);
}


void
draw_all_leds(void)
{
	struct led *leds = &conf.leds[arrangement->leds_off];
	size_t i;

	for (i = 0u; i < arrangement->nleds; i++)
		draw_led(&leds[i]);
}


void
keyboard_leave(void)
{
	key_hover = NONE;
	led_hover = NONE;
	disarm_tooltip_timer();
	hide_tooltip();
}


void
update_keyboard_hover(int redraw)
{
	struct key *key, *keys = &conf.keys[arrangement->keys_off];
	struct led *led, *leds = &conf.leds[arrangement->leds_off];
	xcb_generic_error_t *error;
	xcb_query_pointer_cookie_t cookie;
	xcb_query_pointer_reply_t *reply;
	size_t index, previous;
	int arm = 0;

	if (!window_mapped || window_resize_pending)
		return;

	cookie = xcb_query_pointer(connection, window);
	error = NULL;
	reply = xcb_query_pointer_reply(connection, cookie, &error);
	if (!reply) {
		weprintf("could not query pointer position: %s", xcb_error_message(error));
		free(error);
		return;
	}

	key = key_at(reply->win_x, reply->win_y);
	index = key ? (size_t)(key - keys) : NONE;
	if (index != key_hover) {
		previous = key_hover;
		key_hover = index;
		arm = 1;
		if (redraw) {
			if (previous != NONE) draw_key(&keys[previous]);
			if (index    != NONE) draw_key(&keys[index]);
			present_window();
		}
	}

	led = led_at(reply->win_x, reply->win_y);
	index = led ? (size_t)(led - leds) : NONE;
	if (index != led_hover) {
		led_hover = index;
		arm = 1;
	}

	free(reply);

	if (arm) {
		if ((key || led) && !key_depressed)
			arm_tooltip_timer();
		else
			disarm_tooltip_timer();
		hide_tooltip();
	}
}


static void
toggle_key(struct key *key)
{
	key->active ^= 1u;
	draw_key(key);
	present_window();
	emit_key_transition(key);
}


PURE static enum key_mode
get_key_mode(const struct key *key)
{
	uint16_t keycode;
	size_t i;

	if (!x_layout_stickiness)
		goto use_config;

	if (key->mode != NORMAL && key->mode != STICKY)
		goto use_config;

	if (key->nkeycodes != 1u)
		goto use_config;

	keycode = conf.keycodes[key->pressed_keycodes_off];
	if (keycode > UINT8_MAX)
		goto use_config;

	for (i = 0u; i < layout.nkeys; i++)
		if (layout.keys_keycode[i] == (uint8_t)keycode)
			return layout.keys_data[i].sticky ? STICKY : NORMAL;

use_config:
	return key->mode;
}


void
keyboard_press(int16_t x, int16_t y)
{
	struct key *keys;
	struct key *key;
	size_t previous;

	if (window_resize_pending)
		return;

	key_depressed = 1;
	disarm_tooltip_timer();
	hide_tooltip();

	keys = &conf.keys[arrangement->keys_off];
	key = key_at(x, y);
	previous = key_hover;
	if (key) {
		key_hover = (size_t)(key - keys);
		if (previous != NONE)
			draw_key(&keys[previous]);
		toggle_key(key);
	} else if (key_hover != NONE) {
		key_hover = NONE;
		draw_key(&keys[previous]);
		present_window();
	}
}


void
keyboard_release(int primary)
{
	struct key *keys = &conf.keys[arrangement->keys_off];

	if (key_hover != NONE && keys[key_hover].active)
		if (get_key_mode(&keys[key_hover]) != (primary ? STICKY : NORMAL))
			toggle_key(&keys[key_hover]);

	key_depressed = 0;
	if (key_hover != NONE || led_hover != NONE)
		arm_tooltip_timer();
}


void
layout_changed(struct xlayout *move_maybe_new_layout, uint32_t new_mods)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	size_t i, j, old_level, new_level;
	uint8_t keycode = 0u;

	if (move_maybe_new_layout) {
		free(layout.keys_keycode);
		free(layout.keys_data);
		free(layout.keys_levels_off);
		free(layout.keytypes);
		free(layout.levels);
		free(layout.values);
		layout = *move_maybe_new_layout;
	}

	if (!display_x_layout)
		return;
	if (move_maybe_new_layout) {
		active_mods = new_mods;
		draw_all_keys();
	} else {
		for (i = 0u, j = 0u; i < arrangement->nkeys; i++) {
			if (keys[i].nkeycodes != 1u)
				continue;
			if (conf.keycodes[keys[i].pressed_keycodes_off] > UINT8_MAX)
				break;
			if ((uint8_t)conf.keycodes[keys[i].pressed_keycodes_off] < keycode)
				abort();
			keycode = (uint8_t)conf.keycodes[keys[i].pressed_keycodes_off];

			while (j < layout.nkeys && layout.keys_keycode[j] < keycode)
				j++;
			if (j == layout.nkeys)
				break;
			if (layout.keys_keycode[j] > keycode)
				continue;

			old_level = find_level(j, active_mods);
			new_level = find_level(j, new_mods);
			if (old_level != new_level)
				draw_key_level(&keys[i], j, new_level);
		}
		active_mods = new_mods;
	}
	present_window();
}
