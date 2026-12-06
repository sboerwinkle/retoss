#include "util.h"
#include "list.h"
#include "matrix.h"
#include "gamestate.h"

#include "task.h"

#include "tasks/blast.h"
#include "tasks/doPlayers.h"
#include "tasks/dynamics.h"
#include "tasks/explosion.h"
#include "tasks/grenades.h"
#include "tasks/gunGame.h"
#include "tasks/killPlane.h"
#include "tasks/peepers.h"
#include "tasks/rails.h"
#include "tasks/rifleShot.h"
#include "tasks/rocket.h"
#include "tasks/sign.h"
#include "tasks/stock.h"
#include "tasks/tdmScore.h"

static list<taskDefn> taskDefns;

// This doesn't need to be fast, I think we only
// need it during serialization (and not a whole
// lot even then). If it starts being used more,
// we can always optimize then.
taskDefn* taskLookup(int id) {
	rangeconst(i, taskDefns.num) {
		if (taskDefns[i].id == id) return &taskDefns[i];
	}
	return NULL;
}

// Small helper for adding task defn's during `task_init`.
// Probably shouldn't call this later on, as list reallocation
// can cause exising `taskDefn*`s to become invalid.
static void add(int id, void (*f)(taskDefn*)) {
	taskDefn &defn = taskDefns.add();
	defn.id = id;

	// This handler defaults to NULL;
	// the others are expected to all be populated with valid methods.
	defn.draw = NULL;

	(*f)(&defn);
}

void task_init() {
	taskDefns.init();

	add(TSK_BLAST, &defineTask_blast);
	add(TSK_DO_PLAYERS, &taskDoPlayers_define);
	add(TSK_DYNAMICS, &defineTask_dynamics);
	add(TSK_EXPLOSION, &taskExplosion_define);
	add(TSK_GRENADES, &taskGrenades_define);
	add(TSK_GUNGAME, &taskGunGame_define);
	add(TSK_KILL_PLANE, &defineTask_killPlane);
	add(TSK_PEEPERS, &taskPeepers_define);
	add(TSK_RAILS, &defineTask_rails);
	add(TSK_RIFLE_SHOT, &taskRifleShot_define);
	add(TSK_RIFLE_SHOT_OCT, &taskRifleShot_defineOct);
	add(TSK_ROCKET, &taskRocket_define);
	add(TSK_SIGN, &taskSign_define);
	add(TSK_STOCK, &taskStock_define);
	add(TSK_TDM, &defineTask_tdmScore);
}

void task_destroy() {
	taskDefns.destroy();
}
