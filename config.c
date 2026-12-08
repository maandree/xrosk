/* See LICENSE file for copyright and license details. */
#include "common.h"


#define TEST_KEYWORD(HAVE, WANT)\
	(!strncasecmp(HAVE, WANT, STRLEN(WANT)) &&\
	 (isspace(((const unsigned char *)(HAVE))[STRLEN(WANT)]) ||\
	  (HAVE)[STRLEN(WANT)] == ';' || !(HAVE)[STRLEN(WANT)]))

#define TRY_CONSUME_KEYWORD(HAVE, WANT)\
	(TEST_KEYWORD(HAVE, WANT) &&\
	 ((HAVE) += STRLEN(WANT),\
	  skip_whitespace(&(HAVE)),\
	  1))

#define CHECK_UNIQUE(WHAT, FLAG)\
	do {\
		if (FLAG) {\
			log_errorf(position, "'%s' already configured", WHAT);\
			return 0;\
		}\
		FLAG = 1u;\
	} while (0)

#define CHECK_UNIQUE2(WANT, HAVE, HAVE_FLAG)\
	do {\
		if (HAVE_FLAG) {\
			log_errorf(position, "'%s' conflicts with an existing '%s'", WANT, HAVE);\
			return 0;\
		}\
	} while (0)

#define CHECK_IN_ARRANGEMENT(WHAT)\
	do {\
		if (!c.c.narrangements) {\
			log_errorf(position, "global default '%s' cannot be declared", WHAT);\
			return 0;\
		}\
	} while (0)

#define PAIR(PREFIX, FIRST, SECOND) PREFIX##_##FIRST, PREFIX##_##SECOND

#define ERROR_HEADER "%s: %s:%zu:%zu: ", argv0, pathname, lineno, column
#define ERROR_HEADER_EOF "%s: %s:end of file: ", argv0, pathname
#define ERROR_NULL_BYTE "%s: %s: file contains null bytes\n", argv0, pathname


struct keyboard_geometry_state {
	struct keyboard_geometry geometry;
	uint8_t has_scale : 1;
	uint8_t has_padding : 1;
	uint8_t has_margin : 1;
	uint8_t has_hmargin : 1;
	uint8_t has_vmargin : 1;
	uint8_t has_kill : 1;
	uint8_t has_hkill : 1;
	uint8_t has_vkill : 1;
};

struct configurations_state {
	struct configurations c;
	size_t keycodes_size;
	size_t rectangles_size;
	size_t keys_size;
	size_t ellipsis;
	size_t text_len;
	size_t text_size;
	struct keyboard_geometry default_geometry;
	struct keyboard_geometry_state options;
	char *error_log;
	size_t error_log_len;
	size_t pending_include;
};


static size_t lineno;
static const char *line;
static const char *pathname;
static struct configurations_state c;
static const char *pending_include_position = NULL;

const char *selected_config_file = NULL;
char *home_config_file = NULL;
struct configurations conf;


static void
report_error(const char *s, size_t len)
{
	/* XXX use xmessage(1) if available */

	ssize_t r;

	while (len) {
		r = write(STDERR_FILENO, s, len);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			weprintf("write <stderr>:");
			return;
		}
		s = &s[r];
		len -= (size_t)r;
	}
}


PRINTF_FORMAT(2, 3)
static void
log_errorf(const char *position, const char *restrict fmt, ...)
{
	int len1, len2;
	size_t len, column;
	va_list args1, args2;

	column = position ? (size_t)(position - line) : 0u; /* XXX do proper column counting, not byte counting */

	va_start(args1, fmt);
	va_copy(args2, args1);

	len1 = position ? snprintf(NULL, 0u, ERROR_HEADER)
	                : snprintf(NULL, 0u, ERROR_HEADER_EOF);
	if (len1 < 0)
		eprintf("snprintf:");
	len2 = vsnprintf(NULL, 0u, fmt, args1);
	if (len2 < 0)
		eprintf("vsnprintf:");
	len = (size_t)len1 + (size_t)len2 + sizeof("\n");

	if (c.error_log_len <= SIZE_MAX - len) {
		EREALLOC(c.error_log, c.error_log_len + len);
		if ((position ? sprintf(&c.error_log[c.error_log_len], ERROR_HEADER)
		              : sprintf(&c.error_log[c.error_log_len], ERROR_HEADER_EOF)) != len1)
			eprintf("sprintf:");
		c.error_log_len += (size_t)len1;
		if (vsprintf(&c.error_log[c.error_log_len], fmt, args2) != len2)
			eprintf("vsprintf:");
		c.error_log_len += (size_t)len2;
		c.error_log[c.error_log_len++] = '\n';
		c.error_log[c.error_log_len] = '\0';

		/* XXX print include stack */
	}

	va_end(args2);
	va_end(args1);
}


static size_t
add_text(const char *s, size_t len)
{
	size_t off = c.text_len;
	if (len >= c.text_size - c.text_len)
		EREALLOC(c.c.text, c.text_size = c.text_len + len + 129u);
	memcpy(&c.c.text[c.text_len], s, len);
	c.text_len += len;
	c.c.text[c.text_len++] = '\0';
	return off;
}


static void
skip_whitespace(const char **inputp)
{
start:
	if (!isspace(*(const unsigned char *)*inputp))
		return;
	do {
		if (*(*inputp)++ == '\n') {
			lineno += 1u;
			line = *inputp;
		}
	} while (isspace(*(const unsigned char *)*inputp));
	if (**inputp == '#') {
		while (*++*inputp && **inputp != '\n');
		goto start;
	}
}


static int
consume_whitespace(const char **inputp)
{
	if (!isspace(*(const unsigned char *)*inputp)) {
		log_errorf(*inputp, "expected whitespace");
		return 0;
	}
	skip_whitespace(inputp);
	return 1;
}


static int
consume_symbol(const char **inputp, char symbol)
{
	if (**inputp != symbol) {
		log_errorf(*inputp, "expected '%c'", symbol);
		return 0;
	}
	++*inputp;
	return 1;
}


static int
consume_semicolon(const char **inputp)
{
	skip_whitespace(inputp);
	return consume_symbol(inputp, ';');
}


static int
parse_uint16(const char **inputp, uint16_t *value_out, uint16_t min, uint16_t max, const char *emsg)
{
	unsigned long int value;
	char *end;

	if ((*inputp)[0] == '0') {
		if ('0' <= (*inputp)[1] && (*inputp)[1] <= '9') {
			log_errorf(*inputp, "integers may not have leading zeroes");
			return 0;
		}
	} else if ('0' > (*inputp)[0] || (*inputp)[0] > '9') {
	invalid:
		log_errorf(*inputp, "%s [%u, %u]",
		           emsg ? emsg : "expected unsigned decimal integers inside the range",
		           min, max);
		return 0;
	}

	errno = 0;
	value = strtoul(*inputp, &end, 10);
	if (errno || value < min || value > max)
		goto invalid;
	*inputp = end;
	*value_out = (uint16_t)value;
	return 1;
}


static int
parse_int16(const char **inputp, int16_t *value_out, uint16_t min, int16_t max, const char *emsg)
{
	uint16_t value;
	if (!parse_uint16(inputp, &value, min, (uint16_t)max, emsg))
		return 0;
	*value_out = (int16_t)value;
	return 1;
}


static int
parse_uint16_pair(const char **inputp, uint16_t *first_out, uint16_t *second_out, int allow_single, uint16_t min, uint16_t max)
{
	const char *saved_position;

	if (!parse_uint16(inputp, first_out, min, max, NULL))
		return 0;

	saved_position = *inputp;
	skip_whitespace(inputp);
	if ('0' > **inputp || **inputp > '9') {
		*inputp = saved_position;
		*second_out = *first_out;
		return allow_single;
	}

	return parse_uint16(inputp, second_out, min, max, NULL);
}


static int
parse_keycode(const char **inputp, uint16_t *keycode_out)
{
	return parse_uint16(inputp, keycode_out, MIN_KEYCODE, MAX_KEYCODE,
	                    "keycodes must be unsigned decimal integers inside the range");
}


static int
parse_keycodes(const char **inputp, size_t *keycodes_off_out, size_t *nkeycodes_out)
{
	static uint64_t keycodes[MAX_KEYCODE + 1u];
	static uint64_t iteration = 0u;

	const char *position = *inputp;
	int bracketed, report_nonunique = 1;

	*keycodes_off_out = c.c.nkeycodes;

	bracketed = **inputp == '{';
	if (bracketed) {
		++*inputp;
		skip_whitespace(inputp);
	}

	iteration += 1u;
	for (;;) {
		if (c.c.nkeycodes == c.keycodes_size)
			EREALLOCARRAY(c.c.keycodes, c.keycodes_size += 16u);

		if (!parse_keycode(inputp, &c.c.keycodes[c.c.nkeycodes]))
			return 0;
		c.c.nkeycodes += 1u;

		if (!bracketed)
			break;

		if (report_nonunique) {
			if (keycodes[c.c.keycodes[c.c.nkeycodes - 1u]] == iteration) {
				log_errorf(position, "keycodes must be unique within the list");
				/* not returning, error not fatal to parsing */
				report_nonunique = 0;
			}
			keycodes[c.c.keycodes[c.c.nkeycodes - 1u]] = iteration;
		}

		if (!isspace((unsigned char)**inputp) && **inputp != '}')
			return 0;
		skip_whitespace(inputp);
		if (**inputp == '}') {
			++*inputp;
			break;
		}
	}

	*nkeycodes_out = c.c.nkeycodes - *keycodes_off_out;
	if (!*nkeycodes_out) {
		log_errorf(position, "expected keycode or non-empty list of keycodes");
		return 0;
	}

	return 1;
}


static int
parse_rectangle(const char **inputp, struct xcb_rectangle_t *rectangle_out)
{
	return parse_uint16(inputp, &rectangle_out->width, 1u, (uint16_t)INT16_MAX, NULL) && consume_symbol(inputp, 'x') &&
	       parse_uint16(inputp, &rectangle_out->height, 1u, (uint16_t)INT16_MAX, NULL) && consume_symbol(inputp, '+') &&
	       parse_int16(inputp, &rectangle_out->x, 0u, INT16_MAX, NULL) && consume_symbol(inputp, '+') &&
	       parse_int16(inputp, &rectangle_out->y, 0u, INT16_MAX, NULL);
}


static int
parse_rectangles(const char **inputp, size_t *rectangles_off_out, size_t *nrectangles_out)
{
	const char *position = *inputp;
	int bracketed;

	*rectangles_off_out = c.c.nrectangles;

	bracketed = **inputp == '{';
	if (bracketed) {
		++*inputp;
		skip_whitespace(inputp);
	}

	for (;;) {
		if (c.c.nrectangles == c.rectangles_size)
			EREALLOCARRAY(c.c.rectangles, c.rectangles_size += 16u);

		if (!parse_rectangle(inputp, &c.c.rectangles[c.c.nrectangles]))
			return 0;
		c.c.nrectangles += 1u;

		if (!bracketed)
			break;

		if (!isspace((unsigned char)**inputp) && **inputp != '}')
			return 0;
		skip_whitespace(inputp);
		if (**inputp == '}') {
			++*inputp;
			break;
		}
	}

	*nrectangles_out = c.c.nrectangles - *rectangles_off_out;
	if (!*nrectangles_out) {
		log_errorf(position, "expected rectangle or non-empty list of rectangles");
		return 0;
	} else if (*nrectangles_out > UINT8_MAX) {
		log_errorf(position, "key has too many rectangles, limited to %u", (unsigned)UINT8_MAX);
		return 0;
	}

	return 1;
}


static int
parse_string(const char **inputp, size_t *text_off_out)
{
	/* TODO add backslash-escape support */
	/* TODO validate UTF-8 encoded */

	const char *beginning;

	if (**inputp != '"') {
		log_errorf(*inputp, "expected '\"'-quoted text");
		return 0;
	}

	beginning = ++*inputp;
	while (**inputp && **inputp != '"' && **inputp != '\n')
		++*inputp;

	if (**inputp != '"') {
		log_errorf(*inputp, "missing '\"'");
		return 0;
	}

	*text_off_out = add_text(beginning, (size_t)(*inputp - beginning));
	++*inputp;

	return 1;
}


static int
same_keycodes(const uint16_t *a, const uint16_t *b, size_t n)
{
	uint8_t keycodes[MAX_KEYCODE / 8u + 1u];
	size_t i;

	memset(keycodes, 0, sizeof(keycodes));
	for (i = 0u; i < n; i++)
		keycodes[a[i] >> 3] |= (uint8_t)(1u << (a[i] & 7u));

	for (i = 0u; i < n; i++)
		if (!(keycodes[b[i] >> 3] & (uint8_t)(1u << (b[i] & 7u))))
			return 0;
	return 1;
}


static int
parse_key(const char **inputp, struct key *key_out)
{
	const char *keycode_text;
	size_t i, keycode_len;

	memset(key_out, 0, sizeof(*key_out));
	key_out->mode = NORMAL;

	keycode_text = *inputp;
	if (!parse_keycodes(inputp, &key_out->pressed_keycodes_off, &key_out->npressed_keycodes))
		return 0;
	keycode_len = (size_t)(*inputp - keycode_text);
	if (!consume_whitespace(inputp))
		return 0;

	if (TRY_CONSUME_KEYWORD(*inputp, "->")) {
		if (!parse_keycodes(inputp, &key_out->released_keycodes_off, &key_out->nreleased_keycodes) ||
		    !consume_whitespace(inputp))
			return 0;
		if (key_out->nreleased_keycodes != key_out->npressed_keycodes ||
		    !same_keycodes(&c.c.keycodes[key_out->pressed_keycodes_off],
		                   &c.c.keycodes[key_out->released_keycodes_off],
		                   key_out->npressed_keycodes)) {
			log_errorf(keycode_text, "pressed and released keycode-lists must be permutations of each other");
			/* Not returning, error not fatal to parsing */
		} else if (!memcmp(&c.c.keycodes[key_out->released_keycodes_off],
		                   &c.c.keycodes[key_out->pressed_keycodes_off],
		                   key_out->nreleased_keycodes * sizeof(*c.c.keycodes))) {
			key_out->released_keycodes_off = key_out->pressed_keycodes_off;
			c.c.nkeycodes -= key_out->nreleased_keycodes;
		}
	} else if (key_out->npressed_keycodes < 2u) {
		key_out->released_keycodes_off = key_out->pressed_keycodes_off;
		key_out->nreleased_keycodes = key_out->npressed_keycodes;
	} else {
		if (c.c.nkeycodes + key_out->npressed_keycodes - 1u > c.keycodes_size) {
			c.keycodes_size = c.c.nkeycodes + key_out->npressed_keycodes - 1u;
			EREALLOCARRAY(c.c.keycodes, c.keycodes_size);
		}
		key_out->nreleased_keycodes = key_out->npressed_keycodes;
		key_out->released_keycodes_off = key_out->pressed_keycodes_off + key_out->npressed_keycodes - 1u;
		for (i = 1u; i < key_out->npressed_keycodes; i++)
			c.c.keycodes[key_out->released_keycodes_off + i] = c.c.keycodes[key_out->released_keycodes_off - i];
	}

	if (TRY_CONSUME_KEYWORD(*inputp, "normal"))
		key_out->mode = NORMAL;
	else if (TRY_CONSUME_KEYWORD(*inputp, "sticky"))
		key_out->mode = STICKY;
	else if (TRY_CONSUME_KEYWORD(*inputp, "on-release"))
		key_out->mode = ON_RELEASE;
	else if (TRY_CONSUME_KEYWORD(*inputp, "immediate-release"))
		key_out->mode = IMMEDIATE_RELEASE;

	if (!parse_rectangles(inputp, &key_out->rectangles_off, &key_out->nrectangles))
		return 0;
	skip_whitespace(inputp);

	if (**inputp == '"') {
		if (!parse_string(inputp, &key_out->text_off))
			return 0;
		key_out->has_custom_text = 1u;
	} else if (key_out->npressed_keycodes == 1u &&
	           key_out->nreleased_keycodes == 1u &&
	           key_out->released_keycodes_off == key_out->pressed_keycodes_off) {
		key_out->text_off = add_text(keycode_text, keycode_len);
	} else {
		if (c.ellipsis == NONE)
			c.ellipsis = add_text(STR("..."));
		key_out->text_off = c.ellipsis;
	}
	measure_text(&key_out->metrics, &c.c.text[key_out->text_off]);

	return 1;
}


static int
parse_include(const char **inputp)
{
	pending_include_position = *inputp;
	return parse_string(inputp, &c.pending_include);
}


static int
keycmp(const void *a, const void *b)
{
	return key_order_compare(a, b, &c.c);
}


static void
finalise_arrangement(const char *position)
{
	struct arrangement *a = &c.c.arrangements[c.c.narrangements - 1u];
	a->nrectangles = c.c.nrectangles - a->rectangles_off;
	a->nkeycodes = c.c.nkeycodes - a->keycodes_off;
	a->nkeys = c.c.nkeys - a->keys_off;
	a->geometry = c.options.geometry;
	if (!a->nkeys)
		log_errorf(position, "reached end of arrangement, but it did not contain any keys");
	qsort(&c.c.keys[a->keys_off], a->nkeys, sizeof(*c.c.keys), &keycmp);
}


static int
parse_directive(const char **inputp)
{
	const char *position = *inputp;
	uint16_t u16;

	if (('0' <= **inputp && **inputp <= '9') || **inputp == '{') {
		if (!c.c.narrangements) {
			log_errorf(*inputp, "key entry must be under an arrangement");
			return 0;
		}
		if (c.c.nkeys == c.keys_size)
			EREALLOCARRAY(c.c.keys, c.keys_size += 16u);
		if (!parse_key(inputp, &c.c.keys[c.c.nkeys]))
			return 0;
		c.c.nkeys += 1u;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "arrangement")) {
		if (!c.c.narrangements)
			c.default_geometry = c.options.geometry;
		else
			finalise_arrangement(position);
		EREALLOCARRAY(c.c.arrangements, c.c.narrangements + 1u);
		memset(&c.c.arrangements[c.c.narrangements], 0, sizeof(*c.c.arrangements));
		c.c.arrangements[c.c.narrangements].rectangles_off = c.c.nrectangles;
		c.c.arrangements[c.c.narrangements].keycodes_off = c.c.nkeycodes;
		c.c.arrangements[c.c.narrangements].keys_off = c.c.nkeys;
		memset(&c.options, 0, sizeof(c.options));
		c.options.geometry = c.default_geometry;
		if (!parse_string(inputp, &c.c.arrangements[c.c.narrangements].name_off))
			return 0;
		c.c.narrangements += 1u;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "scale")) {
		CHECK_IN_ARRANGEMENT("scale");
		CHECK_UNIQUE("scale", c.options.has_scale);
		if (!parse_uint16_pair(inputp, PAIR(&c.options.geometry.scale, x, y), 1, 1u, (uint16_t)INT16_MAX))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "padding")) {
		CHECK_IN_ARRANGEMENT("padding");
		CHECK_UNIQUE("padding", c.options.has_padding);
		if (!parse_uint16_pair(inputp, PAIR(&c.options.geometry.padding, x, y), 0, 0u, (uint16_t)INT16_MAX))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "margin")) {
		CHECK_UNIQUE("margin", c.options.has_margin);
		CHECK_UNIQUE2("margin", "h-margin", c.options.has_hmargin);
		CHECK_UNIQUE2("margin", "v-margin", c.options.has_vmargin);
		if (!parse_uint16(inputp, &u16, 0u, (uint16_t)INT16_MAX, NULL))
			return 0;
		c.options.geometry.margin_left = u16;
		c.options.geometry.margin_right = u16;
		c.options.geometry.margin_top = u16;
		c.options.geometry.margin_bottom = u16;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "h-margin")) {
		CHECK_UNIQUE("h-margin", c.options.has_hmargin);
		CHECK_UNIQUE2("h-margin", "margin", c.options.has_margin);
		if (!parse_uint16_pair(inputp, PAIR(&c.options.geometry.margin, left, right), 1, 0u, (uint16_t)INT16_MAX))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "v-margin")) {
		CHECK_UNIQUE("v-margin", c.options.has_vmargin);
		CHECK_UNIQUE2("v-margin", "margin", c.options.has_margin);
		if (!parse_uint16_pair(inputp, PAIR(&c.options.geometry.margin, top, bottom), 1, 0u, (uint16_t)INT16_MAX))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "kill")) {
		CHECK_UNIQUE("kill", c.options.has_kill);
		CHECK_UNIQUE2("kill", "h-kill", c.options.has_hkill);
		CHECK_UNIQUE2("kill", "v-kill", c.options.has_vkill);
		if (!parse_uint16(inputp, &u16, 0u, (uint16_t)INT16_MAX, NULL))
			return 0;
		c.options.geometry.kill_left = u16;
		c.options.geometry.kill_right = u16;
		c.options.geometry.kill_top = u16;
		c.options.geometry.kill_bottom = u16;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "h-kill")) {
		CHECK_UNIQUE("h-kill", c.options.has_hkill);
		CHECK_UNIQUE2("h-kill", "kill", c.options.has_kill);
		if (!parse_uint16_pair(inputp, PAIR(&c.options.geometry.kill, left, right), 1, 0u, (uint16_t)INT16_MAX))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "v-kill")) {
		CHECK_UNIQUE("v-kill", c.options.has_vkill);
		CHECK_UNIQUE2("v-kill", "kill", c.options.has_kill);
		if (!parse_uint16_pair(inputp, PAIR(&c.options.geometry.kill, top, bottom), 1, 0u, (uint16_t)INT16_MAX))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "include")) {
		if (!parse_include(inputp))
			return 0;

	} else {
		log_errorf(position, "%s", "unknown configuration option");
		return 0;
	}

	return consume_semicolon(inputp);
}


static void
skip_directive(const char **inputp)
{
	int comment = 0;
	int string = 0;
	char s;

	while (**inputp) {
		s = *(*inputp)++;
		if (string) {
			string = s != '\"';
		} else if (s == '\n') {
			comment = 0;
			lineno += 1u;
			line = *inputp;
		} else if (!comment) {
			string = s == '\"';
			comment = s == '#';
			if (s == ';')
				break;
		}
	}
}


static int
read_configurations(int fd)
{
	char *buffer = NULL;
	size_t size = 0u;
	size_t len = 0u;
	const char *input;
	ssize_t r;
	int ret = 1;
	char *new_path;
	const char *p;
	size_t poff;
	size_t old_lineno;
	const char *old_line;
	const char *old_pathname;
	int new_fd;

	for (;;) {
		if (len == size)
			EREALLOC(buffer, size += 8192u);
		r = read(fd, &buffer[len], size - len);
		if (r <= 0) {
			if (!r)
				break;
			if (errno == EINTR)
				continue;
			eprintf("read %s:", pathname);
		}
		if (memchr(&buffer[len], 0, (size_t)r)) {
			ret = snprintf(NULL, 0u, ERROR_NULL_BYTE);
			if (ret < 0)
				eprintf("snprintf:");
			len = (size_t)ret + 1u;
			if (c.error_log_len <= SIZE_MAX - len) {
				EREALLOC(c.error_log, c.error_log_len + len);
				if (sprintf(&c.error_log[c.error_log_len], ERROR_NULL_BYTE) != ret)
					eprintf("sprintf:");
				c.error_log_len += (size_t)ret;
			}
			ret = 0;
			goto out;
		}
		len += (size_t)r;
	}
	EREALLOC(buffer, len + 1u);
	buffer[len] = '\0';

	lineno = 1u;
	line = input = buffer;
	for (;;) {
		skip_whitespace(&input);
		if (!*input)
			break;
		if (!parse_directive(&input))
			skip_directive(&input);

		if (c.pending_include != NONE) {
			/* intension: resolve physical path, not logical path */
			if (c.c.text[c.pending_include] == '/' || !(p = strrchr(pathname, '/'))) {
				new_path = estrdup(&c.c.text[c.pending_include]);
			} else {
				poff = (size_t)(p - pathname) + 1u;
				new_path = emalloc(poff + strlen(&c.c.text[c.pending_include]) + 1u);
				memcpy(new_path, pathname, poff);
				stpcpy(&new_path[poff], &c.c.text[c.pending_include]);
			}
			c.text_len = c.pending_include;
			c.pending_include = NONE;

			new_fd = open(new_path, O_RDONLY);
			if (new_fd < 0) {
				log_errorf(pending_include_position,
				           "failed to open '%s' for reading: %s\n", new_path, strerror(errno));
				free(new_path);
				ret = 0;
				goto out;
			}

			old_lineno = lineno;
			old_line = line;
			old_pathname = pathname;
			pathname = new_path;

			ret = read_configurations(new_fd);
			close(new_fd);

			lineno = old_lineno;
			line = old_line;
			pathname = old_pathname;
			free(new_path);

			if (!ret)
				goto out;
		}
	}

out:
	free(buffer);
	return ret;
}


int
reload_configurations(void)
{
	int ret;
	int fd;

	pathname = selected_config_file ? selected_config_file : home_config_file;
	fd = open(pathname, O_RDONLY);
	if (fd < 0 && errno == ENOENT && !selected_config_file) {
		pathname = INSTALLED_CONFIG;
		fd = open(pathname, O_RDONLY);
	}
	if (fd < 0) {
		/* TODO report error */
		return 0;
	}

	memset(&c, 0, sizeof(c));
	c.c.keycodes = NULL;
	c.c.rectangles = NULL;
	c.c.keys = NULL;
	c.c.text = NULL;
	c.ellipsis = NONE;
	c.options.geometry.scale_x = 1u;
	c.options.geometry.scale_y = 1u;
	c.error_log = NULL;
	c.pending_include = NONE;

	ret = read_configurations(fd);
	close(fd);

	finalise_arrangement(NULL);
	if (c.error_log_len) {
		report_error(c.error_log, c.error_log_len);
		ret = 0;
	}
	free(c.error_log);
	if (!c.c.narrangements) {
		log_errorf(NULL, "configuration file did not contain any arrangements");
		goto parse_fail;
	}

	if (!ret) {
	parse_fail:
		free(c.c.rectangles);
		free(c.c.keycodes);
		free(c.c.keys);
		free(c.c.arrangements);
		free(c.c.text);
		return 0;
	}

	/* TODO release keys */

	c.c.scaled_rectangles = EREALLOCARRAY(conf.scaled_rectangles, c.c.nrectangles);
	c.c.displayed_rectangles = EREALLOCARRAY(conf.displayed_rectangles, c.c.nrectangles);
	free(conf.rectangles);
	free(conf.keycodes);
	free(conf.keys);
	free(conf.arrangements);
	free(conf.text);
	conf = c.c;
	arrangement = &conf.arrangements[0];

	return 1;
}
