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
#include <stdlib.h>
#include "domaxis.h"

#define NUM_AXES	6

void domaxis_reset(struct domaxis *dom)
{
	dom->axis = -1;
	dom->peak = 0;
	dom->still = 0;
	dom->still_msec = 0;
}

void domaxis_filter(struct domaxis *dom, int *val, unsigned long now_msec)
{
	int i, mag, cur, maxmag = 0, strongest = -1;

	for(i=0; i<NUM_AXES; i++) {
		if((mag = abs(val[i])) > maxmag) {
			maxmag = mag;
			strongest = i;
		}
	}

	if(dom->axis >= 0) {
		cur = abs(val[dom->axis]);

		if(cur > DOMAXIS_THRESHOLD) {
			dom->still = 0;
			if(cur > dom->peak) {
				dom->peak = cur;
			}

			/* an axis that is clearly stronger means the user changed what they
			 * are doing. It is compared with the peak and not with the current
			 * value, because passing through zero makes the dominant axis weak
			 * for a moment, and any noise would beat that. A small margin would
			 * not do either: a puck seldom reads zero on its other axes, and a bit
			 * of noise on one of them that happened to come first would hold on
			 * to the motion for as long as it lasts
			 */
			if(strongest != dom->axis && maxmag > dom->peak * DOMAXIS_SWITCH_RATIO) {
				dom->axis = strongest;
				dom->peak = maxmag;
			}
		} else if(!dom->still) {
			/* within the band around zero: weak, or at rest. A puck doesn't come
			 * back to exactly zero (it can rest at -13 or 8), so a stop can't be
			 * told apart by the value being zero. Nothing can take over for now,
			 * since this is also what passing through zero looks like
			 */
			dom->still = 1;
			dom->still_msec = now_msec;
		} else if(now_msec - dom->still_msec >= DOMAXIS_RELEASE_MSEC) {
			/* it stayed there for long enough: the movement is over */
			dom->axis = -1;
		}
	}

	if(dom->axis < 0) {
		/* only motion beyond the band can start a dominant axis. Whatever is
		 * within it is the resting offset of the puck, and it is passed on as it
		 * is, which is what happens without dominant axis mode
		 */
		if(maxmag > DOMAXIS_THRESHOLD) {
			dom->axis = strongest;
			dom->peak = maxmag;
		}
		dom->still = 0;
	}

	if(dom->axis >= 0) {
		for(i=0; i<NUM_AXES; i++) {
			if(i != dom->axis) {
				val[i] = 0;
			}
		}
	}
}
