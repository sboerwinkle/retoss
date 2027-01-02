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

	// Peepers can be very long-lived, so tracking the next free soundId is a pain.
	// Instead we just keep a big global counter and let it roll over, but I don't
	// bother to serialize this. "unsynced_" is to remind me not to use this for
	// important things. It's fine as a soundId, since sounds are processed on
	// the graphics thread (so we already avoid letting them impact gamestate
	// at all).
	u32 unsynced_soundId;
};
struct taskPeeperData {
	list<taskPeeper> l;
};

extern void taskPeepers_clear(void *_data);
extern void taskPeepers_clear2(void *_data);

extern void taskPeepers_hit(mover *m, int dmg);

// Called during a tick before `tasks/peepers`.
extern void taskPeepers_add(gamestate *gs, offset p0, offset vel, box *parent, char team);
extern void taskPeepers_wave(gamestate *gs, offset const origin, int num);

extern void taskPeepers_define(taskDefn *d);
