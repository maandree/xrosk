/* See LICENSE file for copyright and license details. */
#include "common.h"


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
key_order_compare(const struct key *a, const struct key *b, const struct configurations *c)
{
	int r;

	if (a->npressed_keycodes < b->npressed_keycodes) return -1;
	if (a->npressed_keycodes > b->npressed_keycodes) return +1;
	r = memcmp(&c->keycodes[a->pressed_keycodes_off],
	           &c->keycodes[b->pressed_keycodes_off],
	           a->npressed_keycodes * sizeof(*c->keycodes));
	if (r)
		return r;

	if (a->nreleased_keycodes < b->nreleased_keycodes) return -1;
	if (a->nreleased_keycodes > b->nreleased_keycodes) return +1;
	r = memcmp(&c->keycodes[a->released_keycodes_off],
	           &c->keycodes[b->released_keycodes_off],
	           a->nreleased_keycodes * sizeof(*c->keycodes));
	return r;
}


void
draw_key(struct key *key)
{
	int hovered = (size_t)(key - &conf.keys[arrangement->keys_off]) == kbd_hover;
	uint32_t key_color, text_color;

	if (key->active) {
		key_color = hovered ? key_active_hover : key_active;
		text_color = hovered ? key_text_active_hover : key_text_active;
	} else {
		key_color = hovered ? key_inactive_hover : key_inactive;
		text_color = hovered ? key_text_inactive_hover : key_text_inactive;
	}

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &key_color);
	xcb_poly_fill_rectangle(connection, window, fill_gc, (uint32_t)key->nrectangles,
	                        &conf.displayed_rectangles[key->rectangles_off]);

	if (key->has_custom_text ? hide_custom_text : hide_keycodes)
		return;

	draw_text(window,
	          conf.displayed_rectangles[key->rectangles_off].x,
	          conf.displayed_rectangles[key->rectangles_off].y,
	          conf.displayed_rectangles[key->rectangles_off].width,
	          conf.displayed_rectangles[key->rectangles_off].height,
	          &conf.text[key->text_off], &key->metrics, text_color, key_color, 1, 0);
}


void
update_keyboard_hover(int redraw)
{
	struct key *key, *keys = &conf.keys[arrangement->keys_off];
	xcb_query_pointer_cookie_t cookie;
	xcb_query_pointer_reply_t *reply;
	size_t index, previous;

	if (!window_mapped)
		return;

	cookie = xcb_query_pointer(connection, window);
	reply = xcb_query_pointer_reply(connection, cookie, NULL);
	if (!reply) {
		weprintf("could not query pointer position"); /* XXX include cause */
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
	}

	free(reply);
}


static void
toggle_key(struct key *key)
{
	key->active ^= 1u;
	draw_key(key);
	emit_key_transition(key);
}


void
keyboard_press(int16_t x, int16_t y)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	struct key *key = key_at(x, y);
	size_t previous = kbd_hover;
	if (key) {
		kbd_hover = (size_t)(key - keys);
		if (previous != NONE)
			draw_key(&keys[previous]);
		toggle_key(key);
	} else if (kbd_hover != NONE) {
		kbd_hover = NONE;
		draw_key(&keys[previous]);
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
