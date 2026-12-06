struct taskPeeper : disc {
	offset vel;
	char team;
};
struct taskPeeperData {
	list<taskPeeper> l;
};

extern void taskPeepers_clear(void *_data);
extern void taskPeepers_clear2(void *_data);
extern void taskPeepers_draw(void *_data, int32_t now);

extern void taskPeepers_add(gamestate *gs, offset p1, offset vel, box *parent, char team);

extern void taskPeepers_define(taskDefn *d);
