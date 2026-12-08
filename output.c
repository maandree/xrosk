/* See LICENSE file for copyright and license details. */
#include "common.h"


static void
emit_keycodes(const uint16_t *codes, size_t ncodes, enum keycode_state state)
{
	size_t i;
	for (i = 0; i < ncodes; i++)
		fprintf(stderr, "%u ", codes[i]);
	fprintf(stderr, "%s\n", state == PRESSED ? "pressed" : "released");
}


void
emit_key_transition(const struct key *key)
{
	if (key->active ^ (uint8_t)(key->mode == ON_RELEASE))
		emit_keycodes(&conf.keycodes[key->pressed_keycodes_off], key->npressed_keycodes, PRESSED);

	if (key->active ^ (uint8_t)(key->mode != IMMEDIATE_RELEASE))
		emit_keycodes(&conf.keycodes[key->released_keycodes_off], key->nreleased_keycodes, RELEASED);
}
