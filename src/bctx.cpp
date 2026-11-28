#include <math.h>

#include "list.h"
#include "matrix.h"

#include "gamestate.h"
#include "constel.h"
#include "tasks/rails.h"

#include "bctx.h"

buildCtx bctx;

void buildCtx::reset(gamestate *gs2) {
	gs = gs2;
	prevBox = gs->vb_root;
	transformStack.num = 0;

	transf.rot[0] = FIXP;
	range(i, 3) {
		transf.pos[i] = 0;
		transf.posPending[i] = 0;
		transf.rot[i+1] = 0;
	}
	transf.scale = 1000; // TODO make this a constant somewhere
	transf.hasPosPending = 0;

	selecting = 0;
}

void buildCtx::complete() {
	gs = NULL;
}

void buildCtx::push() {
	transformStack.add(transf);
}

void buildCtx::pop() {
	if (!transformStack.num) {
		puts("Illegal buildCtx.pop()!");
		return;
	}
	transformStack.num--;
	transf = transformStack[transformStack.num];
}

void buildCtx::peek() {
	if (!transformStack.num) {
		puts("Illegal buildCtx.peek()!");
		return;
	}
	transf = transformStack[transformStack.num-1];
}

void buildCtx::pos(int64_t x, int64_t y, int64_t z) {
	offset tmp = {x, y, z};
	pos(tmp);
}

void buildCtx::pos(int64_t scale, offset const v) {
	offset v2;
	range(i, 3) v2[i] = scale * v[i];
	pos(v2);
}

void buildCtx::pos(offset const v) {
	transf.hasPosPending = 1;
	range(i, 3) transf.posPending[i] += v[i];
}

void buildCtx::finalizeTranslate() {
	if (!transf.hasPosPending) return;
	transf.hasPosPending = 0;
	range(i, 3) transf.posPending[i] = transf.scale * transf.posPending[i] / 1000;
	offset v;
	iquat_applySm(v, transf.rot, transf.posPending);
	range(i, 3) transf.pos[i] += v[i];
	range(i, 3) transf.posPending[i] = 0;
}

void buildCtx::rotQuat(iquat const r) {
	finalizeTranslate();
	iquat tmp;
	iquat_mult_slower(tmp, r, transf.rot);
	memcpy(transf.rot, tmp, sizeof(tmp));
	iquat_norm(transf.rot);
}

// Note that this doesn't normalize the quat, it's probably fine.
void toQuat(iquat out, int32_t const rotParams[3]) {
	int32_t yawSin   = rotParams[0];
	int32_t pitchSin = rotParams[1];
	int32_t rollSin  = rotParams[2];
	if (
		yawSin > FIXP ||
		yawSin < -FIXP ||
		pitchSin > FIXP ||
		pitchSin < -FIXP ||
		rollSin > FIXP ||
		rollSin < -FIXP
	) {
		// TODO: Put this in a `#ifndef NODEBUG` and `exit(1)`
		//       once we have better validations other places
		puts("Bad yaw/pitch/roll to `rot()`");
		return;
	}
	// These "Sin" values are the sine (* FIXP) of half the rotation angle.
	// We will need the cosine as well.
	// This works fine so long as our rotations are always within +/- 180 deg,
	// which means we're using the sine/cosine of something within +/- 90 deg
	// (where the cosine is always positive)

	// I don't want to do trig here, since level generation should (ideally) work the same
	// across clients. I don't trust all computers to do trig exactly the same.
	// However, I feel more comfortable about them finding the correct square root of an integer
	// (at least, after truncation to an integer), so we do compute the cosines here.
	// Note that I don't actually *know* if trig is bad and sqrt is good lol
	int32_t yawCos   = sqrt(FIXP*FIXP-yawSin*yawSin);
	int32_t pitchCos = sqrt(FIXP*FIXP-pitchSin*pitchSin);
	int32_t rollCos  = sqrt(FIXP*FIXP-rollSin*rollSin);

	iquat b,c;

	out[0] = yawCos;
	out[1] = 0;
	out[2] = 0;
	out[3] = yawSin;

	b[0] = pitchCos;
	b[1] = pitchSin;
	b[2] = 0;
	b[3] = 0;

	iquat_mult(c, b, out);
	// `c` is now the result of composing the first 2 rotations,
	// but we still have one more to compose.
	// We can re-use `out` and `b` now, however.

	b[0] = rollCos;
	b[1] = 0;
	b[2] = rollSin;
	//b[3] still 0

	iquat_mult(out, b, c);
}

void buildCtx::rot(int32_t const rotParams[3]) {
	iquat a;
	toQuat(a, rotParams);
	rotQuat(a);
}

void buildCtx::scale(int32_t scale) {
	finalizeTranslate();
	// This 1000 is pretty arbitrary, maybe I'll change it later?
	// We use FIXP for 'precise' math, but this is more human-readable
	// (for level design)
	transf.scale = transf.scale*scale/1000;
}

void buildCtx::resel() {
	while (gs->selection.num) {
		rmSolid(gs, gs->selection[0]);
	}
	selecting = 1;
}

void buildCtx::populate(solid *s) {
	finalizeTranslate();
	memcpy(s->m.rot, transf.rot, sizeof(transf.rot));
	memcpy(s->m.pos, transf.pos, sizeof(offset));
	memcpy(s->m.oldPos, transf.pos, sizeof(offset));
	if (solidCallback) (*solidCallback)(s);
}

void buildCtx::add(int32_t shape, int32_t tex, int64_t size) {
	size = size*transf.scale/1000;
	offset dimens = {size, size, size};
	if (shape > 0) {
		dimens[2] /= 8;
		if (shape > 1) dimens[0] /= 8;
	}

	_add(dimens, tex);
}

void buildCtx::add(offset const dimens, int32_t tex) {
	offset d2;
	range(i, 3) d2[i] = dimens[i]/2;
	_add(d2, tex);
}

void buildCtx::_add(offset const dimens, int32_t tex) {
	solid *s = dumbSolid(gs, prevBox, dimens, tex);
	populate(s);
	prevBox = staticPosition(gs, s, prevBox);

	if (selecting) gs->selection.add(s);
}

constelInst* buildCtx::add(constel *c, int32_t duration) {
	finalizeTranslate();
	constelInst *ci = mkConstelInst(c, duration);
	memcpy(ci->m.oldPos, transf.pos, sizeof(offset));
	memcpy(ci->m.pos, transf.pos, sizeof(offset));
	memcpy(ci->m.oldRot, transf.rot, sizeof(iquat));
	memcpy(ci->m.rot, transf.rot, sizeof(iquat));
	addConstelInst(gs, ci);

	if (solidCallback) {
		rangeconst(i, ci->solids.num) {
			(*solidCallback)(&ci->solids[i]);
		}
	}
	return ci;
}

void buildCtx::addPt(constel *c, offset const size, int32_t tex) {
	finalizeTranslate();
	constelPt &pt = c->points.add();
	memcpy(pt.o, transf.pos, sizeof(offset));
	memcpy(pt.rot, transf.rot, sizeof(iquat));

	range(i, 3) pt.dimens[i] = size[i]/2;
	pt.tex = tex;

	// Usually validation is in whatever method adds the thing to the gamestate,
	// but that doesn't apply here.
	validate(&pt);
}

void buildCtx::addPt(constel *c, int32_t shape, int32_t tex, int64_t size) {
	size = size*transf.scale/1000 * 2;
	offset sizes;
	sizes[0] = sizes[1] = sizes[2] = size;
	if (shape > 0) {
		sizes[2] /= 8;
		if (shape > 1) sizes[0] /= 8;
	}

	addPt(c, sizes, tex);
}

void buildCtx::addPt(tskRailsData *data, int32_t time) {
	addPt(data->instr, time);
}

void buildCtx::addPt(tskRailsInstructions *instr, int32_t time) {
	finalizeTranslate();
	if (time < 0) {
		// Task is pretty flexible, but I'm not sure it handles negatives lol
		// TODO: Make sure it's safe enough, since malicious `/load`s could have
		// negatives.
		puts("Time must be non-negative");
		time = 0;
	}
	tskRailsPt &pt = instr->pts.add();
	memcpy(pt.pos, transf.pos, sizeof(offset));
	memcpy(pt.rot, transf.rot, sizeof(iquat));
	pt.time = time;
	// I don't think we have any validation on this at the moment,
	// the task itself handles weird values OK I believe.
}

void bctx_init() {
	bctx.transformStack.init();
	bctx.gs = NULL;
	bctx.solidCallback = NULL;
}
void bctx_destroy() {
	bctx.transformStack.destroy();
}
