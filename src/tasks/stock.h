
// TSK_GUNGAME also reads to this task's data, and relies on it not being removed.

struct taskStockPlayer {
	char deaths;
	u8 timer;
};

struct taskStock_sa;

struct taskStockData {
	u8 maxScore;
	u8 nextLife, step, start;
	list<taskStockPlayer> players;
	list<offset_t> spawns;
	list<taskStock_sa> spawnAssignments;
	int32_t lastSpawnTime;
	uint32_t seed;
};

extern void taskStock_draw(gamestate *gs, void *_data);
extern void taskStock_create(gamestate *gs, u8 maxScore, u8 step, u8 start);

extern void taskStock_define(taskDefn *d);
