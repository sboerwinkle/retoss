/////////////////////////////////
// Most work by mboerwinkle,
// modified by sboerwinkle
/////////////////////////////////
#pragma once

#include <stdint.h>

// Scaling factor for fixed-point arithmetic. Multiplying two
// fixed-point numbers doubles the precision, so intermediate
// values require more space (before we shift them back). The
// biggest power of 2 that still permits the result of (1*-1)
// to fit in an int32_t without messing up the sign is 1<<15.
#define FIXP 32768

typedef float quat[4];
typedef int32_t iquat[4];
typedef int32_t unitvec[3];
typedef int32_t imat[9];
typedef int64_t offset[3];
// Sometimes you need a non-array type
struct offset_t { offset o; };
// This is currently only used once, but whatever.
struct floatvec_t { float items[3]; };

struct fraction {
	int64_t numer;
	// Not sure what the type should be here. `denom` should probably come from a unitvec (so within FIXP),
	// but we're going to be doing lots of multiplications against `numer` so I assume it's faster to keep
	// it in the same type?
	int64_t denom;
	char lt(fraction const &other) const;
};

extern int64_t getUnitvec(unitvec out, offset const in);

extern void norm_zeroSafe(float v[3]);
extern void vec_norm(unitvec v);
extern void quat_norm(quat t);
extern void iquat_norm(iquat x);
extern void quat_rotateBy(quat x, quat rot);
/* Need to re-evaluate what to do with `strt`
extern void quat_rotX(quat ret, quat strt, float r);
extern void quat_rotY(quat ret, quat strt, float r);
extern void quat_rotZ(quat ret, quat strt, float r);
*/

// Composing rotations in an external/fixed coordinate system: left-to-right
// Composing rotations in an internal/moving coordinate system: right-to-left
// Composing conversions between coordinate systems: left-to-right
extern void quat_mult(quat ret, quat a, quat b);
extern void iquat_mult(iquat ret, iquat const a, iquat const b);
extern void iquat_mult_slower(iquat ret, iquat const a, iquat const b);

extern void quat_apply(float dest[3], quat q, float src[3]);
extern void iquat_apply(unitvec dest, iquat q, unitvec const src);
// TODO clean up usages of old name, I'm too lazy rn
#define iquat_applySm iquat_apply64
extern void iquat_apply64(offset dest, iquat q, offset const src);
extern void iquat_inv(iquat dest, iquat src);
extern void quat_print(quat t);

extern void mat4Multf(float* res, float* m1, float* m2);

extern void mat3FromQuat(float* M, quat rot);
extern void mat4FromQuat(float* M, quat rot);

extern void mat3FromIquat(float *M, iquat const rot);
extern void imatFromIquat(imat M, iquat const rot);
extern void imatFromIquatInv(imat M, iquat const rot);

extern void imat_applySm(offset dest, imat const rot, offset const src);
extern void imat_apply(unitvec dest, imat const rot, unitvec const src);
extern void imat_flipRot(imat rot);

extern void matEmbiggen(float M[16], float in[9], float x, float y, float z);

extern void mat4Transf(float* res, float x, float y, float z);

extern void perspective(float* m, float invSlopeX, float invSlopeY, float zNear);

extern float dot (float const a[3], float const b[3]);
extern int64_t dot(offset const o, unitvec const v);
extern int32_t dot(unitvec const a, unitvec const b);
extern void cross(unitvec output, unitvec const a, unitvec const b);
extern void cross(float output[3], float const a[3], float const b[3]);
extern void cross64(offset output, offset const a, unitvec const b);
// This may underestimate it a small bit, but that should be fine?
extern int64_t mag(offset const v);
extern int64_t magUpper(offset const v);
// `bound` should fit in (I believe) 25 bits?
extern void bound64(offset v, int32_t bound);
// Input vector magnitude should fit in 26 bits.
extern void bound26(int32_t v[3], int32_t bound);

// Quaternions use `sin(x/2)`, and we use quaternions in the
// level-setup functions. IDK how consistent `sin` is across
// computers, though, so this function finds the req'd value
// in 5-degree increments. Input wraps appropriately.
extern int32_t quatSin(int deg5);

// Reviewing these, it looks like they handle the first
// quadrant of sine, with input and output each ranging
// from [0, FIXP]
extern int32_t shittyASin(int32_t input);
extern int32_t shittySin(int32_t input);
