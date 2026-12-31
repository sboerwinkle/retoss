#include "util.h"

#include "gamestate.h"
#include "random.h"
#include "serialize.h"

#include "game_graphics.h"

#include "constel.h"
#include "player.h"

#include "tools/badger.h"
#include "tools/peep_anchor.h"
#include "tools/rifle.h"
#include "tools/rl.h"

list<solid*> solidSerizPtrs;

void resetPlayer(gamestate *gs, int ix) {
	player &p = gs->players[ix];

	range(i, 3) {
		p.dimens[i] = PLAYER_SHAPE_RADIUS;
		// `oldPos` should always be updated elsewhere before it is used,
		// but we still initialize it to be safe.
		p.pos[i] = p.oldPos[i] = 0;
		// This can happen after player input runs,
		// so we're responsible for a sane `oldRot`.
		p.rot[i+1] = p.oldRot[i+1] = 0;
	}
	p.rot[0] = p.oldRot[0] = FIXP;
	p.type = T_PLAYER;
	p.b = NULL;
	// Unused
	p.tex = 0;

	range(i, 3) {
		p.inputs[i] = 0;
	}
	p.team = 2;
	p.loadout = 0;
	p.hitsCount = 0;
	p.maxHits = 4;
	p.prox = gs->vb_root;
	p.skin = NULL;
	// Dummy tool so state is valid
	toolRifle_create(&p.tool, 0);

	softResetPlayer(&p);
}

void softResetPlayer(player *_p) {
	player &p = *_p;
	p.jump = 0;
	p.shoot = 0;
	p.interact = 0;
	p.deadness = 0;
	p.hits = 0;
	p.hitsCooldown = 0;
	range(i, 3) {
		p.vel[i] = 0;
	}

	rekitPlayer(_p);
}

void rekitPlayer(player *_p) {
	player &p = *_p;
	tool_destroy(p.tool);
	if (p.loadout == 2) {
		toolBadger_create(&p.tool);
	} else if (p.loadout == 1) {
		toolRl_create(&p.tool);
	} else if (p.loadout == 3) {
		toolPeepAnchor_create(&p.tool);
	} else if (p.loadout == 4) {
		toolRifle_create(&p.tool, 1);
	} else {
		toolRifle_create(&p.tool, 0);
	}
}

void setupPlayers(gamestate *gs, int numPlayers) {
	gs->players.setMaxUp(numPlayers);
	gs->players.num = numPlayers;
	range(i, gs->players.num) resetPlayer(gs, i);
}

void killPlayer(player *p) {
	p->deadness |= 1;
}

void validateDimens(offset dimens) {
	range(i, 3) {
		int64_t &size = dimens[i];
		if (size <= 0) {
			printf("Invalid size %ld!\n", size);
			size = 1'000;
		}
		// Todo: I'd have to make sure this limit still makes sense,
		//       but I think it does. Really we need `size*FIXP` to not
		//       overflow, but I think it would also be nice if that
		//       holds for mag(dimens) as well.
		if (size >= (int64_t)1<<47) {
			printf("Invalid size %ld (too big)!\n", size);
			size = (int64_t)1<<46; // This is bafflingly large
		}
	}
}

void validateTex(int32_t *_tex) {
	// `s->tex & 31` is used in drawing code in main.cpp
	int tex = *_tex & 31;
	if (tex < 0 || tex >= NUM_TEXS) {
		printf("Invalid shape texture %d!!\n", *_tex);
		*_tex = 0;
	}
}

void solidValidate(solid *s) {
	validateDimens(s->dimens);
	validateTex(&s->tex);
}

// TODO Add a version that accepts `r` so we don't have to recompute each time.
//      For many solids, we will have just removed their old box, so we already
//      know what `r` should be.
void solidPutVb(solid *s, box *guess, int duration) {
	box *tmp = velbox_alloc();
	s->b = tmp;
	memcpy(tmp->pos, s->oldPos, sizeof(tmp->pos));
	range(i, 3) tmp->vel[i] = s->pos[i] - s->oldPos[i];
	tmp->r = magUpper(s->dimens);
	tmp->end = tmp->start + duration;
	tmp->data = s;
	velbox_insert(guess, tmp);
}

static void solidUpdate(gamestate *gs, solid *s) {
	memcpy(s->oldPos, s->pos, sizeof(s->pos));
	// For stuff that doesn't spin, we could maybe just set this up after de-seriz and cloning.
	memcpy(s->oldRot, s->rot, sizeof(s->rot));

	// The only other thing we're doing is updating our velbox,
	// so if it's still live we leave it alone.
	if (vb_live(s->b)) return;
	box *old = s->b;
	box *p = old->parent;
	velbox_reclaimDead(old);
	solidPutVb(s, p, 15);
}

void cpSolid(solid *t, solid *s) {
	*t = *s;
	// Not stictly necessary - dup'd states are never the canon state,
	// but the idea is that we don't want to rely on oldPos until the
	// thing in question has ticked this frame.
	t->oldPos[0] = t->oldPos[1] = t->oldPos[2] = -1;
	// I don't care enough to reset oldRot, but the same logic applies.

	s->clone.ptr = t;
	t->b = (box*)(s->b->clone.ptr);
	t->b->data = t;
}

solid* dumbSolid(gamestate *gs, box *b, offset const dimens, int32_t tex) {
	solid *s = new solid();
	gs->dumbSolids.add(s);
	s->type = 0;
	memcpy(s->dimens, dimens, sizeof(offset));
	s->tex = tex;

	solidValidate(s);
	return s;
}

box* staticPosition(gamestate *gs, solid *s, box *b) {
	gs->staticSolids.add(s);
	// The idea is to spread out which frame various solids need to refresh on.
	// But I'm probably making that branch less predictable, is it worth it?
	solidPutVb(s, b, gs->staticSolids.num % 15 + 1);
	return s->b;
}

void rmSolid(gamestate *gs, solid *s) {
	gs->staticSolids.stableRm(s);
	gs->dumbSolids.stableRm(s);
	velbox_remove(s->b);
	delete s;
}

static void constelMoveSolids(constelInst *_ci) {
	constelInst &ci = *_ci;
	constel &c = *ci.c;
	imat rot1, rot2;
	imatFromIquat(rot1, ci.oldRot);
	imatFromIquat(rot2, ci.rot);
	rangeconst(i, ci.solids.num) {
		solid &s = ci.solids[i];
		constelPt &cp = c.points[i];

		offset o1, o2;
		imat_applySm(o1, rot1, cp.o); // TODO fix dumbass "Sm" naming
		imat_applySm(o2, rot2, cp.o);
		range(j, 3) {
			s.oldPos[j] = ci.m.oldPos[j] + o1[j];
			s.pos[j] = ci.m.pos[j] + o2[j];
		}

		iquat_mult(s.oldRot, cp.rot, ci.oldRot);
		iquat_mult(s.rot   , cp.rot, ci.rot   );
	}
}

static void constelUpdate(gamestate *gs, constelInst *_ci) {
	constelInst &ci = *_ci;
	// For my sanity, probably better if constelInst
	// always has either child solids or the aggregate mover
	// recorded in vb_root at the end of the tick.
	// Will make it simpler for e.g. camera position casting.

	// We don't want to be re-allocating `ci.solids` while it contains stuff
	// (as that would mess up the `mover*`s in `vb_tree`),
	// so it's fair to assume it has either 0 items or the same number as `c.points`.

	if (ci.solids.num) {
		constelMoveSolids(&ci);

		if (!vb_live(ci.solids[0].b)) {
			rangeconst(i, ci.solids.num) {
				box *old = ci.solids[i].b;
				box *p = old->parent;
				velbox_reclaimDead(old);
				solidPutVb(&ci.solids[i], p, ci.duration);
			}
		}
	}
}

static void cpConstelInst(constelInst *b, constelInst *a) {
	b->c = a->c;
	b->c->incr();

	b->m = a->m;
	memcpy(b->rot, a->rot, sizeof(a->rot));
	b->duration = a->duration;

	// Todo: Compiler flag to remove all these operations so
	//       that valgrind notices if stuff depends on these
	//       before initialization?
	// `oldRot` shouldn't be used until otherwise populated.
	range(i, 4) b->oldRot[i] = -1;

	b->solids.init(a->solids.num);
	b->solids.num = a->solids.num;
	rangeconst(i, a->solids.num) {
		cpSolid(&b->solids[i], &a->solids[i]);
	}

	a->clone.ptr = b;
}

constelInst* mkConstelInst(constel *c, int32_t duration) {
	constelInst *ci = (constelInst*)malloc(sizeof(constelInst));

	ci->c = c;
	c->incr();

	// Caller is expected to initialize most of ci->m, but we'll set the type here.
	// It's always 0, we don't even serialize it.
	ci->m.type = 0;

	ci->duration = duration;
	ci->solids.init();
	// For now, we don't really support constelInst's in implicit state,
	// so it's expected you'll pass this to `addConstelInst` to create the solids.

	return ci;
}

void addConstelInst(gamestate *gs, constelInst *ci) {
	constel *c = ci->c;

	ci->solids.setMaxUp(c->points.num);
	ci->solids.num = c->points.num;
	rangeconst(i, c->points.num) {
		constelPt &pt = c->points[i];
		solid &s = ci->solids[i];
		memcpy(s.dimens, pt.dimens, sizeof(offset));
		s.tex = pt.tex;
		s.type = 0;
		// Other stuff is initialized in `constelMoveSolids`, below.
	}
	constelMoveSolids(ci);

	box *p = gs->vb_root;
	rangeconst(i, ci->solids.num) {
		solidPutVb(&ci->solids[i], p, ci->duration);
		p = ci->solids[i].b->parent;
	}

	gs->constels.add(ci);
}

void deleteConstelInst(constelInst *ci) {
	ci->c->decr();
	rangeconst(i, ci->solids.num) {
		velbox_remove(ci->solids[i].b);
	}
	ci->solids.destroy();
	free(ci);
}

void addTaskStart(gamestate *gs, int taskId, void *data) {
	taskInstance *t = new taskInstance;
	t->defn = taskLookup(taskId);
	t->data = data;

	taskInstance *n = gs->tasks.next;
	while (n != &gs->tasks && n->defn->id < taskId) {
		n = n->next;
	}
	t->prev = n->prev;
	t->prev->next = t;
	t->next = n;
	n->prev = t;
}

void addTaskEnd(gamestate *gs, int taskId, void *data) {
	taskInstance *t = new taskInstance;
	t->defn = taskLookup(taskId);
	t->data = data;

	taskInstance *p = gs->tasks.prev;
	while (p != &gs->tasks && p->defn->id > taskId) {
		p = p->prev;
	}
	t->next = p->next;
	t->next->prev = t;
	t->prev = p;
	p->next = t;
}

void** singletonTaskEnd(gamestate *gs, int taskId) {
	taskInstance *p = gs->tasks.prev;
	while (p != &gs->tasks && p->defn->id > taskId) {
		p = p->prev;
	}
	if (p == &gs->tasks || p->defn->id < taskId) {
		// Didn't find any such task, create one
		taskInstance *t = new taskInstance;
		t->defn = taskLookup(taskId);
		t->data = NULL;

		t->next = p->next;
		t->next->prev = t;
		t->prev = p;
		p->next = t;
		p = t;
	}
	return &p->data;
}

taskInstance* findTaskStart(gamestate *gs, int taskId) {
	for (taskInstance *p = gs->tasks.next; ; p = p->next) {
		if (p == &gs->tasks || p->defn->id > taskId) return NULL;
		if (p->defn->id == taskId) return p;
	}
}

taskInstance* findTaskEnd(gamestate *gs, int taskId) {
	for (taskInstance *p = gs->tasks.prev; ; p = p->prev) {
		if (p == &gs->tasks || p->defn->id < taskId) return NULL;
		if (p->defn->id == taskId) return p;
	}
}

void runTick(gamestate *gs) {

	gs->clock++;
	vb_now = gs->clock;
	velbox_refresh(gs->vb_root);
	taskInstance *toDelete = NULL;

	rangeconst(i, gs->staticSolids.num) {
		solidUpdate(gs, gs->staticSolids[i]);
	}

	// TODO: Currently I'm leaning towards making all `constelUpdate`s a task (that we just always have).
	//       Just because the structure is a general concept (we'll need that once constels can become implicit),
	//       doesn't mean the logic to update them can't be a task.
	for (taskInstance *t = gs->tasks.next; t != &gs->tasks; t = t->next) {
		if (t->defn->id == TSK_RAILS) {
			(*t->defn->step)(gs, t->data);
		}
	}
	// Todo: Maybe this step is also a task, have it sit after rails?
	rangeconst(i, gs->constels.num) {
		constelUpdate(gs, gs->constels[i]);
	}
	for (taskInstance *t = gs->tasks.next; t != &gs->tasks; t = t->next) {
		if (t->defn->id == TSK_RAILS) continue;
		if ((*t->defn->step)(gs, t->data)) {
			t->prev->next = t->next;
			t->next->prev = t->prev;
			t->prev = toDelete;
			// Leave t->next intact, for loop will need it
			toDelete = t;
		}
	}

	// Todo: If I cared about efficiency here, `trails` could be a `queue`.
	while(gs->trails.num && gs->trails[0].expiry <= gs->clock) {
		gs->trails.stableRmAt(0);
	}

	while (toDelete) {
		taskInstance *t = toDelete;
		toDelete = t->prev;
		(*t->defn->destroy)(t->data);
		delete t;
	}
}

void prepareGamestateForLoad(gamestate *gs, char strictness) {
	uint32_t seed = gs->seed;
	// Shallow copy of player data.
	// We don't need all of it, but it's okay to be slow here.
	list<player> tmp;
	tmp.init(gs->players);
	rangeconst(i, tmp.num) {
		if (tmp[i].skin) tmp[i].skin->refs++;
	}

	cleanup(gs);
	// Re-initialize with valid (but empty) data
	init(gs);

	// Setup any data that might carry over (player count, teams, and skins)
	setupPlayers(gs, tmp.num);
	if (strictness < 1) {
		rangeconst(i, tmp.num) {
			gs->players[i].team = tmp[i].team;
			gs->players[i].maxHits = tmp[i].maxHits;

			gs->players[i].skin = tmp[i].skin;
			if (tmp[i].skin) tmp[i].skin->refs++;

			gs->players[i].loadout = tmp[i].loadout;
			rekitPlayer(&gs->players[i]);

			if (strictness < 0) {
				memcpy(gs->players[i].pos, tmp[i].pos, sizeof(offset));
				memcpy(gs->players[i].vel, tmp[i].vel, sizeof(offset));
				gs->players[i].deadness = tmp[i].deadness;
			}
		}
	}
	rangeconst(i, tmp.num) {
		if (tmp[i].skin) tmp[i].skin->decr();
	}
	tmp.destroy();
	gs->seed = seed;
}

static void playerDupCleanup(player *p) {
	p->prox = (box*)p->prox->clone.ptr;
	if (p->b) {
		p->b = (box*)p->b->clone.ptr;
		p->b->data = p;
	}
	range(i, 3) p->oldPos[i] = -1;
	if (p->skin) p->skin->refs++;
	// Feels like it shouldn't work, but it's fine
	tool_copy(&p->tool, p->tool);
}

static void playerDestroy(player *p) {
	if (p->skin) p->skin->decr();
	tool_destroy(p->tool);
	// Velbox heirarchy is gone by now, p->b is already dead
}

gamestate* dup(gamestate *orig) {
	gamestate *ret = (gamestate*)malloc(sizeof(gamestate));
	ret->players.init(orig->players);

	ret->vb_root = velbox_dup(orig->vb_root);
	ret->clock = orig->clock;
	ret->seed = orig->seed;
	ret->fogDist = orig->fogDist;

	ret->dumbSolids.init(orig->dumbSolids.num);
	ret->dumbSolids.num = orig->dumbSolids.num;
	rangeconst(i, ret->dumbSolids.num) {
		ret->dumbSolids[i] = new solid();
		cpSolid(ret->dumbSolids[i], orig->dumbSolids[i]);
	}

	ret->constels.init(orig->constels.num);
	ret->constels.num = orig->constels.num;
	rangeconst(i, ret->constels.num) {
		ret->constels[i] = (constelInst*)malloc(sizeof(constelInst));
		cpConstelInst(ret->constels[i], orig->constels[i]);
	}

	// Nothing special in the trail data, we can just copy it all
	ret->trails.init(orig->trails);

	// Copy tasks. These are done backwards for the same reason as `transTasks`.
	// TODO I keep having to do all these allocs,
	//      can I put them in a block somehow?
	//      Or is it even actually a problem?
	ret->tasks.data = ret->tasks.defn = NULL;
	taskInstance *s = &ret->tasks;
	for (taskInstance *t = orig->tasks.prev; t != &orig->tasks; t = t->prev) {
		taskInstance *old = s;
		s = new taskInstance;
		old->prev = s;
		s->next = old;
		s->defn = t->defn;
		(*t->defn->copy)(&s->data, t->data);
	}
	s->prev = &ret->tasks;
	ret->tasks.next = s;

	ret->staticSolids.init(orig->staticSolids.num);
	ret->staticSolids.num = orig->staticSolids.num;
	rangeconst(i, ret->staticSolids.num) {
		ret->staticSolids[i] = (solid*)orig->staticSolids[i]->clone.ptr;
	}

	rangeconst(i, ret->players.num) {
		player *p = &ret->players[i];
		playerDupCleanup(p);
	}

	return ret;
}

void init(gamestate *gs) {
	gs->players.init();
	gs->staticSolids.init();
	gs->dumbSolids.init();
	gs->trails.init();
	gs->tasks.data = gs->tasks.defn = NULL;
	gs->tasks.next = gs->tasks.prev = &gs->tasks;
	gs->vb_root = velbox_getRoot();
	gs->constels.init();

	gs->clock = 0;
	vb_now = 0;
	gs->seed = 1;
	gs->fogDist = 100'000;
}

void cleanup(gamestate *gs) {
	rangeconst(i, gs->constels.num) deleteConstelInst(gs->constels[i]);
	gs->constels.destroy();

	velbox_freeRoot(gs->vb_root);
	while (gs->tasks.next != &gs->tasks) {
		taskInstance *t = gs->tasks.next;
		gs->tasks.next = t->next;
		(*t->defn->destroy)(t->data);
		delete t;
	}
	gs->trails.destroy();
	rangeconst(i, gs->dumbSolids.num) {
		delete gs->dumbSolids[i];
	}
	gs->staticSolids.destroy();
	gs->dumbSolids.destroy();
	rangeconst(i, gs->players.num) playerDestroy(&gs->players[i]);
	gs->players.destroy();
}

void coreSetup(gamestate *gs) {
	addTaskStart(gs, TSK_DO_PLAYERS, NULL);
}

// Seriz / Deser stuff
void transMover(mover *m, int32_t typeFlags) {
	if (seriz_reading) {
		m->type = typeFlags;
	}
#ifndef NODEBUG
	else {
		if (m->type != typeFlags) {
			printf("typeFlags should be %X, but is %X\n", typeFlags, m->type);
		}
	}
#endif
	transBlock(m->pos, sizeof(m->pos));
	transWeakRef(&m->b, &boxSerizPtrs);
	if (seriz_reading) {
		// Nobody should use this value before it is otherwise populated,
		// so we don't serialize it.
		memset(m->oldPos, 0, sizeof(m->oldPos));

		// Box and Solid have ptrs to each other, but only one dir gets
		// explicitly serialized. Other has to be handled by hand during de-seriz.
		if (m->b) m->b->data = m;
	}

}

void transSolid(solid *s, int32_t typeFlags) {
	transStrongRef(s, &solidSerizPtrs);
	transMover(s, typeFlags);
	transOffset(s->dimens);
	transBlock(s->rot, sizeof(s->rot));
	trans32(&s->tex);
	if (seriz_reading) {
		// Nobody should use this value before it is otherwise populated,
		// so we don't serialize it.
		memset(s->oldRot, 0, sizeof(s->oldRot));

		// Sanity / malicious data check.
		// Doing our own serialization means we're responsible for avoiding array access issues...
		solidValidate(s);
	}
}

static void transDumbSolids(gamestate *gs) {
	transItemCount(&gs->dumbSolids);
	rangeconst(i, gs->dumbSolids.num) {
		if (seriz_reading) gs->dumbSolids[i] = new solid();
		transSolid(gs->dumbSolids[i], 0);
	}
}

static void transStaticSolids(gamestate *gs) {
	transItemCount(&gs->staticSolids);
	rangeconst(i, gs->staticSolids.num) {
		transWeakRef(&gs->staticSolids[i], &solidSerizPtrs);
	}
}

static void transConstelInst(constelInst *ci) {
	transConstel(&ci->c);

	// At the moment, `constelInst`s don't move themselves, somebody else moves them
	// (or they just stay put). This means they don't update their own `oldPos`,
	// which means we have to serialize it here. Could maybe improve this somehow?
	range(i, 3) trans64(&ci->m.pos[i]);
	range(i, 3) trans64(&ci->m.oldPos[i]);
	range(i, 4) trans32(&ci->rot[i]);
	range(i, 4) trans32(&ci->oldRot[i]);
	trans32(&ci->duration);
	if (seriz_reading) {
		ci->solids.init();
	}
	// I'm a little groggy, and not sure about this one.
	// The thing is, we don't have to transfer the solids.
	// They're defined by the constel + the mover.
	// So I could always just re-create them during deserialization.
	// Only downside is we'd have to do the velbox placement over again,
	// but that's probably well worth it. Maybe this is a smaller Todo.
	transItemCount(&ci->solids);
	rangeconst(i, ci->solids.num) transSolid(&ci->solids[i], 0);
	// We have no way to serialize a reference to a constelInst's solid right now,
	// which is related to not setting clone.idx here (wouldn't be helpful).
}

static void transAllConstelInsts(gamestate *gs) {
	transItemCount(&gs->constels);
	rangeconst(i, gs->constels.num) {
		if (seriz_reading) gs->constels[i] = (constelInst*)malloc(sizeof(constelInst));
		transConstelInst(gs->constels[i]);
		if (!seriz_reading) {
			// Will need this for the task that holds pointers to constels
			gs->constels[i]->clone.idx = i;
		}
	}

	// We've written all references to the actual `constel`s.
	// Now that we have a complete list, we can serialize them too.
	constelSerizFinalize();

	if (seriz_reading) {
		// Validation that `constelInst`s have the same # of pts as their constels
		range(i, gs->constels.num) {
			constelInst *ci = gs->constels[i];
			if (ci->solids.num && ci->solids.num != ci->c->points.num) {
				if (seriz_error()) puts("Encountered a constelInst with the wrong # of pts");
				deleteConstelInst(ci);
				gs->constels.stableRmAt(i);
				i--;
			}
		}
	}
}

static void transTrail(trail *tr) {
	transBlock(tr->origin, sizeof(tr->origin));
	transBlock(tr->dir, sizeof(tr->dir));
	trans64(&tr->len);
	trans32(&tr->expiry);
}

static void transTrails(gamestate *gs) {
	transItemCount(&gs->trails);
	rangeconst(i, gs->trails.num) {
		transTrail(&gs->trails[i]);
	}
}

static void transTasks(gamestate *gs) {
	// We do these backwards because if Task A manipulates Task B somehow,
	// probably it wants Task B to be serialized first so it can reference
	// it more easily.
	// The big example of this is "physics" vs "logic" - the logic owns
	// the solid, but the physics runs first to position it.
	if (seriz_reading) {
		while (int32_t taskId = read32()) {
			taskInstance *t = new taskInstance;
			t->defn = taskLookup(taskId-1);
			if (!t->defn) {
				if (seriz_error()) {
					printf("Bad task defn ID %d\n", taskId);
				}
				delete t;
				return;
			}
			t->next = gs->tasks.next;
			t->next->prev = t;
			t->prev = &gs->tasks;
			gs->tasks.next = t;
			if ((*t->defn->trans)(gs, &t->data)) {
				// We do the linkage first because `trans` might want to read it,
				// but if `trans` fails we have to undo the linkage.
				gs->tasks.next = t->next;
				t->next->prev = &gs->tasks;
				delete t;
				return;
			}
		}
	} else {
		for (taskInstance *t = gs->tasks.prev; t != &gs->tasks; t = t->prev) {
			write32(t->defn->id + 1);
			(*t->defn->trans)(gs, &t->data);
		}
		write32(0);
	}
}

static void transDyntexHolder(dyntex_holder *dh) {
	trans32(&dh->descr.baseTex);
	transStr(dh->descr.str, DYNTEX_BUF_LEN);
	if (seriz_reading) {
		dh->refs = 1;
		addGgcMsg(GGC_DYNTEX_NEW, dh);
	}
}

static void transPlayer(player *p) {
	transSolid(p, T_PLAYER);
	// (de)seriz happens after player inputs, so we must be explicit about oldRot
	transIquat(p->oldRot);

	range(i, 3) trans64(&p->vel[i]);
	range(i, 3) trans32(&p->inputs[i]);
	trans8(&p->jump);
	trans8(&p->shoot);
	trans8(&p->interact);
	trans8(&p->deadness);
	trans8(&p->team);
	trans8(&p->loadout);
	trans8(&p->hits);
	trans8(&p->hitsCooldown);
	trans8(&p->hitsCount);
	trans8(&p->maxHits);
	if (seriz_reading) tool_destroy(p->tool);
	tool_trans(&p->tool);

	if (seriz_reading) {
		if (p->skin) p->skin->decr();
		if (read8()) {
			p->skin = new dyntex_holder();
		} else {
			p->skin = NULL;
		}
	} else {
		write8(!!p->skin);
	}
	if (p->skin) transDyntexHolder(p->skin);
}

/* Unused
static void writeStr(list<char> *data, const char *str) {
	int len = strlen(str);
	if (len > 255) len = 255;
	data->add((unsigned char) len);
	int end = data->num + len;
	data->setMaxUp(end);
	memcpy(data->items + data->num, str, len);
	data->num = end;
}

static void readStr(const list<const char> *data, int *ix, char *dest, int limit) {
	int reportedLen = (unsigned char) read8(data, ix);
	int i = *ix;
	int avail = data->num - i;
	if (avail < reportedLen || limit - 1 < reportedLen) {
		// Don't mess around even trying to read this.
		// `avail` could be negative, e.g.
		*ix = data->num;
		*dest = '\0';
		return;
	}

	memcpy(dest, data->items + i, reportedLen);
	dest[reportedLen] = '\0';
	*ix = i + reportedLen;
}
*/

static void trans(gamestate *gs) {
	solidSerizPtrs.num = 0;
	velbox_trans(gs->vb_root);
	transDumbSolids(gs);
	transAllConstelInsts(gs);
	transTrails(gs);
	transTasks(gs);
	transStaticSolids(gs);
	trans32(&gs->clock);
	trans32(&gs->seed);
	trans64(&gs->fogDist);
}

void serialize(gamestate *gs, list<char> *data) {
	seriz_data = data;
	seriz_reading = 0;
	seriz_version = seriz_latestVersion;

	seriz_writeHeader();

	trans(gs);

	write8(gs->players.num);
	range(i, gs->players.num) {
		transPlayer(&gs->players[i]);
	}
}

void deserialize(gamestate *gs, list<char> *data, char fullState) {
	seriz_data = data;
	seriz_reading = 1;
	// This will set seriz_version and seriz_index
	// (if no error)
	if (seriz_verifyHeader()) return;

	trans(gs);

	int players = read8();
	// If there are fewer players in the game than the file, ignore extras.
	if (gs->players.num < players) players = gs->players.num;
	// If there are more  players in the game than the file, we rely on
	// `prepareGamestateForLoad` to have consistently initialized them.
	
	range(i, players) transPlayer(&gs->players[i]);
	// Maybe extra data here corresponding to extra players we don't have seated currently
}

void dyntex_holder::decr() {
	refs--;
	if (refs) return;
	addGgcMsg(GGC_DYNTEX_OLD, this);
}

void gamestate_init() {
	solidSerizPtrs.init();
}

void gamestate_destroy() {
	solidSerizPtrs.destroy();
}
