/* See LICENSE file for copyright and license details. */
#include "common.h"


#define TOOLTIP_HORIZONTAL_PADDING 8u
#define TOOLTIP_VERTICAL_PADDING 4u


static int tooltip_timer_fd = -1;
static const char *tooltip_text = NULL;
static uint16_t tooltip_width;
static uint16_t tooltip_height;
static int8_t tooltip_visible = 0;


PRINTF_FORMAT(2, 3)
static size_t
appendf(char **bufp, const char *restrict fmt, ...)
{
	va_list args;
	int len;

	va_start(args, fmt);
	if (bufp) {
		len = vsprintf(*bufp, fmt, args);
		if (len < 0)
			eprintf("vsprintf:");
		(*bufp) = &(*bufp)[len];
	} else {
		len = vsnprintf(NULL, 0u, fmt, args);
		if (len < 0)
			eprintf("vsnprintf:");
	}
	va_end(args);

	return (size_t)len;
}


static size_t
append_keycodes(char **bufp, const char *label, const uint16_t *keycodes, size_t nkeycodes)
{
	size_t i, len;
	len = appendf(bufp, "%s ", label);
	if (nkeycodes) {
		len += appendf(bufp, "%u", keycodes[0u]);
		for (i = 1u; i < nkeycodes; i++)
			len += appendf(bufp, ", %u", keycodes[i]);
	} else {
		len += appendf(bufp, "(none)");
	}
	return len;
}


static size_t
append_key(char **bufp, const struct key *key)
{
	const uint16_t *pressed = &conf.keycodes[key->pressed_keycodes_off];
	const uint16_t *released = &conf.keycodes[key->released_keycodes_off];
	const uint32_t *syms;
	size_t i, nsyms, len;

	len = append_keycodes(bufp, "Keycodes:", pressed, key->nkeycodes);
	if (memcmp(pressed, released, key->nkeycodes * sizeof(*pressed)))
		len += append_keycodes(bufp, "\nRelease order:", released, key->nkeycodes);

	if (display_x_layout && get_current_keysyms(&syms, &nsyms, key)) {
		len += appendf(bufp, "\n");
		if (!nsyms) {
			len += appendf(bufp, "\nNoSymbol");
		} else {
			len += appendf(bufp, "\n%s", get_keysym_text(syms[0u])->text);
			for (i = 1u; i < nsyms; i++)
				len += appendf(bufp, ", %s", get_keysym_text(syms[i])->text);
		}
	}

	return len;
}


static const char *
format_key_tooltip(const struct key *key)
{
	static char *buffer = NULL;
	static size_t size = 0u;

	size_t len;
	char *p;

	len = append_key(NULL, key);
	if (len >= size)
		EREALLOC(buffer, size = len + 1u);
	p = buffer;
	if (append_key(&p, key) != len)
		abort();
	return buffer;
}


static const char *
format_led_tooltip(const struct led *led)
{
	switch (led->code) {
	case LED_NUML:    return "Num lock";
	case LED_CAPSL:   return "Caps lock";
	case LED_SCROLLL: return "Scroll lock";
	case LED_COMPOSE: return "Compose";
	case LED_KANA:    return "Kana";
	default:
		return NULL;
	}
}


static void
measure_tooltip(void)
{
	struct text_metrics metrics;
	measure_text(&metrics, tooltip_text);
	tooltip_height = 0u;
	tooltip_width = (uint16_t)(metrics.left < 0 ? -metrics.left : 0);
	if (metrics.width   > 0) tooltip_width  += (uint16_t)metrics.width;
	if (metrics.ascent  > 0) tooltip_height += (uint16_t)metrics.ascent;
	if (metrics.descent > 0) tooltip_height += (uint16_t)metrics.descent;
	tooltip_width  += (uint16_t)(2u + 2u * TOOLTIP_HORIZONTAL_PADDING);
	tooltip_height += (uint16_t)(2u + 2u * TOOLTIP_VERTICAL_PADDING);
}


static void
show_tooltip(void)
{
	struct key *keys = &conf.keys[arrangement->keys_off];
	struct led *leds = &conf.leds[arrangement->leds_off];
	xcb_generic_error_t *error = NULL;
	xcb_query_pointer_cookie_t cookie;
	xcb_query_pointer_reply_t *reply;
	int16_t root_x, root_y;
	int32_t x, y;
	xcb_rectangle_t monitor;

	if (!window_mapped || window_resize_pending)
		return;

	cookie = xcb_query_pointer(connection, window);
	reply = xcb_query_pointer_reply(connection, cookie, &error);
	if (!reply) {
		weprintf("could not query pointer position: %s", xcb_error_message(error));
		free(error);
		return;
	}

	if (key_hover != NONE && key_hover < arrangement->nkeys && !key_depressed)
		tooltip_text = format_key_tooltip(&keys[key_hover]);
	else if (led_hover != NONE && led_hover < arrangement->nleds)
		tooltip_text = format_led_tooltip(&leds[led_hover]);
	else
		return;

	root_x = reply->root_x;
	root_y = reply->root_y;
	free(reply);

	measure_tooltip();
	monitor_at(&monitor, root_x, root_y);
	if (tooltip_width > monitor.width)
		tooltip_width = monitor.width;
	if (tooltip_height > monitor.height)
		tooltip_height = monitor.height;

	if (conf.tooltip_offset_x_centred)
		x = (int32_t)root_x - (int32_t)tooltip_width / 2;
	else
		x = (int32_t)root_x + conf.tooltip_offset_x;
	if (conf.tooltip_offset_y_centred)
		y = (int32_t)root_y - (int32_t)tooltip_height / 2;
	else
		y = (int32_t)root_y + conf.tooltip_offset_y;
	if (!conf.tooltip_offset_x_centred && x + (int32_t)tooltip_width > (int32_t)monitor.x + (int32_t)monitor.width)
		x = (int32_t)root_x - conf.tooltip_offset_x - (int32_t)tooltip_width;
	if (!conf.tooltip_offset_y_centred && y + (int32_t)tooltip_height > (int32_t)monitor.y + (int32_t)monitor.height)
		y = (int32_t)root_y - conf.tooltip_offset_y - (int32_t)tooltip_height;
	x = MAX(x, (int32_t)monitor.x);
	y = MAX(y, (int32_t)monitor.y);
	x = MIN(x, (int32_t)monitor.x + (int32_t)monitor.width - (int32_t)tooltip_width);
	y = MIN(y, (int32_t)monitor.y + (int32_t)monitor.height - (int32_t)tooltip_height);

	tooltip_visible = 1;
	xcb_configure_window(connection, tooltip,
	                     XCB_CONFIG_WINDOW_X |
	                     XCB_CONFIG_WINDOW_Y |
	                     XCB_CONFIG_WINDOW_WIDTH |
	                     XCB_CONFIG_WINDOW_HEIGHT,
	                     (uint32_t[]){(uint32_t)x, (uint32_t)y, tooltip_width, tooltip_height});
	draw_tooltip();
	xcb_map_window(connection, tooltip);
	xcb_configure_window(connection, tooltip, XCB_CONFIG_WINDOW_STACK_MODE,
	                     (uint32_t[]){XCB_STACK_MODE_ABOVE});
}


int
create_tooltip_timer(void)
{
	tooltip_timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
	if (tooltip_timer_fd < 0)
		eprintf("timerfd_create CLOCK_MONOTONIC TFD_CLOEXEC|TFD_NONBLOCK:");
	return tooltip_timer_fd;
}


void
arm_tooltip_timer(void)
{
	static struct itimerspec timerspec = {{0, 0}, {0, 0}};

	if (tooltip_timer_fd < 0 || conf.tooltip_delay.tv_sec < 0)
		return;

	if (conf.tooltip_delay.tv_sec || conf.tooltip_delay.tv_nsec) {
		timerspec.it_value = conf.tooltip_delay;
		if (timerfd_settime(tooltip_timer_fd, 0, &timerspec, NULL))
			weprintf("timerfd_settime:");
	} else {
		show_tooltip();
	}
}


void
disarm_tooltip_timer(void)
{
	static const struct itimerspec timerspec = {{0, 0}, {0, 0}};
	if (timerfd_settime(tooltip_timer_fd, 0, &timerspec, NULL))
		weprintf("timerfd_settime:");
}


void
draw_tooltip(void)
{
	xcb_rectangle_t background = {0, 0, tooltip_width, tooltip_height};
	xcb_rectangle_t border[4];
	const char *line, *end;
	size_t len;
	struct text_metrics mtx;
	uint16_t text_width, line_height;
	int16_t x, y;

	if (!tooltip_visible || !tooltip_text)
		return;

	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &conf.tooltip);
	xcb_poly_fill_rectangle(connection, tooltip, fill_gc, 1u, &background);

	border[0] = (xcb_rectangle_t){1, 0, (uint16_t)(tooltip_width - 2u), 1u};
	border[1] = (xcb_rectangle_t){0, 0, 1u, tooltip_height};
	border[2] = (xcb_rectangle_t){1, (int16_t)(tooltip_height - 1u), (uint16_t)(tooltip_width - 2u), 1u};
	border[3] = (xcb_rectangle_t){(int16_t)(tooltip_width - 1u), 0, 1u, tooltip_height};
	xcb_change_gc(connection, fill_gc, XCB_GC_FOREGROUND, &conf.tooltip_border);
	xcb_poly_fill_rectangle(connection, tooltip, fill_gc, ELEMSOF(border), border);

	text_width = (uint16_t)(tooltip_width - 2u * TOOLTIP_HORIZONTAL_PADDING);
	x = (int16_t)(1u + TOOLTIP_HORIZONTAL_PADDING);
	y = (int16_t)(1u + TOOLTIP_VERTICAL_PADDING);

	for (line = tooltip_text; *line; line = &end[!!*end]) {
		end = strchrnul(line, '\n');
		len = (size_t)(end - line);

		measure_text_line_segment(&mtx, line, len);
		line_height = (uint16_t)(mtx.ascent + mtx.descent);
		draw_text(tooltip, x, y, text_width, line_height, line, &mtx, conf.tooltip_text, conf.tooltip, 0, 1);
		y += (int16_t)line_height;
	}
}


void
hide_tooltip(void)
{
	if (tooltip_visible) {
		tooltip_visible = 0;
		xcb_unmap_window(connection, tooltip);
		tooltip_text = NULL;
	}
}


void
tooltip_timer_expired(void)
{
again:
	if (read(tooltip_timer_fd, &(uint64_t){0}, sizeof(uint64_t)) < 0) {
		if (errno == EINTR)
			goto again;
		if (errno != EAGAIN)
			weprintf("read tooltip timer:");
		return;
	}

	show_tooltip();
}
