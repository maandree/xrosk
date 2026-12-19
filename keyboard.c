/* See LICENSE file for copyright and license details. */
#include "common.h"

#define ONE_SECOND_NSEC 1000000000L
#define MIN_TIMEGAP_NSEC (ONE_SECOND_NSEC / 20L)


struct arrangement *arrangement;
size_t kbd_hover = NONE;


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


int
key_contains(const struct key *key, int16_t x, int16_t y)
{
	const xcb_rectangle_t *rects = &conf.displayed_rectangles[key->rectangles_off];
	size_t i;
	for (i = 0u; i < key->nrectangles; i++)
		if (in_rectangle(&rects[i], x, y))
			return 1;
	return 0;
}


int
key_order_compare(const struct key *a, const struct configurations *a_config,
                  const struct key *b, const struct configurations *b_config)
{
	int r;

	if (a->npressed_keycodes < b->npressed_keycodes) return -1;
	if (a->npressed_keycodes > b->npressed_keycodes) return +1;
	r = memcmp(&a_config->keycodes[a->pressed_keycodes_off],
	           &b_config->keycodes[b->pressed_keycodes_off],
	           a->npressed_keycodes * sizeof(*a_config->keycodes));
	if (r)
		return r;

	if (a->nreleased_keycodes < b->nreleased_keycodes) return -1;
	if (a->nreleased_keycodes > b->nreleased_keycodes) return +1;
	r = memcmp(&a_config->keycodes[a->released_keycodes_off],
	           &b_config->keycodes[b->released_keycodes_off],
	           a->nreleased_keycodes * sizeof(*a_config->keycodes));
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


void
draw_key(struct key *key)
{
	static struct timespec last_activate_time;

	struct timespec timegap;
	int hovered = (size_t)(key - &conf.keys[arrangement->keys_off]) == kbd_hover;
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

	if (hide_keycodes)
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

	draw_text(window_buffer, x, y, w, h, &conf.text[key->text_off], &key->metrics, text_colour, key_colour, 1, 0);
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
update_keyboard_hover(int redraw)
{
	struct key *key, *keys = &conf.keys[arrangement->keys_off];
	xcb_generic_error_t *error;
	xcb_query_pointer_cookie_t cookie;
	xcb_query_pointer_reply_t *reply;
	size_t index, previous;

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
	if (!redraw) {
		kbd_hover = index;
	} else if (index != kbd_hover) {
		previous = kbd_hover;
		kbd_hover = index;
		if (previous != NONE) draw_key(&keys[previous]);
		if (index    != NONE) draw_key(&keys[index]);
		present_window();
	}

	free(reply);
}


static void
toggle_key(struct key *key)
{
	key->active ^= 1u;
	draw_key(key);
	present_window();
	emit_key_transition(key);
}


void
keyboard_press(int16_t x, int16_t y)
{
	struct key *keys;
	struct key *key;
	size_t previous;

	if (window_resize_pending)
		return;

	keys = &conf.keys[arrangement->keys_off];
	key = key_at(x, y);
	previous = kbd_hover;
	if (key) {
		kbd_hover = (size_t)(key - keys);
		if (previous != NONE)
			draw_key(&keys[previous]);
		toggle_key(key);
	} else if (kbd_hover != NONE) {
		kbd_hover = NONE;
		draw_key(&keys[previous]);
		present_window();
	}
}


void
keyboard_release(int primary)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	if (kbd_hover != NONE && keys[kbd_hover].active)
		if (keys[kbd_hover].mode != (primary ? STICKY : NORMAL))
			toggle_key(&keys[kbd_hover]);
}
