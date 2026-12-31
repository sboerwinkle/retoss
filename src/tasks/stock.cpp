#include "../util.h"

#include "../gamestate.h"

#include "../game_gamestate.h"
#include "../main.h"
#include "../task.h"
#include "../random.h"
#include "../graphics.h"
#include "../serialize.h"

#include "grenades.h"
#include "tdmScore.h"

#include "stock.h"

#define RESPAWN_DELAY 45
#define SPAWN_RESHUFFLE_TIME 60

#define TIMER_ALIVE 255
#define TIMER_RESPAWN 254

struct taskStock_sa {
	char team;
	uint16_t spawnIx;
};

// TODO: Take my very nice display and replace it.
//       LIVES
//        1 MARTIN
//       10 SIMON
//
//       BONUS AT:
//        4
//        3
//        2
//        1
//
//	I will also want to change the interpretation of the args...
void taskStock_draw(gamestate *gs, void *_data) {
	taskStockData *data = (taskStockData*)_data;
	// For now we draw everything character-by-character,
	// because it's easier to think about and I'm very tired.
	// Can always improve this later lol
	char s[2];
	s[1] = '\0';
	range(j, data->maxScore+1) {
		s[0] = '0' + (data->maxScore-j)%10;
		if (j == data->nextLife) {
			// TODO: default text brightness should be a constant so I can reference it here
			spriteColorAdd(0, 0.25, 0, 0);
			// Holds until the end of the row.
		}
		drawText(s, j*5, 0);
	}
	spriteColorAdd(0, 0, 0, 0);

	range(i, gs->players.num) {
		taskStockPlayer *pl = &data->players[i];
		player *p = &gs->players[i];
		char signifier = '?';
		if (p->skin && p->skin->descr.str[0]) {
			signifier = p->skin->descr.str[0];
		}

		range(j, data->maxScore+1) {
			s[0] = (j == pl->deaths) ? signifier : ' ';
			if (j == data->nextLife) {
				spriteColorAdd(0, 0.25, 0, 0);
			}
			drawText(s, j*5, (i+1)*7);
		}
		spriteColorAdd(0, 0, 0, 0);
	}

	if (!data->start) return;

	u8 next = data->start;
	range(j, data->maxScore+1) {
		s[0] = ' ';
		if (j == next) {
			next += data->step;
			s[0] = '<';
			if (j == data->nextLife) {
				spriteColorAdd(0, 0.25, 0, 0);
				defaultTextColor();
			} else {
				spriteColorMult(0.3, 0.3, 0.3, 1);
			}
		}
		drawText(s, j*5, (gs->players.num+1)*7);
	}
	spriteColorAdd(0, 0, 0, 0);
	defaultTextColor();
}

static u32 getSpawnIx(taskStockData *data, char team) {
	uint32_t numAssignments = data->spawnAssignments.num;
	rangeconst(i, numAssignments) {
		taskStock_sa &sa = data->spawnAssignments[i];
		if (sa.team == team) {
			return sa.spawnIx;
		}
	}
	// We fell out of the loop, need to pick a spawn point for the player's team.

	// A player who changes their team right as they respawn could change whether
	// a random call is needed here, so we have to be more careful about where we
	// pull our random info from. It's kind of inevitable that it could alter the
	// spawn positions of subsequent players (since it changes which spawn points
	// are taken), but we'd like it to affect as little else as possible.
	uint32_t r = splitmix32(&data->seed);

	// We don't re-use spawn points until we're forced to (because they're all assigned a team).
	// At that point we're forced to double-up, but we won't triple-up until we're forced to.
	// And etc - call each complete usage of all spawn points one "block" of assignments.
	// To efficiently pick between whatever spawns are remaining in our block,
	// we assume (and preserve) that `data->spawnAssignments` is
	// sorted by `spawnIx` *within each block*.
	// The final block may be incomplete.
	// Thus, we could have (e.g.):
	// 012313, or
	// 012301, or
	// 012323
	uint32_t numSpawns = data->spawns.num;
	int32_t spawnsTaken = numAssignments % numSpawns;

	r = r % (numSpawns - spawnsTaken);
	u32 i = numAssignments - spawnsTaken;
	while (i < numAssignments && data->spawnAssignments[i].spawnIx <= r) {
		r++;
		i++;
	}

	taskStock_sa &sa = data->spawnAssignments.ins(i);
	sa.team = team;
	sa.spawnIx = r;
	return r;
}

static void respawn(gamestate *gs, taskStockData *data, int pix) {
	data->lastSpawnTime = gs->clock;

	player *p = &gs->players[pix];
	softResetPlayer(p);

	u32 spawnIx = getSpawnIx(data, p->team);
	int64_t *spawnPos = data->spawns[spawnIx].o;

	memcpy(p->pos, spawnPos, sizeof(offset));
	// IDK if we technically need this as well, seems reasonable
	memcpy(p->oldPos, spawnPos, sizeof(offset));
}

static void handleNewPlayers(gamestate *gs, taskStockData *data) {
	while (gs->players.num > data->players.num) {
		int i = data->players.num;
		player *p = &gs->players[i];
		taskStockPlayer *pl = &data->players.add();

		// We kill them here (if they're not already dead) so the respawn
		// at the right place (not just map center...), but we don't
		// count it as a death.
		killPlayer(p);
		pl->deaths = 0;
		pl->timer = 0;
	}
}

static char step(gamestate *gs, void *_data) {
	taskStockData *data = (taskStockData*)_data;

	if (gs->clock == data->lastSpawnTime + SPAWN_RESHUFFLE_TIME) {
		data->spawnAssignments.num = 0;
	}
	if (!data->spawns.num) return 0;

	handleNewPlayers(gs, data);
	char addLife = 1;
	u32 numRespawns = 0;

	rangeconst(i, gs->players.num) {
		taskStockPlayer *pl = &data->players[i];
		player *p = &gs->players[i];

		if (p->deadness == 1) {
			if (pl->timer == TIMER_ALIVE) {
				pl->timer = 0;
				pl->deaths++;
			}
			if (pl->deaths < data->maxScore) {
				if (pl->timer >= RESPAWN_DELAY) {
					// If more distinct teams respawn at once than there are spawn points
					// (might be possible at the beginning of a large FFA match on a small map),
					// the order spawn points are assigned in matters
					// (since we don't re-use them until we're forced to).
					// So, we just flag that a respawn is needed here, and shuffle the order
					// when we go to do that actual respawns.
					pl->timer = TIMER_RESPAWN;
					numRespawns++;
				} else {
					pl->timer++;
				}
			}
		}

		if (pl->deaths < data->nextLife) addLife = 0;
	}

	while (numRespawns) {
		// We could use `gs->seed` for this (player spawns are
		// on a delay and thus very predictable), but we might
		// as well use `data->seed` since we have it anyway.
		u32 spawnMe = splitmix32(&data->seed) % numRespawns;
		numRespawns--;

		// This is maybe a little silly, but the idea is that the common case
		// is one (or maybe 2) respawns at a time, so we want to optimize for
		// that and avoid allocating a tiny one-off list just for the shuffle
		// to use. The trade-off is that spawning a bunch of people (like for
		// the start of the round) is O(n^2), but that probably matters less.
		rangeconst(i, gs->players.num) {
			if (data->players[i].timer == TIMER_RESPAWN && !spawnMe--) {
				data->players[i].timer = TIMER_ALIVE;
				respawn(gs, data, i);
				break;
			}
		}
	}

	if (addLife) {
		rangeconst(i, gs->players.num) {
			data->players[i].deaths--;
		}
		data->nextLife += data->step;
	}

	return 0;
}

static char trans(gamestate *gs, void **ptr) {
	taskStockData *&data = *(taskStockData**)ptr;
	if (seriz_reading) {
		data = new taskStockData;
		data->players.init();
		data->spawns.init();
		data->spawnAssignments.init();
	}
	trans8(&data->maxScore);
	trans8(&data->nextLife);
	trans8(&data->step);
	trans8(&data->start);
	trans32(&data->lastSpawnTime);
	trans32(&data->seed);

	transItemCount(&data->players);
	range(i, data->players.num) {
		trans8(&data->players[i].deaths);
		trans8(&data->players[i].timer);
	}

	transItemCount(&data->spawns);
	range(i, data->spawns.num) {
		transOffset(data->spawns[i].o);
	}

	transItemCount(&data->spawnAssignments);
	range(i, data->spawnAssignments.num) {
		auto &sa = data->spawnAssignments[i];
		trans8(&sa.team);
		trans16(&sa.spawnIx);
	}

	return 0;
}

static void copy(void **to, void *from) {
	// Todo:
	// `spawns` need to get moved to a separate data section (not tasks),
	// where they will be copy-on-write.
	// Plus the same for `tdmScore.cpp`.

	taskStockData *dest = new taskStockData;
	*to = dest;
	taskStockData *src = (taskStockData*)from;

	dest->maxScore = src->maxScore;
	dest->nextLife = src->nextLife;
	dest->step = src->step;
	dest->start = src->start;
	dest->lastSpawnTime = src->lastSpawnTime;
	dest->seed = src->seed;
	dest->players.init(src->players);
	dest->spawns.init(src->spawns);
	dest->spawnAssignments.init(src->spawnAssignments);
}

static void destroy(void *_data) {
	taskStockData *data = (taskStockData*)_data;
	data->players.destroy();
	data->spawns.destroy();
	data->spawnAssignments.destroy();
	delete data;
}

void taskStock_create(gamestate *gs, u8 maxScore, u8 step, u8 start) {
	taskStockData *data;
	taskInstance *existingInst;

	if (NULL != (existingInst = findTaskStart(gs, TSK_TDM))) {
		data = new taskStockData;
		addTaskStart(gs, TSK_STOCK, data);
		data->spawns.init(((tskTdmData*)existingInst->data)->spawns);
		taskTdm_destroy(gs, existingInst);
	} else if (NULL != (existingInst = findTaskStart(gs, TSK_STOCK))) {
		data = (taskStockData*)existingInst->data;
		data->players.destroy();
	} else {
		// todo: Only log if `gs==rootState`
		puts("taskStock: No existing TSK_TDM or TSK_STOCK to pull spawns from, aborting");
		return;
	}

	data->maxScore = maxScore;
	data->step = step;
	data->nextLife = data->start = start;
	if (!start) data->nextLife = 255;
	data->players.init();
	data->spawnAssignments.init();

	// We could probably leave this unset and it wouldn't matter
	data->lastSpawnTime = gs->clock;

	data->seed = splitmix32(&gs->seed);

	// Reset players and grenades, game starts immediately.
	// No fancy "get ready" text like for TDM.

	for (taskInstance *tsk = gs->tasks.next; tsk != &gs->tasks; tsk = tsk->next) {
		if (tsk->defn->id == TSK_GRENADES) {
			taskGrenades_clear2(tsk->data);
		}
	}
}

// Any impl of taskStock_destroy should be conscious of TSK_GUNGAME

void taskStock_define(taskDefn *d) {
	d->step = &step;
	d->trans = &trans;
	d->copy = &copy;
	d->destroy = &destroy;
}
