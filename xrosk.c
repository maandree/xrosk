/* See LICENSE file for copyright and license details. */
#include "common.h"

USAGE("[-b bus] [-c config-file] [-e parent-window] [-g geometry] [-k arrangement] "
      "[-n name] [-p product] [-V version] [-v vendor] [-fIKmSstTX]");


int running = 1;
int hide_keycodes = 0;
int no_custom_texts = 0;
int start_maximised = 0;
int start_fullscreen = 0;
int start_above = 0;
int start_sticky = 0;
int can_have_keyboard_focus = 0;
int display_x_layout = 0;
int x_layout_stickiness = 0;
uint16_t keyboard_bus = BUS_VIRTUAL;
uint16_t keyboard_vendor = 0;
uint16_t keyboard_product = 0;
uint16_t keyboard_version = 0;
const char *keyboard_name = "xrosk emulated keyboard";
int has_initial_position = 0;
int16_t initial_x;
int16_t initial_y;
uint16_t initial_width = 0u;
uint16_t initial_height = 0u;
int use_xembed = 0;
xcb_window_t xembed_parent;
const char *xembed_parent_atom = NULL;


static void
parse_xembed_parent(const char *s)
{
	char *end;
	int base;

	if (!*s)
		usage();

	use_xembed = 1;

	if (!isdigit((unsigned char)*s)) {
		xembed_parent_atom = s;
		return;
	}

	base = (s[0u] == '0' && (s[1u] == 'x' || s[1u] == 'X')) ? 16 : 10;
	if (base == 10) {
		if ('0' > *s || *s > '9')
			usage();
	} else {
		s = &s[2u];
		if (!isxdigit(*s))
			usage();
	}
	errno = 0;
	xembed_parent = libsimple_strtou32(s, &end, base);
	if (errno || *end)
		usage();
}


PURE static uint16_t
parse_keyboard_bus(const char *value)
{
#define PLAIN(E) if (!strcasecmp(value, #E)) return BUS_##E
	PLAIN(ADB);
	PLAIN(AMIGA);
	PLAIN(ATARI);
	PLAIN(BLUETOOTH);
	PLAIN(CEC);
	PLAIN(GAMEPORT);
	PLAIN(GSC);
	PLAIN(HIL);
	PLAIN(HOST);
	PLAIN(I2C);
	PLAIN(I8042);
	PLAIN(ISA);
	PLAIN(ISAPNP);
	if (!strcasecmp(value, "ISHTP")) return BUS_INTEL_ISHTP;
	if (!strcasecmp(value, "Intel ISHTP")) return BUS_INTEL_ISHTP;
	if (!strcasecmp(value, "intel-ishtp")) return BUS_INTEL_ISHTP;
	PLAIN(INTEL_ISHTP);
	PLAIN(PARPORT);
	PLAIN(PCI);
	PLAIN(RMI);
	PLAIN(RS232);
	PLAIN(SDW);
	if (!strcasecmp(value, "SFH")) return BUS_AMD_SFH;
	if (!strcasecmp(value, "AMD SFH")) return BUS_AMD_SFH;
	if (!strcasecmp(value, "AMD-SFH")) return BUS_AMD_SFH;
	PLAIN(AMD_SFH);
	PLAIN(SPI);
	PLAIN(USB);
	PLAIN(VIRTUAL);
	PLAIN(XTKBD);
#undef PLAIN
	usage();
}


static void
parse_initial_geometry(const char *s)
{
	char *end;

	errno = 0;

	if ('0' > *s || *s > '9')
		goto position;

	initial_width = libsimple_strtou16(s, &end, 10);
	if (errno || !initial_width)
		usage();
	s = end;

	if (*s++ != 'x')
		usage();
	if ('0' > *s || *s > '9')
		usage();

	initial_height = libsimple_strtou16(s, &end, 10);
	if (errno || !initial_height)
		usage();
	s = end;

	if (!*s)
		return;

position:
	if (*s != '+' && *s != '-')
		usage();

	has_initial_position = 1;

	initial_x = libsimple_strtoi16(s, &end, 10);
	if (errno)
		usage();
	s = end;

	if (*s != '+' && *s != '-')
		usage();

	initial_y = libsimple_strtoi16(s, &end, 10);
	if (errno)
		usage();
	s = end;

	if (*s)
		usage();
}


static uint16_t
parse_keyboard_id(const char *s)
{
	uint16_t ret;
	char *end;
	int base = (s[0u] == '0' && (s[1u] == 'x' || s[1u] == 'X')) ? 16 : 10;
	if (base == 10) {
		if ('0' > *s || *s > '9')
			usage();
	} else {
		s = &s[2u];
		if (!isxdigit(*s))
			usage();
	}
	errno = 0;
	ret = libsimple_strtou16(s, &end, base);
	if (errno || *end)
		usage();
	return ret;
}


static char *
get_home_config_file(void)
{
	static const char suffix[] = "/.config/xrosk/config";
	struct passwd *pwd;
	const char *home = getenv("HOME");
	size_t homelen;
	char *path;

	if (!home || !*home) {
		pwd = getpwuid(getuid());
		if (!pwd || !pwd->pw_dir || !*pwd->pw_dir)
			eprintf("could not determine home directory");
		home = pwd->pw_dir;
	}

	homelen = strlen(home);
	if (homelen > SIZE_MAX - sizeof(suffix))
		eprintf("home directory path is too long");
	path = emalloc(homelen + sizeof(suffix));
	stpcpy(stpcpy(path, home), suffix);
	return path;
}


int
main(int argc, char *argv[])
{
	const char *initial_arrangement = NULL;
	xcb_generic_event_t *event;
	struct pollfd fds[3];

	ARGBEGIN {
	case 'b':
		keyboard_bus = parse_keyboard_bus(ARG());
		break;
	case 'c':
		selected_config_file = ARG();
		break;
	case 'e':
		parse_xembed_parent(ARG());
		break;
	case 'f':
		start_fullscreen = 1;
		break;
	case 'g':
		parse_initial_geometry(ARG());
		break;
	case 'I':
		can_have_keyboard_focus = 1;
		break;
	case 'K':
		hide_keycodes = 1;
		break;
	case 'k':
		initial_arrangement = ARG();
		break;
	case 'm':
		start_maximised = 1;
		break;
	case 'n':
		keyboard_name = ARG();
		if (strlen(keyboard_name) >= UINPUT_MAX_NAME_SIZE)
			usage();
		break;
	case 'p':
		keyboard_product = parse_keyboard_id(ARG());
		break;
	case 'S':
		x_layout_stickiness = 1;
		break;
	case 's':
		start_sticky = 1;
		break;
	case 'T':
		no_custom_texts = 1;
		break;
	case 't':
		start_above = 1;
		break;
	case 'V':
		keyboard_version = parse_keyboard_id(ARG());
		break;
	case 'v':
		keyboard_vendor = parse_keyboard_id(ARG());
		break;
	case 'X':
		display_x_layout = 1;
		break;
	default:
		usage();
	} ARGEND;

	if (argc)
		usage();

	setlocale(LC_CTYPE, "C.UTF-8");

	if (signal(SIGCHLD, SIG_IGN) == SIG_ERR)
		eprintf("signal SIGCHLD SIG_IGN:");

	home_config_file = get_home_config_file();
	connect_to_display();
	load_font();
	if (display_x_layout || x_layout_stickiness)
		init_xkb();

	if (!reload_configurations(initial_arrangement))
		eprintf("could not load configurations");
	set_up_keyboard();

	create_windows();
	draw_window();
	xcb_flush(connection);

	fds[0].fd = xcb_get_file_descriptor(connection);
	fds[2].fd = create_tooltip_timer();

	fds[0].events = POLLIN;
	fds[1].events = POLLIN;
	fds[2].events = POLLIN;

	for (;;) {
		while ((event = xcb_poll_for_event(connection))) {
			if (display_x_layout || x_layout_stickiness)
				if (handle_xkb_event(event))
					goto next_event;
			switch (event->response_type & 0x7Fu) {
			case XCB_NONE:
				event_none(event);
				break;
			case XCB_EXPOSE:
				event_expose(event);
				break;
			case XCB_CONFIGURE_NOTIFY:
				event_configure_notify(event);
				break;
			case XCB_DESTROY_NOTIFY:
				event_destroy_notify(event);
				break;
			case XCB_MAP_NOTIFY:
				event_map_notify(event);
				break;
			case XCB_UNMAP_NOTIFY:
				event_unmap_notify(event);
				break;
			case XCB_MOTION_NOTIFY:
				event_motion_notify(event);
				break;
			case XCB_LEAVE_NOTIFY:
				event_leave_notify(event);
				break;
			case XCB_BUTTON_PRESS:
				event_button_press(event);
				break;
			case XCB_BUTTON_RELEASE:
				event_button_release(event);
				break;
			}
		next_event:
			free(event);
			xcb_flush(connection);
		}
		if (!running)
			break;

		fds[1].fd = uinput_fd; /* may be updated on reload */
		if (poll(fds, ELEMSOF(fds), -1) < 0) {
			if (errno == EINTR)
				continue;
			eprintf("poll:");
		}

		if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))
			break;

		if (fds[1].revents & POLLIN)
			update_keyboard_leds();

		if (fds[2].revents & POLLIN)
			tooltip_timer_expired();

		if ((fds[1].revents | fds[2].revents) & POLLIN)
			xcb_flush(connection);
	}

	release_everything();
	tear_down_keyboard();
	xcb_disconnect(connection);
	free(home_config_file);
	return 0;
}
