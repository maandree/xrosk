/* See LICENSE file for copyright and license details. */
#include "common.h"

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
	const char *initial_arrangement;
	xcb_generic_event_t *event;
	size_t i;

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

	if (!reload_configurations())
		eprintf("could not load configurations");
	if (initial_arrangement) {
		for (i = 0u; i < conf.narrangements; i++)
			if (!strcasecmp(initial_arrangement, &conf.text[conf.arrangements[i].name_off]))
				goto found_arrangement;
		eprintf("could not find arrangement '%s'", initial_arrangement);
	found_arrangement:
		arrangement = &conf.arrangements[i];
	}

	create_windows();
	draw_window();
	xcb_flush(connection);

	while (running && (event = xcb_wait_for_event(connection))) {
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

	/* TODO release active keys */

	if (running)
		eprintf("lost connection to the X server");
	xcb_disconnect(connection);
	free(home_config_file);
	return EXIT_SUCCESS;
}
