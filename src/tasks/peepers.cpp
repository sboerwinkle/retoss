#include <math.h>
#include "../util.h"
#include "../gamestate.h"
#include "../random.h"

#include "../bcast.h"
#include "../collision.h"
#include "../game_gamestate.h"
#include "../graphics.h"
#include "../player.h"
#include "../serialize.h"
#include "../task.h"

#include "peepers.h"

#define RADIUS 800
#define LAUNCH 800
#define MAX_HP 3
// How many might be added during forward simulation?
// Controls the padding on list allocations.
// Exceeding this will mean a re-allocation.
#define PEEPER_COUNT_PAD 5
#define ACCEL 20

static const int32_t SK_RAND_LIMIT=7;
static const int32_t SK_LIMIT=4;
// Basically a velocity??
static const int32_t SK_THRESH=400;
static const int32_t SK_HORIZ=80;
static const int32_t SK_RETURN_TIME=90;

static u16 soundIdCounter = 0;

// Used for debug testing
//int32_t bumpx=300'000, bumpv=1'000;

// Peeper vision range is comically large, but not too too big (compared to int64_t)
// so that the `bcast` functions don't get cranky.
#define VISION 2'000'000'000

#define IDLE_SK_TIME 4
#define IDLE_RECHECK_ITERS 4
// Idle recheck time will be the product of those two ("iters" = iterations of IDLE_SK_TIME)
#define ACTIVE_RECHECK_TIME 3

#define TARGET_RECHECK_TIME 15

static u32 getSoundId() {
	// We use the fact that the low bits vary between peepers
	// to make sure they don't refresh sounds all at once
	return SND_ID_PEEPER + (soundIdCounter++);
}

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
		memcpy(peep->oldPos, peep->pos, sizeof(offset));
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

static void setTargetParams(taskPeeper *peep, player *p) {
	memcpy(peep->targetPos, p->oldPos, sizeof(offset));
	// player gumminess means p->vel will be weird, don't use it directly.
	range(i, 3) peep->targetVel[i] = p->pos[i] - p->oldPos[i];
}

static mover* scanSingle(box *scanParent, taskPeeper *peep, unitvec const dir, fraction *time) {
	bcast_start(scanParent, dir, peep->oldPos);
	mover *result;
	do {
		result = bcast(time, dir, peep->oldPos);
	} while (
		result
		&& (
			// Peeps can see thru rockets
			(result->type & T_MASK) == T_PROJ
			// Peeps can see through other peeps (this also handles the see-thru-self exception).
			// This because not all peeps may have an active velbox at this point, so if they were
			// opaque to each other it might be a little weird.
			|| (result->type & T_MASK) == T_PEEP
		)
	);

	return result;
}

static char validTarget(taskPeeper *peep, mover *m) {
	return m && (m->type & T_MASK) == T_PLAYER && ((player*)m)->team != peep->team;
}

static void targetScan(gamestate *gs, taskPeeper *peep) {
	box *scanParent = velbox_findParent(peep->b->parent, peep->oldPos, peep->vel, VISION);
	fraction best = {.numer=VISION, .denom=FIXP};
	fraction test;
	player *bestTarget = NULL;
	range(ix, gs->players.num) {
		player *p = &gs->players[ix];
		if (p->deadness || p->team == peep->team) continue;
		offset dx;
		range(i, 3) dx[i] = p->oldPos[i] - peep->oldPos[i];
		unitvec dir;
		getUnitvec(dir, dx);

		// In weird situations this could be != p
		mover *result = scanSingle(scanParent, peep, dir, &test);
		if (validTarget(peep, result) && test.lt(best)) {
			best = test;
			bestTarget = (player*)result;
		}
	}

	if (bestTarget) {
		peep->target = 1;
		setTargetParams(peep, bestTarget);
	}
}

// Originally based on player physics
static char physLe(mover* const &a, mover* const &b) {
	int32_t aPl = a->type & T_PLAYER;
	int32_t bPl = b->type & T_PLAYER;
	if (aPl != bPl) return !!aPl;
	return a->pos[2] >= b->pos[2];
}

static void peepSeek(gamestate *gs, taskPeeper *peep) {
	peep->actCooldown++;

	offset pos;
	range(i, 3) {
		pos[i] = peep->targetPos[i] + peep->targetVel[i]*peep->actCooldown - peep->oldPos[i];
	}

	if (peep->actCooldown >= ACTIVE_RECHECK_TIME) {
		peep->actCooldown = 0;

		unitvec dir;
		getUnitvec(dir, pos);
		box *scanParent = velbox_findParent(peep->b->parent, peep->oldPos, peep->vel, VISION);
		// Todo stop calling this `time`, it's a weird distance dammit
		fraction time;
		mover *subj = scanSingle(scanParent, peep, dir, &time);
		if (time.numer*FIXP >= VISION*time.denom) subj = NULL;

		if (validTarget(peep, subj)) {
			setTargetParams(peep, (player*)subj);
			// We calculated `pos` once earlier for aiming,
			// but we know better values now.
			range(i, 3) pos[i] = peep->targetPos[i] - peep->oldPos[i];
		} else {
			// Set stationkeeping params to whatever we saw instead,
			// maybe the player is nearby.
			// (This could also be way in the distance if the player
			//  juked us instead of hiding,  but oh well!)
			// `scanSingle` doesn't return T_PEEP or T_PROJ,
			// so we just have to rule out `T_PLAYER`.
			// (could still have failed `validTarget` if on our team)
			if (subj && (subj->type & T_MASK) != T_PLAYER) {
				peep->zeroTime = gs->clock;
				range(i, 3) {
					peep->zeroVel[i] = subj->pos[i] - subj->oldPos[i];
					peep->zeroPos0[i] = peep->oldPos[i] + dir[i] * time.numer / time.denom;
				}
			}
			peep->target = -1;
			// When we switch to stationkeeping,
			// the interpretation of `peep->accel` changes,
			// effectively dividing our active thrust by IDLE_SK_TIME.
			// This is fine, given the context of what's going on!
			// In seek mode, we replace `peep->accel` each frame,
			// so the reverse isn't a problem.
			return;
		}
	}

	offset vel;
	range(i, 3) {
		vel[i] = peep->targetVel[i] - peep->vel[i];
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
	if (spd < (1<<25) && dist < (((int64_t)1L)<<50)) {
		t = spd + sqrt(spd*spd+dist);
	} else {
		t = spd*2 >= 0 ? spd*2 : 0;
	}
	// Figure out where we're expected to be at the (approximate) time of impact,
	// and aim there.
	range(i, 3) peep->accel[i] = pos[i] + t*vel[i];

	bound64(peep->accel, ACCEL);
	range(i, 3) peep->vel[i] += peep->accel[i];
}

static void stationkeep(gamestate *gs, taskPeeper *peep) {
	peep->actCooldown += IDLE_RECHECK_ITERS;
	if (peep->actCooldown < IDLE_SK_TIME * IDLE_RECHECK_ITERS) return;
	// We get to this point exactly once every IDLE_SK_TIME steps while idling.
	peep->actCooldown -= (IDLE_SK_TIME * IDLE_RECHECK_ITERS) - 1;

	if (peep->actCooldown >= IDLE_RECHECK_ITERS) {
		peep->actCooldown = 0;
		// This might set peep->target,
		// but we'll still to stationkeeping for one more step.
		// That's fine.
		targetScan(gs, peep);
	}

	offset predPos, predVel;
	range(i, 3) {
		predPos[i] = peep->oldPos[i] + SK_HORIZ*peep->vel[i] + IDLE_SK_TIME * peep->accel[i] * (SK_HORIZ/IDLE_SK_TIME) * (SK_HORIZ/IDLE_SK_TIME + 1) / 2 - peep->zeroPos0[i] - (gs->clock - peep->zeroTime + SK_HORIZ)*peep->zeroVel[i];
		predVel[i] = peep->vel[i] + (SK_HORIZ/IDLE_SK_TIME)*peep->accel[i] - peep->zeroVel[i];
	}

	offset err;
	range(i, 3) {
		err[i] = (predPos[i] / -SK_RETURN_TIME - predVel[i]);
	}
	unitvec errDir;
	int64_t m = getUnitvec(errDir, err);
	if (m > SK_THRESH) {
		range(i, 3) {
			peep->accel[i] += SK_LIMIT * errDir[i] / FIXP;
		}
	}


	offset perturbation;
	int32_t result = randBallPt(&peep->seed, perturbation, SK_RAND_LIMIT);
	if (result >= 0) {
		range(i, 3) peep->accel[i] += perturbation[i];
	}

	// We let peepers save the accleration for bursts here.
	// Means we can be more expressive with our SK vectors
	// (since they have overall larger magnitudes),
	// and may in the future also support a small
	// optimization for collision-checking.
	bound64(peep->accel, ACCEL*IDLE_SK_TIME);
	range(i, 3) peep->vel[i] += peep->accel[i];
}

static void peeperBrain(gamestate *gs, taskPeeper *peep) {
	// TODO: After reworking some stuff, `peep->target` is basically a boolean.
	//       Fix name, cleanup, etc
	if (peep->target == -1) {
		stationkeep(gs, peep);
	} else {
		peepSeek(gs, peep);
	}
}

static char peeperPhysics(gamestate *gs, taskPeeper *peep, list<mover*> *_toCheck) {
	list<mover*> &toCheck = *_toCheck;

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
		if (type != T_PLAYER) {
			// We hit a solid thing, set new SK parameters to hover a little distance off the surface.
			peep->zeroTime = gs->clock+1;
			range(i, 3) {
				peep->zeroPos0[i] = dest[i] + forceDir[i] * 2000 / FIXP;
				// We don't use `contactVel` here because it might be spinning,
				// and we don't want to go flying off.
				peep->zeroVel[i] = other->pos[i] - other->oldPos[i];
			}
		}
		// Not sure how physically realistic this is.
		// It's also completely different from how grenades bounce
		// (which is exponential decay, not linear).
		// I'm just doing it this way b/c I want to lol
		// Update: "realism" out the door, hunting peepers suppress bounciness by force of will
		if (peep->target == -1 && normalForce > 200) normalForce += normalForce - 200;
		range(i, 3) peep->vel[i] += normalForce * forceDir[i] / FIXP;
		// Not sure if I want any sort of friction, for now I just don't do it.
	}

	memcpy(peep->pos, dest, sizeof(dest));

	// The only way to kill us (since the last time we checked) sets hp to exactly 0
	if (!peep->hp) return 1;

	// Every 4th frame we need to start the new SND_TONE (they last 4 frames, not counting fade out/in)
	// Mix the clock with soundId so they don't all renew at once
	if (!((gs->clock + peep->unsynced_soundId) & 3)) {
		// Nothing gamestate-altering can happen in here! Depends on unsynced value!

		// We just want to cycle through 16 soundIds (= approx 4 seconds, plenty of time),
		// and conveniently the bit we'd overflow into is not set for SND_PEEPER
		// (actually, the whole nibble)
		peep->unsynced_soundId = (peep->unsynced_soundId + 0x1'0000) & ~0x00F0'0000;
		addSound(gs->clock, peep->oldPos, peep->vel, peep->unsynced_soundId, SND_TONE);
	}

	return 0;
}
static_assert((SND_ID_PEEPER & 0xF0'0000) == 0, "SND_ID_PEEPER should have those bits cleared, we assume they're off");

static char trans(gamestate *gs, void **ptr) {
	if (seriz_reading) *ptr = new taskPeeperData;
	taskPeeperData *data = (taskPeeperData*)*ptr;
	if (seriz_reading) data->l.init();

	transItemCount(&data->l);
	rangeconst(i, data->l.num) {
		taskPeeper *peep = &data->l[i];
		transMover(peep, T_PEEP);
		transOffset(peep->vel);
		transOffset(peep->zeroPos0);
		transOffset(peep->zeroVel);
		trans32(&peep->zeroTime);
		trans8(&peep->team);
		trans8(&peep->hp);
		trans8(&peep->target);
		trans8(&peep->actCooldown);
		transOffset(peep->accel);
		trans32(&peep->seed);
		if (peep->target != -1) {
			transOffset(peep->targetPos);
			transOffset(peep->targetVel);
		}
		if (seriz_reading) {
			peep->unsynced_soundId = getSoundId();
		}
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
	/*
	m->pos[0] += bumpx;
	((taskPeeper*)m)->vel[0] = 0;
	((taskPeeper*)m)->vel[1] = bumpv;
	((taskPeeper*)m)->vel[2] = 0;
	*/
	((taskPeeper*)m)->hp -= dmg;
}

static void draw(void *_data, int32_t now) {
	taskPeeperData *data = (taskPeeperData*)_data;
	float facing[3];
	offset p1, p2;

	range(i, data->l.num) {
		taskPeeper *peep = &data->l[i];
		tint(1, 0, 0, 0.6*(MAX_HP-peep->hp)/(MAX_HP-1));
		drawBillboard(peep->oldPos, peep->pos, TEX_PEEP, 0.0/64, 48.0/64, 16.0/64, RADIUS);
		tint(0,0,0,0);

		float spritesheetY = peep->target == -1 ? 32.0/64 : 16.0/64;
		selectPaneSprite(TEX_PEEP, 0.0/64, spritesheetY, 16.0/64, RADIUS/2);

		// Type conversion here
		range(j, 3) facing[j] = peep->accel[j];
		norm_zeroSafe(facing);

		// Doing this math twice is inefficient, could maybe add an offset to `drawPane` if this is a common pattern.
		range(j, 3) {
			p1[j] = peep->oldPos[j] + (int64_t)(facing[j]*RADIUS);
			p2[j] = peep->pos[j]    + (int64_t)(facing[j]*RADIUS);
		}
		drawPane(p1, p2, facing, RADIUS/2);
	}

	resetAfterBillboards();
}

// Called during a tick before `tasks/peepers`.
void taskPeepers_add(gamestate *gs, offset p0, offset vel, box *parent, char team) {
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
	// Since we assume `tasks/peepers` is still yet to run,
	// we put `p0` in the `pos1` slot, and it will get moved.
	memcpy(peep->pos, p0, sizeof(offset));
	peep->type = T_PEEP;

	memcpy(peep->vel, vel, sizeof(offset));
	memset(peep->accel, 0, sizeof(offset));

	memcpy(peep->zeroPos0, p0, sizeof(offset));
	memcpy(peep->zeroVel, vel, sizeof(offset));
	peep->zeroTime = gs->clock;

	peep->team = team;
	peep->hp = MAX_HP;
	peep->target = -1;
	peep->seed = splitmix32(&gs->seed);
	peep->actCooldown = splitmix32(&peep->seed) % (IDLE_SK_TIME * IDLE_RECHECK_ITERS);

	peep->unsynced_soundId = getSoundId();

	// a dead box with the right parent
	peep->b = velbox_alloc();
	peep->b->parent = parent;
}

extern void taskPeepers_wave(gamestate *gs, offset const origin, int num) {
	static const int64_t R_OUTER = 100'000;
	static const int64_t R_INNER = 10'000;
	static const int64_t SIZE = R_OUTER - R_INNER;
	offset vel = {0};
	box *parent = velbox_findParent(gs->vb_root, origin, vel, R_OUTER);
	while (num-- > 0) {
		// To reduce the number of times we have to sample,
		// we start with a sphere and then push all sampled points out by R_INNER
		// to get the "thick dome" shape we want.
		// I realized that this will mess with the density, but having a lower density
		// on the inner portion of the dome is probably desirable anyway!
		offset d = {0};
		int count = 0;
		while (randBallPt(&gs->seed, d, SIZE) < 0 && count++ < 100);
		// Mirror bottom half of sphere up, to get our dome
		d[2] = labs(d[2]);

		int64_t m = mag(d);
		if (!m) {
			m = 1;
			d[0] = 1;
		}
		range(i, 3) d[i] += R_INNER*d[i]/m + origin[i];

		taskPeepers_add(gs, d, vel, parent, -2);
	}
}

void taskPeepers_define(taskDefn *d) {
	d->step = &step;
	d->trans = &trans;
	d->copy = &copy;
	d->destroy = &destroy;
	d->draw = &draw;
}
