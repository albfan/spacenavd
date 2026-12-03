/*
spacenavd - a free software replacement driver for 6dof space-mice.
Copyright (C) 2007-2026 John Tsiombikas <nuclear@mutantstargoat.com>

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#ifndef DOMAXIS_H_
#define DOMAXIS_H_

/* Dominant axis mode lets a single axis through at a time, so that for
 * instance a pan doesn't pick up a little rotation from a shaky hand.
 *
 * The dominant axis is the strongest one when motion starts. It stays dominant,
 * passing its value through unchanged, for as long as it keeps moving, even if
 * it eases off or another axis picks up some motion, and it gives way in two
 * cases only:
 *
 *  - Another axis becomes clearly stronger, more than DOMAXIS_SWITCH_RATIO times
 *    the strongest the dominant axis has been (its peak), not just its current
 *    value: on the way through zero the dominant axis gets very weak for a
 *    moment, and noise on another axis must not take over then.
 *  - The dominant axis has been still for DOMAXIS_RELEASE_MSEC, which means the
 *    movement is over, and the strongest axis takes over.
 *
 * A puck doesn't come back to exactly zero: it can rest at -13 or 8, and the dead
 * zone can't hide that. So "still" means within DOMAXIS_THRESHOLD of zero, and
 * only an axis beyond it can become the dominant one. Whatever is within it is
 * the resting offset of the puck, and is passed on as it is when no axis is
 * dominant, like without this mode.
 *
 * The pause has to last: a short stop does not count, otherwise reversing
 * direction, which passes through zero, would hand the motion to whichever
 * axis happens to be noisy at that instant.
 */
#define DOMAXIS_RELEASE_MSEC	100
#define DOMAXIS_SWITCH_RATIO	3
#define DOMAXIS_THRESHOLD		16

struct domaxis {
	int axis;					/* the dominant axis, or -1 when there is none */
	int peak;					/* the strongest it has been since it became dominant */
	int still;					/* the dominant axis is currently within the band around zero */
	unsigned long still_msec;	/* since when */
};

void domaxis_reset(struct domaxis *dom);

/* Filters one motion frame in place. val points to the current values of all
 * 6 axes (after dead zones, sensitivity, and inversion), and the ones that are
 * not dominant are set to zero. now_msec is the current time in milliseconds,
 * from any clock that doesn't jump.
 */
void domaxis_filter(struct domaxis *dom, int *val, unsigned long now_msec);

#endif	/* DOMAXIS_H_ */
