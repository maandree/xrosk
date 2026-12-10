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
trim_rectangle(struct xcb_rectangle_t *rectangle_out, const struct xcb_rectangle_t *rectangle,
               const struct grid_neighbours *rectangle_neighbours)
{
	uint16_t kill;

	*rectangle_out = *rectangle;

	if (rectangle_neighbours->w && !rectangle_neighbours->n) {
		kill = MIN(arrangement->geometry.kill_right, (uint16_t)rectangle_out->x);
		rectangle_out->x -= (int16_t)kill;
		rectangle_out->width += kill;
	} else {
		kill = MIN(arrangement->geometry.kill_left, rectangle_out->width);
		rectangle_out->x += (int16_t)kill;
		rectangle_out->width -= kill;
	}

	if (rectangle_neighbours->e && rectangle_neighbours->ne)
		rectangle_out->width += arrangement->geometry.kill_left;
	else
		rectangle_out->width -= MIN(arrangement->geometry.kill_right, rectangle_out->width);

	if (rectangle_neighbours->n) {
		kill = MIN(arrangement->geometry.kill_bottom, (uint16_t)rectangle_out->y);
		rectangle_out->y -= (int16_t)kill;
		rectangle_out->height += kill;
	}
	if (!rectangle_neighbours->n || rectangle_neighbours->w) {
		kill = MIN(arrangement->geometry.kill_top, rectangle_out->height);
		rectangle_out->y += (int16_t)kill;
		rectangle_out->height -= kill;
	}

	if (rectangle_neighbours->s && rectangle_neighbours->sw)
		rectangle_out->height += arrangement->geometry.kill_top;
	rectangle_out->height -= MIN(arrangement->geometry.kill_bottom, rectangle_out->height);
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
			trim_rectangle(&conf.displayed_rectangles[j], &conf.scaled_rectangles[j],
			               &conf.rectangle_neighbours[j]);
	}

	update_keyboard_hover(0);
}


PURE static int
uint16cmp(const void *av, const void *bv)
{
	const uint16_t *a = av, *b = bv;
	return *a < *b ? -1 : *a > *b;
}


size_t
get_subrectangles(struct xcb_rectangle_t *rectangles, struct grid_neighbours *neighbours_out, uint8_t count)
{
	static uint32_t grid[512][16];
	static uint16_t xs[510], ys[510];
	unsigned nxs = 0u, nys = 0u, i, j, n = count;
	unsigned x, y, x1, y1, x2, y2, xw, xe;
	uint16_t xstop, ystop;
	uint32_t bit, bitw, bite;
	size_t ret = 0u;

	if (n <= 1u) {
		if (neighbours_out)
			memset(neighbours_out, 0, n * sizeof(*neighbours_out));
		return n;
	}

	j = 0u;
	for (i = 0u; i < n; i++) {
		xs[j] = xstop = (uint16_t)rectangles[i].x;
		ys[j] = ystop = (uint16_t)rectangles[i].y;
		j++;
		xs[j] = (uint16_t)(xstop + rectangles[i].width);
		ys[j] = (uint16_t)(ystop + rectangles[i].height);
		j++;
	}

	qsort(xs, j, sizeof(*xs), &uint16cmp);
	qsort(ys, j, sizeof(*ys), &uint16cmp);
	for (i = 1u; i < j; i++) {
		if (xs[i] != xs[nxs]) xs[++nxs] = xs[i];
		if (ys[i] != ys[nys]) ys[++nys] = ys[i];
	}
	nxs += 1u;
	nys += 1u;

	memset(grid, 0, (nys + 2u) * sizeof(*grid));

	for (i = 0u; i < n; i++) {
		xstop = (uint16_t)rectangles[i].x;
		ystop = (uint16_t)rectangles[i].y;
		for (x1 = 0u; xs[x1] != xstop; x1++);
		for (y1 = 0u; ys[y1] != ystop; y1++);
		xstop = (uint16_t)(xstop + rectangles[i].width);
		ystop = (uint16_t)(ystop + rectangles[i].height);
		for (x2 = x1; xs[x2] != xstop; x2++);
		for (y2 = y1; ys[y2] != ystop; y2++);
		for (y = y1 + 1u; y <= y2; y++) {
			for (x = x1 + 1u; x <= x2; x++) {
				bit = (uint32_t)1u << (x & 31u);
				ret += (size_t)!(grid[y][x / 32u] & bit);
				grid[y][x / 32u] |= bit;
			}
		}
	}

	if (!neighbours_out)
		return ret;

	memset(neighbours_out, 0, ret * sizeof(*neighbours_out));

	i = 0u;
	for (y = 1u; y <= nys; y++) {
		for (x = 1u; x <= nxs; x++) {
			bit = (uint32_t)1u << (x & 31u);
			if (!(grid[y][x / 32u] & bit))
				continue;
			rectangles[i].x = (int16_t)xs[x - 1u];
			rectangles[i].y = (int16_t)ys[y - 1u];
			rectangles[i].width = (uint16_t)(xs[x] - xs[x - 1u]);
			rectangles[i].height = (uint16_t)(ys[y] - ys[y - 1u]);
			xw = x - 1u;
			xe = x + 1u;
			bitw = (uint32_t)1u << (xw & 31u);
			bite = (uint32_t)1u << (xe & 31u);
			if (grid[y - 1u][xw / 32u] & bitw) neighbours_out[i].nw = 1u;
			if (grid[y - 1u][x  / 32u] & bit)  neighbours_out[i].n  = 1u;
			if (grid[y - 1u][xe / 32u] & bite) neighbours_out[i].ne = 1u;
			if (grid[y     ][xw / 32u] & bitw) neighbours_out[i].w  = 1u;
			if (grid[y     ][xe / 32u] & bite) neighbours_out[i].e  = 1u;
			if (grid[y + 1u][xw / 32u] & bitw) neighbours_out[i].sw = 1u;
			if (grid[y + 1u][x  / 32u] & bit)  neighbours_out[i].s  = 1u;
			if (grid[y + 1u][xe / 32u] & bite) neighbours_out[i].se = 1u;
			i++;
		}
	}
	if (i != ret)
		abort();

	return ret;
}
