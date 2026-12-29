#pragma once
#include "vita/gfx.h"
#include "chr.h"
#include "chrlight.h"

// In-engine cutscenes (the PC's DramaDemo player, Event/demoview.c), from pack/demo/<key>.dem written
// by tools/sh2conv/demos.py. See port/CUTSCENES.md.
//
// A stage program asks for a cutscene with prog_demo_request(id); main.c's demo hook calls
// demo_start() once and then reports the scene as running until demo_update() says it is over.
// While a scene runs, main.c takes the camera from demo_camera(), draws the scene's characters with
// demo_draw() instead of James (when the scene has its own James) and shows demo_subtitle(). START skips the scene, as on the PC.

// Loads the scene for a ProgDemo id (prog.h): script, motions, character models, voice. False when
// the pack has nothing for it (the scene then counts as watched, as before).
bool demo_start(const char* pack_dir, int prog_demo_id);
// True while anything of a request runs: a scene, or the voice of a voice-and-subtitles step.
bool demo_active(void);
// True while a scene is on screen (its camera and characters); a voice step alone keeps the game view.
bool demo_scene_shown(void);
// The demo's sequence plays its movies itself, in the PC's order (main.c then skips the name's).
bool demo_has_sequence(int prog_demo_id);

// One frame: advances the scene clock (30 frames a second), starts motions, the voice stream and
// subtitles. down: keys pressed this frame (START skips). True once the scene is over; the caller
// then calls demo_end().
bool demo_update(u32 down, float dt);

// Frees the models, motions and the voice stream.
void demo_end(void);

// A scene started while this is on does not close at its end (or when skipped): it stays on its last
// picture (demo_held) for the message its program shows over it, until demo_release or the next scene.
void demo_hold_next(bool on);
bool demo_held(void);
void demo_release(void);
void demo_no_fade_in(void);         // the scene just started shows at once

// Camera of the current frame (world space, Y down) and vertical field of view in radians. focus (may
// be NULL): the distance from the eye to the point the camera looks at (stereo.h).
bool demo_camera(Mat4* view, float* fovy, float eye[3], float* focus);
// Enhanced Edition "ReduceCutsceneFOV" (default on): keep the 4:3 horizontal framing on the 5:3 screen.
void demo_set_reduce_fov(bool on);

// The script's own lights at this frame, NULL when it has none on. Its parallel lights go into stage, over
// the room's 1 and 2 (0x47b6c0).
const SceneLights* demo_lights(StageLights* stage);

// Draws every visible character of the scene. The skinning program, projection and light
// environment must be bound; uModelView / uBones are the skin shader's uniform locations.
void demo_draw(const Mat4* view);

// Scene number of the running scene (DramaDemo_PlayInfo.demo_no, the PC's cutscene id), -1 when none.
int demo_number(void);
bool demo_eye(float eye[3]);        // where its camera stood last, false when no scene runs
int demo_cuts(void);                // cuts shown since it began
// 0x546550: the room's mirror, if James standing at pos has one. Writes the reflection to lay over his
// model matrix.
bool demo_mirror(const float pos[3], Mat4* reflect);
// gCutsceneTimer (0x1f7d3b8): the scene frame minus one, as the stage code and the Enhanced Edition
// compare it.
float demo_timer(void);
// The frame Mary and the boss start to trade places in the running scene, -1 when it has none (0x43eac0).
float demo_mary_from(void);
// The light of a shot fired in the running scene (0x509f40), as combat_shot_light.
float demo_shot_light(void);
// True on the frame of such a shot: the gun's muzzle and the way it points, for its fire and smoke.
// 0x581090: the television breaks in the scene with Angela and the Abstract Daddy; true once.
bool demo_glass(void);
bool demo_shot(float at[3], float dir[3]);
// The floor under a scene's character, for its drop shadow.
void demo_floor_hook(bool (*floor)(const float pos[3], float* y));
// Called by demo_draw before each character with a factor for the character light (1 = normal),
// so main.c can scale its light environment. NULL: no hook.
void demo_light_hook(void (*set_scale)(float scale));

// True if the scene brings its own James (the player model is hidden while it plays).
bool demo_has_james(void);
// The James of the running scene for his flashlight (0x536190), posed for this frame: his model, with his
// place and yaw written to pos and yaw. NULL, and both left alone, when the scene has none.
const Character* demo_lamp_james(float pos[3], float* yaw);
// The same for the flashlight itself in the scenes that have it in his hand (0x5367e0), else NULL.
const Character* demo_lamp_prop(float pos[3], float* yaw);
bool demo_has_kind(int kind);
// The running scene has the chara of that kind and id: 0x4a0b30 takes an existing one (0x537950) for each
// of its characters and creates one only when there is none, so a character the stage's code placed is the
// scene's own for the whole scene (stagemdl.c), whatever the script's show flag says.
bool demo_takes_chara(int kind, int id);

// Text of the subtitle on screen now (the stage message the PC shows), NULL when none. *serial
// changes whenever the subtitle changes, so the caller redraws only then.
const char* demo_subtitle(int* serial);

// A voice-and-subtitles track (pack/demo/<key>.voc) that plays while the game goes on, as the PC's
// stage code starts some (demo_active stays false); tick it every game frame, true while it runs.
bool demo_voice_free(const char* pack_dir, const char* key);
bool demo_voice_free_tick(float dt);

bool demo_opens_on_room(int id);   // it begins with a voice over the room: no fade before it starts
// 0..1 black over the picture: short fades at the start and the end of a scene.
float demo_fade(void);

// Status line for the debug HUD.
const char* demo_status(void);

// Debug: the pack key ("tenbou") played for "demo <key>" in debug.txt, or NULL.
bool demo_start_key(const char* pack_dir, const char* key);
// Debug: jumps the scene to a frame (the voice is left out when the jump passes its start).
void demo_seek(float frame);
// Debug: "demo <key> <frame> hold" keeps the scene on that frame (faces and lights can be compared).
void demo_debug_hold(bool on);
