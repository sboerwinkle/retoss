#include "../gamestate.h"

#include "../game.h"
#include "../game_gamestate.h"
#include "../graphics.h"
#include "../main.h"
#include "../player.h"
#include "../serialize.h"
#include "../tool.h"

#include "../tasks/peepers.h"

#include "peep_anchor.h"

#define COOLDOWN 10

// TODO Same as rocket and rifle and grenades, need to centralize
static void draw(gamestate *gs, player *p, float y, toolInst *_data) {
	toolPeepAnchor &data = *(toolPeepAnchor*)_data;

	// We've got it on the "font" texture for now.
	// We double the resolution b/c we have to draw halves in some cases,
	// and need to split a pixel for that.
	selectTex2d(1, 128, 128);
	centeredGrid2d(256);
	// gold tint. Does this match what I use on the peepers?
	// Todo: Really this one needs a distinct reticule more than any of them.
	spriteColorMult(0.7, 0.7, 0.0, 1);
	y *= displayAreaBounds[1];
	if (data.cooldown) {
		// Split crosshair
		float distance = (data.cooldown - gfx_interpRatio)/2;
		// src coords, size, dest coords
		sprite2d(0, 10, 5, 10, -5-distance, y-5);
		sprite2d(5, 10, 5, 10,    distance, y-5);
	} else {
		// Could draw it as 2 halves in this case as well,
		// I'm just not sure if it might look funny b/c of
		// pixel nonsense.
		sprite2d(0, 10, 10, 10, -5, y-5);
	}
	spriteColorMult(1, 1, 1, 1);
}

static void use(gamestate *gs, player *p, char input, toolInst *_data) {
	toolPeepAnchor &data = *(toolPeepAnchor*)_data;
	if (data.cooldown) data.cooldown--;
	if (input && !data.cooldown) {
		data.cooldown = COOLDOWN;

		// TODO: This is pretty common now, add helper method for it
		unitvec look;
		iquat_apply(look, p->m.rot, ((unitvec const){0, FIXP, 0}));
		offset p1;
		offset vel;
		range(i, 3) {
			p1[i] = p->m.oldPos[i] + 500*look[i]/FIXP;
			vel[i] = p->m.pos[i] - p->m.oldPos[i] + 100*look[i]/FIXP;
		}

		p->shoot += 4;
		taskPeepers_add(gs, p1, vel, p->prox, p->team);
	}
}

static char trans(toolInst **_data) {
	if (seriz_reading) {
		*_data = (toolPeepAnchor*)malloc(sizeof(toolPeepAnchor));
	}
	toolPeepAnchor &data = *(toolPeepAnchor*)*_data;
	trans32(&data.cooldown);
	return 0;
}

static void copy(toolInst **_to, toolInst *_from) {
	*_to = (toolPeepAnchor*)malloc(sizeof(toolPeepAnchor));
	toolPeepAnchor &to = *(toolPeepAnchor*)*_to;
	toolPeepAnchor &from = *(toolPeepAnchor*)_from;
	to.cooldown = from.cooldown;
}

static void destroy(toolInst *data) {
	free(data);
}

void toolPeepAnchor_create(toolInst **_data) {
	*_data = (toolPeepAnchor*)malloc(sizeof(toolPeepAnchor));
	toolPeepAnchor &data = *(toolPeepAnchor*)*_data;
	data.defn = toolLookup(TOOL_PEEP_ANCHOR);
	data.cooldown = COOLDOWN;
}

void toolPeepAnchor_define(toolDefn *defn) {
	defn->draw = draw;
	defn->use = use;
	defn->trans = trans;
	defn->copy = copy;
	defn->destroy = destroy;
}
