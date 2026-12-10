/* See LICENSE file for copyright and license details. */
#include "common.h"


static size_t press_count[MAX_KEYCODE + 1u];


static void
emit_keycodes(const uint16_t *keycodes, size_t nkeycodes, enum keycode_state state, size_t emit_if, size_t post_inc)
{
	int any = 0;
	size_t i;
	for (i = 0u; i < nkeycodes; i++) {
		if (keycodes[i] >= ELEMSOF(press_count))
			abort();
		if (press_count[keycodes[i]] == emit_if) {
			fprintf(stderr, "%u ", keycodes[i]);
			any = 1;
		}
		press_count[keycodes[i]] += post_inc;
	}
	if (any)
		fprintf(stderr, "%s\n", state == PRESSED ? "pressed" : "released");
}


void
emit_key_transition(const struct key *key)
{
	if (key->active ^ (uint8_t)(key->mode == ON_RELEASE))
		emit_keycodes(&conf.keycodes[key->pressed_keycodes_off],
		              key->npressed_keycodes, PRESSED, 0u, 1u);

	if (key->active ^ (uint8_t)(key->mode != IMMEDIATE_RELEASE))
		emit_keycodes(&conf.keycodes[key->released_keycodes_off],
		              key->nreleased_keycodes, RELEASED, 1u, SIZE_MAX);
}


void
release_everything(void)
{
	int any = 0;
	uint16_t keycode;
	size_t i;
	for (i = 0u; i < ELEMSOF(press_count); i++) {
		if (press_count[i]) {
			press_count[i] = 0u;
			keycode = (uint16_t)i;
			fprintf(stderr, "%u ", keycode);
			any = 1;
		}
	}
	if (any)
		fprintf(stderr, "%s\n", "released");
}
