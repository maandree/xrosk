/* See LICENSE file for copyright and license details. */
#include "common.h"


int
in_rectangle(const struct xcb_rectangle_t *rect, int16_t x, int16_t y)
{
	return rect->x <= x && (uint16_t)(x - rect->x) < rect->width &&
	       rect->y <= y && (uint16_t)(y - rect->y) < rect->height;
}


int
in_monitor(const struct xcb_randr_monitor_info_t *rect, int16_t x, int16_t y)
{
	return rect->x <= x && (uint16_t)(x - rect->x) < rect->width &&
	       rect->y <= y && (uint16_t)(y - rect->y) < rect->height;
}


void
scale_rectangles(double scale, int16_t x_offset, int16_t y_offset)
{
	const struct xcb_rectangle_t *sources = &conf.rectangles[arrangement->rectangles_off];
	struct xcb_rectangle_t *scaleds = &conf.scaled_rectangles[arrangement->rectangles_off];
	uint16_t x1, y1, x2, y2;
	size_t i;

	for (i = 0u; i < arrangement->nrectangles; i++) {
		x1 = (uint16_t)(sources[i].x * arrangement->geometry.scale_x);
		y1 = (uint16_t)(sources[i].y * arrangement->geometry.scale_y);
		x2 = (uint16_t)(x1 + sources[i].width * arrangement->geometry.scale_x);
		y2 = (uint16_t)(y1 + sources[i].height * arrangement->geometry.scale_y);

		x1 = (uint16_t)(x1 * scale);
		y1 = (uint16_t)(y1 * scale);
		x2 = (uint16_t)(x2 * scale);
		y2 = (uint16_t)(y2 * scale);

		scaleds[i].x = (int16_t)x1 + x_offset;
		scaleds[i].y = (int16_t)y1 + y_offset;
		scaleds[i].width = x2 - x1;
		scaleds[i].height = y2 - y1;
	}
}


void
keyboard_rectangle(struct xcb_rectangle_t *rectangle_out)
{
	const struct xcb_rectangle_t *rectangles = &conf.rectangles[arrangement->rectangles_off];
	int16_t left, right = INT16_MIN;
	int16_t top, bottom = INT16_MIN;
	size_t i;

	for (i = 0u; i < arrangement->nrectangles; i++) {
		right  = MAX(right,  (int16_t)(rectangles[i].x + (int16_t)rectangles[i].width));
		bottom = MAX(bottom, (int16_t)(rectangles[i].y + (int16_t)rectangles[i].height));
	}

	left   = (int16_t)arrangement->geometry.kill_left;
	top    = (int16_t)arrangement->geometry.kill_top;
	right  = (int16_t)(right  * arrangement->geometry.scale_x - arrangement->geometry.kill_right);
	bottom = (int16_t)(bottom * arrangement->geometry.scale_y - arrangement->geometry.kill_bottom);

	right  = (int16_t)(right  + (int16_t)arrangement->geometry.padding_x);
	bottom = (int16_t)(bottom + (int16_t)arrangement->geometry.padding_y);

	rectangle_out->x = left;
	rectangle_out->y = top;
	rectangle_out->width = (uint16_t)(right - left);
	rectangle_out->height = (uint16_t)(bottom - top);
}


static void
trim_rectangle(struct xcb_rectangle_t *rectangle_out, const struct xcb_rectangle_t *rectangle)
{
	/* TODO */

	uint16_t kill;

	*rectangle_out = *rectangle;

	kill = MIN(arrangement->geometry.kill_left, rectangle_out->width);
	rectangle_out->x += (int16_t)kill;
	rectangle_out->width -= kill;

	kill = MIN(arrangement->geometry.kill_right, rectangle_out->width);
	rectangle_out->width -= kill;

	kill = MIN(arrangement->geometry.kill_top, rectangle_out->height);
	rectangle_out->y += (int16_t)kill;
	rectangle_out->height -= kill;

	kill = MIN(arrangement->geometry.kill_bottom, rectangle_out->height);
	rectangle_out->height -= kill;
}


void
arrange_keys(void)
{
	struct key *key, *keys = &conf.keys[arrangement->keys_off];
	struct xcb_rectangle_t rectangle;
	double scale, scale_x, scale_y;
	uint16_t width, height;
	int16_t x, y;
	size_t i, j;

	window_margins(&width, &height);
	width  = window_width  < width  ? 0 : window_width  - width;
	height = window_height < height ? 0 : window_height - height;

	keyboard_rectangle(&rectangle);
	scale_x = rectangle.width  ? (double)width  / rectangle.width  : 0.0;
	scale_y = rectangle.height ? (double)height / rectangle.height : 0.0;
	scale = MIN(scale_x, scale_y);

	x = (int16_t)(0.5 * (width  - rectangle.width  * scale));
	y = (int16_t)(0.5 * (height - rectangle.height * scale));
	x = (int16_t)(arrangement->geometry.margin_left + x - rectangle.x * scale);
	y = (int16_t)(arrangement->geometry.margin_top  + y - rectangle.y * scale);

	scale_rectangles(scale, x, y);

	for (i = 0u; i < arrangement->nkeys; i++) {
		key = &keys[i];
		for (j = key->rectangles_off; j < key->rectangles_off + key->nrectangles; j++)
			trim_rectangle(&conf.displayed_rectangles[j], &conf.scaled_rectangles[j]);
	}

	update_keyboard_hover(0);
}
