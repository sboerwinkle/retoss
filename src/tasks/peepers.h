struct taskPeeper : disc {
	offset vel;
	char team;
	char hp;
};
struct taskPeeperData {
	list<taskPeeper> l;
};

extern void taskPeepers_clear(void *_data);
extern void taskPeepers_clear2(void *_data);

extern void taskPeepers_hit(mover *m, int dmg);

extern void taskPeepers_add(gamestate *gs, offset p1, offset vel, box *parent, char team);

extern void taskPeepers_define(taskDefn *d);
