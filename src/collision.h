
extern int64_t collide_check(offset const oldPos, offset const dest, int32_t radius, solid *s, unitvec forceDir_out, offset contactVel_out, int32_t *time_out);

// Note that in edge cases, forceDir_out may be zero.
extern int64_t collide_sphere(offset const p1, offset const p2, int64_t radius, mover *m, unitvec forceDir_out, int32_t *time);

extern char raycast(fraction *best, mover *m, offset const origin, unitvec const dir);
extern char raycast_interp(fraction *best, mover *m, offset const origin1, offset const origin2, unitvec const dir, float interpRatio);
