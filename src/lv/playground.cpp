#include <stdio.h>

#include "../gamestate.h"
#include "../bctx.h"
#include "../dl_helpers.h"

static void rubblePortion();

//#name lv_playground
extern "C" void lv_playground(gamestate *gs) {
	prepareGamestateForLoad(gs, var("respawn", 1) ? 0 : -1);
	coreSetup(gs);
	bctx.reset(gs);
	bctx.push();

	gp("ground");
	bctx.pos(pvar("pos", (offset const){0, 19500, -8000}));
	bctx.add(svar("size", (offset const){32000, 71000, 4000}), var("tex", 7));
	bctx.peek();

	// Start dumbass 2x scale stuff I don't want to think about
	bctx.scale(2000);
	bctx.push();

	gp("funnel");
	bctx.pos(pvar("pos", (offset const){-11970, 0, -6200}));
	range(i, 4) {
		bctx.push();
		bctx.pos(pvar("p1", (offset const){0, 1500, 0}));
		bctx.rot(rvar("rot", (int32_t const[]){0, 12540, 0}));
		bctx.add(var("shape", 1), 4, var("scale", 4000));
		bctx.pop();
		bctx.rot(rvar("r2", (int32_t const[]){23170, 0, 0}));
	}
	bctx.peek();

	gp("ground.2");
	bctx.pos(pvar("pos", (offset const){0, -16000, -4000}));
	bctx.add(var("shape", 1), 4, var("scale", 8000));
	bctx.push();
	gp("7");
	bctx.pos(pvar("pos", (offset const){-2900, 3600, 1690}));
	bctx.rot(rvar("rot", (int32_t const[]){30274, 8481, 0}));
	range(i, var("num", 6)) {
		bctx.push();
		// TODO really gotta get better about this...
		range(j, i+1) bctx.rot(rvar("shift_r", (int32_t const[]){0, 0, 2571}));
		bctx.add(var("shape", 2), var("spr", 5), var("scale", 2000));
		bctx.pop();
		bctx.pos(pvar("shift", (offset const){-1500, 0, 0}));
	}
	bctx.pop();

	// End dumbass 2x scale stuff I don't want to think about
	bctx.pop();
	bctx.peek();

	gp("slp.8");
	bctx.pos(pvar("pos", (offset const){-10000, 16000, -5000}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 8481, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 8));
	bctx.peek();

	gp("slp.9");
	bctx.pos(pvar("pos", (offset const){-7000, 21000, -4610}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 7092, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 5));
	bctx.peek();

	gp("slp.10");
	bctx.pos(pvar("pos", (offset const){-4000, 26000, -4270}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 5690, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 5));
	bctx.peek();

	gp("slp.11");
	bctx.pos(pvar("pos", (offset const){-1000, 31000, -3930}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 4277, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 8));
	bctx.peek();

	gp("slp.12");
	bctx.pos(pvar("pos", (offset const){2000, 36000, -3630}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 2856, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 5));
	bctx.peek();

	gp("slp.13");
	bctx.pos(pvar("pos", (offset const){5000, 41000, -3320}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 1429, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 5));
	bctx.peek();

	gp("slp.14");
	bctx.pos(pvar("pos", (offset const){8000, 46000, -3000}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 0, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 8));
	bctx.peek();

	gp("slp.15");
	bctx.pos(pvar("pos", (offset const){2000, 16000, -6100}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 12540, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 8));
	bctx.peek();

	gp("slp.16");
	bctx.pos(pvar("pos", (offset const){5000, 21000, -5800}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 11207, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 5));
	bctx.peek();

	gp("slp.17");
	bctx.pos(pvar("pos", (offset const){8000, 26000, -5400}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 9854, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 5));
	bctx.peek();

	gp("slp.18");
	bctx.pos(pvar("pos", (offset const){11000, 31000, -5000}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 8481, 0}));
	bctx.add(svar("size", (offset const){6000, 6000, 6000}), var("tex", 8));
	bctx.peek();

	//#add_here

	// Other b.s.
	bctx.pop();
	bctx.pos(-10000, 0, -10000);
	bctx.push();

	gp("4");
	bctx.pos(pvar("pos", (offset const){12200, 1800, 10000}));
	bctx.rot(rvar("rot", (int32_t const[]){-12540, 0, 0}));
	bctx.add(var("shape", 0), 4, var("scale", 1000));
	bctx.peek();
	gp("6");
	bctx.pos(pvar("pos", (offset const){4038, -733, 9934}));
	bctx.scale(var("scale", 1000));
	bctx.add(var("shape", 0), 4, 1000);
	bctx.peek();

	bctx.reset(gs);
	rubblePortion();
}

static void rubblePortion() {
	bctx.push();
	gp("0");
	bctx.pos(pvar("pos", (offset const){32000, 0, -8000}));
	bctx.add(var("shape", 1), 5, var("scale", 16000));
	bctx.peek();

	gp("arch");
	bctx.pos(pvar("pos", (offset const){26000, -7000, -3000}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 23170, 0}));
	bctx.push();
	gp("a.1");
	bctx.pos(pvar("pos", (offset const){0, 0, 0}));
	bctx.add(var("shape", 1), 5, var("scale", 3000));
	bctx.peek();
	gp("a.2");
	bctx.pos(pvar("pos", (offset const){9000, 0, 0}));
	bctx.add(var("shape", 1), 5, var("scale", 3000));
	bctx.peek();
	gp("a.3");
	bctx.pos(pvar("pos", (offset const){4500, 1500, 0}));
	bctx.add(var("shape", 1), 5, var("scale", 1500));
	bctx.peek();
	// End of arch
	bctx.pop();
	bctx.peek();

	gp("1");
	bctx.pos(pvar("pos", (offset const){25100, -5000, -4400}));
	bctx.add(var("shape", 0), 4, var("scale", 1600));
	bctx.peek();
	gp("2");
	bctx.pos(pvar("pos", (offset const){27588, -5210, -4780}));
	bctx.rot(rvar("rot", (int32_t const[]){-5126, -12540, -3709}));
	bctx.add(var("shape", 2), 4, var("scale", 2000));
	bctx.peek();
	gp("3");
	bctx.pos(pvar("pos", (offset const){24100, -4000, -2200}));
	bctx.add(var("shape", 0), 4, var("scale", 600));
	bctx.peek();
	gp("w1");
	bctx.pos(pvar("pos", (offset const){22700, -3800, -3000}));
	bctx.rot(rvar("rot", (int32_t const[]){-23170, 23170, 0}));
	bctx.add(var("shape", 1), 4, var("scale", 3000));
	bctx.peek();
	gp("w2");
	bctx.pos(pvar("pos", (offset const){24700, -200, -3600}));
	bctx.rot(rvar("rot", (int32_t const[]){-32488, 23170, 0}));
	bctx.add(var("shape", 1), 4, var("scale", 2400));
	bctx.peek();
	gp("w3");
	bctx.pos(pvar("pos", (offset const){34800, -400, -5000}));
	bctx.rot(rvar("rot", (int32_t const[]){23170, 0, 0}));
	bctx.add(var("shape", 2), 4, var("scale", 8100));
	bctx.peek();
	gp("pillar1");
	bctx.pos(pvar("pos", (offset const){27800, 7000, -4300}));
	bctx.add(var("shape", 0), 4, var("scale", 1700));
	bctx.peek();
	gp("pillar2");
	bctx.pos(pvar("pos", (offset const){33500, 4600, -5300}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 23170, 0}));
	bctx.add(var("shape", 2), 4, var("scale", 12600));
	bctx.peek();
	gp("pillar3");
	bctx.pos(pvar("pos", (offset const){33500, 11800, 6600}));
	bctx.rot(rvar("rot", (int32_t const[]){0, 23170, 0}));
	bctx.add(var("shape", 2), 4, var("scale", 12600));
	bctx.peek();
	gp("rubble_wall");
	bctx.pos(pvar("pos", (offset const){26800, 10100, -4800}));
	bctx.rot(rvar("rot", (int32_t const[]){23170, 16384, 0}));
	bctx.add(var("shape", 1), 4, var("scale", 1400));
	bctx.peek();
	// //#add_here

	/*#1
	//#gp
	bctx.pos(pvar("pos", look(3000)));
	bctx.rot(rvar("rot", (int32_t const[]){0, 0, 0}));
	bctx.add(svar("size"), var("tex", 4));
	bctx.peek();

	*/
}
