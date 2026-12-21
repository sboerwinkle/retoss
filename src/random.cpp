#include <stdint.h>
#include "matrix.h"

// Not sure where this originates from, but I got it from this StackOverflow answer:
// https://stackoverflow.com/questions/17035441/looking-for-decent-quality-prng-with-only-32-bits-of-state/52056161#52056161
// I think it may actually be pretty common.
uint32_t splitmix32(uint32_t *state) {
    uint32_t z = (*state += 0x9e3779b9);
    z ^= z >> 16; z *= 0x21f0aaad;
    z ^= z >> 15; z *= 0x735a2d97;
    z ^= z >> 15;
    return z;
}

/*
A sphere occupies only about 52% of its circumscribing cube.
However, it occupies over 60% of its circumscribing octahedron!
This means I totally didn't waste my time with this overcomplicated
rejection-sampling method.

If the sample fails, -1 is returned, and `dest` is unchanged.

Otherwise, we return some leftover bits of randomness (in case you want them),
which happens to fall in [0, FIXP). `dest` is populated with the sampled point.
*/
int32_t randBallPt(uint32_t *seed, offset dest, int64_t r) {
	uint32_t r1 = splitmix32(seed);
	uint32_t r2 = splitmix32(seed);
	int32_t x = r1 & (FIXP-1);
	int32_t y = (r1/FIXP) & (FIXP-1);
	int32_t z = r2 & (FIXP-1);
	if (x+y+z > FIXP*3/2) {
		x -= FIXP;
		y -= FIXP;
		z -= FIXP;
	}
#define R 28377
	if ((uint32_t)(x*x + y*y + z*z) > R*R) {
		return -1;
	}
	if (r2 & FIXP) x *= -1;
	if (r2 & (2*FIXP)) y *= -1;
	dest[0] = x * r / R;
	dest[1] = y * r / R;
	dest[2] = z * r / R;
	return r2 / (4*FIXP);
#undef R
}
