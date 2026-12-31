#pragma once

#include <stddef.h>

#include "util.h"
#include "list.h"
#include "matrix.h"
struct mover; // "box" and "gamestate" reference each other's types
#include "box.h"
#include "task.h"
#include "tool.h"

#define GRAVITY 30
#define PLAYER_SHAPE_RADIUS 800
#define TRAIL_LIFETIME 45
#define NUM_TEXS 14
#define TEX_TEAM_SHIRT 10
#define TEX_SNAKE 12
#define TEX_PEEP 13

#define T_MASK (15*16)
// 16 unused?
#define T_PLAYER 32
#define T_PEEP 48
#define T_PROJ 64

// Heirarchy of types is a mess right now.
// Presumably as more things get added, what I need will become
// more clear.
#define ST_MASK 15
// Subtypes for T_PROJ
#define ST_P_NADE 1
#define ST_P_ROCKET 2

#define FLAG_INTERACT (1<<8)

struct mover { // This is kind of just a grouping of fields; we use it for e.g. rendering
	int64_t pos[3];
	int64_t oldPos[3];
	int32_t type;
	box *b;
};

struct solid : mover {
	//int64_t vel[3];
	offset dimens;
	iquat rot, oldRot;
	// Might move this somewhere else, since not everything with a rectangular shape needs an explicit texture
	int32_t tex;

	// Would like to get rid of this, not sure I can.
	// Used b/c `staticSolids` and `dumbSolids` are different lists but have a lot of overlap.
	clone_t clone;
};

// TODO collision.cpp for T_PROJ uses the box radius, maybe just do that??? IDK
struct disc : mover {
	int64_t r;
};

#define DYNTEX_BUF_LEN 8
struct dyntex_description {
	int32_t baseTex;
	char str[DYNTEX_BUF_LEN];
};

struct dyntex_holder {
	uint32_t tex; // graphics thread reads/writes this
	dyntex_description descr;
	int refs;

	void decr();
};

struct player : solid {
	int64_t vel[3];
	int32_t inputs[3];
	// `jump` and `shoot` use the higher bits to count actions (jumps and shots),
	// which helps distinguish what should be distinct sounds.
	u8 jump, shoot, interact, deadness;
	char team;
	char loadout;
	u8 hits, hitsCooldown, hitsCount, maxHits;
	box *prox;
	dyntex_holder *skin;
	toolInst *tool;
};

struct interactable;
struct interactInfo {
	void (*action)(gamestate *gs, interactable *s, mover *src);
	// Something for rendering?
	// Something for describing what kinds of actions it accepts?
};
struct interactable : solid {
	interactInfo *info;
};

// Constellations.
// A set of solids, fixed relative to each other, that may appear multiple times (like a blueprint).
// Eventually the idea is that each instance won't always be "explicit" in the world,
// and can be "implicit" if nothing's colliding with it.

struct constelPt {
	offset o;
	iquat rot;
	offset dimens;
	int32_t tex;
};

// `constel`s are COW (copy-on-write), to reduce gamestate copy overhead.
struct constel {
	list<constelPt> points;
	int64_t r;
	int refCount;
	int serizIx;

	void incr();
	void decr();
	// Not super smart, will likely be larger than necessary.
	// Still, quick-and-easy if you don't have a custom `r`
	// to populate.
	void estimateRadius();
};

struct constelInst {
	constel *c;
	mover m;
	iquat rot, oldRot;
	// box *prox; // Will need this once it's ever implicit.
	int32_t duration;
	list<solid> solids;
	clone_t clone;
};

// Todo Could make this copy-on-write (since we never write it) to save a little effort on gamestate duplication
struct trail {
	offset origin;
	unitvec dir;
	int64_t len;
	int32_t expiry;
};

struct gamestate {
	list<player> players;
	list<constelInst*> constels;
	list<solid*> staticSolids;
	list<solid*> dumbSolids;
	list<trail> trails;
	taskInstance tasks;
	box *vb_root;
	int32_t clock;
	uint32_t seed;
	int64_t fogDist;
};


extern list<solid*> solidSerizPtrs;


extern void resetPlayer(gamestate *gs, int i);
extern void softResetPlayer(player *p);
extern void rekitPlayer(player *p);
extern void setupPlayers(gamestate *gs, int numPlayers);
extern void killPlayer(player *p);

extern void validateDimens(offset dimens);
extern void validateTex(int32_t *_tex);
extern void solidValidate(solid *s);

extern void solidPutVb(solid *s, box *guess, int duration);
extern void cpSolid(solid *t, solid *s);
extern solid* dumbSolid(gamestate *gs, box *b, offset const dimens, int32_t tex);
extern box* staticPosition(gamestate *gs, solid *s, box *b);
extern void rmSolid(gamestate *gs, solid *s);

extern constelInst* mkConstelInst(constel *c, int32_t duration);
extern void addConstelInst(gamestate *gs, constelInst *ci);
extern void deleteConstelInst(constelInst *ci);

extern void addTaskStart(gamestate *gs, int taskId, void *data);
extern void addTaskEnd(gamestate *gs, int taskId, void *data);
extern void** singletonTaskEnd(gamestate *gs, int taskId);
extern taskInstance* findTaskStart(gamestate *gs, int taskId);
extern taskInstance* findTaskEnd(gamestate *gs, int taskId);

extern void runTick(gamestate *gs);

extern gamestate* dup(gamestate *orig);
extern void prepareGamestateForLoad(gamestate *gs, char strictness);
extern void init(gamestate *gs);
extern void cleanup(gamestate *gs);
extern void coreSetup(gamestate *gs);

extern void write32(list<char> *data, int32_t v);
extern void transMover(mover *m, int32_t typeFlags);
extern void transSolid(solid *s, int32_t typeFlags);
extern void serialize(gamestate *gs, list<char> *data);
extern void deserialize(gamestate *gs, list<char> *data, char fullState);

extern void gamestate_init();
extern void gamestate_destroy();
