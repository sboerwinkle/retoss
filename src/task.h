#pragma once

struct gamestate;

struct taskDefn {
	int id;
	char (*step)(gamestate *gs, void *data);
	char (*trans)(gamestate *gs, void **data);
	void (*copy)(void **to, void *from);
	void (*destroy)(void *data);
	void (*draw)(void *data, int32_t now);
};

#define taskInstFromData(x) ((taskInstance*)((char*)(x) - offsetof(taskInstance, data)))
struct taskInstance {
	void *data;
	taskDefn *defn;
	taskInstance *prev, *next;
};

#define TSK_BLAST 1
// This one may get moved to some list of "data" tasks, where we can skip per-frame checks.
#define TSK_SIGN 2
#define TSK_GUNGAME 98
#define TSK_STOCK 99
#define TSK_TDM 100
#define TSK_KILL_PLANE 120
#define TSK_RAILS 140
#define TSK_DYNAMICS 200
#define TSK_DO_PLAYERS 300
#define TSK_PEEPERS 350
#define TSK_ROCKET 400
#define TSK_GRENADES 450
#define TSK_RIFLE_SHOT 500
#define TSK_RIFLE_SHOT_OCT 501
#define TSK_EXPLOSION 600

extern taskDefn* taskLookup(int id);

extern void task_init();
extern void task_destroy();
