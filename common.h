/* See LICENSE file for copyright and license details. */
#include <linux/uinput.h>
#include <sys/timerfd.h>
#include <locale.h>
#include <libsimple.h>
#include <libsimple-arg.h>
#include <libutf8.h>
#include <xcb/dbe.h>
#include <xcb/randr.h>
#include <xcb/shape.h>
#include <xcb/xcb.h>
#include <xcb/xinput.h>
#include <xcb/xkb.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-x11.h>


#if defined(__GNUC__)
# pragma GCC diagnostic ignored "-Waggregate-return"
# pragma GCC diagnostic ignored "-Wunsuffixed-float-constants"
# define PURE __attribute__((__pure__))
# define PRINTF_FORMAT(FMT, FIRST) __attribute__((__format__(gnu_printf, FMT, FIRST)))
#else
# define PURE
# define PRINTF_FORMAT
#endif


#define ONE_SECOND_NSEC 1000000000L
#define ONE_MILLISECOND_NSEC (ONE_SECOND_NSEC / 1000L)

#define MAXELEMS(PTR) (SIZE_MAX / sizeof(*(PTR)))
#define STR(S) S, STRLEN(S)
#define GREY(INTENSITY) ((uint32_t)(UINT32_C(INTENSITY) * UINT32_C(0x010101)))

#define NONE SIZE_MAX
#define MIN_KEYCODE 1u
#define MAX_KEYCODE 0x2FFu

#define EREALLOCARRAY(VARIABLE, COUNT)\
	((VARIABLE) = ereallocarray((VARIABLE), (COUNT), sizeof(*(VARIABLE))))

#define EREALLOC(VARIABLE, SIZE)\
	((VARIABLE) = erealloc((VARIABLE), (SIZE)))


#ifndef INSTALLED_CONFIG
# define INSTALLED_CONFIG PREFIX "/share/xrosk/config"
#endif


enum keycode_state {
	PRESSED,
	RELEASED,
};

enum key_mode {
	NORMAL,
	STICKY,
	IMMEDIATE_RELEASE,
	ON_RELEASE,
	N_KEY_MODES
};

struct keyboard_geometry {
	uint16_t scale_x, scale_y;
	uint16_t padding_x, padding_y;
	uint16_t margin_left, margin_right;
	uint16_t margin_top, margin_bottom;
	uint16_t kill_left, kill_right;
	uint16_t kill_top, kill_bottom;
};

struct text_metrics {
	int16_t left;
	int16_t ascent;
	int16_t descent;
	int16_t width;
};

struct key {
	size_t text_off;
	struct text_metrics metrics;
	size_t rectangles_off, nrectangles;
	size_t pressed_keycodes_off;
	size_t released_keycodes_off;
	size_t nkeycodes;
	enum key_mode mode;
	uint8_t active : 1;
};

struct led {
	uint8_t code;
	size_t text_off;
	struct text_metrics metrics;
	size_t rectangles_off, nrectangles;
};

struct arrangement {
	size_t name_off;
	struct keyboard_geometry geometry;
	size_t rectangles_off, nrectangles;
	size_t keycodes_off, nkeycodes;
	size_t keys_off, nkeys;
	size_t leds_off, nleds;
};

struct menuitem {
	size_t name_off;
	size_t subitem_index;
	size_t nsubmenus;
	uint16_t width;
	uint16_t height;
	uint16_t menuitem_height;
	int16_t x;
	int16_t y;
	uint8_t selected : 1;
};

struct grid_neighbours {
	uint8_t nw : 1, n : 1, ne : 1;
	uint8_t  w : 1,         e : 1;
	uint8_t sw : 1, s : 1, se : 1;
};

struct configurations {
	struct xcb_rectangle_t *rectangles;
	struct xcb_rectangle_t *displayed_rectangles;
	struct xcb_rectangle_t *scaled_rectangles;
	struct grid_neighbours *rectangle_neighbours;
	size_t nrectangles;
	uint16_t *keycodes;
	size_t nkeycodes;
	struct key *keys;
	size_t nkeys;
	struct led *leds;
	size_t nleds;
	struct arrangement *arrangements;
	size_t narrangements;
	struct menuitem *menuitems;
	size_t nmenuitems;
	char *text;
	uint8_t max_level;
	uint8_t tooltip_offset_x_centred;
	uint8_t tooltip_offset_y_centred;
	int16_t tooltip_offset_x;
	int16_t tooltip_offset_y;
	uint32_t menu_border;
	uint32_t menuitem_inactive;
	uint32_t menuitem_inactive_hover;
	uint32_t menuitem_active;
	uint32_t menuitem_active_hover;
	uint32_t menuitem_text_inactive;
	uint32_t menuitem_text_inactive_hover;
	uint32_t menuitem_text_active;
	uint32_t menuitem_text_active_hover;
	uint32_t tooltip_border;
	uint32_t tooltip;
	uint32_t tooltip_text;
	struct timespec tooltip_delay;
	uint32_t window_background;
	uint32_t key_inactive[N_KEY_MODES];
	uint32_t key_inactive_hover[N_KEY_MODES];
	uint32_t key_active[N_KEY_MODES];
	uint32_t key_active_hover[N_KEY_MODES];
	uint32_t key_text_inactive[N_KEY_MODES];
	uint32_t key_text_inactive_hover[N_KEY_MODES];
	uint32_t key_text_active[N_KEY_MODES];
	uint32_t key_text_active_hover[N_KEY_MODES];
	uint32_t led_inactive;
	uint32_t led_active;
	uint32_t led_text_inactive;
	uint32_t led_text_active;
};

struct xlayout_keytype {
	uint32_t modifiers;
	size_t levels_off; /* maps level to modifier masks */
	size_t nlevels;
};

struct xlayout_level {
	size_t off;
	size_t n;
};

struct xlayout_keydata {
	uint8_t type;
	int8_t sticky;
};

struct xlayout {
	uint8_t *keys_keycode; /* Linux keycode, 8 less than X keycode which the X protocol limits to [8, 255] */
	struct xlayout_keydata *keys_data;
	size_t *keys_levels_off; /* maps level to keysyms */
	struct xlayout_keytype *keytypes;
	struct xlayout_level *levels;
	uint32_t *values;
	size_t nkeys;
	size_t nkeytypes;
	size_t nlevels;
	size_t nvalues;
};

struct measured_text {
	struct text_metrics metrics;
	char text[];
};


/* config.c */
extern const char *selected_config_file;
extern char *home_config_file;
extern struct configurations conf;
int reload_configurations(const char *initial_arrangement);


/* geometry.c */
PURE int in_rectangle(const struct xcb_rectangle_t *rect, int16_t x, int16_t y);
PURE int in_monitor(const struct xcb_randr_monitor_info_t *rect, int16_t x, int16_t y);
void scale_rectangles(double scale, int16_t x_offset, int16_t y_offset);
void keyboard_rectangle(struct xcb_rectangle_t *rectangle_out);
void arrange_keys(void);
size_t get_subrectangles(struct xcb_rectangle_t *rectangles, struct grid_neighbours *neighbours_out, uint8_t count);


/* keyboard.c */
extern struct arrangement *arrangement;
extern int key_depressed;
extern size_t key_hover;
extern size_t led_hover;
PURE int key_contains(const struct key *key, int16_t x, int16_t y);
PURE int led_contains(const struct led *led, int16_t x, int16_t y);
PURE struct key *key_at(int16_t x, int16_t y);
PURE struct led *led_at(int16_t x, int16_t y);
PURE int key_order_compare(const struct key *a, const struct configurations *a_config,
                           const struct key *b, const struct configurations *b_config);
void transfer_key_states(struct configurations *new_config, size_t arrangement_index);
int get_current_keysyms(const uint32_t **syms_out, size_t *nsyms_out, const struct key *key);
void draw_key(struct key *key);
void draw_all_keys(void);
void draw_led(struct led *led);
void draw_all_leds(void);
void update_keyboard_hover(int redraw);
void keyboard_leave(void);
void keyboard_press(int16_t x, int16_t y);
void keyboard_release(int primary);
void layout_changed(struct xlayout *move_maybe_new_layout, uint32_t new_mods);


/* menu.c */
extern uint16_t menu_width;
extern uint16_t menu_height;
extern uint16_t menuitem_height;
extern int8_t menu_visible;
void set_up_menu(void);
void hide_menu(void);
void show_menu(int16_t root_x, int16_t root_y);
PURE size_t menuitem_at(int16_t x, int16_t y);
void draw_menu(void);
void menu_motion(int16_t x, int16_t y, int16_t root_x, int16_t root_y);
void menu_leave(void);
int menu_click(int16_t x, int16_t y);
void draw_submenu(size_t level);
void submenu_motion(size_t level, int16_t x, int16_t y, int16_t root_x, int16_t root_y);
void submenu_leave(size_t level, int16_t root_x, int16_t root_y);
int submenu_click(size_t level, int16_t x, int16_t y);


/* output.c */
extern int uinput_fd;
void tear_down_keyboard(void);
void set_up_keyboard(void);
PURE int is_led_active(uint8_t code);
void update_keyboard_leds(void);
void emit_key_transition(const struct key *key);
void release_everything(void);


/* text.c */
extern xcb_font_t font;
void load_font(void);
const char *parse_string_escape(const char *s, char *buffer_out, size_t *len_out);
void transcode_text(xcb_char2b_t **out, size_t *sizep, size_t *len_out, const char *text);
void measure_text_line_segment(struct text_metrics *mtx_out, const char *text, size_t len);
void measure_text_line(struct text_metrics *mtx_out, const char *text);
void measure_text(struct text_metrics *mtx_out, const char *text);
void draw_text(xcb_drawable_t drawable, int16_t x, int16_t y, uint16_t width, uint16_t height, const char *text,
               const struct text_metrics *metrics, uint32_t foreground, uint32_t background, int centred, int always);


/* tooltip.c */
int create_tooltip_timer(void);
void arm_tooltip_timer(void);
void disarm_tooltip_timer(void);
void draw_tooltip(void);
void hide_tooltip(void);
void tooltip_timer_expired(void);


/* window.c */
extern xcb_window_t window;
extern xcb_window_t tooltip;
extern xcb_window_t menu;
extern xcb_window_t submenus[256];
extern xcb_dbe_back_buffer_t window_buffer;
extern int window_double_buffered;
extern int window_mapped;
extern int window_resize_pending;
extern struct text_metrics reload_metrics;
extern struct text_metrics exit_metrics;
extern uint16_t window_width;
extern uint16_t window_height;
void initial_position(int16_t *x, int16_t *y);
void window_margins(uint16_t *width, uint16_t *height);
void calculate_window_geometry(void);
void init_ui_elements(void);
void draw_window(void);
void present_window(void);
void window_leave(void);


/* x.c */
extern xcb_gcontext_t fill_gc;
extern xcb_gcontext_t text_gc;
extern xcb_connection_t *connection;
extern xcb_screen_t *screen;
const char *xcb_error_message(const xcb_generic_error_t *error);
void load_atoms(void);
void monitor_at(xcb_rectangle_t *rect_out, int16_t x, int16_t y);
void primary_monitor(xcb_rectangle_t *rect_out);
void resize_window_for_arrangement(void);
void create_windows(void);
void create_missing_submenus(void);
void connect_to_display(void);
void event_none(xcb_generic_event_t *event);
void event_expose(xcb_generic_event_t *event);
void event_configure_notify(xcb_generic_event_t *event);
void event_destroy_notify(xcb_generic_event_t *event);
void event_map_notify(xcb_generic_event_t *event);
void event_unmap_notify(xcb_generic_event_t *event);
void event_motion_notify(xcb_generic_event_t *event);
void event_leave_notify(xcb_generic_event_t *event);
void event_button_press(xcb_generic_event_t *event);
void event_button_release(xcb_generic_event_t *event);


/* xkb.c */
void init_xkb(void);
void want_xkb_layout(const char *sysname);
void forget_xkb_device(void);
int handle_xkb_event(xcb_generic_event_t *event);
const struct measured_text *get_keysym_text(uint32_t keysym);


/* xrosk.c */
extern int running;
extern int hide_keycodes;
extern int no_custom_texts;
extern int start_maximised;
extern int start_fullscreen;
extern int start_above;
extern int start_sticky;
extern int can_have_keyboard_focus;
extern int display_x_layout;
extern int x_layout_stickiness;
extern uint16_t keyboard_bus;
extern uint16_t keyboard_vendor;
extern uint16_t keyboard_product;
extern uint16_t keyboard_version;
extern const char *keyboard_name;
extern int has_initial_position;
extern int16_t initial_x;
extern int16_t initial_y;
extern uint16_t initial_width;
extern uint16_t initial_height;
extern int use_xembed;
extern xcb_window_t xembed_parent;
extern const char *xembed_parent_atom;
