/* See LICENSE file for copyright and license details. */
#include "common.h"


struct levelmeta {
	size_t nsyms;
	size_t nmods;
};


static uint8_t xkb_event_base;
static uint8_t core_kbd_device_id;
static const xcb_query_extension_reply_t *xi_ext;
static char *wanted_device = NULL;

static struct {
	xcb_atom_t device_node;
} atoms;

static struct {
	struct xkb_context *ctx;
	struct xkb_keymap *keymap;
	struct xkb_state *state;
	uint32_t last_layout;
	uint32_t last_mods;
	uint8_t device_id;
	uint8_t layout_device_id;
	uint8_t master_device_id;
	int8_t exists;
} kbd;


static int
is_wanted_device(xcb_input_device_id_t device_id)
{
	xcb_input_xi_get_property_cookie_t cookie;
	xcb_input_xi_get_property_reply_t *reply;
	void *data;
	int match;

	cookie = xcb_input_xi_get_property(connection, device_id, 0u, atoms.device_node,
	                                   XCB_GET_PROPERTY_TYPE_ANY, 0u, 256u);
	reply = xcb_input_xi_get_property_reply(connection, cookie, NULL);
	if (!reply)
		return 0;

	if (reply->format != 8u || !reply->num_items) {
		free(reply);
		return 0;
	}

	data = xcb_input_xi_get_property_items(reply);
	match = !strcmp(data, wanted_device);
	free(reply);

	return match;
}


static char *
sysname_to_input_path(const char *sysname)
{
	int dfd, fd;
	char *found;
	DIR *dir;
	struct dirent *f;

	dfd = open("/sys/devices/virtual/input/", O_PATH);
	if (dfd < 0)
		eprintf("open /sys/devices/virtual/input/ O_PATH:");

	fd = openat(dfd, sysname, O_DIRECTORY);
	if (fd < 0)
		eprintf("openat /sys/devices/virtual/input/ %s O_DIRECTORY:", sysname);
	if (dfd != AT_FDCWD)
		close(dfd);

	dir = fdopendir(fd);
	if (!dir)
		eprintf("fdopendir /sys/devices/virtual/input/%s:", sysname);

	errno = 0;
	while ((f = readdir(dir))) {
		if (!strncmp(f->d_name, "event", 5u) && isdigit(f->d_name[5u])) {
			found = emalloc(sizeof("/dev/input/") + strlen(f->d_name));
			stpcpy(stpcpy(found, "/dev/input/"), f->d_name);
			closedir(dir);
			return found;
		}
	}
	if (errno)
		eprintf("readdir /sys/devices/virtual/input/%s:", sysname);
	eprintf("/dev/input device not found for %s", sysname);
}


static int
try_subscribe_to_xkb_events(uint8_t device_id, int exit_on_failure)
{
	static const uint16_t events =
		XCB_XKB_EVENT_TYPE_NEW_KEYBOARD_NOTIFY |
		XCB_XKB_EVENT_TYPE_MAP_NOTIFY |
		XCB_XKB_EVENT_TYPE_STATE_NOTIFY;

	static const uint16_t map_parts =
		XCB_XKB_MAP_PART_KEY_TYPES |
		XCB_XKB_MAP_PART_KEY_SYMS |
		XCB_XKB_MAP_PART_MODIFIER_MAP |
		XCB_XKB_MAP_PART_EXPLICIT_COMPONENTS |
		XCB_XKB_MAP_PART_KEY_ACTIONS |
		XCB_XKB_MAP_PART_KEY_BEHAVIORS |
		XCB_XKB_MAP_PART_VIRTUAL_MODS |
		XCB_XKB_MAP_PART_VIRTUAL_MOD_MAP;

	xcb_void_cookie_t cookie;
	xcb_generic_error_t *error;

	cookie = xcb_xkb_select_events_checked(connection, (uint16_t)device_id,
	                                       events, 0u, events, map_parts, map_parts, NULL);

	error = xcb_request_check(connection, cookie);

	if (!error) {
		kbd.layout_device_id = device_id;
		kbd.master_device_id = device_id;
		return 1;
	}
	if (!exit_on_failure) {
		free(error);
		return 0;
	}
	eprintf("XKB event selection failed; try without options -S and -X: %s", xcb_error_message(error));
}


static void
subscribe_to_xkb_events(void)
{
	if (!try_subscribe_to_xkb_events(kbd.device_id, 0))
		try_subscribe_to_xkb_events(core_kbd_device_id, 1);
}


static void
unsubscribe_from_xkb_events(uint8_t device_id)
{
        xcb_xkb_select_events(connection, (uint16_t)device_id, 0u, 0u, 0u, 0u, 0u, NULL);
}


static void
subscribe_to_xkb_master_events(uint8_t device_id)
{
	xcb_void_cookie_t cookie;
	xcb_generic_error_t *error;

	cookie = xcb_xkb_select_events_checked(connection, (uint16_t)device_id,
	                                       XCB_XKB_EVENT_TYPE_STATE_NOTIFY, 0u,
	                                       XCB_XKB_EVENT_TYPE_STATE_NOTIFY, 0u, 0u, NULL);
	error = xcb_request_check(connection, cookie);
	if (error)
		eprintf("XKB state event selection failed; try without options -S and -X: %s", xcb_error_message(error));

	kbd.master_device_id = device_id;
}


static void
unsubscribe_from_xkb_master_events(void)
{
	if (kbd.master_device_id != kbd.layout_device_id) {
		xcb_xkb_select_events(connection, (uint16_t)kbd.master_device_id,
		                      XCB_XKB_EVENT_TYPE_STATE_NOTIFY,
		                      XCB_XKB_EVENT_TYPE_STATE_NOTIFY, 0u, 0u, 0u, NULL);
		kbd.master_device_id = kbd.layout_device_id;
	}
}


static int
is_nonlocking_modifier(xkb_keycode_t key, struct xkb_state *virtual_state)
{
	int ret;
	xkb_state_update_key(virtual_state, key, XKB_KEY_DOWN);
	ret = xkb_state_serialize_mods(virtual_state, XKB_STATE_MODS_DEPRESSED) &&
	      !xkb_state_serialize_mods(virtual_state, XKB_STATE_MODS_LOCKED);
	xkb_state_update_key(virtual_state, key, XKB_KEY_UP);
	return ret;
}


static uint8_t
find_keytype(struct xlayout *layout, const struct levelmeta *levels, size_t nlevels, uint32_t modifiers, const uint32_t *masks)
{
	size_t i, j, n, off;

	for (i = 0u; i < layout->nkeytypes; i++) {
		if (layout->keytypes[i].modifiers != modifiers)
			continue;
		if (layout->keytypes[i].nlevels != nlevels)
			continue;
		for (j = 0u; j < nlevels; j++)
			if (layout->levels[layout->keytypes[i].levels_off + j].n != levels[j].nmods)
				goto next_type;
		for (j = 0u, off = 0u; j < nlevels; off += levels[j++].nmods)
			if (memcmp(&layout->values[layout->levels[layout->keytypes[i].levels_off + j].off],
			           &masks[off], levels[j].nmods * sizeof(*layout->values)))
				goto next_type;
		return (uint8_t)i;
	next_type:;
	}

	layout->keytypes = ereallocarray(layout->keytypes, layout->nkeytypes + 1u, sizeof(*layout->keytypes));
	layout->keytypes[layout->nkeytypes].modifiers = modifiers;
	layout->keytypes[layout->nkeytypes].levels_off = layout->nlevels;
	layout->keytypes[layout->nkeytypes].nlevels = nlevels;
	layout->levels = ereallocarray(layout->levels, layout->nlevels + nlevels, sizeof(*layout->levels));
	for (i = 0u, n = 0u; i < nlevels; i++) {
		layout->levels[layout->nlevels].off = layout->nvalues + n;
		n += layout->levels[layout->nlevels].n = levels[i].nmods;
		layout->nlevels++;
	}
	layout->values = ereallocarray(layout->values, layout->nvalues + n, sizeof(*layout->values));
	memcpy(&layout->values[layout->nvalues], masks, n * sizeof(*layout->values));
	layout->nvalues += n;
	return (uint8_t)layout->nkeytypes++;
}


static void
load_layout(uint32_t layout)
{
	uint32_t min = xkb_keymap_min_keycode(kbd.keymap);
	uint32_t max = xkb_keymap_max_keycode(kbd.keymap);
	uint32_t key, level, nlevels, effective_mods, *masks = NULL;
	size_t masks_size = 0u;
	const uint32_t *syms;
	int nsyms;
	struct xlayout xlayout;
	size_t nmods, nnew_syms;
	struct levelmeta *levels = NULL;
	size_t levels_size = 0u;
	size_t off, i;
	struct xkb_state *virtual_state;

	min = MAX(min, 8u);
	max = MIN(max, 8u + 255u);

	memset(&xlayout, 0, sizeof(xlayout));
	xlayout.keytypes = NULL;
	xlayout.levels = NULL;
	xlayout.values = NULL;

	xlayout.keys_keycode    = emalloc((max + 1u - min) * sizeof(*xlayout.keys_keycode));
	xlayout.keys_data       = emalloc((max + 1u - min) * sizeof(*xlayout.keys_data));
	xlayout.keys_levels_off = emalloc((max + 1u - min) * sizeof(*xlayout.keys_levels_off));

	virtual_state = NULL;
	if (x_layout_stickiness) {
		virtual_state = xkb_state_new(kbd.keymap);
		if (!virtual_state)
			eprintf("xkb_state_new; try without option -S:");
	}

	for (key = min; key <= max; key++) {
		if (layout >= xkb_keymap_num_layouts_for_key(kbd.keymap, key))
			continue;

		nlevels = xkb_keymap_num_levels_for_key(kbd.keymap, key, layout);

		if (nlevels > levels_size)
			levels = ereallocarray(levels, levels_size = nlevels, sizeof(*levels));

		nnew_syms = 0u;
		off = 0u;
		for (level = 0u; level < nlevels; level++) {
			nsyms = xkb_keymap_key_get_syms_by_level(kbd.keymap, key, layout, level, &syms);
			if (nsyms < 0)
				continue;
			nnew_syms += (size_t)nsyms;

			nmods = xkb_keymap_key_get_mods_for_level(kbd.keymap, key, layout, level,
			                                          &masks[off], masks_size - off);
			if (nmods > (size_t)SSIZE_MAX)
				goto next_key;
			while (nmods >= masks_size - off) {
				masks = ereallocarray(masks, masks_size = off + nmods + 8u, sizeof(*masks));
				nmods = xkb_keymap_key_get_mods_for_level(kbd.keymap, key, layout, level,
				                                          &masks[off], masks_size - off);
				if (!nmods)
					goto next_key;
			}

			levels[level].nsyms = (size_t)nsyms;
			levels[level].nmods = nmods;
			off += nmods;
		}

		effective_mods = 0u;
		for (i = 0u; i < off; i++)
			effective_mods |= masks[i];

		xlayout.keys_keycode[xlayout.nkeys] = (uint8_t)(key - 8u);
		xlayout.keys_data[xlayout.nkeys].type = find_keytype(&xlayout, levels, nlevels, effective_mods, masks);
		xlayout.keys_data[xlayout.nkeys].sticky = (int8_t)(virtual_state ? is_nonlocking_modifier(key, virtual_state) : 0);
		xlayout.keys_levels_off[xlayout.nkeys] = xlayout.nlevels;

		xlayout.levels = ereallocarray(xlayout.levels, xlayout.nlevels + nlevels, sizeof(*xlayout.levels));
		xlayout.values = ereallocarray(xlayout.values, xlayout.nvalues + nnew_syms, sizeof(*xlayout.values));

		off = 0u;
		for (level = 0u, i = xlayout.nlevels; level < nlevels; level++, i++) {
			xlayout.levels[i].off = xlayout.nvalues + off;
			off += xlayout.levels[i].n = levels[level].nsyms;

			nsyms = xkb_keymap_key_get_syms_by_level(kbd.keymap, key, layout, level, &syms);
			if ((ssize_t)nsyms != (ssize_t)levels[level].nsyms) {
				weprintf("xkb_keymap_key_get_syms_by_level:");
				goto next_key;
			}

			memcpy(&xlayout.values[xlayout.levels[i].off], syms, xlayout.levels[i].n * sizeof(*syms));
		}

		xlayout.nkeys += 1u;
		xlayout.nlevels += nlevels;
		xlayout.nvalues += off;

	next_key:;
	}

	free(levels);
	if (virtual_state)
		xkb_state_unref(virtual_state);

	layout_changed(&xlayout, kbd.last_mods);
}


static void
keyboard_reload(void)
{
	struct xkb_keymap *keymap;
	struct xkb_state *state;

	keymap = xkb_x11_keymap_new_from_device(kbd.ctx, connection, (int32_t)kbd.layout_device_id, XKB_KEYMAP_COMPILE_NO_FLAGS);
	if (!keymap)
		return;

	state = xkb_x11_state_new_from_device(keymap, connection, (int32_t)kbd.master_device_id);
	if (!state) {
		xkb_keymap_unref(keymap);
		return;
	}

	xkb_state_unref(kbd.state);
	xkb_keymap_unref(kbd.keymap);

	kbd.last_layout = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
	kbd.last_mods = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
	kbd.state = state;
	kbd.keymap = keymap;

	load_layout(kbd.last_layout);
}


static void
keyboard_state_changed(void)
{
	uint32_t new_layout, new_mods;

	new_layout = xkb_state_serialize_layout(kbd.state, XKB_STATE_LAYOUT_EFFECTIVE);
	new_mods = xkb_state_serialize_mods(kbd.state, XKB_STATE_MODS_EFFECTIVE);

	if (new_layout != kbd.last_layout) {
		kbd.last_layout = new_layout;
		kbd.last_mods = new_mods;
		load_layout(kbd.last_layout);
	} else if (new_mods != kbd.last_mods) {
		kbd.last_mods = new_mods;
		layout_changed(NULL, kbd.last_mods);
	}
}


static void
input_key_event(xcb_input_key_press_event_t *e)
{
	struct xkb_state *state;

	if (!kbd.keymap)
		return;

	state = xkb_x11_state_new_from_device(kbd.keymap, connection, (int32_t)e->deviceid);
	if (!state)
		return;

	xkb_state_unref(kbd.state);
	kbd.state = state;
	keyboard_state_changed();
}


static void
select_master_device(xcb_input_device_id_t device_id)
{
	if (device_id > UINT8_MAX) {
		weprintf("master keyboard device ID is too large");
		return;
	}
	if (kbd.master_device_id != (uint8_t)device_id) {
		unsubscribe_from_xkb_master_events();
		subscribe_to_xkb_master_events((uint8_t)device_id);
	}
	keyboard_reload();
}


void
init_xkb(void)
{
	const xcb_query_extension_reply_t *reply;
	xcb_input_xi_query_version_cookie_t xi_cookie;
	xcb_input_xi_query_version_reply_t *xi_version;
	xcb_intern_atom_cookie_t atom_cookie;
	xcb_intern_atom_reply_t *atom_reply;
	xcb_void_cookie_t void_cookie;
	xcb_generic_error_t *error;
	struct {
		xcb_input_event_mask_t header;
		uint32_t mask[1];
	} event_mask;
	int r;

	reply = xcb_get_extension_data(connection, &xcb_input_id);
	if (!reply || !reply->present)
		eprintf("XInput extension not available; options -S and -X not supported");

	reply = xcb_get_extension_data(connection, &xcb_xkb_id);
	if (!reply || !reply->present)
		eprintf("XKB extension not available; options -S and -X not supported");

	xi_cookie = xcb_input_xi_query_version(connection, 2u, 0u);
	error = NULL;
	xi_version = xcb_input_xi_query_version_reply(connection, xi_cookie, &error);
	if (!xi_version)
		eprintf("could not query XInput version; options -S and -X not supported: %s", xcb_error_message(error));
	if (xi_version->major_version < 2u)
		eprintf("XInput 2.0 not available; options -S and -X not supported");
	free(xi_version);

	if (!xkb_x11_setup_xkb_extension(connection,
	                                 XKB_X11_MIN_MAJOR_XKB_VERSION,
	                                 XKB_X11_MIN_MINOR_XKB_VERSION,
	                                 XKB_X11_SETUP_XKB_EXTENSION_NO_FLAGS,
	                                 NULL, NULL, &xkb_event_base, NULL))
		eprintf("cannot initialise XKB extension; try without options -S and -X");

	xi_ext = xcb_get_extension_data(connection, &xcb_input_id);

	atom_cookie = xcb_intern_atom(connection, 0u, (uint16_t)STRLEN("Device Node"), "Device Node");
	error = NULL;
	atom_reply = xcb_intern_atom_reply(connection, atom_cookie, &error);
	if (!atom_reply)
		eprintf("could not intern atom %s; try without options -S and -X: %s", "Device Node", xcb_error_message(error));
	atoms.device_node = atom_reply->atom;
	free(atom_reply);

	event_mask.header.deviceid = XCB_INPUT_DEVICE_ALL;
	event_mask.header.mask_len = 1u;
	event_mask.mask[0u] = XCB_INPUT_XI_EVENT_MASK_HIERARCHY |
	                      XCB_INPUT_XI_EVENT_MASK_KEY_PRESS |
	                      XCB_INPUT_XI_EVENT_MASK_KEY_RELEASE;
	void_cookie = xcb_input_xi_select_events_checked(connection, screen->root, 1u, (void *)&event_mask);
	error = xcb_request_check(connection, void_cookie);
	if (error)
		eprintf("XInput event selection failed; try without options -S and -X: %s", xcb_error_message(error));

	kbd.ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	if (!kbd.ctx)
		eprintf("xkb_context_new XKB_CONTEXT_NO_FLAGS; try without options -S and -X:");

	r = xkb_x11_get_core_keyboard_device_id(connection);
	if (r < 0)
		eprintf("xkb_x11_get_core_keyboard_device_id; try without options -S and -X:");
	core_kbd_device_id = (uint8_t)r;
}


void
want_xkb_layout(const char *sysname)
{
	free(wanted_device);
	wanted_device = sysname_to_input_path(sysname);
}


void
forget_xkb_device(void)
{
	if (kbd.exists) {
		unsubscribe_from_xkb_events(kbd.layout_device_id);
		unsubscribe_from_xkb_master_events();
		kbd.exists = 0;
	}
}


static void
input_hierarchy_event(xcb_input_hierarchy_event_t *e)
{
	xcb_input_hierarchy_info_iterator_t iter;
	xcb_input_hierarchy_info_t *info;

	for (iter = xcb_input_hierarchy_infos_iterator(e); iter.rem; xcb_input_hierarchy_info_next(&iter)) {
		info = iter.data;
		if (kbd.exists && info->deviceid == (uint16_t)kbd.device_id) {
			if (info->flags & XCB_INPUT_HIERARCHY_MASK_SLAVE_REMOVED) {
				unsubscribe_from_xkb_events(kbd.layout_device_id);
				unsubscribe_from_xkb_master_events();
				kbd.exists = 0;
			} else if (info->flags & XCB_INPUT_HIERARCHY_MASK_SLAVE_DETACHED) {
				unsubscribe_from_xkb_master_events();
			}
		}
	}

	for (iter = xcb_input_hierarchy_infos_iterator(e); iter.rem; xcb_input_hierarchy_info_next(&iter)) {
		info = iter.data;
		if (info->flags & XCB_INPUT_HIERARCHY_MASK_SLAVE_ADDED) {
			if (!kbd.exists && info->deviceid <= UINT8_MAX && is_wanted_device(info->deviceid)) {
				kbd.device_id = (uint8_t)info->deviceid;
				subscribe_to_xkb_events();
				kbd.exists = 1;
				if (info->attachment)
					select_master_device(info->attachment);
				else
					keyboard_reload();
			}
		}
		if (info->flags & XCB_INPUT_HIERARCHY_MASK_SLAVE_ATTACHED)
			if (kbd.exists && info->deviceid == (uint16_t)kbd.device_id && info->attachment)
				select_master_device(info->attachment);
	}
}


static void
map_notify_event(xcb_xkb_map_notify_event_t *e)
{
	if (e->deviceID == kbd.layout_device_id)
		keyboard_reload();
}


static void
names_notify_event(xcb_xkb_names_notify_event_t *e)
{
	if (e->deviceID == kbd.layout_device_id)
		keyboard_reload();
}


static void
compat_map_notify_event(xcb_xkb_compat_map_notify_event_t *e)
{
	if (e->deviceID == kbd.layout_device_id)
		keyboard_reload();
}


static void
new_keyboard_notify_event(xcb_xkb_new_keyboard_notify_event_t *e)
{
	if (e->deviceID == kbd.layout_device_id)
		keyboard_reload();
}


static void
state_notify_event(xcb_xkb_state_notify_event_t *e)
{
	if (e->deviceID != kbd.master_device_id)
		return;

	xkb_state_update_mask(kbd.state, e->baseMods, e->latchedMods, e->lockedMods,
	                      (uint32_t)e->baseGroup, (uint32_t)e->latchedGroup, e->lockedGroup);

	keyboard_state_changed();
}


int
handle_xkb_event(xcb_generic_event_t *event)
{
	xcb_ge_generic_event_t *ge;
	void *e = event;

	if ((event->response_type & 0x7Fu) == XCB_GE_GENERIC) {
		ge = e;
		if (ge->extension == xi_ext->major_opcode) {
			switch (ge->event_type) {
			case XCB_INPUT_HIERARCHY:
				input_hierarchy_event(e);
				break;
			case XCB_INPUT_KEY_PRESS:
			case XCB_INPUT_KEY_RELEASE:
				input_key_event(e);
				break;
			default:
				break;
			}
		}
	} else if ((event->response_type & 0x7Fu) == xkb_event_base) {
		switch (event->pad0) {
		case XCB_XKB_MAP_NOTIFY:
			map_notify_event(e);
			break;
		case XCB_XKB_NEW_KEYBOARD_NOTIFY:
			new_keyboard_notify_event(e);
			break;
		case XCB_XKB_STATE_NOTIFY:
			state_notify_event(e);
			break;
		case XCB_XKB_NAMES_NOTIFY:
			names_notify_event(e);
			break;
		case XCB_XKB_COMPAT_MAP_NOTIFY:
			compat_map_notify_event(e);
			break;
		default:
			break;
		}
	} else {
		return 0;
	}
	return 1;
}


static int
bsearch_u32(size_t *position_out, uint32_t sought, const uint32_t *array, size_t n)
{
	size_t high = n, low = 0u, i;

	while (low < high) {
		i = (low + high) / 2u;  /* I'm not a klanker, a klanker would never dare write this. I am human! */

		if (array[i] == sought) {
			*position_out = i;
			return 1;
		} else if (array[i] < sought) {
			low = i + 1u;
		} else {
			high = i;
		}
	}

	*position_out = low;
	return 0;
}


const struct measured_text *
get_keysym_text(uint32_t keysym)
{
	static char *buf = NULL;
	static size_t size = 64u;
	static struct measured_text **cache = NULL;
	static uint32_t *cache_keysyms = NULL;
	static size_t cache_size = 0u;

	struct measured_text *ret;
	uint32_t codepoint;
	int len, found;
	size_t i;

	if (!buf)
		buf = emalloc(size);

	found = bsearch_u32(&i, keysym, cache_keysyms, cache_size);
	if (found)
		return cache[i];

	codepoint = xkb_keysym_to_utf32(keysym);
	if ((uint32_t)' ' < codepoint && codepoint < UINT32_C(127)) {
		buf[0u] = (char)(unsigned char)codepoint;
		buf[1u] = '\0';
		len = 1;
	} else if (codepoint > (uint32_t)' ') {
		len = sprintf(buf, "U+%04"PRIX32, codepoint);
		if (len < 0)
			eprintf("sprintf:");
	} else {
retry:
		len = xkb_keysym_get_name(keysym, buf, size);
		if (len <= 0) {
			len = sprintf(buf, "0x%"PRIX32, keysym);
			if (len < 0)
				eprintf("sprintf:");
		} else if ((size_t)len >= size) {
			size = (size_t)len + 1u;
			buf = erealloc(buf, size);
			goto retry;
		}
	}

	ret = emalloc(offsetof(struct measured_text, text) + (size_t)len + 1u);
	memcpy(ret->text, buf, (size_t)len + 1u);
	measure_text_line(&ret->metrics, ret->text);

	cache = ereallocarray(cache, cache_size + 1u, sizeof(*cache));
	cache_keysyms = ereallocarray(cache_keysyms, cache_size + 1u, sizeof(*cache_keysyms));
	memmove(&cache[i + 1u], &cache[i], (cache_size - i) * sizeof(*cache));
	memmove(&cache_keysyms[i + 1u], &cache_keysyms[i], (cache_size - i) * sizeof(*cache_keysyms));
	cache_size += 1u;
	cache[i] = ret;
	cache_keysyms[i] = keysym;

	return ret;
}
