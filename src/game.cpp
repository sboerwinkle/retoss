#ifdef _WIN32
#define _USE_MATH_DEFINES
#endif

#include <stdio.h>
#include <math.h>
#include <time.h>

// Need GLFW header for callbacks and input/window stuff,
// not GL per se. Including `glad` since I'm still not
// 100% sure how this all works, and I know glfw3.h looks
// for some stuff it defines.
#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "util.h"
#include "queue.h"
#include "matrix.h"
#include "mtx.h"

// TODO sort some of this
#include "main.h"
#include "gamestate.h"
#include "game_graphics.h" // needs gamestate
#include "graphics.h"
#include "dl.h"
#include "dl_game.h"
#include "bctx.h"
#include "constel.h"
#include "file.h"
#include "http.h"
#include "lv.h"
#include "mypoll.h"
#include "player.h"
#include "random.h"
#include "serialize.h"
#include "sound.h" // needs game_graphics
#include "bcast.h"
#include "task.h"
#include "tool.h"
#include "config.h"

#include "collision.h" // For raycasting

#include "tasks/blast.h"
#include "tasks/grenades.h"
#include "tasks/gunGame.h"
#include "tasks/peepers.h"
#include "tasks/rocket.h"
#include "tasks/stock.h"
#include "tasks/tdmScore.h"

#include "game.h"
#include "game_callbacks.h"
#include "main_graphics.h"

// `main.cpp` has some `BIN_CMD`s, but those start at 128 and work up.
#define BIN_CMD_HEIGHTMAP 255

struct timing {
	long minNanos, maxNanos;
	long nextMin, nextMax;
	int counter;
};
static timing logicTiming = {0};
#ifdef MAXFPS
static int lastFps = 0, thisFps = 0;
static int64_t lastFpsTime = 0;
static void updateFps();
#else
static timing renderTiming = {0}, renderTotalTiming = {0};
#endif
static void updateTiming(timing *t, long nanos);
static int getTeamShirt(char team);

static list<strbuf> inputThreadCmds;
static char mouseGrabbed = 0;
static char mouseDragMode = 0;
static int mouseDragSize = 60, mouseDragSteps = 0;
static int altDragStepsX = 0, altDragStepsY = 0;
static double mouseX = 0, mouseY = 0;
static double dragBaseX = 0, dragBaseY = 0;
static char ctrlPressed = 0, shiftPressed = 0, altPressed = 0;
static char tabPressed = 0;
enum { AIM_NONE, AIM_LOW, AIM_HIGH };
static lookConfig look1, look2;
static lookConfig* look = &look1;
quat quatCamRotation = {1,0,0,0};
// "dome" as distinct from 6DoF free-look. Felt descriptive to me.
static double domeYaw = 0, domePitch = 0;
// I'm pretty sure writes to a `float` are already atomic on most architectures,
// so I think this compiles about the same as a normal float?
// Todo: Look into std::atomic<float>::is_always_lock_free, maybe warn at compile time if false.
static std::atomic<float> aimAtCamTan(0.0f);
static list<mover*> crosshairCandidates;
static char renderStats = 0;

char editMenuState = -1;
static int scrollAmt = 0, ctrlScrollAmt = 0, ctrlShiftScrollAmt = 0;
// For now this is just for editing, will need to update it some if it becomes for other stuff too
static int numberPressed = 0;

char shotPredictionRules[2];

struct {
	struct {
		char u, d, l, r, z, Z;
		char jump, shoot, interact;
	} state;
	struct {
		char jump, shoot, interact;
	} event;
} activeInputs = {}, sharedInputs = {};
static char sentJumpState = 0, sentShootState = 0, sentInteractState = 0;

//// Config parsing stuff ////

// Could move this to config.cpp,
// but at the moment that file doesn't concern itself with
// the *meaning* of any config values.
// Todo: Maybe a config2.cpp.

static double cfgBounds(char const *name, double in, int min, int max) {
	if (in < min) {
		printf("Correcting %s %f to %d\n", name, in, min);
		return min;
	} else if (in > max) {
		printf("Correcting %s %f to %d\n", name, in, max);
		return max;
	} else {
		return in;
	}
}

static double parseFov(cfg_item &cfg) {
	double deg = cfgBounds("fov", cfg.getDouble(), 50, 150);

	// Our "fovInv" corresponds to the cotangent.
	// Rather than compute `1/tan(x)`, we compute `tan(90-x)` (b/c division sux).
	// `/2` is because we need the angle from the center, not the whole fov.
	// And of course the last bit is just degrees-to-radians conversion.
	return tan((90 - deg/2)*M_PI/180);
}

static double parseCamAngle(cfg_item &cfg) {
	double deg = cfg.getDouble();
	return cfgBounds("hover angle", deg, -15, 15)*M_PI/180;
}

static double parseHovDist(cfg_item &cfg) {
	return cfgBounds("hover distance", cfg.getDouble(), -1000, 4000);
}

static u8 parseAimType(char const *str) {
	if (!strcmp(str, "NONE")) return AIM_NONE;
	if (!strcmp(str, "LOW")) return AIM_LOW;
	if (!strcmp(str, "HIGH")) return AIM_HIGH;
	printf(
		"Unknown aim option \"%s\". Defaulting to \"LOW\". Options are:\n"
		"\tNONE: Crosshair drawn in center of screen, player shoots forwards.\n"
		"\tLOW: Crosshair drawn where player would shoot.\n"
		"\tHIGH: Crosshair drawn in center of screen, player shoots at crosshair.\n"
		,
		str
	);
	return AIM_LOW;
}

static cfg_item& fallback(cfg_item &a, cfg_item &b) {
	return a.present ? a : b;
}

static void readPredictionConfigs() {
	if (cfg_pred_shot_self.present) {
		shotPredictionRules[0] = cfg_pred_shot_self.getDouble();
	} else {
		shotPredictionRules[0] = 2;
	}
	if (cfg_pred_shot_others.present) {
		shotPredictionRules[1] = cfg_pred_shot_others.getDouble();
	} else {
		shotPredictionRules[1] = 2;
	}
}

static void readLookConfigs() {
	look1.sensitivity = cfg_sensitivity_1.getDouble();
	look2.sensitivity = fallback(cfg_sensitivity_2, cfg_sensitivity_1).getDouble();

	look1.fovInv = parseFov(cfg_fov_1);
	look2.fovInv = parseFov(fallback(cfg_fov_2, cfg_fov_1));

	double rads = parseCamAngle(cfg_cam_angle_1);
	look1.hovCos = cos(rads);
	look1.hovSin = sin(rads);
	rads = parseCamAngle(fallback(cfg_cam_angle_2, cfg_cam_angle_1));
	look2.hovCos = cos(rads);
	look2.hovSin = sin(rads);

	look1.hovDist = parseHovDist(cfg_cam_dist_1);
	look2.hovDist = parseHovDist(fallback(cfg_cam_dist_2, cfg_cam_dist_1));

	look1.aimType = parseAimType(cfg_aim_1.get());
	look2.aimType = parseAimType(fallback(cfg_aim_2, cfg_aim_1).get());
}

static void initConfigs() {
	if (!cfg_sensitivity_1.present) {
		cfg_sensitivity_1.set("0.0016");
		if (!cfg_sensitivity_2.present) {
			cfg_sensitivity_2.set("0.0012");
		}
	}
	if (!cfg_fov_1.present) {
		cfg_fov_1.set("70");
		if (!cfg_fov_2.present) {
			cfg_fov_2.set("50");
		}
	}
	if (!cfg_cam_angle_1.present) {
		cfg_cam_angle_1.set("15");
	}
	if (!cfg_cam_dist_1.present) {
		cfg_cam_dist_1.set("4000");
		if (!cfg_cam_dist_2.present) {
			cfg_cam_dist_2.set("200");
		}
	}
	if (!cfg_aim_1.present) {
		cfg_aim_1.set("HIGH");
	}

	readLookConfigs();
	readPredictionConfigs();
}

//// Boring init stuff ////

void game_init() {
	crosshairCandidates.init();
	inputThreadCmds.init();

	initGraphics();
	task_init();
	tool_init();
	velbox_init();
	gamestate_init();
	player_init();
	dl_init();
	bctx_init();
	bcast_init();
	constel_init();

	http_init();
	sound_init();
}

gamestate* game_init2() {
	initConfigs();

	gamestate *gs = (gamestate*)malloc(sizeof(gamestate));
	// It's okay to do level gen in this method, but correct initialization of the gamestate
	// is handled by gamestate.cpp (in this call)
	init(gs);

	timespec now;
	clock_gettime(CLOCK_MONOTONIC_RAW, &now);
	gs->seed = now.tv_sec;

	coreSetup(gs);
	lv_tdm1(gs);

	if (strcmp("y", cfg_no_ui.get())) {
		// This setup code actually runs before we get our response from the server,
		// which can result in weirdness if we wind up hanging waiting for a connection
		// (as we won't serve the HTTP request).
		// This way we just queue it to be processed once the game is "running".
		strcpy(outboundCmds.add().items, "/ui");
	}

	return gs;
}

void game_undeadlock() {
	// This is *not* called from the game thread, which could still be running.
	// However, we are guaranteed that `globalRunning` is 0.
	mtx_lock(pollMutex);
	mtx_signal(httpCond);
	mtx_unlock(pollMutex);
}

void game_destroy2() {}
void game_destroy() {
	sound_destroy();
	http_destroy();

	constel_destroy();
	bcast_destroy();
	bctx_destroy();
	dl_destroy();
	player_destroy();
	gamestate_destroy();
	velbox_destroy();
	tool_destroy();
	task_destroy();
	gfx_destroy();

	inputThreadCmds.destroy();
	crosshairCandidates.destroy();
}

//// Game-Graphics-Communication stuff ////

void ggcDestroy(ggc_msg *msg) {
	if (msg->type == GGC_DYNTEX_OLD) {
		delete msg->data.texHolder;
	}
}

void addGgcMsg(int type, dyntex_holder *data) {
	ggc_msg &x = msgs_game->add();
	x.type = type;
	x.data.texHolder = data;
}

static ggc_msg *addSoundMsg(int32_t time, uint32_t id, int sound) {
	ggc_msg &x = msgs_game->add();
	x.type = GGC_SND;
	x.data.snd.time = time;
	x.data.snd.id = id;
	x.data.snd.sound = sound;
	return &x;
}

void addSound(int32_t time, offset pos, offset vel, uint32_t id, int sound) {
	ggc_msg &x = *addSoundMsg(time, id, sound);
	memcpy(x.data.snd.pos, pos, sizeof(offset));
	memcpy(x.data.snd.vel, vel, sizeof(offset));
	x.data.snd.posType = SND_POS_COORDS;
}

void addPlayerSound(int32_t time, int who, uint32_t id, int sound) {
	ggc_msg &x = *addSoundMsg(time, id, sound);
	x.data.snd.pos[0] = who;
	x.data.snd.posType = SND_POS_PLAYER;
}

static void clearSkin(player *p) {
	if (p->skin) {
		p->skin->decr();
		p->skin = NULL;
	}
}

static void setSkin(player *p, char const *name) {
	dyntex_holder *dh = new dyntex_holder();
	p->skin = dh;
	dh->refs = 1;
	dh->descr.baseTex = getTeamShirt(p->team);
	snprintf(dh->descr.str, DYNTEX_BUF_LEN, "%s", name);
	addGgcMsg(GGC_DYNTEX_NEW, dh);
}

void redoSkin(player *p) {
	dyntex_holder *skin = p->skin;
	if (!skin) return;
	setSkin(p, skin->descr.str);
	skin->decr();
}

//// Input callbacks + related stuff ////

void timekeeping(long inputs_nanos, long update_nanos, long follow_nanos) {
	long totalNanos = inputs_nanos + update_nanos + follow_nanos;
	updateTiming(&logicTiming, totalNanos);

	// I should probably make a better place to put this nonsense, 
}

void handleKey(int key, int action) {
	// I can't imagine a scenario where I actually need to know about repeat events
	if (action == GLFW_REPEAT) return;

	     if (key == GLFW_KEY_D)     activeInputs.state.r = action;
	else if (key == GLFW_KEY_A)     activeInputs.state.l = action;
	else if (key == GLFW_KEY_S)     activeInputs.state.d = action;
	else if (key == GLFW_KEY_W)     activeInputs.state.u = action;
	else if (key == GLFW_KEY_SPACE) {
		activeInputs.state.jump = activeInputs.state.z = action;
		if (action) activeInputs.event.jump = 1;
	} else if (key == GLFW_KEY_E) {
		activeInputs.state.interact = action;
		if (action) {
			if (ctrlPressed) {
				editMenuState = ~editMenuState;
			} else {
				activeInputs.event.interact = 1;
			}
		}
	} else if (key == GLFW_KEY_C) {
		if (ctrlPressed && action) {
			strcpy(inputThreadCmds.add().items, "/dl_cp");
		} else {
			activeInputs.state.Z = action;
		}
	} else if (key == GLFW_KEY_LEFT_CONTROL || key == GLFW_KEY_RIGHT_CONTROL) {
		ctrlPressed = action;
	} else if (key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT) {
		shiftPressed = action;
	} else if (key == GLFW_KEY_LEFT_ALT || key == GLFW_KEY_RIGHT_ALT) {
		altPressed = action;
	} else if (key == GLFW_KEY_TAB) {
		tabPressed = action;
	} else if (action) {
		if (key == GLFW_KEY_F3) {
			renderStats ^= 1;
		} else if (key == GLFW_KEY_F) {
			if (ctrlPressed) {
				strcpy(inputThreadCmds.add().items, "/lookAtGp");
			}
		} else if (key == GLFW_KEY_ESCAPE) {
			mouseGrab(0);
			mouseGrabbed = 0;
		} else if (key >= GLFW_KEY_1 && key <= GLFW_KEY_9) { // We exclude 0 because it's less than 1 and I'm paranoid
			numberPressed = key+1-GLFW_KEY_1;
		}
	}
}

static void handleLook(double dx, double dy) {
	quat o;

	// dome look stuff
	domeYaw   -= dx*look->sensitivity;
	domePitch -= dy*look->sensitivity;
	while (domeYaw >  M_PI) domeYaw -= 2*M_PI;
	while (domeYaw < -M_PI) domeYaw += 2*M_PI;
	if (domePitch > M_PI_2) domePitch = M_PI_2;
	else if (domePitch < -M_PI_2) domePitch = -M_PI_2;
	// Now construct and apply our quats
	double y = domeYaw/2;
	double p = domePitch/2;
	quat yawRot = {(float)cos(y), 0, 0, (float)sin(y)};
	quat pitchRot = {(float)cos(p), (float)sin(p), 0, 0};
	quat_mult(o, pitchRot, yawRot);

	/* Free-look stuff. I'm kinda proud of this, keeping it in!
	float dist = sqrt(dx*dx + dy*dy);
	float scale = -0.0008; // This negation was a later addition, need to factor it through
	float radians = dist * scale;
	// Because of quaternion math, this represents a rotation of `radians*2`.
	// We cap it at under a half rotation, after which I'm not sure my
	// quaternions keep behaving haha
	if (radians > 1.5) radians = 1.5;
	float s = sin(radians);
	// (Not sure if the below notes are still right actually:)
	// Positive X -> mouse to the right -> rotate about +Z
	// Positive Y -> mouse down -> rotate around +X

	quat r = {cos(radians), (float)(s*dy/dist), 0, (float)(s*dx/dist)};
	quat_mult(o, r, quatCamRotation);
	*/

	// Common cleanup stuff
	quat_norm(o);
	memcpy(quatCamRotation, o, sizeof(quat));
}

static void doDragAxis(double *base, double current, int *steps) {
	int delta = (current-*base)/mouseDragSize;
	*base += mouseDragSize * delta;
	*steps += delta;
}

static void handleDrag(double x, double y) {
	if (mouseDragMode == 1) {
		// Still need to pick a direction
		if (fabs(x-dragBaseX) >= mouseDragSize) {
			mouseDragMode = 2;
		} else if (fabs(y-dragBaseY) >= mouseDragSize) {
			mouseDragMode = 3;
		} else {
			return;
		}
	}
	if (mouseDragMode == 2) {
		doDragAxis(&dragBaseX, x, &mouseDragSteps);
	} else if (mouseDragMode == 3) {
		doDragAxis(&dragBaseY, y, &mouseDragSteps);
	} else if (mouseDragMode == 4) {
		doDragAxis(&dragBaseX, x, &altDragStepsX);
		doDragAxis(&dragBaseY, y, &altDragStepsY);
	}
}

void cursor_position_callback(GLFWwindow *window, double x, double y) {
	if (mouseGrabbed) {
		if (mouseDragMode == 0) {
			handleLook(x - mouseX, y - mouseY);
		} else if (mouseDragMode == -1) {
			// Don't look this frame, just update mouseX/mouseY
			mouseDragMode = 0;
		} else {
			handleDrag(x, y);
		}
	}
	mouseX = x;
	mouseY = y;
}

static char editClick(int button) {
	if (button == 0) {
		if (ctrlPressed) mouseDragMode = 1;
		else if (altPressed) mouseDragMode = 4;
		else return 0;
		dragBaseX = mouseX;
		dragBaseY = mouseY;
	} else if (button == 1 && ctrlPressed) {
		if (editMenuState) {
			editMenuState = 0;
		} else {
			strcpy(outboundCmds.add().items, "/gp ");
		}
	} else {
		return 0;
	}
	return 1;
}
void mouse_button_callback(GLFWwindow *window, int button, int action, int mods) {
	if (!mouseGrabbed && action == GLFW_PRESS) {
		mouseGrab(1);
		mouseGrabbed = 1;
		return;
	}
	if (mouseDragMode > 0 && button == GLFW_MOUSE_BUTTON_LEFT && !action) {
		if (editMenuState == 0 && mouseDragMode == 1) {
			// Mouse wasn't actually dragged (this is just a click),
			// and the edit menu is visible and at the top level.
			// Go into the deeper level.
			editMenuState = 1;
		}
		mouseDragMode = 0;
		return;
	}
	if (editMenuState >= 0 && action) {
		if (editClick(button)) return;
	}

	if (button == GLFW_MOUSE_BUTTON_LEFT) {
		if (action) activeInputs.event.shoot = 1;
		activeInputs.state.shoot = action;
	} else if (button == GLFW_MOUSE_BUTTON_RIGHT) {
		look = action ? &look2 : &look1;
	}
}
void scroll_callback(GLFWwindow *window, double x, double y) {
	if (altPressed && editMenuState >= 0) {
		int amt = (int) y;
		if (amt) {
			snprintf(inputThreadCmds.add().items, TEXT_BUF_LEN, "/alt 1 %d", amt);
		}
		return;
	}
	if (ctrlPressed) {
		if (shiftPressed) ctrlShiftScrollAmt += y;
		else ctrlScrollAmt += y;
	} else {
		scrollAmt += y;
	}
}
void window_focus_callback(GLFWwindow *window, int focused) {
	if (!focused) {
		mouseGrab(0);
		mouseGrabbed = 0;
	}
}

static void copyEvent(char *a, char *b) {
	// If they're both 1, do I clear b?
	// For now I don't, which makes it
	// easier to hit an input every single frame
	// (since we effectively have a queue 1 frame long)
	if (!*a && *b) {
		*a = 1;
		*b = 0;
	}
}

void copyInputs() {
	// This matter a lot more if you're doing anything non-atomic writes,
	// or if serializing the inputs means writing something
	// (like for commands you want to be sent out exactly once).
	sharedInputs.state = activeInputs.state;
	copyEvent(&sharedInputs.event.jump, &activeInputs.event.jump);
	copyEvent(&sharedInputs.event.shoot, &activeInputs.event.shoot);
	copyEvent(&sharedInputs.event.interact, &activeInputs.event.interact);

	outboundCmds.addAll(&inputThreadCmds);
	inputThreadCmds.num = 0;

	if (editMenuState >= 0) {
		if (scrollAmt) {
			snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "/dlVarSel %d", scrollAmt);
		}
		if (ctrlScrollAmt) {
			snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "/v@+ 1 %d", ctrlScrollAmt);
		}
		if (ctrlShiftScrollAmt) {
			snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "/dlVarInc %d", ctrlShiftScrollAmt);
		}
		if (numberPressed) {
			snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "/hotbar %d", numberPressed);
		}

		if (altDragStepsX) {
			snprintf(inputThreadCmds.add().items, TEXT_BUF_LEN, "/alt 0 %d", altDragStepsX);
		}
		if (altDragStepsY) {
			snprintf(inputThreadCmds.add().items, TEXT_BUF_LEN, "/alt 2 %d", -altDragStepsY);
		}
		// Todo: Need to standardize if I clear these out inside vs outside the block.
		altDragStepsX = altDragStepsY = 0;
	}
	scrollAmt = ctrlScrollAmt = ctrlShiftScrollAmt = 0;
	numberPressed = 0;

	if (mouseDragSteps) {
		if (mouseDragMode > 1) {
			int axis;
			if (mouseDragMode == 2) {
				axis = 0;
			} else {
				axis = 2;
				mouseDragSteps *= -1;
			}
			snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "/v@+ %d %d", axis, mouseDragSteps);
		}
		mouseDragSteps = 0;
	}
}

//// Player control stuff ////

static void serializeEvent(char *event, char state, char *sentState, char const *cmdUp, char const *cmdDown) {
	if (*event) {
		*event = 0;
		// Todo We know this is getting serialized out,
		//      whereas `outboundCmds` is checked
		//      to see if it's a local command first.
		//      Slight inefficiency.
		strcpy(outboundCmds.add().items, cmdUp);
		*sentState = 1;
	}
	if (*sentState && !state) {
		strcpy(outboundCmds.add().items, cmdDown);
		*sentState = 0;
	}
}

static void computeAimAtCamRotation(iquat output) {
	double y = domeYaw/2;

	double p = domePitch;
	float tan = aimAtCamTan.load(std::memory_order::relaxed);
	if (isfinite(tan)) {
		p += atan(tan);
		if (tan < 0) p += M_PI;
	} else {
		// Limit case, looking straight up
		p += M_PI_2;
	}
	p /= 2;

	quat yawRot = {(float)cos(y), 0, 0, (float)sin(y)};
	quat pitchRot = {(float)cos(p), (float)sin(p), 0, 0};
	quat o;
	quat_mult(o, pitchRot, yawRot);
	range(i, 4) {
		output[i] = round(FIXP*o[i]);
	}
}

// In theory I think this would let us have a dynamic size of input data per-frame.
// In practice we don't use that, partly because anything that *might* winds up
// being better implemented as a command, which ensures delivery (even if late,
// or stacked up with commands from other frames).
int getInputsSize() { return 7*sizeof(int32_t); }
void serializeInputs(char * dest) {
	// TODO I have all this nice stuff for serializing, and I'm going to ignore it
	int32_t *p = (int32_t*) dest;

	auto &inpState = sharedInputs.state;
	float moveKeyboard[3] = {
		(float)(inpState.r-inpState.l),
		(float)(inpState.u-inpState.d),
		(float)(inpState.z-inpState.Z),
	};
	float moveWorld[3];

	// free-look stuff
	//quat_apply(moveWorld, quatCamRotation, moveKeyboard);

	// dome-look stuff
	{
		double c = cos(domeYaw);
		double s = sin(domeYaw);
		moveWorld[0] = c*moveKeyboard[0] - s*moveKeyboard[1];
		moveWorld[1] = c*moveKeyboard[1] + s*moveKeyboard[0];
		moveWorld[2] = moveKeyboard[2];
	}

	range(i, 3) p[i] = FIXP*moveWorld[i];
	if (look->aimType == AIM_HIGH) {
		computeAimAtCamRotation(p+3);
	} else {
		range(i, 4) p[3+i] = round(quatCamRotation[i]*FIXP);
	}

	// jump stuff.
	serializeEvent(&sharedInputs.event.jump, sharedInputs.state.jump, &sentJumpState, "/_J", "/_j");
	serializeEvent(&sharedInputs.event.shoot, sharedInputs.state.shoot, &sentShootState, "/_S", "/_s");
	serializeEvent(&sharedInputs.event.interact, sharedInputs.state.interact, &sentInteractState, "/_I", "/_i");

	char x;
	if ((x = poll_game_flag.load(std::memory_order::acquire))) {
		if (x == 1) {
			// Candidate for DL loading
			snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "/dl %s", poll_game_data);
		} else if (x == 2) {
			// Command from HTTP server
			snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "%s", poll_game_data);
		}
		poll_game_flag.store(0, std::memory_order::release);
	}
}

void playerInputs(player *p, char const *data, int size) {
	// This always runs for all players (regardless of network state)
	// before the gamestate steps, so this guarantees `oldRot` is initialized.
	memcpy(p->oldRot, p->rot, sizeof(p->rot));

	// This can happen if:
	// - Malicious client
	// - No data yet seen from client
	// - Some other case I'm not sure about, maybe when client is late?
	if (size < 7*(int)sizeof(int32_t)) {
		// Set inputs to zero
		range(i, 3) p->inputs[i] = 0;
		// Reset facing - a visual indicator I guess?
		p->rot[0] = FIXP;
		range(i, 3) p->rot[i+1] = 0;
		return;
	}

	int32_t *ptr = (int32_t*)(data);
	range(i, 3) p->inputs[i] = ptr[i];
	range(i, 4) p->rot[i] = ptr[3+i];
}

//// Text command stuff ////

static char getAxisAndAmt(char const *pos, int *axis, int *amt) {
	if (!getNum(&pos, axis) || !getNum(&pos, amt)) {
		puts("/v@+ requires 2 (numeric) args!");
		return 1;
	}
	if (!(*axis >= 0 && *axis < 3)) {
		puts("/v@+ invalid axis");
		return 1;
	}
	return 0;
}

static void camToVar(int axis, dl_var *v, int *out_axis, int *out_sign) {
	float *varQuat;
	if (v->type == VAR_T_POS) {
		varQuat = v->value.position.rot;
	} else if (v->type == VAR_T_SIZ) {
		varQuat = v->value.size.rot;
	} else {
		printf("Bad variable type %d for `camToVar`", v->type);
		*out_axis = 0;
		*out_sign = 1;
		return;
	}

	quat composedRotation;
	quat_mult(composedRotation, quatCamRotation, varQuat);
	float cameraSpace[3] = {0,0,0};
	cameraSpace[axis] = 1;
	float variableSpace[3];
	quat_apply(variableSpace, composedRotation, cameraSpace);
	int bestAxis = 0;
	float bestComponent = 0;
	int bestSign = 0;
	range(i, 3) {
		float component = fabs(variableSpace[i]);
		if (component > bestComponent) {
			bestComponent = component;
			bestAxis = i;
			bestSign = variableSpace[i] > 0 ? 1 : -1;
		}
	}
	*out_axis = bestAxis;
	*out_sign = bestSign;
}

// TODO get rid of pinning, I think
static int64_t* pvarUpdatePtr(dl_var *v) {
	if (v->value.position.pinned) {
		return v->value.position.transfDest;
	} else {
		return v->value.position.vec;
	}
}

char handleLocalCommand(char * buf, list<char> * outData) {
	if (isCmd(buf, "/ui")) {
		if (buf[3]) cfg_browser.simpleSet(buf+4);
		http_spawnClient();
		return 1;
	}
	if (isCmd(buf, "/dl") || isCmd(buf, "/selall") || isCmd(buf, "/lookAtGp")) {
		strcpy(loopbackCommandBuffer, buf);
		return 1;
	}
	if (isCmd(buf, "/dlVarSel")) {
		char const *pos = buf + 9;
		int x;
		if (getNum(&pos, &x)) {
			int num = dl_selectedGroup->vars.num;
			// Flip sign on x, since we display them top-to-bottom
			dl_selectedVar = ((dl_selectedVar-x)%num+num)%num;
		}
		return 1;
	}
	if (isCmd(buf, "/v@+")) {
		int axis, amt;
		if (getAxisAndAmt(buf+4, &axis, &amt)) return 1;

		dl_selectedGroup->touched = 1;
		dl_var &v = dl_selectedGroup->vars[dl_selectedVar];
		v.touched = 1;
		if (v.type == VAR_T_INT) {
			v.value.integer += amt * v.incr;
		} else if (v.type == VAR_T_POS) {
			int bestAxis, bestSign;
			camToVar(axis, &v, &bestAxis, &bestSign);
			pvarUpdatePtr(&v)[bestAxis] += bestSign * v.incr * amt;
		} else if (v.type == VAR_T_SIZ) {
			int bestAxis, bestSign;
			camToVar(axis, &v, &bestAxis, &bestSign);
			char corn = v.value.size.corner[bestAxis];
			if (!corn) bestSign = 1;
			else if (corn == -1) bestSign *= -1;
			amt *= bestSign * v.incr;
			v.value.size.size[bestAxis] += amt;
			if (corn) {
				for (int pvarIx = dl_selectedVar-1; pvarIx >= 0; pvarIx--) {
					dl_var &posVar = dl_selectedGroup->vars[pvarIx];
					if (posVar.type == VAR_T_POS) {
						posVar.touched = 1;
						float output[3], input[3] = {0,0,0};
						input[bestAxis] = corn*amt/2;
						quat q1, q2;
						range(i, 4) q1[i] = v.value.size.rot[i];
						range(i, 3) q1[i+1] *= -1;
						quat_mult(q2, q1, posVar.value.position.rot);
						quat_apply(output, q2, input);
						int64_t *p = pvarUpdatePtr(&posVar);
						range(i, 3) p[i] += lroundf(output[i]);
						break;
					}
				}
			}
		} else if (v.type == VAR_T_ROT) {
			// Input system maps up-down as Z (axis 2) and scroll as Y (axis 1),
			// but we want these two flipped for rotation inputs
			// (e.g. up-down is pitch (axis 1)).
			// Separately, axis 0 feels backwards so flip it.
			if (axis > 0) axis = 3-axis;
			else amt *= -1;
			int32_t angle = v.value.rotation.angles[axis];
			angle += amt * v.incr;
			while (angle >  180) angle -= 360;
			while (angle < -180) angle += 360;
			v.value.rotation.angles[axis] = angle;
			v.value.rotation.rotParams[axis] = round(FIXP*sin((double)angle/2/180*M_PI));
		}
		strcpy(loopbackCommandBuffer, "/dlUpd");
		return 1;
	}
	if (isCmd(buf, "/alt")) {
		int axis, amt;
		if (getAxisAndAmt(buf+4, &axis, &amt)) return 1;

		dl_var &v = dl_selectedGroup->vars[dl_selectedVar];
		if (v.type == VAR_T_SIZ) {
			int bestAxis, bestSign;
			camToVar(axis, &v, &bestAxis, &bestSign);
			char &x = v.value.size.corner[bestAxis];
			x += bestSign * amt;
			if (x < -1) x = -1;
			else if (x > 1) x = 1;
		}
		// No need for a dlUpd in this case.
		// Actually, I could move the selected corner
		// to be global state (not tied to a var),
		// but we'll leave that for later
		return 1;
	}
	if (isCmd(buf, "/rd")) {
		dl_selectedGroup->touched = 1;
		dl_var &v = dl_selectedGroup->vars[dl_selectedVar];
		v.touched = 1;
		if (v.type == VAR_T_INT) {
			v.value.integer = v.value.integer / v.incr * v.incr;
		} else if (v.type == VAR_T_POS) {
			int bestAxis, dummy;
			camToVar(1, &v, &bestAxis, &dummy);
			int64_t &x = pvarUpdatePtr(&v)[bestAxis];
			x = x/v.incr*v.incr;
		} else if (v.type == VAR_T_SIZ) {
			puts("/rd not implemented for sizes yet");
			// Basically the same as `VAR_T_POS`,
			// but we'd want to adjust the center based on the
			// change the rounding produced and that's a headache.
		} else if (v.type == VAR_T_ROT) {
			range(i, 3) {
				int32_t &x = v.value.rotation.angles[i];
				x = x/v.incr*v.incr;
				v.value.rotation.rotParams[i] = round(FIXP*sin((double)x/2/180*M_PI));
			}
		}
		strcpy(loopbackCommandBuffer, "/dlUpd");
		return 1;
	}
	if (isCmd(buf, "/dlVarInc")) {
		char const *pos = buf + 9;
		int x;
		if (getNum(&pos, &x)) {
			dl_var &v = dl_selectedGroup->vars[dl_selectedVar];
			if (v.type == VAR_T_ROT) {
				// Only increments for rotations are 1/15/90.
				// If you can do that more elegantly, go for it.
				if (x > 0) {
					if (x == 1 && v.incr < 15) v.incr = 15;
					else v.incr = 90;
				} else if (x < 0) {
					if (x == -1 && v.incr > 15) v.incr = 15;
					else v.incr = 1;
				}
			} else if (v.type == VAR_T_SIZ) {
				if (v.incr == 2) v.incr = 1;
				range(i, x) v.incr *= 10;
				range(i, -x) v.incr /= 10;
				if (!v.incr) v.incr = 2;
				v.incr += (v.incr & 1);
			} else {
				while (x > 0) {
					x--;
					v.incr *= 10;
				}
				while (x < 0) {
					x++;
					v.incr /= 10;
				}
				if (!v.incr) v.incr = 1;
			}
		}
		return 1;
	}
	if (!strncmp(buf, "/gp ", 4)) {
		dl_selectGp(buf+4);
		return 1;
	}
	if (isCmd(buf, "/bake")) {
		dl_bake();
		return 1;
	}
	if (isCmd(buf, "/hotbar")) {
		if (buf[7]) dl_hotbar(buf+8);
		else dl_hotbar("");
		return 1;
	}
	if (!strncmp(buf, "/edit_save ", 11)) {
		dl_bake();
		dl_edit_save(buf+11);
		return 1;
	}
	if (!strncmp(buf, "/edit_load ", 11)) {
		dl_resetGps();
		// The "unload" here is just to prevent any value-changing commands
		// from causing the old `lvlUpd` to run (and repopulate groups)
		// before dl_edit_load completes.
		dl_unload();
		dl_edit_load(buf+11);
		return 1;
	}
	if (isCmd(buf, "/resetgps")) {
		dl_resetGps();
		strcpy(loopbackCommandBuffer, "/dlUpd 1");
		return 1;
	}
	if (isCmd(buf, "/dl_unload")) {
		dl_unload();
		return 1;
	}
	if (!strcmp(buf, "/rmgp")) { // No args allowed, they would be ignored
		dl_rmgp();
		return 1;
	}
	if (!strcmp(buf, "/dl_cp")) { // No args allowed, they would be ignored
		dl_bake();
		dl_cp();
		return 1;
	}
	if (isCmd(buf, "/_cfgcam")) {
		readLookConfigs();
		return 1;
	}
	if (isCmd(buf, "/_cfgpred")) {
		readPredictionConfigs();
		return 1;
	}
	if (isCmd(buf, "/name")) {
		if (buf[5]) {
			cfg_name.set(buf+6);
		} else {
			cfg_name.unset();
		}
		// Command should still be sent out
		return 0;
	}
	if (isCmd(buf, "/http_info")) {
		player *p = &rootState->players[myPlayer];
		// Can't do this if there's any chance the poll thread
		// is reading these. This is possible if you issue the
		// command manually I guess?
		// The check doesn't need to be in a mutex:
		// - Writes from our own thread, we'll see
		// - memory fences around poll_game_flag ensure that
		//   we'll see when the other thread sets it to 0.
		if (httpGameInfo.ready) {
			puts("Ignored /http_info");
		} else {
			mtx_lock(pollMutex);
			httpGameInfo.ready = 1;
			httpGameInfo.team = p->team;
			httpGameInfo.kit = p->loadout;
			httpGameInfo.maxhp = p->maxHits;
			mtx_signal(httpCond);
			mtx_unlock(pollMutex);
		}
		return 1;
	}
	if (isCmd(buf, "/hmap")) {
		if (!buf[5] || !buf[6]) {
			puts("/hmap requires a filename");
			return 1;
		}
		list<char> &out = *outData;
		// The rest of this was pretty much lifted from the code for `/load`
		const char *file = buf + 6;
		int initial = out.num;
		// We'll record the size here later
		out.setMaxUp(out.num += 4);

		out.add((char)BIN_CMD_HEIGHTMAP);
		if (readFile(file, &out)) {
			// If reading the file failed, don't send anything out at all
			out.num = initial;
			return 1;
		} else {
			printf("Loading heightmap level from %s\n", file);
			write32Raw(outData, initial, out.num - initial - 4);
			return 2;
		}
	}
	return 0;
}

char customLoopbackCommand(gamestate *gs, char const * str) {
	if (isCmd(str, "/dl")) {
		if (!str[3]) {
			puts("/dl requires an arg!");
			return 1;
		}
		dl_processFile(str+4, gs, myPlayer);
		return 1;
	}
	if (isCmd(str, "/dlUpd")) {
		int firstLoad = 0;
		char const *arg = str+6;
		getNum(&arg, &firstLoad);
		dl_upd(gs, myPlayer, firstLoad);
		return 1;
	}
	if (isCmd(str, "/lookAtGp")) {
		dl_lookAtGp(gs, myPlayer);
		return 1;
	}
	return 0;
}

char processBinCmd(gamestate *gs, player *p, char const *data, int chars, char isMe, char isReal) {
	if (chars && (*data == (char)BIN_CMD_HEIGHTMAP)) {
		if (isReal) {
			lv_heightmap(gs, data+1, chars-1);
		}
		return 1;
	}
	return 0;
}

char processTxtCmd(gamestate *gs, player *p, char *str, char isMe, char isReal) {
	// Put the super common commands up at the front (tiny optimization)
	if (isCmd(str, "/_J")) {
		p->jump |= 3; // Set 'jump this frame' and 'jump continuing' bits
	} else if (isCmd(str, "/_j")) {
		p->jump &= ~1; // Clear 'jump continuing' bit
	} else if (isCmd(str, "/_S")) {
		p->shoot |= 3;
	} else if (isCmd(str, "/_s")) {
		p->shoot &= ~1;
	} else if (isCmd(str, "/_I")) {
		p->interact |= 3;
	} else if (isCmd(str, "/_i")) {
		p->interact &= ~1;
	} else if (isCmd(str, "/team")) {
		char const *pos = str + 5;
		int team;
		if (getNum(&pos, &team)) {
			p->team = team;
			if (isReal) redoSkin(p);
		} else if (isMe && isReal) {
			printf("team = %hhd\n", p->team);
		}
	} else if (isCmd(str, "/kit")) {
		char const *pos = str + 4;
		int kit;
		if (getNum(&pos, &kit)) {
			p->loadout = kit;
			rekitPlayer(p);
		} else if (isMe && isReal) {
			printf("kit = %hhd\n", p->loadout);
		}
	} else if (isCmd(str, "/name")) {
		// We could do this without waiting for
		// `isReal`, we'd just have to send and
		// process more `ggc_msg`s.
		if (isReal) {
			clearSkin(p);
			if (str[5]) {
				setSkin(p, str+6);
			}
		}
	} else if (isCmd(str, "/maxhp")) {
		char const *pos = str + 6;
		int h;
		if (getNum(&pos, &h)) {
			if (h < 1 || h > 100) {
				if (isMe && isReal) {
					printf("/maxhp should be in [1,100] (got %d)\n", h);
				}
				h = 1;
			}
			p->maxHits = h;
		} else if (!isMe) {
			// With no arg, just display for myself
			return 1;
		}
		if (isReal) {
			fputs("HPs: ", stdout);
			rangeconst(i, gs->players.num) {
				player &p2 = gs->players[i];
				char team;
				if (p2.team == 0) team = 'r';
				else if (p2.team == 1) team = 'b';
				else team = '?';
				printf("%c%d ", team, p2.maxHits);
			}
			putchar('\n');
		}
	} else if (isCmd(str, "/maxscore")) {
		char const *pos = str + 9;
		u8 *maxScore = NULL;
		int divisor;
		for (taskInstance *t = gs->tasks.next; t != &gs->tasks; t = t->next) {
			if (t->defn->id == TSK_TDM) {
				maxScore = &((tskTdmData*)t->data)->scoreLimit;
				// tdm is funny and stores 1/10ths of score
				divisor = 10;
				break;
			}
			if (t->defn->id == TSK_STOCK) {
				maxScore = &((taskStockData*)t->data)->maxScore;
				divisor = 1;
				break;
			}
		}
		if (maxScore) {
			int num;
			if (getNum(&pos, &num)) {
				*maxScore = divisor*num;
				if (isReal) {
					printf("/maxscore set to %.1f\n", (double)*maxScore/divisor);
				}
			} else if (isMe && isReal) {
				printf("/maxscore: %.1f\n", (double)*maxScore/divisor);
			}
		} else if (isMe && isReal) {
			puts("/maxscore: No task with scoring is active");
		}
	} else if (isCmd(str, "/stock")) {
		char const *pos = str+6;
		int32_t num = 5;
		getNum(&pos, &num);
		int32_t step = 0;
		getNum(&pos, &step);
		int32_t start = step;
		getNum(&pos, &start);
		taskStock_create(gs, num, step, start);
	} else if (isCmd(str, "/gungame")) {
		char const *pos = str+8;
		int32_t num = 5;
		getNum(&pos, &num);
		int32_t step = 0;
		getNum(&pos, &step);
		int32_t start = step;
		getNum(&pos, &start);
		taskGunGame_create(gs, num, step, start);
	} else if (isCmd(str, "/shuffle")) {
		char const *pos = str+8;
		int32_t numTeams = 2;
		getNum(&pos, &numTeams);
		if (isReal) printf("%d teams /shuffle'd\n", numTeams);

		list<u8> teamsPool;
		teamsPool.init(gs->players.num);
		teamsPool.num = gs->players.num;
		if (numTeams > 0) {
			range(i, teamsPool.num) teamsPool[i] = i % numTeams;
		} else {
			range(i, teamsPool.num) teamsPool[i] = gs->players[i].team;
		}

		uint32_t seed = gs->clock;
		rangeconst(i, gs->players.num) {
			int32_t ix = splitmix32(&seed) % teamsPool.num;

			player *p2 = &gs->players[i];
			p2->team = teamsPool[ix];
			p2->pos[2] += PLAYER_SHAPE_RADIUS / 2;
			redoSkin(p2);

			teamsPool.quickRmAt(ix);
		}
		teamsPool.destroy();
	} else if (isCmd(str, "/ffa")) {
		if (isReal) puts("Free-for-all! (/ffa)");
		rangeconst(i, gs->players.num) {
			player *p2 = &gs->players[i];
			p2->team = 10+i;
			p2->pos[2] += PLAYER_SHAPE_RADIUS / 2;
			redoSkin(p2);
		}
	} else if (isCmd(str, "/peep_wave")) {
		// We do a bunch of random sampling for the spawning,
		// which could be slow.
		if (isReal) {
			char const *pos = str+10;
			int32_t peepCount = 10;
			getNum(&pos, &peepCount);
			// TODO: I still need to get this clock shit sorted out :(
			//       For now, this code runs *before* we advance the clock,
			//       while the function to add a peeper assumes it is
			//       caused by a tool (which runs *after* we advance the clock),
			//       so we fuck with the clock a bit.
			//       I had to check this was safe, and it is.
			//       Actually it winds up not mattering at all in this case since
			//       we give them a 0 starting vel, but it's the principle of the matter!
			gs->clock++;
			taskPeepers_wave(gs, p->pos, peepCount);
			gs->clock--;
		}
	} else if (isCmd(str, "/lv_tdm1")) {
		if (isReal) {
			lv_tdm1(gs);
		}
	} else if (isCmd(str, "/lv_playground")) {
		if (isReal) {
			lv_playground(gs);
		}
	} else if (isCmd(str, "/lv_swarm")) {
		if (isReal) {
			lv_swarm(gs);
		}
	} else if (isCmd(str, "/lv_peaks")) {
		if (isReal) {
			lv_peaks(gs);
		}
	} else if (isCmd(str, "/lv_bldgs")) {
		if (isReal) {
			lv_bldgs(gs);
		}
	} else if (isCmd(str, "/die")) {
		killPlayer(p);
	} else if (isCmd(str, "/respawn")) {
		softResetPlayer(p);
	} else if (isCmd(str, "/exile")) {
		char const *pos = str+6;
		int32_t who;
		if (!getNum(&pos, &who)) {
			if (isMe && isReal) puts("/exile requires arg");
		} else if (who < 0 || who >= gs->players.num) {
			if (isMe && isReal) {
				printf("/exile: Bad arg, %d players exist\n", gs->players.num);
			}
		} else {
			player *p2 = &gs->players[who];
			p2->deadness ^= 2;
			if (isReal) {
				printf("/exile: Player %d %sexiled\n", who, (p2->deadness & 2) ? "" : "UN-");
			}
		}
	} else if (isCmd(str, "/players")) {
		if (isMe && isReal) {
			char const *const noname = "(no name)";
			rangeconst(i, gs->players.num) {
				player *p2 = &gs->players[i];
				char const *name;
				if (p2->skin) {
					name = p2->skin->descr.str;
				} else {
					name = noname;
				}
				char const *exiled = p2->deadness >= 2 ? " (E)" : "";
				printf("%2d: %s%s\n", i, name, exiled);
			}
		}
	} else {
		// If unprocessed, "main.cpp" puts this in a text chat buffer.
		// We don't render that though, so it's basically lost.
		if (isReal) printf("Unprocessed cmd: %s\n", str);
		return 0;
	}
	// We hit one of the earlier blocks, the command was processed.
	return 1;
}

void prefsToCmds() {
	if (cfg_name.present) {
		snprintf(outboundCmds.add().items, TEXT_BUF_LEN, "/name %s", cfg_name.get());
	}
}

//// graphics stuff! ////

void renderThreadSwitchOn() {
	sound_grab();
}

void renderThreadSwitchOff() {
	sound_ungrab();
}

// GGC = game-graphics communication
static void checkGgc(player *p) {
	list<ggc_msg> &l = *msgs_gfx;
	rangeconst(i, l.num) {
		ggc_msg &m = l[i];
		if (m.type == GGC_DYNTEX_NEW) {
			newDyntexHolder(m.data.texHolder);
		} else if (m.type == GGC_DYNTEX_OLD) {
			oldDyntexHolder(m.data.texHolder);
		} else if (m.type == GGC_SND) {
			sound_add(&m.data.snd, p->oldPos);
		}
		ggcDestroy(&m);
	}
	l.num = 0;
}

static void setSoundPosition(gamestate const *gs, player const *_p, int playerIx) {
	// Similar to the gfx math, but not quite.
	// - This is based on player pos, not cam pos
	// - Runs even if player in question is dead
	// Also the gfx code doesn't know if it's drawing a player
	// or something else, so doing it there would be a pain
	// anyway!
	player const &p = *_p;
	player const &p2 = gs->players[playerIx];
	offset &dest = sound_playerPositions[playerIx].o;
	range(i, 3) {
		int64_t d1 = p2.oldPos[i] - p.oldPos[i];
		dest[i] = d1 + gfx_interpRatio * (p2.pos[i] - p.pos[i] - d1);
	}
}

static int getTeamShirt(char team) {
	if (team >= 0 && team < 2) {
		return TEX_TEAM_SHIRT + team;
	} else {
		return 3;
	}
}

static void drawPlayer(player *p, float alpha) {
	if (p->deadness) return;

	float tint_alpha = 0.5;
	if (p->hits < p->maxHits) tint_alpha = 0.3 * p->hits / p->maxHits;
	tint(1, 0, 0, tint_alpha);

	int sprite;
	int mode = 1;

	if (p->skin) {
		sprite = p->skin->tex;
		// In this case `sprite` is a GL texture ID, not one of ours
		mode |= 32;
	} else {
		sprite = getTeamShirt(p->team);
	}

	drawCube(p, sprite, mode, alpha);
}

static mover* castCam(gamestate *gs, player *self, offset p1, offset p2, unitvec dir, fraction *best) {
	// This used to be the same as RIFLE_RANGE before the framework was set up
	// for multiple tools
	best->numer=100'000;
	best->denom=FIXP;

	// Todo:
	// This is horribly inefficient, but we're only doing it once per frame,
	// and I just don't care enough. Can fix it later.
	// I think `bcast.cpp` has better code for this, but I'd need to account
	// for interpolation and also make sure the lists used are threadsafe.
	crosshairCandidates.num = 0;
	velbox_all_leafs(gs->vb_root, &crosshairCandidates);

	mover *winner = NULL;
	rangeconst(i, crosshairCandidates.num) {
		mover *m = crosshairCandidates[i];
		if (m == self || (m->type & T_PROJ)) continue;
		if (raycast_interp(best, m, p1, p2, dir, gfx_interpRatio)) {
			winner = m;
		}
	}
	return winner;
}

static mover* castInteract(player *self, unitvec dir, fraction *best) {
	best->numer = PLAYER_INTERACT_RANGE;
	best->denom = FIXP;

	mover *winner = NULL;
	rangeconst(i, gfx_nearMovers.num) {
		mover *m = gfx_nearMovers[i];
		if (m == self || (m->type & T_PROJ)) continue;
		if (raycast_interp(best, m, self->oldPos, self->pos, dir, gfx_interpRatio)) {
			winner = m;
		}
	}
	return winner;
}

static void drawCrosshair(gamestate *gs, player *self) {
	float y;
	fraction subjectDist;
	mover *subject;

	unitvec camDir;
	range(i, 3) camDir[i] = gfx_lookDir[i] * FIXP;

	if (look->aimType == AIM_HIGH) {
		y = 0;
		// We just draw the crosshair in the middle in this case.
		// The other thread will use the distance calculated here
		// to determine the angle the player is looking, however.
		fraction best;
		offset p1, p2;
		memcpy(p1, gfx_camPos1, sizeof(offset));
		memcpy(p2, gfx_camPos2, sizeof(offset));
		// Start our raycast from above the player. This helps prevent weirdness
		// if another player passes right in front of the camera.
		float start = look->hovCos * gfx_camDist;
		range(i, 3) {
			p1[i] += start * gfx_lookDir[i];
			p2[i] += start * gfx_lookDir[i];
		}
		castCam(gs, self, p1, p2, camDir, &best);

		float dist = (float)best.numer*FIXP/best.denom;
		float vert = gfx_camDist * look->hovSin;
		aimAtCamTan.store(vert/dist, std::memory_order::relaxed);

		offset o;
		range(i, 3) {
			o[i] = p1[i] + camDir[i]*best.numer/best.denom - self->oldPos[i];
		}
		double d = sqrt((double)o[0]*o[0] + (double)o[1]*o[1] + (double)o[2]*o[2]) / FIXP;
		if (!d) d = 1; // Don't care what happens here, just don't want a crash
		unitvec playerAimDir;
		range(i, 3) playerAimDir[i] = o[i]/d;
		subject = castInteract(self, playerAimDir, &subjectDist);
	} else if (look->aimType == AIM_LOW) {
		subject = castCam(gs, self, self->oldPos, self->pos, camDir, &subjectDist);
		if (subjectDist.numer*FIXP > PLAYER_INTERACT_RANGE*subjectDist.denom) {
			// We found something to draw the crosshair on,
			// but it's too far away to be interactable.
			subject = NULL;
		}
		// We don't need to `castInteract` in this case, it would be
		// checking the same vector as `castCam`.

		float dist = gfx_camDist * look->hovCos + (float)subjectDist.numer*FIXP/subjectDist.denom;
		float vert = gfx_camDist * look->hovSin;

		if (!dist) y = 0;
		else y = look->fovInv * vert / dist;
	} else { // AIM_NONE
		subject = castInteract(self, camDir, &subjectDist);
		y = 0;
	}

	if (!self->deadness) {
		toolInst *tool = self->tool;
		(*tool->defn->draw)(gs, self, y, tool);
		if (subject && (subject->type & FLAG_INTERACT)) {
			selectTex2d(1, 64, 64);
			centeredGrid2d(128);
			spriteColorMult(1, 1, 1, 0.5);
			sprite2d(45, 29, 6, 1, -3, 40);
			float dist = (float)subjectDist.numer*FIXP/subjectDist.denom/PLAYER_INTERACT_RANGE;
			sprite2d(45, 29, 6, 8, -3, 51 - dist*10);
			spriteColorMult(1, 1, 1, 1);
		}
	} else {
		selectTex2d(1, 64, 64);
		centeredGrid2d(128);
		y *= displayAreaBounds[1];
		sprite2d(14, 5, 5, 5, -2.5, y-2.5);
	}
}

static char orientLe(floatvec_t const &a, floatvec_t const &b) {
	return a.items[1] >= b.items[1];
}

// The supplied gamestate is not being changed by anyone else (owned by the graphics thread),
// but the game thread *can* be cloning it (`dup`) if there's no newer server data yet.
// Graphics thread must bear this in mind if it wants to do any writes to data in `gs`.
void draw(gamestate *gs, float interpRatio, long drawingNanos, long totalNanos) {
#ifdef MAXFPS
	updateFps();
#else
	updateTiming(&renderTotalTiming, totalNanos);
	updateTiming(&renderTiming, drawingNanos);
#endif
	gfx_interpRatio = interpRatio;
	int32_t now = gs->clock;

	player *p = &gs->players[myPlayer];
	checkGgc(p);
	// Above a couple % on the performance meter,
	// you can see flickering in the direction of the jump guide
	// if you're turning fast. Simplest fix is capture the yaw
	// at around the same time as the view direction is set.
	double yaw = domeYaw;
	setupFrame(p, gs, look);

	// Draw normal solids
	rangeconst(i, gs->dumbSolids.num) {
		drawSolid(gs->dumbSolids[i]);
	}
	// Draw solids in constels
	rangeconst(i, gs->constels.num) {
		constelInst *ci = gs->constels[i];
		// Currently all constels are always expanded, so this is pretty easy
		rangeconst(j, ci->solids.num) {
			drawSolid(&ci->solids[j]);
		}
	}
	// This just handles 3D rendering that tasks need.
	// Tasks that render UI components happen later.
	for (taskInstance *t = gs->tasks.next; t != &gs->tasks; t = t->next) {
		if (t->defn->draw) {
			(*t->defn->draw)(t->data, now);
		}
	}

	sound_playerPositions.setMaxUp(gs->players.num);
	sound_playerPositions.num = gs->players.num;
	rangeconst(i, gs->players.num) {
		setSoundPosition(gs, p, i);
		if (i == myPlayer) continue;
		player *p2 = &gs->players[i];
		drawPlayer(p2, 1.0f);
	}
	tint(0, 0, 0, 0); // Clear tint.

	if (ctrlPressed && !p->deadness) {
		drawJumpGuide(p->oldPos, yaw);
	}

	rangeconst(i, gs->trails.num) {
		trail &tr = gs->trails[i];
		drawTrail(tr.origin, tr.dir, tr.len, 1.0f - ((float)(tr.expiry-now)-interpRatio)/TRAIL_LIFETIME);
	}


	// This used to go to 0 right as the camera hits the player's edge,
	// but there are some minor inaccuracies:
	// - Ideally we'd consider the near Z plane, not the camera itself.
	// - Player is a cube, not round, so the angle the camera hovers at
	//   affects the distance to the player's surface.
	// GL will handle clamping if `alpha` goes negative, so no worries there.
	float alpha = (gfx_camDist-PLAYER_SHAPE_RADIUS) / (GFX_CAM_DIST_MAX-PLAYER_SHAPE_RADIUS) * 0.6;
	drawPlayer(p, alpha);


	setup2dDrawing();

	drawCrosshair(gs, p);

	// Draw hearts for player health
	if (!p->deadness) {
		centeredGrid2d(96);
		selectTex2d(1, 64, 64);
		double heartsOffset = -4*p->maxHits + 0.5;
		rangeconst(i, p->maxHits - p->hits) {
			sprite2d(6, 7, 7, 7, heartsOffset+8*i, displayAreaBounds[1]-7);
		}
	}

	setup2dTextDrawing();

	for (taskInstance *t = gs->tasks.next; t != &gs->tasks; t = t->next) {
		if (t->defn->id == TSK_TDM) {
			taskTdm_draw(t->data, interpRatio);
			setup2dTextDrawing();
		} else if (t->defn->id == TSK_STOCK) {
			if (tabPressed) {
				taskStock_draw(gs, t->data);
				// It's just text, so I don't bother to
				// `setup2dTextDrawing()` here.
			}
		}
	}

	if (main_typingLen >= 0) {
		drawText(main_textBuffer, 1, 1);
	}
	char msg[20];

	/*
	snprintf(msg, 20, "(%5ld,%5ld,%5ld)", p->prox->pos[0], p->prox->pos[1], p->prox->pos[2]);
	drawText(msg, 1, 8);
	snprintf(msg, 20, "r %6ld", p->prox->r);
	drawText(msg, 1, 15);
	*/

	// Can move all this up the screen some if I want to, the debug stuff above it is gone for now
	if (editMenuState >= 0) {
		mtx_lock(dl_varMtx);
		if (editMenuState == 0) {
			list<dl_var> &vars = dl_selectedGroup->vars;
			rangeconst(i, vars.num) {
				dl_var &v = vars[i];
				if (v.type == VAR_T_INT) {
					snprintf(msg, 20, "%s: %ld", v.name, v.value.integer);
				} else if (v.type == VAR_T_POS) {
					snprintf(
						msg, 20, "%s: %ld, %ld, %ld",
						v.name,
						v.value.position.vec[0],
						v.value.position.vec[1],
						v.value.position.vec[2]
					);
				} else if (v.type == VAR_T_SIZ) {
					snprintf(
						msg, 20, "%s: %ld, %ld, %ld",
						v.name,
						v.value.size.size[0],
						v.value.size.size[1],
						v.value.size.size[2]
					);
				} else if (v.type == VAR_T_ROT) {
					snprintf(
						msg, 20, "%s: %d, %d, %d",
						v.name,
						v.value.rotation.angles[0],
						v.value.rotation.angles[1],
						v.value.rotation.angles[2]
					);
				}
				drawText(msg, 7, 1+7*(i+4));
			}
			drawText(">", 1, 1+7*(dl_selectedVar+4));
		} else {
			dl_var &v = dl_selectedGroup->vars[dl_selectedVar];
			snprintf(msg, 20, "%s (+/-%ld)", v.name, v.incr);
			drawText(msg, 7, 29);
			if (v.type == VAR_T_INT) {
				snprintf(msg, 20, "%ld", v.value.integer);
				drawText(msg, 7, 36);
			} else if (v.type == VAR_T_POS) {
				range(i, 3) {
					snprintf(
						msg, 20, "%ld",
						v.value.position.vec[i]
					);
					drawText(msg, 7, 36 + 7*i);
				}
			} else if (v.type == VAR_T_SIZ) {
				range(i, 3) {
					snprintf(
						msg, 20, "%ld",
						v.value.size.size[i]
					);
					drawText(msg, 7, 36 + 7*i);
				}
			} else if (v.type == VAR_T_ROT) {
				range(i, 3) {
					snprintf(
						msg, 20, "%d",
						v.value.rotation.angles[i]
					);
					drawText(msg, 7, 36 + 7*i);
				}
			}
		}

		{
			char const *gpName = dl_selectedGroup->name;
			int len = strlen(gpName);
			drawText(gpName, displayAreaBounds[0]*2-5*len, 1);
		}

		// Draw orientation indicator
		dl_var &v = dl_selectedGroup->vars[dl_selectedVar];
		if (v.type == VAR_T_SIZ) {
			quat objToCam;
			quat_mult(objToCam, quatCamRotation, v.value.size.rot);
			range(i, 3) objToCam[i+1] *= -1;
			floatvec_t items[4];
			list<floatvec_t> l = {.items=items,.num=1,.max=4};
			range(i, 3) l[0].items[i] = 0;
			range(corn, 3) {
				if (v.value.size.corner[corn]) {
					float input[3] = {0,0,0};
					input[corn] = v.value.size.corner[corn];
					quat_apply(l.add().items, objToCam, input);
				}
			}
			l.qsort(&orientLe);
			rangeconst(i, l.num) {
				float *vec = l[i].items;
				sprite2d(6, 7, 7, 7,
					displayAreaBounds[0]-14+7*vec[0],
					displayAreaBounds[1]-14-7*vec[2]
				);
			}
		}

		mtx_unlock(dl_varMtx);
	}

	if (renderStats) {
#ifndef MAXFPS
		long renderDenom = renderTotalTiming.minNanos;
		if (!renderDenom) renderDenom = 1;
		snprintf(
			msg, 20, "%3ld%%%3ld%%%3ld%%%3ld%%",
			100*logicTiming.minNanos/ADJUST_NANOS,
			100*logicTiming.maxNanos/ADJUST_NANOS,
			100*renderTiming.minNanos/renderDenom,
			100*renderTiming.maxNanos/renderDenom
		);
#else
		snprintf(msg, 20, "%d", lastFps);
#endif
		drawText(msg, 1, displayAreaBounds[1]*2-8);
	}

	sound_frame(p->oldPos, p->pos, now, interpRatio, now - renderPhantomFrames);
}

static void updateTiming(timing *t, long nanos) {
	if (!t->counter) {
		t->counter = 15;
		t->minNanos = t->nextMin;
		t->maxNanos = t->nextMax;
		t->nextMin = t->nextMax = nanos;
	} else {
		if (nanos < t->nextMin) t->nextMin = nanos;
		if (nanos > t->nextMax) t->nextMax = nanos;
	}
	t->counter--;
}

#ifdef MAXFPS
static void updateFps() {
	timespec now;
	clock_gettime(CLOCK_MONOTONIC_RAW, &now);
	if (now.tv_sec > lastFpsTime) {
		lastFpsTime = now.tv_sec;
		lastFps = thisFps;
		thisFps = 0;
	}
	thisFps++;
}
#endif
