/* vtfm, a matrix times a point, where psprecomp has the matrix the wrong way round.
 *
 * Like vmmul the instruction takes its first operand transposed: each lane of the result is the point's product with a
 * column of the matrix it names, so that `vtfm4.q C000, E100, C200` is M100 times C200. psprecomp does that for vmmul but
 * not here. The game uses it to turn a camera's place into its view and to move points: with it wrong, a camera that looks
 * straight ahead is right and one that is turned or tilted looks past what it is meant to show.
 *
 * CMakeLists.txt gives psprecomp's own the name below. */
#include <psprecomp/vfpu.h>

#define TRANSPOSED 0x20u

void toolkit_vtfm(uint32_t vd, uint32_t vs, uint32_t vt, int size);

void psp_vtfm(uint32_t vd, uint32_t vs, uint32_t vt, int size) { toolkit_vtfm(vd, vs ^ TRANSPOSED, vt, size); }
