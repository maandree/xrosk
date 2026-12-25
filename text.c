/* See LICENSE file for copyright and license details. */
#include "common.h"


#define FONT "fixed"


xcb_font_t font;


static int16_t font_ascent;
static int16_t font_descent;


void
load_font(void)
{
	xcb_generic_error_t *error;
	xcb_query_font_cookie_t cookie;
	xcb_query_font_reply_t *reply;

	font = xcb_generate_id(connection);
	xcb_open_font(connection, font, (uint32_t)STRLEN(FONT), FONT);

	cookie = xcb_query_font(connection, font);
	error = NULL;
	reply = xcb_query_font_reply(connection, cookie, &error);
	if (!reply)
		eprintf("could not load font %s: %s", FONT, xcb_error_message(error));
	font_ascent = reply->font_ascent;
	font_descent = reply->font_descent;
	free(reply);
}


static int
parse_hexadecimal_digit(char chr)
{
	if ('0' <= chr && chr <= '9') return chr - '0';
	if ('a' <= chr && chr <= 'f') return chr - 'a' + 10;
	if ('A' <= chr && chr <= 'F') return chr - 'A' + 10;
	return -1;
}


const char *
parse_string_escape(const char *s, char *buffer_out, size_t *len_out)
{
	uint_least32_t value;
	int digit;
	unsigned int digits;
	char byte;

	if (!*s)
		return NULL;

	switch (*s++) {
	case '\\': byte = '\\'; break;
	case '\'': byte = '\''; break;
	case '"': byte = '"'; break;
	case 'a': byte = '\a'; break;
	case 'b': byte = '\b'; break;
	case 'e': byte = '\033'; break;
	case 'f': byte = '\f'; break;
	case 'n': byte = '\n'; break;
	case 'r': byte = '\r'; break;
	case 't': byte = '\t'; break;
	case 'v': byte = '\v'; break;

	case 'x':
		value = 0u;
		digit = parse_hexadecimal_digit(*s++);
		if (digit < 0)
			return NULL;
		value = (unsigned)digit << 4;
		digit = parse_hexadecimal_digit(*s++);
		if (digit < 0)
			return NULL;
		value |= (unsigned)digit;
		byte = (char)value;
		break;

	case 'u':
	case 'U':
		value = 0u;
		digits = s[-1] == 'u' ? 4u : 6u;
		while (digits--) {
			digit = parse_hexadecimal_digit(*s++);
			if (digit < 0)
				return NULL;
			value = (value << 4) | (unsigned)digit;
		}
		*len_out = libutf8_encode(buffer_out, value);
		return s;

	case '0': case '1': case '2': case '3':
	case '4': case '5': case '6': case '7':
		value = (uint_least32_t)(s[-1] - '0');
		for (digits = 1u; digits < 3u && '0' <= *s && *s <= '7'; digits++)
			value = (value << 3) | (unsigned)(*(s)++ - '0');
		if (value > UINT8_MAX)
			return NULL;
		byte = (char)value;
		break;

	default:
		return NULL;
	}

	buffer_out[0u] = byte;
	*len_out = 1u;
	return s;
}


static void
transcode_text_segment(xcb_char2b_t **out, size_t *sizep, size_t *len_out, const char *text, size_t len)
{
	const unsigned char *utext = (const unsigned char *)text;
	uint8_t utf16excess = 0u;
	uint16_t high1, high2, high, low1, low2, low;
	size_t i, j;

	/* The safety of this function relies on validation during configuration parsing */

	*len_out = 0u;
	for (i = 0u; i < len; i++) {
		if ((utext[i] & 0xF0u) == 0xF0u) {
			/* 1110xxxx 10xxxxxx 10xxxxxx -> 4 + 6 + 6 = 16 */
			*len_out += 2u;
		} else if ((utext[i] & 0xC0u) != 0x80u) {
			*len_out += 1u;
		}
	}

	if (*len_out > *sizep)
		EREALLOCARRAY(*out, *sizep = *len_out);

	for (i = 0u, j = 0u; i < len; i++) {
		if (!(utext[i] & 0x80u)) {
			/* 0xxxxxxx */
			(*out)[j].byte1 = 0u;
			(*out)[j++].byte2 = utext[i];
		} else if (!(utext[i] & 0x40u)) {
			utf16excess = (uint8_t)((*out)[j - 1u].byte1 >> 2);
			(*out)[j - 1u].byte1 = (uint8_t)(((*out)[j - 1u].byte1 << 6) | ((*out)[j - 1u].byte2 >> 2));
			(*out)[j - 1u].byte2 = (uint8_t)(((*out)[j - 1u].byte2 << 6) | (utext[i] & 0x3Fu));
			if (utf16excess) {
				high1 = (uint16_t)(utf16excess - 1u);
				high2 = (uint16_t)((*out)[j - 1u].byte1 >> 2);
				low1 = (uint16_t)((*out)[j - 1u].byte1 & 0x03u);
				low2 = (uint16_t)((*out)[j - 1u].byte2);
				high = (uint16_t)((high1 << 6) | high2 | (UINT16_C(0x36) /* 110110 */ << 10));
				low = (uint16_t)((low1 << 8) | low2 | (UINT16_C(0x37) /* 110111 */ << 10));
				(*out)[j - 1u].byte1 = (uint8_t)(high >> 8);
				(*out)[j - 1u].byte2 = (uint8_t)high;
				(*out)[j].byte1 = (uint8_t)(low >> 8);
				(*out)[j++].byte2 = (uint8_t)low;
			}
		} else if (!(utext[i] & 0x20u)) {
			/* 110xxxxx 10xxxxxx */
			(*out)[j].byte1 = 0u;
			(*out)[j++].byte2 = (uint8_t)(utext[i] & 0x1Fu);
		} else if (!(utext[i] & 0x10u)) {
			/* 1110xxxx 10xxxxxx 10xxxxxx */
			(*out)[j].byte1 = 0u;
			(*out)[j++].byte2 = (uint8_t)(utext[i] & 0x0Fu);
		} else if (!(utext[i] & 0x08u)) {
			/* 11110xxx 10xxxxxx 10xxxxxx 10xxxxxx */
			(*out)[j].byte1 = 0u;
			(*out)[j++].byte2 = (uint8_t)(utext[i] & 0x07u);
		}
	}

	if (j > *len_out)
		abort();
}


void
transcode_text(xcb_char2b_t **out, size_t *sizep, size_t *len_out, const char *text)
{
	transcode_text_segment(out, sizep, len_out, text, strlen(text));
}


void
measure_text_line_segment(struct text_metrics *mtx_out, const char *text, size_t len)
{
	static xcb_char2b_t *text16 = NULL;
	static size_t size = 0u;

	xcb_generic_error_t *error;
	xcb_query_text_extents_cookie_t cookie;
	xcb_query_text_extents_reply_t *reply;
	size_t length;

	transcode_text_segment(&text16, &size, &length, text, len);

	cookie = xcb_query_text_extents(connection, font, (uint32_t)length, text16);

	error = NULL;
	reply = xcb_query_text_extents_reply(connection, cookie, &error);
	if (reply == NULL)
		eprintf("could not measure text: %s", xcb_error_message(error));
	mtx_out->left = (int16_t)MIN(reply->overall_left, INT16_MAX);
	mtx_out->ascent = MAX(reply->overall_ascent, font_ascent);
	mtx_out->descent = MAX(reply->overall_descent, font_descent);
	mtx_out->width = (int16_t)MIN(reply->overall_width, INT16_MAX);
	free(reply);
}


void
measure_text_line(struct text_metrics *mtx_out, const char *text)
{
	measure_text_line_segment(mtx_out, text, strlen(text));
}


void
measure_text(struct text_metrics *mtx_out, const char *text)
{
	struct text_metrics mtx;
	const char *end;
	size_t len;
	int16_t right;

	end = strchrnul(text, '\n');
	len = (size_t)(end - text);

	measure_text_line_segment(mtx_out, text, len);
	text = &end[!!*end];

	if (!*text)
		return;

	right = mtx_out->left + mtx_out->width;

	do {
		end = strchrnul(text, '\n');
		len = (size_t)(end - text);

		measure_text_line_segment(&mtx, text, len);
		text = &end[!!*end];

		mtx_out->ascent += (int16_t)(mtx.ascent + mtx.descent);
		right = MAX(right, (int16_t)(mtx.left + mtx.width));
		mtx_out->left = MIN(mtx_out->left, mtx.left);
	} while (*text);

	mtx_out->width = (int16_t)(right - mtx_out->left);
}


void
draw_text(xcb_drawable_t drawable, int16_t x, int16_t y, uint16_t width, uint16_t height, const char *text,
          const struct text_metrics *metrics, uint32_t foreground, uint32_t background, int centred, int always)
{
	static xcb_char2b_t *text16 = NULL;
	static size_t size = 0u;

	uint32_t values[] = {foreground, background};
	int16_t baseline, text_x;
	size_t length;

	if (!always) {
		if (!centred && metrics->left < 0)
			return;
		if (metrics->left >= 0 && (uint16_t)metrics->width > width - (uint16_t)metrics->left)
			return;
		if (font_ascent + font_descent > (int16_t)height)
			return;
	}

	text_x = (int16_t)(x - metrics->left);
	if (centred)
		text_x = (int16_t)(text_x + ((int)width - metrics->width) / 2);

	baseline = (int16_t)(y + ((int)height - font_ascent - font_descent) / 2 + font_ascent);

	xcb_change_gc(connection, text_gc, XCB_GC_FOREGROUND | XCB_GC_BACKGROUND, values);
	transcode_text(&text16, &size, &length, text);
	xcb_image_text_16(connection, (uint8_t)length, drawable, text_gc, text_x, baseline, text16);
}
