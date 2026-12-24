/* See LICENSE file for copyright and license details. */
#include "common.h"

#define PRINT_DONT_EMULATE 0


static size_t press_count[MAX_KEYCODE + 1u];
static uint8_t led_states[LED_MAX / 8u + 1u];
#if !PRINT_DONT_EMULATE
static uint8_t registered[MAX_KEYCODE / 8u + 1u];
#endif

int uinput_fd = -1;


#if !PRINT_DONT_EMULATE
static int
check_has_new_keys(void)
{
	int new = 0;
	size_t i, word;
	uint8_t bit;

	for (i = 0u; i < conf.nkeycodes; i++) {
		word = conf.keycodes[i] >> 3;
		bit = (uint8_t)(1u << (conf.keycodes[i] & 7u));
		if (registered[word] & bit)
			continue;
		registered[word] |= bit;
		new = 1;
	}

	return new;
}
#endif


void
tear_down_keyboard(void)
{
#if !PRINT_DONT_EMULATE
	if (uinput_fd < 0)
		return;
	if (ioctl(uinput_fd, UI_DEV_DESTROY) < 0)
		weprintf("ioctl /dev/uinput UI_DEV_DESTROY:");
	close(uinput_fd);
	uinput_fd = -1;
#endif
}


void
set_up_keyboard(void)
{
#if !PRINT_DONT_EMULATE
	struct uinput_setup usetup;
	char sysname[UINPUT_MAX_NAME_SIZE];
	int r, j;
	size_t i;

	if (!check_has_new_keys() && uinput_fd >= 0)
		return;

	if (uinput_fd >= 0) {
		if (display_x_layout || x_layout_stickiness)
			forget_xkb_device();
		tear_down_keyboard();
	}

	uinput_fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (uinput_fd < 0) {
		if (errno == ENODEV)
			eprintf("open /dev/uinput O_RDWR|O_NONBLOCK|O_CLOEXEC: %s; %s",
			        strerror(ENODEV), "probably unable to load kernel module 'uinput'");
		else
			eprintf("open /dev/uinput O_RDWR|O_NONBLOCK|O_CLOEXEC:");
	}
	if (uinput_fd <= STDERR_FILENO) {
		r = fcntl(uinput_fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
		if (r <= STDERR_FILENO) {
			r = errno;
			close(uinput_fd);
			errno = r;
			eprintf("fnctl /dev/uinput F_DUPFD_CLOEXEC STDERR_FILENO+1:");
		}
		close(uinput_fd);
		uinput_fd = r;
	}

	if (ioctl(uinput_fd, UI_SET_EVBIT, EV_KEY) < 0)
		eprintf("ioctl /dev/uinput UI_SET_EVBIT EV_KEY:");
	for (i = 0u; i < ELEMSOF(registered); i++)
		for (j = 0; j < 8; j++)
			if ((registered[i] >> j) & 1u)
				if (ioctl(uinput_fd, UI_SET_KEYBIT, (int)(i << 3) | j) < 0)
					eprintf("ioctl /dev/uinput UI_SET_KEYBIT %i:", (int)(i << 3) | j);

	if (ioctl(uinput_fd, UI_SET_EVBIT, EV_LED) < 0)
		eprintf("ioctl /dev/uinput UI_SET_EVBIT EV_LED:");
	if (ioctl(uinput_fd, UI_SET_LEDBIT, LED_NUML) < 0)
		eprintf("ioctl /dev/uinput UI_SET_LEDBIT LED_NUML:");
	if (ioctl(uinput_fd, UI_SET_LEDBIT, LED_CAPSL) < 0)
		eprintf("ioctl /dev/uinput UI_SET_LEDBIT LED_CAPSL:");
	if (ioctl(uinput_fd, UI_SET_LEDBIT, LED_SCROLLL) < 0)
		eprintf("ioctl /dev/uinput UI_SET_LEDBIT LED_SCROLLL:");
	if (ioctl(uinput_fd, UI_SET_LEDBIT, LED_COMPOSE) < 0)
		eprintf("ioctl /dev/uinput UI_SET_LEDBIT LED_COMPOSE:");
	if (ioctl(uinput_fd, UI_SET_LEDBIT, LED_KANA) < 0)
		eprintf("ioctl /dev/uinput UI_SET_LEDBIT LED_KANA:");

	memset(&usetup, 0, sizeof(usetup));
	usetup.id.bustype = keyboard_bus;
	usetup.id.vendor = keyboard_vendor;
	usetup.id.product = keyboard_product;
	usetup.id.version = keyboard_version;
	stpcpy(usetup.name, keyboard_name);
	if (ioctl(uinput_fd, UI_DEV_SETUP, &usetup) < 0)
		eprintf("ioctl /dev/uinput UI_DEV_SETUP:");

	if (ioctl(uinput_fd, UI_DEV_CREATE) < 0)
		eprintf("ioctl /dev/uinput UI_DEV_CREATE:");

	memset(sysname, 0, sizeof(sysname)); /* valgrind doesn't know UI_GET_SYSNAME (patch submitted) */
	r = ioctl(uinput_fd, UI_GET_SYSNAME(sizeof(sysname)), sysname);
	if (r < 0) {
		eprintf("ioctl /dev/uinput UI_GET_SYSNAME(%zu):", sizeof(sysname));
	} else if ((size_t)r >= sizeof(sysname)) {
		/* r cannot actually be greater than sizeof(sysname),
		 * the string is instead truncated and null terminated */
		eprintf("ioctl /dev/uinput UI_GET_SYSNAME(%zu): buffer too short", sizeof(sysname));
	} else {
		sysname[r] = '\0'; /* not actually necessary, just a defensive precaution */
		printf("/sys/devices/virtual/input/%s\n", sysname);
		fflush(stdout);
        }

	if (display_x_layout || x_layout_stickiness)
		want_xkb_layout(sysname);

#else
	if (display_x_layout || x_layout_stickiness)
		weprintf("options -S and -X are not supported while PRINT_DONT_EMULATE is defined");
#endif
}


int
is_led_active(uint8_t code)
{
	return code <= LED_MAX && (led_states[code >> 3] & (1u << (code & 7u)));
}


void
update_keyboard_leds(void)
{
#if !PRINT_DONT_EMULATE
	struct input_event events[32];
	ssize_t n;
	size_t i, j;
	int any = 0;

	for (;;) {
		n = read(uinput_fd, events, sizeof(events));
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno != EAGAIN)
				weprintf("read /dev/uinput:");
			break;
		}
		if (!n)
			break;
		if ((size_t)n % sizeof(*events)) {
			weprintf("read /dev/uinput: incomplete input event");
			break;
		}
		for (i = 0u; i < (size_t)n / sizeof(*events); i++) {
			if (events[i].type != EV_LED || events[i].code > LED_MAX)
				continue;
			j = events[i].code >> 3;
			if ((led_states[j] >> (events[i].code & 7u) & 1u) == (events[i].value ? 1u : 0u))
				continue;
			led_states[j] = (uint8_t)(led_states[j] ^ (1u << (events[i].code & 7u)));
			any = 1;
		}
	}

	if (!any)
		return;
	for (i = 0u; i < arrangement->nleds; i++)
		draw_led(&conf.leds[arrangement->leds_off + i]);
	present_window();
#endif
}


#if !PRINT_DONT_EMULATE
static void
xwrite(const void *data, size_t n)
{
	struct pollfd pfd;
	const unsigned char *text = data;
	size_t off = 0u;
	ssize_t r;

	while (off < n) {
		r = write(uinput_fd, &text[off], n - off);
		if (r >= 0) {
			off += (size_t)r;
		} else if (errno == EAGAIN) {
			pfd.fd = uinput_fd;
			pfd.events = POLLOUT;
			(void) poll(&pfd, 1u, -1);
		} else if (errno != EINTR) {
			eprintf("write /dev/uinput:");
		}
	}
}
#endif


static void
emit_keycodes(const uint16_t *keycodes, size_t nkeycodes, enum keycode_state state, size_t emit_if, size_t post_inc)
{
#if PRINT_DONT_EMULATE
	struct timespec now;
#else
	static struct input_event ie;
#endif
	int any = 0;
	size_t i;

#if PRINT_DONT_EMULATE
	clock_gettime(CLOCK_MONOTONIC, &now);
	fprintf(stderr, "%ji.%09li ", (intmax_t)now.tv_sec, (long)now.tv_nsec);
#else
	ie.type = EV_KEY;
	ie.value = state == PRESSED;
#endif

	for (i = 0u; i < nkeycodes; i++) {
		if (keycodes[i] >= ELEMSOF(press_count))
			abort();
		if (press_count[keycodes[i]] == emit_if) {
#if PRINT_DONT_EMULATE
			fprintf(stderr, "%u ", keycodes[i]);
#else
			ie.code = keycodes[i];
			xwrite(&ie, sizeof(ie));
#endif
			any = 1;
		}
		press_count[keycodes[i]] += post_inc;
	}
	if (any) {
#if PRINT_DONT_EMULATE
		fprintf(stderr, "%s\n", state == PRESSED ? "pressed" : "released");
#else
		ie.type = EV_SYN;
		ie.code = SYN_REPORT;
		ie.value = 0;
		xwrite(&ie, sizeof(ie));
#endif
	}
}


void
emit_key_transition(const struct key *key)
{
	if (key->active ^ (uint8_t)(key->mode == ON_RELEASE))
		emit_keycodes(&conf.keycodes[key->pressed_keycodes_off],
		              key->nkeycodes, PRESSED, 0u, 1u);

	if (key->active ^ (uint8_t)(key->mode != IMMEDIATE_RELEASE))
		emit_keycodes(&conf.keycodes[key->released_keycodes_off],
		              key->nkeycodes, RELEASED, 1u, SIZE_MAX);
}


void
release_everything(void)
{
#if PRINT_DONT_EMULATE
	struct timespec now;
#else
	static struct input_event ie;
#endif
	int any = 0;
	size_t i;

#if PRINT_DONT_EMULATE
	clock_gettime(CLOCK_MONOTONIC, &now);
	fprintf(stderr, "%ji.%09li ", (intmax_t)now.tv_sec, (long)now.tv_nsec);
#else
	ie.type = EV_KEY;
	ie.value = 0;
#endif

	for (i = 0u; i < ELEMSOF(press_count); i++) {
		if (press_count[i]) {
			press_count[i] = 0u;
#if PRINT_DONT_EMULATE
			fprintf(stderr, "%u ", (uint16_t)i);
#else
			ie.code = (uint16_t)i;
			xwrite(&ie, sizeof(ie));
#endif
			any = 1;
		}
	}
	if (any) {
#if PRINT_DONT_EMULATE
		fprintf(stderr, "%s\n", "released");
#else
		ie.type = EV_SYN;
		ie.code = SYN_REPORT;
		xwrite(&ie, sizeof(ie));
#endif
	}
}
