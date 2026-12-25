/* See LICENSE file for copyright and license details. */
#include "common.h"


#define TEST_KEYWORD(HAVE, WANT)\
	(!strncasecmp(HAVE, WANT, STRLEN(WANT)) &&\
	 (isspace(((const unsigned char *)(HAVE))[STRLEN(WANT)]) ||\
	  (HAVE)[STRLEN(WANT)] == '[' || (HAVE)[STRLEN(WANT)] == ']' ||\
	  (HAVE)[STRLEN(WANT)] == '{' || (HAVE)[STRLEN(WANT)] == '}' ||\
	  (HAVE)[STRLEN(WANT)] == '(' || (HAVE)[STRLEN(WANT)] == ')' ||	\
	  (HAVE)[STRLEN(WANT)] == ';' || !(HAVE)[STRLEN(WANT)]))

#define TRY_CONSUME_KEYWORD(HAVE, WANT)\
	(TEST_KEYWORD(HAVE, WANT) &&\
	 ((HAVE) += STRLEN(WANT),\
	  skip_whitespace(&(HAVE)),\
	  1))

#define CHECK_IS_NONE(WHAT, VALUE)\
	do {\
		if ((VALUE) != NONE) {\
			log_errorf(position, "'%s' already configured", WHAT);\
			return 0;\
		}\
	} while (0)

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

#define CHECK_IS_GLOBAL(WHAT)\
	do {\
		if (c.c.narrangements) {\
			log_errorf(position, "'%s' configuration must be global", WHAT);\
			return 0;\
		}\
	} while (0)

#define PAIR(PREFIX, FIRST, SECOND) PREFIX##_##FIRST, PREFIX##_##SECOND

#define ERROR_HEADER "%s: %s:%zu:%zu: ", argv0, pathname, lineno, column
#define ERROR_HEADER_EOF "%s: %s:end of file: ", argv0, pathname
#define ERROR_NULL_BYTE "%s: %s: file contains null bytes\n", argv0, pathname
#define STACK_INCLUDE(F) "%s:     included from %s:%zu:%zu\n", argv0, (F)->including_pathname,\
                                                               (F)->including_lineno, (F)->including_column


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

struct included_file {
	dev_t device;
	ino_t inode;
	const char *including_pathname;
	size_t including_lineno;
	size_t including_column;
};

struct configurations_state {
	struct configurations c;
	struct included_file *included_files;
	size_t nincluded_files;
	size_t included_files_size;
	size_t keycodes_size;
	size_t rectangles_size;
	size_t keys_size;
	size_t leds_size;
	size_t ellipsis;
	size_t text_len;
	size_t text_size;
	struct keyboard_geometry default_geometry;
	struct keyboard_geometry_state options;
	char *error_log;
	size_t error_log_len;
	size_t pending_include;
	size_t alias_arrangement;
	size_t delimiter_off;
	const char *initial_arrangement;
	uint8_t has_tooltip_offset : 1;
};


static size_t lineno;
static const char *line;
static const char *pathname;
static struct configurations_state c;
static const char *pending_include_position_path = NULL;
static const char *pending_include_position_line = NULL;

const char *selected_config_file = NULL;
char *home_config_file = NULL;
struct configurations conf;


static size_t
get_column(const char *position, const char *line_beginning)
{
	size_t len, off, col, n;
	uint_least32_t cp;
	int width;

	if (!position || !line_beginning)
		return 0u;

	len = (size_t)(position - line_beginning);
	off = 0u;
	col = 0u;

	while (off < len) {
		n = libutf8_decode_mem(&line_beginning[off], len - off, &cp, LIBUTF8_RETURN_INVALID);
		if (n > len - off)
			break;
		if (!n) {
			off += 1u;
			col += 1u;
			continue;
		}
		off += n;
		width = wcwidth((wchar_t)cp);
		if (width > 0)
			col += (size_t)width;
	}

	return col;
}


static void
report_error(const char *s, size_t len)
{
	pid_t pid;
	ssize_t r;
	int fds[2];
	size_t off;

	for (off = 0u; off < len;) {
		r = write(STDERR_FILENO, &s[off], len - off);
		if (r < 0) {
			if (errno == EINTR)
				continue;
			weprintf("write <stderr>:");
			break;
		}
		off += (size_t)r;
	}

	pid = fork();
	switch (pid) {
	case -1:
		weprintf("fork:");
		close(fds[0]);
		close(fds[1]);
		return;
	case 0:
		break;
	default:
		return;
	}

	if (socketpair(PF_LOCAL, SOCK_STREAM, 0, fds)) {
		weprintf("socketpair PF_LOCAL SOCK_STREAM 0:");
		goto out;
	}

	shutdown(fds[0], SHUT_WR);
	shutdown(fds[1], SHUT_RD);

	pid = fork();
	switch (pid) {
	case -1:
		weprintf("fork:");
		close(fds[0]);
		close(fds[1]);
		break;

	case 0:
		close(fds[1]);
		if (fds[0] != STDIN_FILENO) {
			if (dup2(fds[0], STDIN_FILENO) != STDIN_FILENO) {
				weprintf("dup2 <socket> STDIN_FILENO:");
				break;
			}
			close(fds[0]);
		}
		execlp("xmessage", "xmessage", "-file", "-", NULL);
		if (errno != ENOENT)
			weprintf("execlp xmessage:");
		break;

	default:
		close(fds[0]);
		for (off = 0u; off < len;) {
			r = send(fds[1], &s[off], len - off, MSG_NOSIGNAL);
			if (r < 0) {
				if (errno == EINTR)
					continue;
				kill(pid, SIGKILL);
				break;
			}
			off += (size_t)r;
		}
		close(fds[1]);
		break;
	}

out:
	_exit(127);
}


PRINTF_FORMAT(1, 2)
static void
report_errorf(const char *restrict fmt, ...)
{
	int len1;
	size_t len;
	va_list args1, args2;
	char *msg;

	va_start(args1, fmt);
	va_copy(args2, args1);

	len1 = vsnprintf(NULL, 0u, fmt, args1);
	if (len1 < 0)
		eprintf("vsnprintf:");
	len = (size_t)len1;

	msg = emalloc(len);

	if (vsprintf(msg, fmt, args2) != len1)
		eprintf("vsprintf:");

	report_error(msg, len);
	free(msg);

	va_end(args2);
	va_end(args1);
}


static void
add_include_stack(void)
{
	const struct included_file *file;
	int len;
	size_t i;

	for (i = c.nincluded_files; i-- > 1u;) {
		file = &c.included_files[i];

		len = snprintf(NULL, 0u, STACK_INCLUDE(file));
		if (len < 0)
			eprintf("snprintf:");

		if (c.error_log_len > SIZE_MAX - (size_t)len - 1u)
			return;
		EREALLOC(c.error_log, c.error_log_len + (size_t)len + 1u);

		if (sprintf(&c.error_log[c.error_log_len], STACK_INCLUDE(file)) != len)
			eprintf("sprintf:");
		c.error_log_len += (size_t)len;
	}
}



PRINTF_FORMAT(2, 3)
static void
log_errorf(const char *position, const char *restrict fmt, ...)
{
	int len1, len2;
	size_t len, column;
	va_list args1, args2;

	column = get_column(position, line);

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
		add_include_stack();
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
parse_colour(const char **inputp, uint32_t *colour_out, int could_have_been_semicolon)
{
	unsigned digits;
	uint32_t digit;

	*colour_out = 0u;
	for (digits = 0u; digits < 7u; digits++) {
		if ('0' <= (*inputp)[digits] && (*inputp)[digits] <= '9')
			digit = (unsigned)((*inputp)[digits] - '0');
		else if ('a' <= (*inputp)[digits] && (*inputp)[digits] <= 'f')
			digit = (unsigned)((*inputp)[digits] - 'a') + 10u;
		else if ('A' <= (*inputp)[digits] && (*inputp)[digits] <= 'F')
			digit = (unsigned)((*inputp)[digits] - 'A') + 10u;
		else
			break;
		*colour_out = (*colour_out << 4) | digit;
	}

	switch (digits) {
	case 1:
		*colour_out *= UINT32_C(0x111111);
		break;
	case 2:
		*colour_out *= UINT32_C(0x010101);
		break;
	case 3:
		*colour_out = ((*colour_out & UINT32_C(0x00000F)) << 0)
		            | ((*colour_out & UINT32_C(0x0000F0)) << 4)
		            | ((*colour_out & UINT32_C(0x000F00)) << 8);
		*colour_out *= UINT32_C(0x000011);
		break;
	case 6:
		break;
	default:
		log_errorf(*inputp, "expected %s1, 2, 3, or 6 hexadecimal digits",
		           could_have_been_semicolon ? "';' or " : "");
		return 0;
	}

	*inputp = &(*inputp)[digits];
	return 1;
}


static int
parse_colours(const char **inputp, uint32_t *colour1a_out, uint32_t *colour1b_out, uint32_t *colour2a_out, uint32_t *colour2b_out)
{
	if (!parse_colour(inputp, colour1a_out, 0))
		return 0;
	skip_whitespace(inputp);

	if (!parse_colour(inputp, colour2a_out, 0))
		return 0;
	skip_whitespace(inputp);

	if (**inputp == ';') {
		*colour1b_out = *colour1a_out;
		*colour2b_out = *colour2a_out;
		return 1;
	} else {
		*colour1b_out = *colour2a_out;
	}

	if (!parse_colour(inputp, colour2a_out, 1))
		return 0;
	skip_whitespace(inputp);

	if (!parse_colour(inputp, colour2b_out, 0))
		return 0;
	return 1;
}


static int
parse_uintmax(const char **inputp, uintmax_t *value_out, uintmax_t min, uintmax_t max, const char *emsg)
{
	char *end;

	if ((*inputp)[0] == '0') {
		if ('0' <= (*inputp)[1] && (*inputp)[1] <= '9') {
			log_errorf(*inputp, "integers may not have leading zeroes");
			return 0;
		}
	} else if ('0' > (*inputp)[0] || (*inputp)[0] > '9') {
	invalid:
		log_errorf(*inputp, "%s [%ju, %ju]",
		           emsg ? emsg : "expected unsigned decimal integer inside the range",
		           min, max);
		return 0;
	}

	errno = 0;
	*value_out = strtoumax(*inputp, &end, 10);
	if (errno || *value_out < min || *value_out > max)
		goto invalid;
	*inputp = end;
	return 1;
}


static int
parse_intmax(const char **inputp, intmax_t *value_out, intmax_t min, intmax_t max, const char *emsg)
{
	uintmax_t value;
	int negative = 0;
	char *end;

	if (min >= 0) {
		if (!parse_uintmax(inputp, &value, (uintmax_t)min, (uintmax_t)max, emsg))
			return 0;
		*value_out = (intmax_t)value;
		return 1;
	}

	switch ((*inputp)[0u]) {
	case '-':
		negative = 1;
		/* fall through */
	case '+':
		++*inputp;
		break;
	default:
		break;
	}

	if ((*inputp)[0] == '0') {
		if ('0' <= (*inputp)[1] && (*inputp)[1] <= '9') {
			log_errorf(*inputp, "integers may not have leading zeroes");
			return 0;
		}
	} else if ('0' > (*inputp)[0] || (*inputp)[0] > '9') {
	invalid:
		log_errorf(*inputp, "%s [%ji, %ji]",
		           emsg ? emsg : "expected decimal integer inside the range",
		           min, max);
		return 0;
	}

	errno = 0;
	*value_out = strtoimax(&(*inputp)[-negative], &end, 10);
	if (errno || *value_out < min || *value_out > max)
		goto invalid;
	*inputp = end;
	return 1;
}


static int
parse_uint16(const char **inputp, uint16_t *value_out, uint16_t min, uint16_t max, const char *emsg)
{
	uintmax_t value;
	int ret = parse_uintmax(inputp, &value, min, max, emsg);
	*value_out = (uint16_t)value;
	return ret;
}


static int
parse_uint32(const char **inputp, uint32_t *value_out, uint32_t min, uint32_t max, const char *emsg)
{
	uintmax_t value;
	int ret = parse_uintmax(inputp, &value, min, max, emsg);
	*value_out = (uint32_t)value;
	return ret;
}


static int
parse_int16(const char **inputp, int16_t *value_out, int16_t min, int16_t max, const char *emsg)
{
	intmax_t value;
	if (!parse_intmax(inputp, &value, min, max, emsg))
		return 0;
	*value_out = (int16_t)value;
	return 1;
}


static int
parse_tooltip_offset(const char **inputp, int16_t *offset_out, uint8_t *centred_out)
{
	if (TRY_CONSUME_KEYWORD(*inputp, "centre")) {
		*offset_out = 0;
		*centred_out = 1u;
		return 1;
	} else {
		*centred_out = 0u;
		return parse_int16(inputp, offset_out, -INT16_MAX, INT16_MAX,
		                   "expected 'centre' or a decimal integer inside the range");
	}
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
	       parse_int16(inputp, &rectangle_out->x, 0, INT16_MAX, NULL) && consume_symbol(inputp, '+') &&
	       parse_int16(inputp, &rectangle_out->y, 0, INT16_MAX, NULL);
}


static int
parse_rectangles(const char **inputp, size_t *rectangles_off_out, size_t *nrectangles_out)
{
	const char *position = *inputp;
	int bracketed;
	size_t n, n2;

	*rectangles_off_out = c.c.nrectangles;
	*nrectangles_out = 0u;

	bracketed = **inputp == '{';
	if (bracketed) {
		++*inputp;
		skip_whitespace(inputp);
	}

	for (;;) {
		if (c.c.nrectangles == c.rectangles_size) {
			c.rectangles_size += 16u;
			EREALLOCARRAY(c.c.rectangles, c.rectangles_size);
			EREALLOCARRAY(c.c.rectangle_neighbours, c.rectangles_size);
		}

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
	n = c.c.nrectangles - *rectangles_off_out;
	c.c.nrectangles = *rectangles_off_out;

	if (!n) {
		log_errorf(position, "expected rectangle or non-empty list of rectangles");
		return 0;
	} else if (n > UINT8_MAX) {
		log_errorf(position, "key has too many rectangles, limited to %u", (unsigned)UINT8_MAX);
		return 0;
	}

	n2 = get_subrectangles(&c.c.rectangles[*rectangles_off_out], NULL, (uint8_t)n);
	if (n2 + 1u > c.rectangles_size - c.c.nrectangles) {
		c.rectangles_size = c.c.nrectangles + n2 + 1u;
		EREALLOCARRAY(c.c.rectangles, c.rectangles_size);
		EREALLOCARRAY(c.c.rectangle_neighbours, c.rectangles_size);
	}
	c.c.rectangles[*rectangles_off_out + n2] = c.c.rectangles[*rectangles_off_out];
	n2 = get_subrectangles(&c.c.rectangles[*rectangles_off_out], &c.c.rectangle_neighbours[*rectangles_off_out], (uint8_t)n);
	c.c.nrectangles += *nrectangles_out = n2;
	memset(&c.c.rectangle_neighbours[c.c.nrectangles], 0, sizeof(*c.c.rectangle_neighbours));
	c.c.nrectangles += 1u;

	return 1;
}


static int
parse_string(const char **inputp, size_t *text_off_out)
{
	const char *position, *end;
	char *text = NULL;
	uint_least32_t codepoint;
	size_t i, r, w, n, len, units = 0u, width, off;
	int ret = 0;

	if (**inputp != '"') {
		log_errorf(*inputp, "expected '\"'-quoted text");
		return 0;
	}
	position = ++*inputp;

	for (; **inputp && **inputp != '"' && **inputp != '\n'; ++*inputp) {
		if (**inputp != '\\')
			continue;
		++*inputp;
		if (!**inputp || **inputp == '\n') {
			log_errorf(&(*inputp)[-1], "incomplete escape sequence");
			return 0;
		}
	}
	if (**inputp != '"') {
		log_errorf(*inputp, "missing '\"'");
		goto out;
	}

	n = (size_t)((*inputp)++ - position);
	off = add_text(position, n);
	c.text_len -= n + 1u;
	text = &c.c.text[off];
	if (text_off_out)
		*text_off_out = off;

	for (r = 0u, w = 0u; r < n;) {
		if (text[r] != '\\') {
			text[w++] = text[r++];
		} else if ((end = parse_string_escape(&text[++r], &text[w], &width))) {
			r = (size_t)(end - text);
			w += width;
		} else {
			log_errorf(&position[r], "invalid escape sequence");
			goto out;
		}
	}
	len = w;
	text[w++] = '\0';
	if (text_off_out)
		c.text_len += w;

	for (i = 0u; i < len; i += width) {
		width = libutf8_decode_mem(&text[i], len - i, &codepoint, LIBUTF8_RETURN_INVALID);
		if (!width || width > len - i) {
			log_errorf(position, "text is not valid UTF-8");
			goto out;
		}
		units += codepoint > UINT16_MAX ? 2u : 1u;
		if (!libutf8_is_valid(codepoint))
			log_errorf(position, "text contains an invalid Unicode codepoint");
		else if (libutf8_is_noncharacter(codepoint))
			log_errorf(position, "text contains a noncharacter Unicode codepoint");
		else if (codepoint <= 0x1Fu || (0x7Fu <= codepoint && codepoint <= 0x9Fu))
			log_errorf(position, "text contains a control character");
		else
			continue;
		goto out;
	}

	if (units > UINT8_MAX) {
		log_errorf(position, "text is limited to %u UTF-16 code units", (unsigned)UINT8_MAX);
		goto out;
	}

	ret = 1;
out:
	return ret;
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
parse_key_mode(const char **inputp, enum key_mode *mode_out)
{
	if (TRY_CONSUME_KEYWORD(*inputp, "normal"))
		*mode_out = NORMAL;
	else if (TRY_CONSUME_KEYWORD(*inputp, "sticky"))
		*mode_out = STICKY;
	else if (TRY_CONSUME_KEYWORD(*inputp, "on-release"))
		*mode_out = ON_RELEASE;
	else if (TRY_CONSUME_KEYWORD(*inputp, "immediate-release"))
		*mode_out = IMMEDIATE_RELEASE;
	else
		return 0;
	return 1;
}


static int
parse_ordinal(const char **inputp, size_t *ordinal_out)
{
	uintmax_t ordinal;
	int ret = parse_uintmax(inputp, &ordinal, 1u, SSIZE_MAX,
	                        "expected 'any' or unsigned decimal integer inside the range");
	*ordinal_out = (size_t)ordinal;
	return ret;
}


static int
parse_set(const char **inputp, const char *position)
{
	struct arrangement *a;
	const uint16_t *keycodes;
	struct key *key;
	size_t keycodes_off, nkeycodes, ordinal, nmatches, i;
	enum key_mode mode;
	int any;

	if (!parse_key_mode(inputp, &mode)) {
		log_errorf(*inputp, "expected key mode");
		return 0;
	}

	if (!parse_keycodes(inputp, &keycodes_off, &nkeycodes))
		return 0;
	keycodes = &c.c.keycodes[keycodes_off];
	skip_whitespace(inputp);

	ordinal = NONE;
	any = 0;

	if (**inputp == '[') {
		++*inputp;
		skip_whitespace(inputp);
		if (TRY_CONSUME_KEYWORD(*inputp, "any]")) {
			any = 1;
		} else if (TRY_CONSUME_KEYWORD(*inputp, "any")) {
			any = 1;
			if (!TRY_CONSUME_KEYWORD(*inputp, "]"))
				return 0;
		} else if (parse_ordinal(inputp, &ordinal)) {
			skip_whitespace(inputp);
			if (!consume_symbol(inputp, ']'))
				return 0;
		} else {
			return 0;
		}
	}

	nmatches = 0u;

	a = &c.c.arrangements[c.c.narrangements - 1u];
	for (i = 0u; i < c.c.nkeys - a->keys_off; i++) {
		key = &c.c.keys[a->keys_off + i];
		if (key->nkeycodes != nkeycodes ||
		    !same_keycodes(keycodes, &c.c.keycodes[key->pressed_keycodes_off], nkeycodes))
			continue;
		nmatches += 1u;
		if (ordinal == NONE || nmatches == ordinal)
			key->mode = mode;
	}
	c.c.nkeycodes = keycodes_off;

	if (ordinal != NONE) {
		if (ordinal > nmatches)
			log_errorf(position, "ordinal %zu exceeds number of matching keys (%zu)", ordinal, nmatches);
	} else if (!nmatches && !any) {
		log_errorf(position, "set does not match an earlier key");
	}
	return 1;
}


static int
parse_key(const char **inputp, struct key *key_out)
{
	const char *keycode_text;
	size_t i, keycode_len;
	size_t nreleased_keycodes;

	memset(key_out, 0, sizeof(*key_out));
	key_out->mode = NORMAL;

	keycode_text = *inputp;
	if (!parse_keycodes(inputp, &key_out->pressed_keycodes_off, &key_out->nkeycodes))
		return 0;
	keycode_len = (size_t)(*inputp - keycode_text);
	if (!consume_whitespace(inputp))
		return 0;

	if (TRY_CONSUME_KEYWORD(*inputp, "->")) {
		if (!parse_keycodes(inputp, &key_out->released_keycodes_off, &nreleased_keycodes) ||
		    !consume_whitespace(inputp))
			return 0;
		if (nreleased_keycodes != key_out->nkeycodes ||
		    !same_keycodes(&c.c.keycodes[key_out->pressed_keycodes_off],
		                   &c.c.keycodes[key_out->released_keycodes_off],
		                   key_out->nkeycodes)) {
			log_errorf(keycode_text, "pressed and released keycode-lists must be permutations of each other");
			/* Not returning, error not fatal to parsing */
		} else if (!memcmp(&c.c.keycodes[key_out->released_keycodes_off],
		                   &c.c.keycodes[key_out->pressed_keycodes_off],
		                   key_out->nkeycodes * sizeof(*c.c.keycodes))) {
			key_out->released_keycodes_off = key_out->pressed_keycodes_off;
			c.c.nkeycodes -= key_out->nkeycodes;
		}
	} else if (key_out->nkeycodes < 2u) {
		key_out->released_keycodes_off = key_out->pressed_keycodes_off;
		key_out->nkeycodes = key_out->nkeycodes;
	} else {
		if (c.c.nkeycodes + key_out->nkeycodes - 1u > c.keycodes_size) {
			c.keycodes_size = c.c.nkeycodes + key_out->nkeycodes - 1u;
			EREALLOCARRAY(c.c.keycodes, c.keycodes_size);
		}
		key_out->released_keycodes_off = key_out->pressed_keycodes_off + key_out->nkeycodes - 1u;
		for (i = 1u; i < key_out->nkeycodes; i++)
			c.c.keycodes[key_out->released_keycodes_off + i] = c.c.keycodes[key_out->released_keycodes_off - i];
		c.c.nkeycodes += key_out->nkeycodes - 1u;
	}

	(void) parse_key_mode(inputp, &key_out->mode);

	if (!parse_rectangles(inputp, &key_out->rectangles_off, &key_out->nrectangles))
		return 0;
	skip_whitespace(inputp);

	if (**inputp == '"') {
		if (no_custom_texts) {
			if (!parse_string(inputp, NULL))
				return 0;
			goto use_keycode;
		} else {
			if (!parse_string(inputp, &key_out->text_off))
				return 0;
		}
	} else {
	use_keycode:
		if (key_out->nkeycodes == 1u &&
		    key_out->released_keycodes_off == key_out->pressed_keycodes_off) {
			key_out->text_off = add_text(keycode_text, keycode_len);
		} else {
			if (c.ellipsis == NONE)
				c.ellipsis = add_text(STR("..."));
			key_out->text_off = c.ellipsis;
		}
	}
	measure_text_line(&key_out->metrics, &c.c.text[key_out->text_off]);

	return 1;
}


static int
parse_led(const char **inputp, struct led *led_out)
{
	memset(led_out, 0, sizeof(*led_out));

	if (TRY_CONSUME_KEYWORD(*inputp, "num")) {
		led_out->code = LED_NUML;
	} else if (TRY_CONSUME_KEYWORD(*inputp, "cap")) {
		led_out->code = LED_CAPSL;
	} else if (TRY_CONSUME_KEYWORD(*inputp, "scroll")) {
		led_out->code = LED_SCROLLL;
	} else if (TRY_CONSUME_KEYWORD(*inputp, "compose")) {
		led_out->code = LED_COMPOSE;
	} else if (TRY_CONSUME_KEYWORD(*inputp, "kana")) {
		led_out->code = LED_KANA;
	} else {
		log_errorf(*inputp, "expected 'num', 'cap', 'scroll', 'compose', or 'kana'");
		return 0;
	}

	if (!parse_rectangles(inputp, &led_out->rectangles_off, &led_out->nrectangles))
		return 0;
	skip_whitespace(inputp);

	if (**inputp != '"')
		led_out->text_off = add_text("", 0u);
	else if (!parse_string(inputp, &led_out->text_off))
		return 0;
	measure_text_line(&led_out->metrics, &c.c.text[led_out->text_off]);

	return 1;
}


static int
parse_colour_directive(const char **inputp)
{
	const char *position = *inputp;
	enum key_mode m, mode = NORMAL;
	int all = 1;

	if (TRY_CONSUME_KEYWORD(*inputp, "window")) {
		if (!parse_colour(inputp, &c.c.window_background, 0))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "menu")) {
		position = *inputp;
		if (TRY_CONSUME_KEYWORD(*inputp, "border")) {
			if (!parse_colour(inputp, &c.c.menu_border, 0))
				return 0;
		} else if (TRY_CONSUME_KEYWORD(*inputp, "background")) {
			if (!parse_colours(inputp, &c.c.menuitem_inactive, &c.c.menuitem_inactive_hover,
					   &c.c.menuitem_active, &c.c.menuitem_active_hover))
				return 0;
		} else if (TRY_CONSUME_KEYWORD(*inputp, "foreground")) {
			if (!parse_colours(inputp, &c.c.menuitem_text_inactive, &c.c.menuitem_text_inactive_hover,
					   &c.c.menuitem_text_active, &c.c.menuitem_text_active_hover))
				return 0;
		} else {
			log_errorf(position, "%s", "unrecognised subject colour");
			return 0;
		}

	} else if (TRY_CONSUME_KEYWORD(*inputp, "tooltip")) {
		position = *inputp;
		if (TRY_CONSUME_KEYWORD(*inputp, "border")) {
			if (!parse_colour(inputp, &c.c.tooltip_border, 0))
				return 0;
		} else if (TRY_CONSUME_KEYWORD(*inputp, "background")) {
			if (!parse_colour(inputp, &c.c.tooltip, 0))
				return 0;
		} else if (TRY_CONSUME_KEYWORD(*inputp, "foreground")) {
			if (!parse_colour(inputp, &c.c.tooltip_text, 0))
				return 0;
		} else {
			log_errorf(position, "%s", "unrecognised subject colour");
			return 0;
		}

	} else if (TRY_CONSUME_KEYWORD(*inputp, "key")) {
	key:
		position = *inputp;
		if (TRY_CONSUME_KEYWORD(*inputp, "background")) {
			if (!parse_colours(inputp, &c.c.key_inactive[mode], &c.c.key_inactive_hover[mode],
					   &c.c.key_active[mode], &c.c.key_active_hover[mode]))
				return 0;
			if (all) {
				for (m = (enum key_mode)0; m < N_KEY_MODES; m++) {
					c.c.key_inactive[m] = c.c.key_inactive[mode];
					c.c.key_inactive_hover[m] = c.c.key_inactive_hover[mode];
					c.c.key_active[m] = c.c.key_active[mode];
					c.c.key_active_hover[m] = c.c.key_active_hover[mode];
				}
			}
		} else if (TRY_CONSUME_KEYWORD(*inputp, "foreground")) {
			if (!parse_colours(inputp, &c.c.key_text_inactive[mode], &c.c.key_text_inactive_hover[mode],
					   &c.c.key_text_active[mode], &c.c.key_text_active_hover[mode]))
				return 0;
			if (all) {
				for (m = (enum key_mode)0; m < N_KEY_MODES; m++) {
					c.c.key_text_inactive[m] = c.c.key_text_inactive[mode];
					c.c.key_text_inactive_hover[m] = c.c.key_text_inactive_hover[mode];
					c.c.key_text_active[m] = c.c.key_text_active[mode];
					c.c.key_text_active_hover[m] = c.c.key_text_active_hover[mode];
				}
			}
		} else {
			log_errorf(position, "%s", "unrecognised subject colour");
			return 0;
		}

	} else if (TRY_CONSUME_KEYWORD(*inputp, "led")) {
		position = *inputp;
		if (TRY_CONSUME_KEYWORD(*inputp, "background")) {
			if (!parse_colour(inputp, &c.c.led_inactive, 0) ||
			    !consume_whitespace(inputp) ||
			    !parse_colour(inputp, &c.c.led_active, 0))
				return 0;
		} else if (TRY_CONSUME_KEYWORD(*inputp, "foreground")) {
			if (!parse_colour(inputp, &c.c.led_text_inactive, 0) ||
			    !consume_whitespace(inputp) ||
			    !parse_colour(inputp, &c.c.led_text_active, 0))
				return 0;
		} else {
			log_errorf(position, "%s", "unrecognised subject colour");
			return 0;
		}

		if (!parse_colour(inputp, &c.c.led_inactive, 0) ||
		    !consume_whitespace(inputp) ||
		    !parse_colour(inputp, &c.c.led_active, 0))
			return 0;

	} else if (parse_key_mode(inputp, &mode)) {
		if (!TRY_CONSUME_KEYWORD(*inputp, "key")) {
			log_errorf(position, "%s", "expected 'key'");
			return 0;
		}
		all = 0;
		goto key;

	} else {
		log_errorf(position, "%s", "unrecognised configuration subject");
		return 0;
	}

	return 1;
}


static int
keycmp(const void *a, const void *b)
{
	return key_order_compare(a, &c.c, b, &c.c);
}


static void
finalise_arrangement(const char *position)
{
	struct arrangement *a = &c.c.arrangements[c.c.narrangements - 1u];
	a->nrectangles = c.c.nrectangles - a->rectangles_off;
	a->nkeycodes = c.c.nkeycodes - a->keycodes_off;
	a->nkeys = c.c.nkeys - a->keys_off;
	a->nleds = c.c.nleds - a->leds_off;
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
	uint32_t u32;
	size_t alias_off;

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

	} else if (TRY_CONSUME_KEYWORD(*inputp, "delimiter")) {
		CHECK_IS_GLOBAL("delimiter");
		CHECK_IS_NONE("delimiter", c.delimiter_off);
		if (!parse_string(inputp, &c.delimiter_off))
			return 0;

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
		c.c.arrangements[c.c.narrangements].leds_off = c.c.nleds;
		memset(&c.options, 0, sizeof(c.options));
		c.options.geometry = c.default_geometry;
		if (!parse_string(inputp, &c.c.arrangements[c.c.narrangements].name_off))
			return 0;
		c.c.narrangements += 1u;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "led")) {
		CHECK_IN_ARRANGEMENT("led");
		if (c.c.nleds == c.leds_size)
			EREALLOCARRAY(c.c.leds, c.leds_size += 3u);
		if (!parse_led(inputp, &c.c.leds[c.c.nleds]))
			return 0;
		c.c.nleds += 1u;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "set")) {
		CHECK_IN_ARRANGEMENT("set");
		if (!parse_set(inputp, position))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "alias")) {
		CHECK_IN_ARRANGEMENT("alias");
		if (!parse_string(inputp, &alias_off))
			return 0;
		if (c.initial_arrangement && c.alias_arrangement == NONE &&
		    !strcasecmp(c.initial_arrangement, &c.c.text[alias_off]))
			c.alias_arrangement = c.c.narrangements - 1u;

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
		pending_include_position_line = position;
		pending_include_position_path = *inputp;
		if (!parse_string(inputp, &c.pending_include))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "colour")) {
		if (!parse_colour_directive(inputp))
			return 0;

	} else if (TRY_CONSUME_KEYWORD(*inputp, "tooltip-offset")) {
		CHECK_IS_GLOBAL("tooltip-offset");
		if (c.has_tooltip_offset) {
			log_errorf(position, "'%s' already configured", "tooltip-offset");
			return 0;
		}
		c.has_tooltip_offset = 1u;
		if (!parse_tooltip_offset(inputp, &c.c.tooltip_offset_x, &c.c.tooltip_offset_x_centred))
			return 0;
		skip_whitespace(inputp);
		if (**inputp == ';') {
			c.c.tooltip_offset_y = c.c.tooltip_offset_x;
			c.c.tooltip_offset_y_centred = c.c.tooltip_offset_x_centred;
		} else if (!parse_tooltip_offset(inputp, &c.c.tooltip_offset_y, &c.c.tooltip_offset_y_centred)) {
			return 0;
		}

	} else if (TRY_CONSUME_KEYWORD(*inputp, "delay")) {
		CHECK_IS_GLOBAL("delay");
		if (!TRY_CONSUME_KEYWORD(*inputp, "tooltip")) {
			log_errorf(position, "expected 'tooltip'");
			return 0;
		}
		if (TRY_CONSUME_KEYWORD(*inputp, "eternity")) {
			c.c.tooltip_delay = (struct timespec){-1, 0}; /* negative since 0 means immedately */
		} else {
			if (!parse_uint32(inputp, &u32, 0u, UINT32_MAX,
			                  "expected 'eternity' or an unsigned decimal integer inside the range"))
				return 0;
			c.c.tooltip_delay.tv_sec = (time_t)(u32 / 1000u);
			c.c.tooltip_delay.tv_nsec = (long)(u32 % 1000u) * ONE_MILLISECOND_NSEC;
		}

	} else {
		log_errorf(position, "%s", "unrecognised configuration option");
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
add_included_file(int fd, const char *including_position)
{
	struct stat st;
	size_t i;

	if (fstat(fd, &st) < 0)
		eprintf("fstat %s:", pathname);
	for (i = 0u; i < c.nincluded_files; i++)
		if (c.included_files[i].device == st.st_dev && c.included_files[i].inode == st.st_ino)
			return 0;
	if (c.nincluded_files == c.included_files_size)
		EREALLOCARRAY(c.included_files, c.included_files_size += 16u);
	c.included_files[c.nincluded_files].device = st.st_dev;
	c.included_files[c.nincluded_files].inode = st.st_ino;
	c.included_files[c.nincluded_files].including_pathname = pathname;
	c.included_files[c.nincluded_files].including_lineno = lineno;
	c.included_files[c.nincluded_files].including_column = get_column(including_position, line);
	c.nincluded_files += 1u;
	return 1;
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
				add_include_stack();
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
				log_errorf(pending_include_position_path,
				           "failed to open '%s' for reading: %s", new_path, strerror(errno));
				free(new_path);
				ret = 0;
				goto out;
			}

			if (!add_included_file(new_fd, pending_include_position_line)) {
				log_errorf(pending_include_position_path, "include loop detected for '%s'", new_path);
				close(new_fd);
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
	c.nincluded_files -= 1u;
	free(buffer);
	return ret;
}


static size_t
insert_menuitems(size_t first, size_t count, size_t text_off, uint8_t level, uint8_t *max_levelp)
{
	size_t delimiter_len;
	size_t end = first + count;
	const char *t, *p;
	size_t nitems = 0u;
	size_t prefix;
	size_t i, menu_i;

	if (level > *max_levelp)
		*max_levelp = level;

	if (c.delimiter_off == NONE) {
		EREALLOCARRAY(c.c.menuitems, c.c.nmenuitems + count);
		memset(&c.c.menuitems[c.c.nmenuitems], 0, count * sizeof(*c.c.menuitems));
		for (i = first; i < end; i++, c.c.nmenuitems++) {
			t = &c.c.text[c.c.arrangements[i].name_off + text_off];
			p = strstr(t, &c.c.text[c.delimiter_off]);
			c.c.menuitems[c.c.nmenuitems].name_off = c.c.arrangements[i].name_off + text_off;
			c.c.menuitems[c.c.nmenuitems].subitem_index = i;
		}
		return count;
	}

	delimiter_len = strlen(&c.c.text[c.delimiter_off]);

	for (i = first; i < end; nitems++) {
		t = &c.c.text[c.c.arrangements[i].name_off + text_off];
		p = strstr(t, &c.c.text[c.delimiter_off]);
		if (!p) {
			i++;
			continue;
		}
		t -= text_off;
		prefix = (size_t)(&p[delimiter_len] - t);
		for (++i; i < end; i++)
			if (strncmp(t, &c.c.text[c.c.arrangements[i].name_off], prefix))
				break;
	}

	EREALLOCARRAY(c.c.menuitems, c.c.nmenuitems + nitems);
	memset(&c.c.menuitems[c.c.nmenuitems], 0, nitems * sizeof(*c.c.menuitems));
	menu_i = c.c.nmenuitems;
	c.c.nmenuitems += nitems;

	for (i = first; i < end;) {
		t = &c.c.text[c.c.arrangements[i].name_off + text_off];
		p = strstr(t, &c.c.text[c.delimiter_off]);
		if (!p) {
			c.c.menuitems[menu_i].name_off = c.c.arrangements[i].name_off + text_off;
			c.c.menuitems[menu_i].subitem_index = i;
			menu_i++;
			i++;
			continue;
		}
		prefix = (size_t)(p - t);
		c.c.menuitems[menu_i].name_off = add_text(t, prefix);
		c.c.menuitems[menu_i].subitem_index = c.c.nmenuitems;
		t -= text_off;
		prefix += text_off + delimiter_len;
		c.c.menuitems[menu_i].nsubmenus = 1u;
		for (++i; i < end; i++) {
			if (strncmp(t, &c.c.text[c.c.arrangements[i].name_off], prefix))
				break;
			c.c.menuitems[menu_i].nsubmenus += 1u;
		}
		insert_menuitems(i - c.c.menuitems[menu_i].nsubmenus,
		                 c.c.menuitems[menu_i].nsubmenus,
		                 prefix, (uint8_t)(level + 1u), max_levelp);
		menu_i++;
	}

	return nitems;
}


int
reload_configurations(const char *initial_arrangement)
{
	int fd, ret;
	size_t i, arrangement_index = 0u;

	pathname = selected_config_file ? selected_config_file : home_config_file;
	fd = open(pathname, O_RDONLY);
	if (fd < 0 && errno == ENOENT && !selected_config_file) {
		pathname = INSTALLED_CONFIG;
		fd = open(pathname, O_RDONLY);
	}
	if (fd < 0) {
		report_errorf("%s: failed to open %s: %s\n", argv0, pathname, strerror(errno));
		return 0;
	}

	memset(&c, 0, sizeof(c));
	c.c.keycodes = NULL;
	c.c.rectangles = NULL;
	c.c.rectangle_neighbours = NULL;
	c.c.keys = NULL;
	c.c.leds = NULL;
	c.c.menuitems = NULL;
	c.c.text = NULL;
	c.included_files = NULL;
	c.ellipsis = NONE;
	c.options.geometry.scale_x = 1u;
	c.options.geometry.scale_y = 1u;
	c.error_log = NULL;
	c.pending_include = NONE;
	c.alias_arrangement = NONE;
	c.delimiter_off = NONE;

	c.initial_arrangement = initial_arrangement;
	c.c.menu_border = GREY(0x60);
	c.c.menuitem_inactive = GREY(0x20);
	c.c.menuitem_inactive_hover = GREY(0x60);
	c.c.menuitem_active = GREY(0x50);
	c.c.menuitem_active_hover = GREY(0x80);
	c.c.menuitem_text_inactive = GREY(0xFF);
	c.c.menuitem_text_inactive_hover = GREY(0xFF);
	c.c.menuitem_text_active = GREY(0xFF);
	c.c.menuitem_text_active_hover = GREY(0xFF);
	c.c.tooltip_border = GREY(0x60);
	c.c.tooltip = GREY(0x20);
	c.c.tooltip_text = GREY(0xFF);
	c.c.tooltip_delay = (struct timespec){0, ONE_SECOND_NSEC / 2L};
	c.c.tooltip_offset_x = 0;
	c.c.tooltip_offset_y = 16;
	c.c.tooltip_offset_x_centred = 1u;
	c.c.tooltip_offset_y_centred = 0u;
	c.c.window_background = GREY(0x00);
	c.c.led_inactive = UINT32_C(0x204020);
	c.c.led_active = UINT32_C(0x00C000);
	c.c.led_text_inactive = GREY(0x00);
	c.c.led_text_active = GREY(0x00);
	for (i = 0u; i < N_KEY_MODES; i++) {
		c.c.key_inactive[i] = GREY(0x40);
		c.c.key_inactive_hover[i] = GREY(0x60);
		c.c.key_active[i] = GREY(0xC0);
		c.c.key_active_hover[i] = GREY(0xFF);
		c.c.key_text_inactive[i] = GREY(0xFF);
		c.c.key_text_inactive_hover[i] = GREY(0xFF);
		c.c.key_text_active[i] = GREY(0x00);
		c.c.key_text_active_hover[i] = GREY(0x00);
	}

	add_included_file(fd, NULL);
	ret = read_configurations(fd);
	close(fd);
	free(c.included_files);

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
		free(c.c.rectangle_neighbours);
		free(c.c.keycodes);
		free(c.c.keys);
		free(c.c.leds);
		free(c.c.arrangements);
		free(c.c.menuitems);
		free(c.c.text);
		return 0;
	}

	if (arrangement) {
		for (i = 0u; i < c.c.narrangements; i++) {
			if (!strcmp(&c.c.text[c.c.arrangements[i].name_off], &conf.text[arrangement->name_off])) {
				arrangement_index = i;
				break;
			}
		}
		transfer_key_states(&c.c, arrangement_index);
	} else if (initial_arrangement) {
		for (i = 0u; i < c.c.narrangements; i++)
			if (!strcasecmp(initial_arrangement, &c.c.text[c.c.arrangements[i].name_off]))
				break;
		if (i < c.c.narrangements)
			arrangement_index = i;
		else if (c.alias_arrangement != NONE)
			arrangement_index = c.alias_arrangement;
		else
			eprintf("could not find arrangement '%s'", initial_arrangement);
	}

	c.c.nmenuitems = insert_menuitems(0u, c.c.narrangements, 0u, 0u, &c.c.max_level);

	c.c.scaled_rectangles = EREALLOCARRAY(conf.scaled_rectangles, c.c.nrectangles);
	c.c.displayed_rectangles = EREALLOCARRAY(conf.displayed_rectangles, c.c.nrectangles);
	free(conf.rectangles);
	free(conf.rectangle_neighbours);
	free(conf.keycodes);
	free(conf.keys);
	free(conf.leds);
	free(conf.arrangements);
	free(conf.menuitems);
	free(conf.text);
	conf = c.c;
	arrangement = &conf.arrangements[arrangement_index];

	return 1;
}
