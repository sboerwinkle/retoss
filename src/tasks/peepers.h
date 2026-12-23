struct taskPeeper : disc {
	offset vel;
	offset accel;
	// These are for station-keeping while idle.
	offset zeroPos0;
	offset zeroVel;
	int32_t zeroTime;
	// We need a separate set for pursuit (we don't want to re-scan every frame...)
	// Can't be the same set as the idle set, b/c we need to revert to idle if
	// we lose them.
	offset targetPos;
	offset targetVel;
	// Don't need `targetTime`, it will be implicit from `actCooldown`
	// (since it controls re-scans during pursuit).
	char team;
	char hp;
	char target;
	char actCooldown;
	uint32_t seed;
};
struct taskPeeperData {
	list<taskPeeper> l;
};

extern int32_t PEEP_RAND_LIMIT;
extern int32_t SK_POS_DIV, SK_POS_LIMIT;
extern int32_t SK_VEL_DIV, SK_VEL_LIMIT;
extern int32_t SK_VEL_HORIZ;
extern int32_t PEEP_HIT_SLIDE;
extern int32_t PEEP_HIT_BOOST;

extern void taskPeepers_clear(void *_data);
extern void taskPeepers_clear2(void *_data);

extern void taskPeepers_hit(mover *m, int dmg);

// Called during a tick before `tasks/peepers`.
extern void taskPeepers_add(gamestate *gs, offset p0, offset vel, box *parent, char team);
extern void taskPeepers_wave(gamestate *gs, offset const origin, int num);

extern void taskPeepers_define(taskDefn *d);
