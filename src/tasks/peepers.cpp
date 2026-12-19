#include <math.h>
#include "../util.h"

#include "../matrix.h"
#include "../gamestate.h"

#include "../collision.h"
#include "../game_gamestate.h"
#include "../graphics.h"
#include "../player.h"
#include "../serialize.h"
#include "../task.h"

#include "peepers.h"

#define RADIUS 800
#define LAUNCH 800
// How many might be added during forward simulation?
// Controls the padding on list allocations.
// Exceeding this will mean a re-allocation.
#define PEEPER_COUNT_PAD 5
#define ACCEL 20

// TODO Peepers can probably coast along for several frames at a time while idle,
//      which means their physics can avoid continuous re-checks in that state
//      (just check the box's list of actual intersects)

// todo: is this common enough to do something with?
static void putVb(taskPeeper *peep, box *guess) {
	box *tmp = velbox_alloc();
	peep->b = tmp;
	memcpy(tmp->pos, peep->oldPos, sizeof(tmp->pos));
	range(i, 3) tmp->vel[i] = peep->pos[i] - peep->oldPos[i];
	tmp->r = RADIUS;
	tmp->end = tmp->start + 1;
	tmp->data = peep;
	velbox_insert(guess, tmp);
}

static void hitPlayer(gamestate *gs, taskPeeper *peep, mover *p2) {
	player* p = (player*)p2;
	player_hit(gs, gs->clock+1, p, 3);
	offset l;
	range(i, 3) l[i] = peep->pos[i] - p->pos[i];
	// Probably overkill but oh well
	int64_t m = mag(l);
	range(i, 3) p->vel[i] += LAUNCH * l[i] / m;
}

static void peeperBrain(gamestate *gs, taskPeeper *peep);

static char peeperPhysics(gamestate *gs, taskPeeper *peep, list<mover*> *_toCheck);

static char step(gamestate *gs, void *_data) {
	taskPeeperData *data = (taskPeeperData*)_data;
	list<taskPeeper> &l = data->l;

	list<mover*> toCheck;
	toCheck.init();
	range(i, l.num) {
		taskPeeper *peep = &l[i];
		peeperBrain(gs, peep);
		if (peeperPhysics(gs, peep, &toCheck)) {
			l.quickRmAt(i);
			if (i < l.num) {
				// Last item was moved into *peep
				peep->b->data = peep;
			}
			i--;
		}
	}
	toCheck.destroy();

	range(i, l.num) {
		taskPeeper *peep = &l[i];
		// A prospective parent got stored in `peep->b` during `peeperPhysics`.
		putVb(peep, peep->b);
	}

	return !l.num;
}

// Originally based on player physics
static char physLe(mover* const &a, mover* const &b) {
	int32_t aPl = a->type & T_PLAYER;
	int32_t bPl = b->type & T_PLAYER;
	if (aPl != bPl) return !!aPl;
	return a->pos[2] >= b->pos[2];
}

static void peeperBrain(gamestate *gs, taskPeeper *peep) {
	player *p = &gs->players[0];
	offset pos;
	offset vel;
	// We have to use `oldPos`, since the peeper hasn't positioned itself yet :(
	// Could also do it after physics, I guess that would be fine.
	range(i, 3) {
		pos[i] = p->oldPos[i] - peep->oldPos[i];
		// player gumminess means p->vel will be weird, don't use it directly.
		vel[i] = p->pos[i] - p->oldPos[i] - peep->vel[i];
	}
	int64_t dist = mag(pos);
	unitvec dir;
	range(i, 3) dir[i] = pos[i]*FIXP/dist;
	int64_t spd = dot(vel, dir);
	// t^2 - spd*t - dist = 0
	// t = spd/2 +- sqrt(spd^2 + 4*dist)/2
	//   = spd/2 +- sqrt((spd/2)^2 + dist)
	// That only works if accel == 2 (a/2*t^2 == t^2),
	// so we scale stuff:
	dist = dist*2/ACCEL;
	spd = spd/ACCEL;
	int64_t t;
	if (spd < (1<<25) && dist < (1L<<50)) {
		t = spd + sqrt(spd*spd+dist);
	} else {
		t = spd*2 >= 0 ? spd*2 : 0;
	}
	// Figure out where we're expected to be at the (approximate) time of impact,
	// and aim there.
	range(i, 3) pos[i] += t*vel[i];
	dist = mag(pos);
	range(i, 3) peep->vel[i] += pos[i]*ACCEL/dist;
}

static char peeperPhysics(gamestate *gs, taskPeeper *peep, list<mover*> *_toCheck) {
	list<mover*> &toCheck = *_toCheck;

	memcpy(peep->oldPos, peep->pos, sizeof(offset));
	range(i, 3) {
		peep->pos[i] += peep->vel[i];
	}
	box *parent = peep->b->parent;
	// 1-frame boxes, so it must be dead
	velbox_reclaimDead(peep->b);

	if (peep->hp <= 0) return 1;

	offset dest;
	// TODO uhhhhh do I need to have this in `pos` until the very end? Or not?
	memcpy(dest, peep->pos, sizeof(dest));
	unitvec forceDir;
	offset contactVel;
	int32_t time; // unused

	toCheck.num = 0;
	// TODO these guys are expected to move quite fast,
	//      and will maintain what they consider to be "stationary",
	//      so can use that relative velocity in the query radius here.
	peep->b = velbox_query(parent, peep->oldPos, peep->vel, 3*RADIUS, &toCheck);
	// TODO Do I need this? Do I want this or care?
	toCheck.qsort(physLe);

	rangeconst(iter, toCheck.num) {
		mover *other = toCheck[iter];
		int32_t type = other->type & T_MASK;
		if (type == T_PROJ) {
			// Don't collide with rockets or grenades
			continue;
		}
		if (type == T_PEEP) {
			// For now, no peep-peep collisions
			continue;
		}
		if (type && type != T_PLAYER) {
			printf("tasks/peepers: bad type 0x%X\n", type);
			continue;
		}
		solid *s = (solid*) other;

		int64_t dist = collide_check(peep->oldPos, dest, RADIUS, s, forceDir, contactVel, &time);
		if (!dist) continue;
		range(i, 3) contactVel[i] += peep->vel[i];
		range(i, 3) dest[i] += forceDir[i] * dist / FIXP;
		if (type == T_PLAYER && peep->team != ((player*)other)->team) {
			hitPlayer(gs, peep, other);
			peep->hp = 0;
			// Mostly the break here is to prevent hitting multiple players in edge cases.
			// It will probably affect the velocity of death particles once I add those.
			break;
		}
		int64_t normalForce = -dot(contactVel, forceDir);
		if (normalForce <= 0) continue;
		// Not sure how physically realistic this is.
		// It's also completely different from how grenades bounce
		// (which is exponential decay, not linear).
		// I'm just doing it this way b/c I want to lol
		if (normalForce > 200) normalForce += normalForce - 200;
		range(i, 3) peep->vel[i] += normalForce * forceDir[i] / FIXP;
		// Not sure if I want any sort of friction, for now I just don't do it.
	}

	memcpy(peep->pos, dest, sizeof(dest));

	// The only way to kill us since the last time we checked sets hp to exactly 0
	return !peep->hp;
}

static char trans(gamestate *gs, void **ptr) {
	if (seriz_reading) *ptr = new taskPeeperData;
	taskPeeperData *data = (taskPeeperData*)*ptr;
	if (seriz_reading) data->l.init();

	transItemCount(&data->l);
	rangeconst(i, data->l.num) {
		taskPeeper *peep = &data->l[i];
		transMover(peep, T_PEEP);
		transOffset(peep->vel);
		trans8(&peep->team);
		trans8(&peep->hp);
	}

	return 0;
}

static void copy(void **_to, void *_from) {
	taskPeeperData *from = (taskPeeperData*)_from;
	taskPeeperData *to = new taskPeeperData;
	*_to = to;

	to->l.init(from->l.num + PEEPER_COUNT_PAD);
	to->l.addAll(&from->l);

	rangeconst(i, to->l.num) {
		taskPeeper* peep = &to->l[i];
		peep->b = (box*)peep->b->clone.ptr;
		peep->b->data = peep;
	}
}

static void destroy(void *_data) {
	taskPeeperData *data = (taskPeeperData*)_data;

	// No need to clean up our boxes.
	// During a game cleanup the velbox heirarchy will already be torn down,
	// and we only explicitly request a destroy after all peepers are gone.

	data->l.destroy();
	delete data;
}

// This stuff mostly just copied from grenades. Maybe needs cleanup.
void taskPeepers_clear(void *_data) {
	taskPeeperData *data = (taskPeeperData*)_data;
	list<taskPeeper> &l = data->l;
	range(i, l.num) {
		velbox_reclaimDead(l[i].b);
	}
	l.num = 0;
}
void taskPeepers_clear2(void *_data) {
	taskPeeperData *data = (taskPeeperData*)_data;
	list<taskPeeper> &l = data->l;
	range(i, l.num) {
		velbox_remove(l[i].b);
	}
	l.num = 0;
}

extern void taskPeepers_hit(mover *m, int dmg) {
	((taskPeeper*)m)->hp -= dmg;
}

static void draw(void *_data, int32_t now) {
	taskPeeperData *data = (taskPeeperData*)_data;
	int64_t r = RADIUS;
	range(i, data->l.num) {
		taskPeeper *peep = &data->l[i];
		tint(1, 0, 0, 0.6*(4-peep->hp)/3);
		drawBillboard(peep->oldPos, peep->pos, TEX_PEEP, 0.0/64, 48.0/64, 16.0/64, r);
	}
	tint(0,0,0,0);

	// Iris smaller than eyeball
	r/=2;

	// Not sure if re-looping this data (bad memory access pattern)
	// is worth saving the extra GL Uniform writes. Oh well.
	selectPaneSprite(TEX_PEEP, 0.0/64, 32.0/64, 16.0/64, r);
	// Eventually they will actually look different directions lol
	float facing[3] = {1, 0, 0};
	offset p1, p2;
	range(i, data->l.num) {
		taskPeeper *peep = &data->l[i];
		// Doing this math twice is inefficient, could maybe add an offset to `drawPane` if this is a common pattern.
		range(j, 3) {
			p1[j] = peep->oldPos[j] + (int64_t)(facing[j]*RADIUS);
			p2[j] = peep->pos[j]    + (int64_t)(facing[j]*RADIUS);
		}
		drawPane(p1, p2, facing, r);
	}

	resetAfterBillboards();
}

void taskPeepers_add(gamestate *gs, offset p1, offset vel, box *parent, char team) {
	void **tmp = singletonTaskEnd(gs, TSK_PEEPERS);
	taskPeeperData *tsk;
	if (*tmp == NULL) {
		*tmp = tsk = new taskPeeperData;
		tsk->l.init(PEEPER_COUNT_PAD);
	} else {
		tsk = (taskPeeperData*)*tmp;
	}
	list<taskPeeper> &l = tsk->l;
	char moved = (l.num == l.max);
	taskPeeper *peep = &tsk->l.add();
	// I may think of a better way to do this eventually
	if (moved) {
		rangeconst(i, l.num - 1) {
			l[i].b->data = &l[i];
		}
	}

	range(i, 3) {
		peep->oldPos[i] = -1;
	}
	memcpy(peep->pos, p1, sizeof(offset));
	memcpy(peep->vel, vel, sizeof(offset));

	peep->type = T_PEEP;
	peep->team = team;
	peep->hp = 4;

	// a dead box with the right parent
	peep->b = velbox_alloc();
	peep->b->parent = parent;
}

void taskPeepers_define(taskDefn *d) {
	d->step = &step;
	d->trans = &trans;
	d->copy = &copy;
	d->destroy = &destroy;
	d->draw = &draw;
}
