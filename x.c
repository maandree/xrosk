/* See LICENSE file for copyright and license details. */
#include "common.h"


#define APP_NAME "xrosk"
#define APP_TITLE "xrosk"
#define APP_ICON_NAME "keyboard"
#define XEMBED_EMBEDDED_NOTIFY 0u
#define XEMBED_PROTOCOL_VERSION 0u


#define LIST_ATOMS(X, D)\
	  X(WM_HINTS)\
	D X(WM_NORMAL_HINTS)\
	D X(WM_CLASS)\
	D X(_NET_WM_NAME)\
	D X(_NET_WM_ICON_NAME)\
	D X(_NET_WM_WINDOW_TYPE)\
	D X(_NET_WM_WINDOW_TYPE_UTILITY)\
	D X(_NET_WM_STATE)\
	D X(_NET_WM_STATE_ABOVE)\
	D X(_NET_WM_STATE_FULLSCREEN)\
	D X(_NET_WM_STATE_MAXIMIZED_HORZ)\
	D X(_NET_WM_STATE_MAXIMIZED_VERT)\
	D X(_NET_WM_STATE_STICKY)\
	D X(_NET_WM_DESKTOP)\
	D X(_NET_WM_PID)\
	D X(_NET_WM_CLIENT_MACHINE)\
	D X(UTF8_STRING)\
	D X(_XEMBED)\
	D X(_XEMBED_INFO)


static struct atoms {
#define X(A) xcb_atom_t A
	LIST_ATOMS(X, ;);
#undef X
} atoms;

static uint8_t pressing;

xcb_connection_t *connection;
xcb_screen_t *screen;
xcb_gcontext_t fill_gc;
xcb_gcontext_t text_gc;


static int
get_submenu(size_t *level_out, xcb_window_t window_id)
{
	size_t i;
	if (window_id == XCB_NONE)
		return 0;
	for (i = 0u; i < conf.max_level; i++) {
		if (submenus[i] == window_id) {
			*level_out = i;
			return 1;
		}
	}
	return 0;
}


const char *
xcb_error_message(const xcb_generic_error_t *error)
{
	int connection_error;

	if (error) {
		switch (error->error_code) {
		case XCB_REQUEST:        return "Bad request";
		case XCB_VALUE:          return "Bad value";
		case XCB_WINDOW:         return "Bad window";
		case XCB_PIXMAP:         return "Bad pixmap";
		case XCB_ATOM:           return "Bad atom";
		case XCB_CURSOR:         return "Bad cursor";
		case XCB_FONT:           return "Bad font";
		case XCB_MATCH:          return "Bad match";
		case XCB_DRAWABLE:       return "Bad drawable";
		case XCB_ACCESS:         return "Access denied";
		case XCB_ALLOC:          return "Insufficient resources";
		case XCB_COLORMAP:       return "Bad colour map";
		case XCB_G_CONTEXT:      return "Bad graphics context";
		case XCB_ID_CHOICE:      return "Invalid resource ID";
		case XCB_NAME:           return "Unknown resource name";
		case XCB_LENGTH:         return "Invalid request length";
		case XCB_IMPLEMENTATION: return "Unsupported request";
		default:                 return "Unknown X server error";
		}
	}

	if (!connection)
		return "could not allocate an X connection";

	connection_error = xcb_connection_has_error(connection);
	switch (connection_error) {
	case XCB_CONN_ERROR:                   return "X server connection error";
	case XCB_CONN_CLOSED_EXT_NOTSUPPORTED: return "X server does not support a required extension";
	case XCB_CONN_CLOSED_MEM_INSUFFICIENT: return "Insufficient memory for the X server connection";
	case XCB_CONN_CLOSED_REQ_LEN_EXCEED:   return "X server rejected an oversized request";
	case XCB_CONN_CLOSED_PARSE_ERR:        return "Invalid DISPLAY variable";
	case XCB_CONN_CLOSED_INVALID_SCREEN:   return "Requested X screen does not exist";
	case XCB_CONN_CLOSED_FDPASSING_FAILED: return "X server file-descriptor passing failed";
	default:                               return "X server did not return an error";
	}
}


void
load_atoms(void)
{
#define X(A) xcb_intern_atom_cookie_t cookie_##A = xcb_intern_atom(connection, 0, (uint16_t)STRLEN(#A), #A)
	LIST_ATOMS(X, ;);
#undef X
	xcb_generic_error_t *error;
	xcb_intern_atom_reply_t *reply;

#define X(A)\
	do {\
		error = NULL;\
		reply = xcb_intern_atom_reply(connection, cookie_##A, &error);\
		if (!reply)\
			eprintf("could not intern atom %s: %s", #A, xcb_error_message(error));\
		atoms.A = reply->atom;\
		free(reply);\
	} while (0)
	LIST_ATOMS(X, ;);
#undef X
}


static xcb_atom_t
intern_atom(const char *name)
{
	xcb_intern_atom_cookie_t cookie;
	xcb_intern_atom_reply_t *reply;
	xcb_generic_error_t *error = NULL;
	xcb_atom_t atom;

	cookie = xcb_intern_atom(connection, 0u, (uint16_t)strlen(name), name);
	reply = xcb_intern_atom_reply(connection, cookie, &error);
	if (!reply)
		eprintf("could not intern atom %s: %s", name, xcb_error_message(error));

	atom = reply->atom;
	free(reply);
	free(error);
	return atom;
}


static void
find_xembed_parent(xcb_atom_t socket_atom)
{
	xcb_get_selection_owner_cookie_t cookie;
	xcb_get_selection_owner_reply_t *reply;

	cookie = xcb_get_selection_owner(connection, socket_atom);
	reply = xcb_get_selection_owner_reply(connection, cookie, NULL);
	if (!reply || reply->owner == XCB_NONE)
		eprintf("no XEmbed socket is available");

	xembed_parent = reply->owner;
	free(reply);
}


static void
watch_xembed_parent(void)
{
	xcb_change_window_attributes(connection, xembed_parent, XCB_CW_EVENT_MASK,
	                             &(uint32_t){XCB_EVENT_MASK_STRUCTURE_NOTIFY});
}


static void
set_xembed_info(void)
{
	uint32_t info[] = {XEMBED_PROTOCOL_VERSION, 0u};

	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._XEMBED_INFO,
	                    atoms._XEMBED_INFO, 32u, (uint32_t)ELEMSOF(info), info);
}


static void
embed_window(void)
{
	xcb_void_cookie_t cookie;
	xcb_generic_error_t *error;

	cookie = xcb_reparent_window_checked(connection, window, xembed_parent, 0, 0);
	error = xcb_request_check(connection, cookie);
	if (error)
		eprintf("could not embed window in XEmbed socket: %s", xcb_error_message(error));
	free(error);
}


static void
send_xembed_embedded_notify(void)
{
	xcb_client_message_event_t event = {0};

	event.response_type = XCB_CLIENT_MESSAGE;
	event.format = 32u;
	event.window = window;
	event.type = atoms._XEMBED;
	event.data.data32[0] = XCB_CURRENT_TIME;
	event.data.data32[1] = XEMBED_EMBEDDED_NOTIFY;
	event.data.data32[3] = XEMBED_PROTOCOL_VERSION;
	xcb_send_event(connection, 0u, xembed_parent, XCB_EVENT_MASK_NO_EVENT, (char *)&event);
}


static void
xembed_parent_size(uint16_t *width, uint16_t *height)
{
	xcb_get_geometry_cookie_t cookie;
	xcb_get_geometry_reply_t *reply;
	xcb_generic_error_t *error;

	cookie = xcb_get_geometry(connection, xembed_parent);
	error = NULL;
	reply = xcb_get_geometry_reply(connection, cookie, &error);
	if (!reply)
		eprintf("could not get XEmbed socket geometry: %s", xcb_error_message(error));

	*width = reply->width;
	*height = reply->height;
	free(reply);
}


void
monitor_at(xcb_rectangle_t *rect_out, int16_t x, int16_t y)
{
	xcb_randr_get_monitors_cookie_t cookie;
	xcb_randr_get_monitors_reply_t *reply;
	xcb_randr_monitor_info_iterator_t iterator;
	xcb_randr_monitor_info_t *m, *monitor = NULL;
	uint32_t minheight = UINT32_MAX;

	rect_out->x = 0;
	rect_out->y = 0;
	rect_out->width = screen->width_in_pixels;
	rect_out->height = screen->height_in_pixels;

	cookie = xcb_randr_get_monitors(connection, screen->root, 1);
	reply = xcb_randr_get_monitors_reply(connection, cookie, NULL);
	if (!reply)
		return;

	iterator = xcb_randr_get_monitors_monitors_iterator(reply);
	for (; iterator.rem > 0; xcb_randr_monitor_info_next(&iterator)) {
		m = iterator.data;
		if (!in_monitor(m, x, y))
			continue;
		if (m->primary ? m->height <= minheight : m->height < minheight) {
			monitor = m;
			minheight = minheight;
		}
	}
	if (monitor) {
		rect_out->x = monitor->x;
		rect_out->y = monitor->y;
		rect_out->width = monitor->width;
		rect_out->height = monitor->height;
	}

	free(reply);
}


void
primary_monitor(xcb_rectangle_t *rect_out)
{
	xcb_randr_get_monitors_cookie_t cookie;
	xcb_randr_get_monitors_reply_t *reply;
	xcb_randr_monitor_info_iterator_t iterator;
	xcb_randr_monitor_info_t *monitor = NULL;

	rect_out->x = 0;
	rect_out->y = 0;
	rect_out->width = screen->width_in_pixels;
	rect_out->height = screen->height_in_pixels;

	cookie = xcb_randr_get_monitors(connection, screen->root, 1);
	reply = xcb_randr_get_monitors_reply(connection, cookie, NULL);
	if (!reply)
		return;

	iterator = xcb_randr_get_monitors_monitors_iterator(reply);
	for (; iterator.rem > 0; xcb_randr_monitor_info_next(&iterator)) {
		if (!monitor || iterator.data->primary) {
			monitor = iterator.data;
			if (monitor->primary)
				break;
		}
	}
	if (monitor) {
		rect_out->x = monitor->x;
		rect_out->y = monitor->y;
		rect_out->width = monitor->width;
		rect_out->height = monitor->height;
	}

	free(reply);
}


static void
set_minimum_dimension(void)
{
	uint32_t normal_hints[18] = {0u};
	uint16_t minimum_width, minimum_height;
	window_margins(&minimum_width, &minimum_height);
	normal_hints[0] = 1u << 4; /* PMinSize */
	normal_hints[5] = (uint32_t)MAX(minimum_width, 1u);
	normal_hints[6] = (uint32_t)MAX(minimum_height, 1u);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms.WM_NORMAL_HINTS,
	                    atoms.WM_NORMAL_HINTS, 32u, (uint32_t)ELEMSOF(normal_hints), normal_hints);
}


static void
create_window_buffer(void)
{
	xcb_generic_error_t *error;
	xcb_void_cookie_t cookie;

	window_buffer = xcb_generate_id(connection);
	if (window_double_buffered) {
		cookie = xcb_dbe_allocate_back_buffer_checked(connection, window, window_buffer, XCB_DBE_SWAP_ACTION_COPIED);
		error = xcb_request_check(connection, cookie);
		if (!error)
			return;
		free(error);
		window_double_buffered = 0;
	}
	xcb_create_pixmap(connection, screen->root_depth, window_buffer, window, window_width, window_height);
}


static void
recreate_window_buffer(void)
{
	if (!window_double_buffered) {
		xcb_free_pixmap(connection, window_buffer);
		create_window_buffer();
	}
}


static uint16_t
get_fixed_dimensions(void)
{
	xcb_get_property_cookie_t cookie;
	xcb_get_property_reply_t *reply;
	xcb_atom_t *states;
	size_t nstates, i;
	uint16_t ret = 0u;

	cookie = xcb_get_property(connection, 0, window, atoms._NET_WM_STATE, XCB_ATOM_ATOM, 0u, UINT32_MAX);
	reply = xcb_get_property_reply(connection, cookie, NULL);
	if (!reply)
		return 0;
	if (reply->format == 32u) {
		states = xcb_get_property_value(reply);
		nstates = (size_t)xcb_get_property_value_length(reply) / sizeof(*states);
		for (i = 0u; i < nstates; i++) {
			if (states[i] == atoms._NET_WM_STATE_FULLSCREEN) {
				ret = (uint16_t)(XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT);
				break;
			} else if (states[i] == atoms._NET_WM_STATE_MAXIMIZED_HORZ) {
				ret |= (uint16_t)XCB_CONFIG_WINDOW_WIDTH;
			} else if (states[i] == atoms._NET_WM_STATE_MAXIMIZED_VERT) {
				ret |= (uint16_t)XCB_CONFIG_WINDOW_HEIGHT;
			}
		}
	}
	free(reply);
	return ret;
}


void
resize_window_for_arrangement(void)
{
	uint16_t previous_width = window_width;
	uint16_t previous_height = window_height;
	uint16_t mask = (uint16_t)(XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT);
	uint32_t dimensions[2];
	size_t ndimensions = 0u;

	if (use_xembed) {
		arrange_keys();
		draw_window();
		return;
	}

	mask ^= get_fixed_dimensions();

	scale_rectangles(1.0, 0.0, 0.0);
	calculate_window_geometry();

	if (mask & XCB_CONFIG_WINDOW_WIDTH)
		dimensions[ndimensions++] = (uint32_t)window_width;
	else
		window_width = previous_width;

	if (mask & XCB_CONFIG_WINDOW_HEIGHT)
		dimensions[ndimensions++] = (uint32_t)window_height;
	else
		window_height = previous_height;

	if (ndimensions)
		xcb_configure_window(connection, window, mask, dimensions);

	set_minimum_dimension();
	if (window_width == previous_width && window_height == previous_height) {
		arrange_keys();
		draw_window();
	} else {
		window_resize_pending = 1;
	}
}


static void
set_initial_window_state(void)
{
	xcb_atom_t states[5];
	size_t nstates = 0u;

	if (start_maximised) {
		states[nstates++] = atoms._NET_WM_STATE_MAXIMIZED_HORZ;
		states[nstates++] = atoms._NET_WM_STATE_MAXIMIZED_VERT;
	}
	if (start_fullscreen)
		states[nstates++] = atoms._NET_WM_STATE_FULLSCREEN;
	if (start_above)
		states[nstates++] = atoms._NET_WM_STATE_ABOVE;
	if (start_sticky) {
		states[nstates++] = atoms._NET_WM_STATE_STICKY;
		xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._NET_WM_DESKTOP,
		                    XCB_ATOM_CARDINAL, 32u, 1u, &(uint32_t){UINT32_MAX});
	}
	if (nstates)
		xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._NET_WM_STATE,
		                    XCB_ATOM_ATOM, 32u, (uint32_t)nstates, states);
}


static void
request_initial_window_state(void)
{
#define SEND_EVENT()\
	xcb_send_event(connection, 0, screen->root,\
	               XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,\
	               (const char *)&event)

	xcb_client_message_event_t event = {0};

	event.response_type = XCB_CLIENT_MESSAGE;
	event.format = 32u;
	event.window = window;

	event.type = atoms._NET_WM_STATE;
	event.data.data32[0] = 1u; /* _NET_WM_STATE_ADD */
	event.data.data32[3] = 1u; /* source indication: application */

	if (start_maximised) {
		event.data.data32[1] = atoms._NET_WM_STATE_MAXIMIZED_HORZ;
		event.data.data32[2] = atoms._NET_WM_STATE_MAXIMIZED_VERT;
		SEND_EVENT();
	}

	event.data.data32[2] = XCB_ATOM_NONE;

	if (start_fullscreen) {
		event.data.data32[1] = atoms._NET_WM_STATE_FULLSCREEN;
		SEND_EVENT();
	}

	if (start_above) {
		event.data.data32[1] = atoms._NET_WM_STATE_ABOVE;
		SEND_EVENT();
	}

	if (start_sticky) {
		event.data.data32[1] = atoms._NET_WM_STATE_STICKY;
		SEND_EVENT();

		event.type = atoms._NET_WM_DESKTOP;
		event.data.data32[0] = UINT32_MAX;
		event.data.data32[1] = 1u; /* source indication: application */
		event.data.data32[2] = 0u;
		event.data.data32[3] = 0u;
		SEND_EVENT();
	}
}


static void
create_main_window(void)
{
	uint32_t window_values[] = {
		conf.window_background,
		XCB_GRAVITY_CENTER,
		XCB_EVENT_MASK_EXPOSURE |
		XCB_EVENT_MASK_BUTTON_PRESS |
		XCB_EVENT_MASK_BUTTON_RELEASE |
		XCB_EVENT_MASK_POINTER_MOTION |
		XCB_EVENT_MASK_LEAVE_WINDOW |
		XCB_EVENT_MASK_STRUCTURE_NOTIFY
	};
	uint32_t wm_hints[9] = {0u};
	const char wm_class[] = APP_NAME "\0" "xrosk";
	char hostname[128];

	if (!use_xembed && !has_initial_position)
		initial_position(&initial_x, &initial_y);

	window = xcb_generate_id(connection);
	xcb_create_window(connection, XCB_COPY_FROM_PARENT, window,
	                  screen->root, initial_x, initial_y, window_width, window_height, 0u,
	                  XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
	                  XCB_CW_BACK_PIXEL |
	                  XCB_CW_BIT_GRAVITY |
	                  XCB_CW_EVENT_MASK,
	                  window_values);

	gethostname(hostname, sizeof(hostname));
	hostname[sizeof(hostname) - 1u] = '\0';

	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_NAME,
	                    XCB_ATOM_STRING, 8u, (uint32_t)STRLEN(APP_TITLE), APP_TITLE);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_ICON_NAME,
	                    XCB_ATOM_STRING, 8u, (uint32_t)STRLEN(APP_ICON_NAME), APP_ICON_NAME);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._NET_WM_NAME,
	                    atoms.UTF8_STRING, 8u, (uint32_t)STRLEN(APP_TITLE), APP_TITLE);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._NET_WM_ICON_NAME,
	                    atoms.UTF8_STRING, 8u, (uint32_t)STRLEN(APP_ICON_NAME), APP_ICON_NAME);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._NET_WM_CLIENT_MACHINE,
	                    atoms.UTF8_STRING, 8u, (uint32_t)strlen(hostname), hostname);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms.WM_CLASS,
	                    XCB_ATOM_STRING, 8u, (uint32_t)ELEMSOF(wm_class), wm_class);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._NET_WM_PID,
	                    XCB_ATOM_CARDINAL, 32u, 1u, &(uint32_t){(uint32_t)getpid()});

	wm_hints[0] = 1u << 0; /* InputHint */
	wm_hints[1] = (uint32_t)can_have_keyboard_focus;
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms.WM_HINTS,
	                    atoms.WM_HINTS, 32u, (uint32_t)ELEMSOF(wm_hints), wm_hints);

	if (use_xembed) {
		set_xembed_info();
		embed_window();
		return;
	}

	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, atoms._NET_WM_WINDOW_TYPE,
	                    XCB_ATOM_ATOM, 32u, 1u, &atoms._NET_WM_WINDOW_TYPE_UTILITY);
	xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, XCB_ATOM_WM_TRANSIENT_FOR,
	                    XCB_ATOM_WINDOW, 32u, 1u, &screen->root);

	set_initial_window_state();
	set_minimum_dimension();
}


static xcb_window_t
create_a_menu_window(uint16_t width, uint16_t height)
{
	xcb_window_t window_id;
	uint32_t menu_values[] = {
		conf.menuitem_inactive, 1u, 1u,
		XCB_EVENT_MASK_EXPOSURE |
		XCB_EVENT_MASK_BUTTON_PRESS |
		XCB_EVENT_MASK_POINTER_MOTION |
		XCB_EVENT_MASK_LEAVE_WINDOW
	};

	window_id = xcb_generate_id(connection);
	xcb_create_window(connection, XCB_COPY_FROM_PARENT, window_id,
	                  screen->root, 0, 0, width, height, 0u,
	                  XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
	                  XCB_CW_BACK_PIXEL |
	                  XCB_CW_EVENT_MASK |
	                  XCB_CW_OVERRIDE_REDIRECT |
	                  XCB_CW_SAVE_UNDER,
	                  menu_values);

	return window_id;
}


static void
create_menu_window(void)
{
	menu = create_a_menu_window(menu_width, menu_height);
}


static void
create_tooltip_window(void)
{
	uint32_t values[] = {
		conf.tooltip,
		1u,
		1u,
		XCB_EVENT_MASK_EXPOSURE
	};

	tooltip = xcb_generate_id(connection);
	xcb_create_window(connection, XCB_COPY_FROM_PARENT, tooltip,
	                  screen->root, 0, 0, 1u, 1u, 0u,
	                  XCB_WINDOW_CLASS_INPUT_OUTPUT, screen->root_visual,
	                  XCB_CW_BACK_PIXEL |
	                  XCB_CW_EVENT_MASK |
	                  XCB_CW_OVERRIDE_REDIRECT |
	                  XCB_CW_SAVE_UNDER,
	                  values);

	if (xcb_get_extension_data(connection, &xcb_shape_id)->present)
		xcb_shape_rectangles(connection, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_INPUT,
		                     XCB_CLIP_ORDERING_UNSORTED, tooltip, 0, 0, 0u, NULL);
}


void
create_windows(void)
{
	const xcb_query_extension_reply_t *dbe;

	init_ui_elements();

	scale_rectangles(1.0, 0.0, 0.0);
	calculate_window_geometry();
	if (initial_width)
		window_width = initial_width;
	if (initial_height)
		window_height = initial_height;
	if (use_xembed)
		xembed_parent_size(&window_width, &window_height);
	arrange_keys();
	set_up_menu();

	create_main_window();
	create_menu_window();
	create_tooltip_window();

	fill_gc = xcb_generate_id(connection);
	text_gc = xcb_generate_id(connection);
	xcb_create_gc(connection, fill_gc, window, XCB_GC_FOREGROUND, &conf.window_background);
	xcb_create_gc(connection, text_gc, window, XCB_GC_FOREGROUND | XCB_GC_FONT,
	              &(uint32_t[]){conf.key_text_inactive[0], font});
	dbe = xcb_get_extension_data(connection, &xcb_dbe_id);
	window_double_buffered = dbe && dbe->present;
	create_window_buffer();

	xcb_map_window(connection, window);
	if (use_xembed)
		send_xembed_embedded_notify();
	else
		request_initial_window_state();
}


void
create_missing_submenus(void)
{
	static size_t nhave = 0u;

	for (; nhave < (size_t)conf.max_level; nhave++)
		submenus[nhave] = create_a_menu_window(1u, 1u);
}


void
connect_to_display(void)
{
	int screen_number;
	xcb_screen_iterator_t iterator;

	connection = xcb_connect(NULL, &screen_number);
	if (!connection || xcb_connection_has_error(connection))
		eprintf("could not connect to the X server: %s", xcb_error_message(NULL));

	iterator = xcb_setup_roots_iterator(xcb_get_setup(connection));
	while (screen_number-- > 0 && iterator.rem)
		xcb_screen_next(&iterator);
	screen = iterator.data;

	if (!screen)
		eprintf("could not find an X screen");

	load_atoms();
	if (use_xembed) {
		if (xembed_parent_atom)
			find_xembed_parent(intern_atom(xembed_parent_atom));
		watch_xembed_parent();
	}
}


void
event_none(xcb_generic_event_t *event)
{
	xcb_generic_error_t *e = (void *)(unsigned char *)event;
	weprintf("X server error %u", e->error_code);
}


void
event_expose(xcb_generic_event_t *event)
{
	xcb_expose_event_t *e = (void *)(unsigned char *)event;
	size_t level;
	if (e->window == window && !window_resize_pending)
		draw_window();
	else if (e->window == tooltip)
		draw_tooltip();
	else if (e->window == menu)
		draw_menu();
	else if (get_submenu(&level, e->window))
		draw_submenu(level);
}


void
event_configure_notify(xcb_generic_event_t *event)
{
	xcb_configure_notify_event_t *e = (void *)(unsigned char *)event;
	if (use_xembed && e->window == xembed_parent) {
		xcb_configure_window(connection, window,
		                     XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT,
		                     (uint32_t[]){e->width, e->height});
	} else if (e->window == window) {
		window_width = e->width;
		window_height = e->height;
		window_resize_pending = 0;
		recreate_window_buffer();
		arrange_keys();
		draw_window();
	}
}


void
event_destroy_notify(xcb_generic_event_t *event)
{
	xcb_destroy_notify_event_t *e = (void *)(unsigned char *)event;
	if (use_xembed && e->window == xembed_parent)
		running = 0;
}


void
event_map_notify(xcb_generic_event_t *event)
{
	xcb_map_notify_event_t *e = (void *)(unsigned char *)event;
	if (e->window == window) {
		window_mapped = 1;
		update_keyboard_hover(1);
	}
}


void
event_unmap_notify(xcb_generic_event_t *event)
{
	xcb_unmap_notify_event_t *e = (void *)(unsigned char *)event;
	if (e->window == window) {
		window_mapped = 0;
		keyboard_leave();
	}
}


void
event_motion_notify(xcb_generic_event_t *event)
{
	xcb_motion_notify_event_t *e = (void *)(unsigned char *)event;
	size_t level;
	if (!menu_visible && e->event == window && !pressing)
		update_keyboard_hover(1);
	else if (menu_visible && e->event == menu)
		menu_motion(e->event_x, e->event_y, e->root_x, e->root_y);
	else if (menu_visible && get_submenu(&level, e->event))
		submenu_motion(level, e->event_x, e->event_y, e->root_x, e->root_y);
}


void
event_leave_notify(xcb_generic_event_t *event)
{
	xcb_leave_notify_event_t *e = (void *)event;
	size_t level;
	if (e->event == window && !pressing)
		window_leave();
	else if (e->event == menu)
		menu_leave();
	else if (get_submenu(&level, e->event))
		submenu_leave(level, e->root_x, e->root_y);
}


void
event_button_press(xcb_generic_event_t *event)
{
	xcb_button_press_event_t *e = (void *)event;
	size_t level;
	int hide;
	if (menu_visible) {
		hide = 1;
		if (e->detail == 1u) {
			if (e->event == menu)
				hide = menu_click(e->event_x, e->event_y);
			else if (get_submenu(&level, e->event))
				hide = submenu_click(level, e->event_x, e->event_y);
		}
		if (hide)
			hide_menu();
	} else if (e->event == window) {
		if (e->detail == 1u || e->detail == 2u) {
			if (!pressing)
				keyboard_press(e->event_x, e->event_y);
			pressing |= e->detail;
		} else if (e->detail == 3u && !pressing) {
			window_leave();
			show_menu(e->root_x, e->root_y);
		}
	}
}


void
event_button_release(xcb_generic_event_t *event)
{
	xcb_button_release_event_t *e = (void *)event;
	if (e->event == window) {
		if (pressing && (e->detail == 1u || e->detail == 2u)) {
			pressing &= (uint8_t)~e->detail;
			if (!pressing)
				keyboard_release(e->detail == 1u);
		}
	}
}
