/* See LICENSE file for copyright and license details. */
#include "common.h"
#include <poll.h>

USAGE("[-c config-file] [-k arrangement] [-fKmsTt]");


int running = 1;
int hide_keycodes;
int hide_custom_text;
int start_maximised;
int start_fullscreen;
int start_above;
int start_sticky;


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
	struct pollfd fds[2];

	ARGBEGIN {
	case 'c':
		selected_config_file = ARG();
		break;
	case 'f':
		start_fullscreen = 1;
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
	case 's':
		start_sticky = 1;
		break;
	case 'T':
		hide_custom_text = 1;
		break;
	case 't':
		start_above = 1;
		break;
	default:
		usage();
	} ARGEND;

	if (argc)
		usage();

	home_config_file = get_home_config_file();
	connect_to_display();
	load_font();

	if (!reload_configurations(initial_arrangement))
		eprintf("could not load configurations");
	set_up_keyboard();

	create_windows();
	draw_window();
	xcb_flush(connection);

	fds[0].fd = xcb_get_file_descriptor(connection);

	for (;;) {
		while ((event = xcb_poll_for_event(connection))) {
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
			free(event);
			xcb_flush(connection);
		}
		if (!running)
			break;

		fds[0].events = POLLIN;
		fds[1].events = POLLIN;
		fds[1].fd = uinput_fd; /* may be updated on reload */
		if (poll(fds, ELEMSOF(fds), -1) < 0) {
			if (errno == EINTR)
				continue;
			eprintf("poll:");
		}
		if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))
			break;
		if (fds[1].revents & POLLIN) {
			update_keyboard_leds();
			xcb_flush(connection);
		}
	}

	release_everything();
	tear_down_keyboard();

	if (running)
		eprintf("lost connection to the X server");
	xcb_disconnect(connection);
	free(home_config_file);
	return EXIT_SUCCESS;
}
