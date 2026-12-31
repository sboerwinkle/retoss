#include "../util.h"

#include "../gamestate.h"
#include "../task.h"
#include "../random.h"
#include "../graphics.h"
#include "../serialize.h"

#include "grenades.h"

#include "tdmScore.h"

// Whole space avail
static void drawPrepStartText() {
	drawTextCentered("SET YOUR /TEAM", 0);
	drawTextCentered("SHOOT SOMEONE WHEN READY", 7);
}

static void teamTextColor(u8 team) {
	// Match text colors with the colors on the snake spritesheet
	if (team == 0) {
		spriteColorMult(0.84, 0.2, 0.2, 1);
	} else {
		spriteColorMult(0.24, 0.24, 1.0, 1);
	}
}

// Whole space avail
static void drawSmallScores(u8 const scores[2]) {
	range(i, 2) {
		teamTextColor(i);
		// I don't know offhand how printf handles rounding vs truncating,
		// so a bit of math to make sure truncate/round both look correct.
		float displayScore = (3.0f * scores[i] + 1)/30;
		char text[5];
		snprintf(text, 5, "%.1f", displayScore);
		drawText(text, 0, i*7);
	}
}

#define SNAKE_BASIC 0
#define SNAKE_OHNO  1
#define SNAKE_CHOMP_1 3
// Didn't wind up drawing a separate sprite, it re-uses SNAKE_BASIC
#define SNAKE_CHOMP_2 0

// Whole space avail
static void drawSnakes(tskTdmData const *data, u8 dests[2], u8 heads[2], float interp) {
	drawSmallScores(dests);
	char text[6];
	snprintf(text, 6, "of %d", data->scoreLimit/10);
	defaultTextColor();
	drawText(text, 0, 14);

	selectTex2d(TEX_SNAKE, 40, 40);
	// Color multiple is set different for text, need to reset it for sprites.
	spriteColorMult(1, 1, 1, 1);
	// We have 5 display units per score point,
	// but 10 internal units per score point,
	// so we have to divide `scoreLimit` by 2.
	float left = (data->scoreLimit/2 + 20)/-2.0f;
	interp = (data->timer + interp) / 15;
	range(i, 2) {
		float amt = data->scores[i];
		amt += (dests[i]-amt)*interp;
		amt /= 2;
		int shift = i*10;
		float snakeY = -displayAreaBounds[1] + shift;
		// tail
		sprite2d(0, 40-shift, 10, 10, left, snakeY);
		// segments
		for (int x = 0; x < amt; x += 5) {
			sprite2d(10, 40-shift, 5, 10, left+10+x, snakeY);
		}
		// head
		float headX = 20*(heads[i] & 1) + 5;
		float headY = 10*(heads[i] & 2) + 20 - shift;
		sprite2d(headX, headY, 15, 10, left+amt+5, snakeY);
	}
}

// Leave space for `drawSnakes`
static void drawRoundWinner(char winner) {
	char text[13];
	char const * printMe;
	if (winner >= 0) {
		snprintf(text, 13, "%s SCORES!", winner ? "BLUE" : "RED");
		printMe = text;
	} else if (winner == -1) {
		printMe = "ROUND TIED";
	} else {
		printMe = "TEAMS SET";
	}
	drawTextCentered(printMe, 21);
}

// Leave space for `drawSnakes`
static void drawGameWinner(u8 winnerTeam) {
	char text[18];
	teamTextColor(winnerTeam);
	snprintf(text, 18, "%s TEAM WINS!!!", winnerTeam ? "BLUE" : "RED");
	drawTextCentered(text, 21);
}

// Leave space for `drawSnakes` and `drawRoundWinner`
static void drawPrepText() {
	drawTextCentered(">>> STARTING <<<", 28);
}

// For now, we can assume `setup2dTextDrawing` was already called,
// and that it will be called again for us when we exit.
// Conveniently, this means we can ignore it.
void taskTdm_draw(void *_data, float interp) {
	tskTdmData const *data = (tskTdmData*)_data;
	u8 state = data->state;
	if (state == TSK_TDM_ST_PREP_START) {
		drawPrepStartText();
		return;
	} else if (state == TSK_TDM_ST_PLAY) {
		drawSmallScores(data->scores);
		return;
	}
	u8 winnerTeam = !!data->winner;
	u8 dests[2];
	memcpy(dests, data->scores, sizeof(dests));
	u8 heads[2] = {SNAKE_BASIC, SNAKE_BASIC};
	if (state == TSK_TDM_ST_GROW_ANIM) {
		dests[winnerTeam] = data->animDest;
		drawRoundWinner(winnerTeam);
	} else if (state == TSK_TDM_ST_CHOMP_ANIM) {
		dests[1-winnerTeam] = data->animDest;
		heads[winnerTeam] = ((data->timer % 5) > 1) ? SNAKE_CHOMP_1 : SNAKE_CHOMP_2;
		heads[1-winnerTeam] = SNAKE_OHNO;
		drawRoundWinner(winnerTeam);
	} else if (state == TSK_TDM_ST_PREP_AGAIN) {
		// This state also handles ties and first round prep,
		// so we can't use `winnerTeam` (which assumes 0/1)
		drawRoundWinner(data->winner);
		// This state uses `animDest` as the timer destination.
		// Show the prep text for 2 seconds before the next round starts.
		if (data->timer >= data->animDest-30) {
			drawPrepText();
		}
	} else { // TSK_TDM_ST_DONE
		heads[1-winnerTeam] = SNAKE_OHNO;
		drawGameWinner(winnerTeam);
	}
	drawSnakes(data, dests, heads, interp);
}

static int32_t getSpawnPts(gamestate const *gs, tskTdmData *data) {
	int numPts = data->spawns.num;
	if (numPts < 2) return 0;

	uint32_t seed = gs->clock;
	u8 s1 = splitmix32(&seed) % numPts;
	u8 s2 = splitmix32(&seed) % (numPts-1);
	if (s2 >= s1) s2++;

	return 0x100 * s1 + s2;
}

static void handlePlay(gamestate *gs, tskTdmData *data) {
	char aliveTeam = -1;
	rangeconst(i, gs->players.num) {
		player &p = gs->players[i];
		if (p.deadness || p.team < 0 || p.team >= 2) continue;

		// First live player seen
		if (aliveTeam == -1) aliveTeam = p.team;
		// Boring
		if (aliveTeam == p.team) continue;
		// Else we have multiple teams alive, nothing to do.
		return;
	}
	if (aliveTeam == -1) {
		// Ties are declared as soon as everyone's dead. No delay.
		data->winner = -1;
		data->state = TSK_TDM_ST_PREP_AGAIN;
		data->timer = 0;
		// PREP_AGAIN uses this to know how long to wait,
		// since animated states take time and we'd like the
		// total to be consistent.
		data->animDest = 75;
	} else {
		// Looks like we have a winnner, wait a sec to see if they die.
		// Right now there's nothing more delayed than dying of a gunshot wound,
		// so we don't have to wait very long.
		data->timer++;
		if (data->timer < 15) return;
		// We know `aliveTeam` must be 0 or 1 at this point
		data->winner = aliveTeam;
		data->state = TSK_TDM_ST_GROW_ANIM;
		data->timer = 0;
		// Add 1.0 pts, animate to that score.
		data->animDest = data->scores[(u8)aliveTeam] + 10;
	}
}

static void handleGrowAnim(tskTdmData *data) {
	// 1 second spent on this anim
	data->timer++;
	if (data->timer < 15) return;

	u8 winner = !!data->winner;
	data->scores[winner] = data->animDest;
	// Okay, time to see what state is next...
	u8 loserScore = data->scores[1-winner];
	// Store scores as 8 bits because I'm coocoo.
	// This means a limit of 24 points per round,
	// because if it was 25, winner could go from
	// 24.9 -> 25.9 pts (overflows: 25.9 == 259).
	// Score diff must be in a wider type so that
	// we can represent negatives.
	int diff = (int)loserScore - data->animDest;
	if (diff > 0) {
		data->state = TSK_TDM_ST_CHOMP_ANIM;
		data->timer = 0;
		data->animDest = loserScore - (diff+1)/2;
	} else if (data->animDest >= data->scoreLimit) {
		data->state = TSK_TDM_ST_DONE;
		// No need for further data in this state
	} else {
		data->state = TSK_TDM_ST_PREP_AGAIN;
		data->timer = 0;
		// 5 sec intermission - 1 sec grow = 4 seconds here
		data->animDest = 60;
	}
}

static void handleChompAnim(tskTdmData *data) {
	// 1 second spent on this anim
	data->timer++;
	if (data->timer < 15) return;

	u8 winner = !!data->winner;
	data->scores[1-winner] = data->animDest;

	data->state = TSK_TDM_ST_PREP_AGAIN;
	data->timer = 0;
	// 5 sec intermission - 1 sec grow - 1 sec chomp = 3 seconds here
	data->animDest = 45;
}

static uint32_t rand(uint32_t input) {
	return splitmix32(&input);
}

static void spawn(gamestate *gs, int i, tskTdmData *data, int32_t spawnPts) {
	player *p = &gs->players[i];
	if (data->spawns.num < 2) return;

	softResetPlayer(p);

	char team = p->team;
	if (team < 0 || team >= 2) {
		team = 1 & rand(gs->clock + i + 1);
	}

	u8 spawn;
	// Take either first 8 bits, or next 8 bits, from `spawnPts`
	spawn = 0xFF & (spawnPts >> (team*8));
	memcpy(p->pos, data->spawns[spawn].o, sizeof(offset));
	// IDK if we technically need this as well, seems reasonable
	memcpy(p->oldPos, data->spawns[spawn].o, sizeof(offset));
}

static void beginRound(gamestate *gs, tskTdmData *data) {
	int32_t spawnPts = getSpawnPts(gs, data);
	rangeconst(i, gs->players.num) {
		if (gs->players[i].deadness < 2) {
			spawn(gs, i, data, spawnPts);
		}
	}

	data->state = TSK_TDM_ST_PLAY;
	data->timer = 0;

	for (taskInstance *tsk = gs->tasks.next; tsk != &gs->tasks; tsk = tsk->next) {
		if (tsk->defn->id == TSK_GRENADES) {
			taskGrenades_clear(tsk->data);
		}
	}
}

static void handlePrepAgain(gamestate *gs, tskTdmData *data) {
	data->timer++;
	if (data->timer < data->animDest) return;

	beginRound(gs, data);
}

static void handlePrepStart(gamestate *gs, tskTdmData *data) {
	char hasUndecided = 0;
	char hasDead = 0;
	int32_t spawnPts = getSpawnPts(gs, data);
	rangeconst(i, gs->players.num) {
		if (gs->players[i].deadness == 1) {
			spawn(gs, i, data, spawnPts);
			hasDead = 1;
		}
		char team = gs->players[i].team;
		if (team < 0 || team >= 2) hasUndecided = 1;
	}

	// This is how we know people are happy with the teams: someone gets shot
	if (hasDead && !hasUndecided) {
		data->winner = -2;
		data->state = TSK_TDM_ST_PREP_AGAIN;
		data->timer = 0;
		// 3 seconds for initial startup
		data->animDest = 45;
	}
}

static void handleDone(gamestate *gs, tskTdmData *data) {
	int32_t spawnPts = getSpawnPts(gs, data);
	rangeconst(i, gs->players.num) {
		if (gs->players[i].deadness == 1) spawn(gs, i, data, spawnPts);
	}
}

static char step(gamestate *gs, void *_data) {
	tskTdmData *data = (tskTdmData*)_data;
	// Todo If I really cared that much I could do a bounds check on `data->state` and do a lookup lol
	if (data->state == TSK_TDM_ST_PLAY) {
		handlePlay(gs, data);
	} else if (data->state == TSK_TDM_ST_GROW_ANIM) {
		handleGrowAnim(data);
	} else if (data->state == TSK_TDM_ST_CHOMP_ANIM) {
		handleChompAnim(data);
	} else if (data->state == TSK_TDM_ST_PREP_AGAIN) {
		handlePrepAgain(gs, data);
	} else if (data->state == TSK_TDM_ST_DONE) {
		handleDone(gs, data);
	} else if (data->state == TSK_TDM_ST_PREP_START) {
		handlePrepStart(gs, data);
	}
	return 0;
}

static char trans(gamestate *gs, void **ptr) {
	tskTdmData *&data = *(tskTdmData**)ptr;
	if (seriz_reading) {
		data = (tskTdmData*)malloc(sizeof(tskTdmData));
	}
	trans8(&data->scores[0]);
	trans8(&data->scores[1]);
	trans8(&data->state);
	trans8(&data->winner);
	trans8(&data->animDest);
	trans8(&data->timer);
	trans8(&data->scoreLimit);
	if (seriz_reading) {
		data->spawns.init();
	}
	transItemCount(&data->spawns);
	range(i, data->spawns.num) {
		transOffset(data->spawns[i].o);
	}
	return 0;
}

static void copy(void **to, void *from) {
	// There's no reason to be copying this data around every frame, especially `spawns`.
	// Heck, if we updated `timer` to be a destination frame # (and not an offset),
	// we'd usually not be updating anything, and the whole thing could be copy-on-write.
	// ...
	// but for now I just want to get this to work.

	tskTdmData *dest = (tskTdmData*)malloc(sizeof(tskTdmData));
	*to = dest;
	tskTdmData *src = (tskTdmData*)from;

	*dest = *src;
	dest->spawns.init(src->spawns);
}

static void destroy(void *data) {
	((tskTdmData*)data)->spawns.destroy();
	free(data);
}

tskTdmData* taskTdm_create(gamestate *gs, int maxScore) {
	if (maxScore > 24) {
		printf("Currently, greatest allowable max score is 24! Replacing %d with 24.\n", maxScore);
		maxScore = 24;
	}
	tskTdmData *data = (tskTdmData*)malloc(sizeof(tskTdmData));
	addTaskStart(gs, TSK_TDM, data);
	data->scores[0] = data->scores[1] = data->winner = data->animDest = data->timer = 0;
	data->state = TSK_TDM_ST_PREP_START;
	data->scoreLimit = maxScore * 10;
	data->spawns.init();
	return data;
}

void taskTdm_addSpawn(tskTdmData *data, offset const s) {
	memcpy(&data->spawns.add().o, s, sizeof(offset));
}

void taskTdm_spawnAll(gamestate *gs, void *_data) {
	tskTdmData *data = (tskTdmData*)_data;
	int32_t spawnPts = getSpawnPts(gs, data);
	rangeconst(i, gs->players.num) {
		if (gs->players[i].deadness < 2) spawn(gs, i, data, spawnPts);
	}
}

void taskTdm_destroy(gamestate *gs, taskInstance *ti) {
	destroy(ti->data);
	ti->prev->next = ti->next;
	ti->next->prev = ti->prev;
	delete ti;
}

void defineTask_tdmScore(taskDefn *d) {
	d->step = &step;
	d->trans = &trans;
	d->copy = &copy;
	d->destroy = &destroy;
}
