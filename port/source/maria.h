#pragma once
#include "vita/gfx.h"
#include "collide.h"
#include "enemy.h"

// Maria as James' companion (chr/mar lll_mar), ported from the PC follower code (m3_maria_sub.c in
// the PS2 beta's names, 0x529480..0x52df40 in sh2pc.exe). She is there while game flag 15 is set
// (gGameFlag 0x8000, raised and cleared by the stage programs), walks after James along a trail of
// his recent positions, can be hurt by the enemies' blows and, if she dies, the game is over.
// enemy.c drives the whole module, so it needs no hooks of its own in main.c.

void maria_init(const char* pack);
void maria_exit(void);
void maria_reset(void);                       // new game or loaded save: full health, no room yet
void maria_room_enter(const Collision* col);  // a room was loaded (MariaInitOnConnect)
void maria_update(const EnPlayer* p, float dt);
void maria_event_tick(float dt);                // a stage program has James: she stands and waits
void maria_draw(const Mat4* view);

// An enemy blow from (x, z) facing yaw, reaching `reach` within `arc` radians to either side:
// true if it caught her (she takes `ap`); id is the PC's attack id.
bool maria_hit(int id, float x, float z, float yaw, float reach, float arc, float ap);
void maria_struck(int id, float ap, float dx, float dz);   // a blow of James' that met her column (0x52d280)
int maria_step_id(int material);               // the sound of her step on a floor material
bool maria_present(void);
// A stage program puts her down following James: 0x539310 on her (0x105) at the end of a scene, or
// 0x48fcc0 where it makes her
void maria_put(float x, float y, float z, float yaw);
// Her column for the characters' push (enemy_push_apart), and the place it leaves her
bool maria_column(float* x, float* y, float* z, float* r);
void maria_pushed(float x, float z);
// The ending counters' distance to James (0x1fb3b14): 0 before she first comes along, her last
// distance after she has left.
float maria_distance(void);
// Maria as an enemy's target (0x542ad0: an enemy goes for whichever of the two is closer). False
// when she is not following James or is down.
bool maria_target(const EnPlayer* james, EnPlayer* out);                    // to James, < 0 when she is not with him (ending score)
bool maria_dead(void);                         // her death has played out: game over
const char* maria_status(void);
