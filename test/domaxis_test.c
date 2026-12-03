/* Tests for dominant axis mode (src/domaxis.c). Run them with: make check
 *
 * The device reports only the axes that changed, so a "frame" is the stored
 * value of all 6 axes after each report. This mimics what event.c does: update
 * the stored value, then filter a copy of the stored values.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "domaxis.h"

static int failures;

#define CHECK(cond, ...) \
	do { \
		if(!(cond)) { \
			printf("  FAIL: "); \
			printf(__VA_ARGS__); \
			printf("\n"); \
			failures++; \
		} \
	} while(0)

struct sim {
	struct domaxis dom;
	int stored[6];	/* what the daemon accumulates; never filtered */
	int out[6];		/* what the clients receive */
};

static void sim_init(struct sim *s)
{
	memset(s, 0, sizeof *s);
	domaxis_reset(&s->dom);
}

/* one report from the device at time t (in ms): axis moved to value v */
static void sim_report(struct sim *s, unsigned long t, int axis, int v)
{
	s->stored[axis] = v;
	memcpy(s->out, s->stored, sizeof s->out);
	domaxis_filter(&s->dom, s->out, t);
}

/* the filter as upstream had it before: a per-report decision, made while the
 * value was stored. The dominant axis is zeroed whenever its magnitude is not
 * above the one it had in the previous report.
 */
struct old_sim {
	int cur_axis_mag[6], cur_dom_axis;
	int out[6];
};

static void old_report(struct old_sim *o, int axis, int v)
{
	int mag = abs(v);

	if(mag > o->cur_axis_mag[o->cur_dom_axis]) {
		o->cur_dom_axis = axis;
	} else {
		v = 0;
	}
	o->cur_axis_mag[axis] = mag;
	o->out[axis] = v;
}

static int only(const int *out, int axis)
{
	int i;
	for(i=0; i<6; i++) {
		if(i != axis && out[i] != 0) return 0;
	}
	return 1;
}

static void test_ease_off(void)
{
	/* push along X, then ease off while still holding it: the reported
	 * positions are not monotonic, and none of them may be dropped
	 */
	static const int path[] = {50, 100, 150, 140, 120, 100, 100, 100, 60, 30};
	struct sim s;
	struct old_sim o;
	int i, n = sizeof path / sizeof *path;

	printf("pushing TX up to 150 and easing off:\n");
	printf("  %-8s %-14s %-14s\n", "raw TX", "before (TX)", "now (TX)");

	sim_init(&s);
	memset(&o, 0, sizeof o);
	for(i=0; i<n; i++) {
		old_report(&o, 0, path[i]);
		sim_report(&s, i * 10, 0, path[i]);
		printf("  %-8d %-14d %-14d%s\n", path[i], o.out[0], s.out[0],
				o.out[0] != path[i] ? "   <- before: lost" : "");

		CHECK(s.out[0] == path[i], "TX should pass unchanged: raw %d got %d", path[i], s.out[0]);
		CHECK(only(s.out, 0), "no other axis may get through");
	}
}

static void test_held_steady(void)
{
	struct sim s;
	int i;

	printf("a steady hold, re-sent by the repeat interval, keeps passing:\n");
	sim_init(&s);
	sim_report(&s, 0, 0, 100);
	for(i=1; i<=20; i++) {
		memcpy(s.out, s.stored, sizeof s.out);
		domaxis_filter(&s.dom, s.out, i * 50);	/* 1 second of repeats */
		CHECK(s.out[0] == 100 && only(s.out, 0), "repeat %d: %d", i, s.out[0]);
	}
}

static void test_other_axis_stays_out(void)
{
	struct sim s;

	printf("a stronger axis does not take over while one is held:\n");
	sim_init(&s);

	sim_report(&s, 0, 0, 100);		/* start panning along X */
	CHECK(s.out[0] == 100 && only(s.out, 0), "X is dominant");

	sim_report(&s, 10, 3, 30);		/* shaky hand adds rotation */
	CHECK(s.out[0] == 100 && s.out[3] == 0, "rotation held back (%d, %d)", s.out[0], s.out[3]);

	sim_report(&s, 20, 0, 20);		/* X eases off ... */
	sim_report(&s, 30, 3, 50);		/* ... and rotation is now stronger, but not by much */
	CHECK(s.out[0] == 20, "X keeps passing unchanged: %d", s.out[0]);
	CHECK(s.out[3] == 0, "rotation still held back: %d", s.out[3]);
	CHECK(s.dom.axis == 0, "X is still dominant: %d", s.dom.axis);
}

static void test_clearly_stronger_takes_over(void)
{
	struct sim s;

	printf("an axis that is clearly stronger takes over:\n");
	sim_init(&s);

	sim_report(&s, 0, 0, 20);		/* a gentle pan along X */
	sim_report(&s, 10, 3, 55);		/* rotation, 2.75 times as strong: not enough */
	CHECK(s.dom.axis == 0, "not yet (axis %d)", s.dom.axis);
	sim_report(&s, 20, 3, 70);		/* 3.5 times as strong */
	CHECK(s.dom.axis == 3 && s.out[3] == 70 && only(s.out, 3),
			"rotation took over (axis %d, RX %d)", s.dom.axis, s.out[3]);
}

static void test_noise_first(void)
{
	struct sim s;

	printf("noise that is reported first does not hold on to the motion:\n");
	sim_init(&s);

	sim_report(&s, 0, 4, 5);		/* a bit of noise on RY, alone in its frame */
	CHECK(s.dom.axis == -1, "noise within the band does not become dominant (axis %d)", s.dom.axis);
	sim_report(&s, 8, 0, 9);		/* the real push on X starts ... */
	sim_report(&s, 16, 0, 40);		/* ... and quickly gets going */
	CHECK(s.dom.axis == 0 && s.out[0] == 40 && only(s.out, 0),
			"X took over (axis %d, X %d)", s.dom.axis, s.out[0]);
}

static void test_reversal_does_not_flicker(void)
{
	struct sim s;

	printf("reversing direction through zero keeps the axis, even next to a noisy one:\n");
	sim_init(&s);

	sim_report(&s, 0, 0, 50);		/* push X one way */
	sim_report(&s, 10, 0, 0);		/* ... it passes through zero ... */
	sim_report(&s, 12, 1, 3);		/* ... just as Y shows some noise */
	CHECK(s.out[1] == 0, "Y noise must not take over for an instant (%d)", s.out[1]);
	sim_report(&s, 25, 0, -50);		/* ... and X comes back the other way */
	CHECK(s.dom.axis == 0 && s.out[0] == -50 && s.out[1] == 0,
			"X is still dominant and passes: axis %d, X %d, Y %d", s.dom.axis, s.out[0], s.out[1]);
}

static void test_passing_through_zero(void)
{
	/* rotate one way, pass through the center, and carry on the other way.
	 * Close to zero the axis is weak for a moment, and a little noise on
	 * another axis is far stronger than that, but it must not take over
	 */
	static const int path[] = {100, 40, 8, 3, 0, -3, -9, -40, -100};
	struct sim s;
	int i, n = sizeof path / sizeof *path;

	printf("passing through zero on the way to the other side:\n");
	sim_init(&s);

	for(i=0; i<n; i++) {
		sim_report(&s, i * 15, 3, path[i]);
		if(i == 3) {
			sim_report(&s, i * 15 + 5, 1, 12);	/* noise on TY, 4 times the weak RX */
		}
		CHECK(s.dom.axis == 3, "step %d (RX %d): the dominant axis changed to %d", i, path[i], s.dom.axis);
		CHECK(s.out[3] == path[i] && s.out[1] == 0, "step %d: RX %d passes, TY held back (RX %d, TY %d)",
				i, path[i], s.out[3], s.out[1]);
	}
}

static void test_rest_offsets(void)
{
	/* the puck does not come back to exactly zero: the axis that was moved
	 * rests at -13, another one at 8 (the dead zone can't help with this)
	 */
	struct sim s;

	printf("axes that rest away from zero (-13, 8) still count as stopped:\n");
	sim_init(&s);

	sim_report(&s, 0, 0, 120);		/* push X */
	sim_report(&s, 50, 1, 8);		/* Y rests at 8 ... */
	sim_report(&s, 400, 0, -13);	/* ... and letting go leaves X at -13 */
	CHECK(s.dom.axis == 0, "X is still dominant right after letting go (axis %d)", s.dom.axis);

	sim_report(&s, 700, 2, 80);		/* much later, a push along Z */
	CHECK(s.dom.axis == 2 && s.out[2] == 80 && only(s.out, 2),
			"Z took over from an X that rests at -13 (axis %d, Z %d)", s.dom.axis, s.out[2]);

	/* and the other way around: the resting offsets are not candidates */
	sim_init(&s);
	sim_report(&s, 0, 0, -13);
	sim_report(&s, 10, 1, 8);
	sim_report(&s, 500, 3, 14);		/* still within the band */
	CHECK(s.dom.axis == -1, "nothing within +-%d starts a dominant axis (axis %d)", DOMAXIS_THRESHOLD, s.dom.axis);
	CHECK(s.out[0] == -13 && s.out[1] == 8 && s.out[3] == 14, "and it all passes as it is (%d, %d, %d)",
			s.out[0], s.out[1], s.out[3]);
	sim_report(&s, 520, 4, DOMAXIS_THRESHOLD + 1);
	CHECK(s.dom.axis == 4 && only(s.out, 4), "just beyond the band does (axis %d)", s.dom.axis);
}

static void test_slow_pass_through_the_center(void)
{
	/* the band is wide, so a slow reversal can stay inside it for more than
	 * the release time. The motion must still not go to the noisy axis
	 */
	struct sim s;

	printf("a slow reversal through the center does not go to a noisy axis:\n");
	sim_init(&s);

	sim_report(&s, 0, 3, 100);
	sim_report(&s, 40, 3, 12);		/* into the band */
	sim_report(&s, 60, 1, 14);		/* noise on TY, within the band */
	sim_report(&s, 300, 3, -10);	/* 260 ms inside it, still going */
	CHECK(s.out[1] == 14 || s.out[1] == 0, "TY is just noise here");
	CHECK(s.dom.axis != 1, "TY did not become dominant (axis %d)", s.dom.axis);
	sim_report(&s, 340, 3, -60);	/* out the other side */
	CHECK(s.dom.axis == 3 && s.out[3] == -60 && only(s.out, 3),
			"RX is dominant again and passes (axis %d, RX %d)", s.dom.axis, s.out[3]);
}

static void test_release_after_a_pause(void)
{
	struct sim s;

	printf("a pause of the dominant axis releases it, a short stop does not:\n");
	sim_init(&s);

	sim_report(&s, 0, 0, 100);
	sim_report(&s, 1000, 0, 0);		/* X stops */
	sim_report(&s, 1050, 1, 40);	/* 50 ms later the user starts on Y */
	CHECK(s.dom.axis == 0 && s.out[1] == 0, "too soon, X is still the dominant axis (axis %d, Y %d)", s.dom.axis, s.out[1]);

	sim_report(&s, 1120, 1, 42);	/* more than 100 ms after X stopped */
	CHECK(s.dom.axis == 1 && s.out[1] == 42 && only(s.out, 1),
			"Y took over after the pause (axis %d, Y %d)", s.dom.axis, s.out[1]);
}

static void test_no_stuck_axis(void)
{
	struct sim s;

	printf("an axis that never reads exactly zero does not hold the motion forever:\n");
	sim_init(&s);

	/* a real puck seldom has every other axis at exactly zero. X is moved
	 * and let go while RY keeps reading a small constant offset
	 */
	sim_report(&s, 0, 4, 6);		/* RY offset */
	sim_report(&s, 10, 0, 120);		/* push X */
	sim_report(&s, 500, 0, 0);		/* let go of X, RY is still 6 */
	sim_report(&s, 700, 2, 80);		/* then push Z, a long while later */
	CHECK(s.dom.axis == 2 && s.out[2] == 80 && only(s.out, 2),
			"Z takes over even though RY never went to zero (axis %d, Z %d)", s.dom.axis, s.out[2]);
}

static void test_held_back_values_are_kept(void)
{
	struct sim s;

	printf("the values of held back axes are not lost:\n");
	sim_init(&s);

	sim_report(&s, 0, 0, 100);
	sim_report(&s, 10, 3, 30);
	CHECK(s.stored[3] == 30, "stored RX value is intact: %d", s.stored[3]);
}

static void test_first_frame_and_signs(void)
{
	struct sim s;
	int v[6];

	printf("first frame picks the strongest axis, signs are kept:\n");

	sim_init(&s);
	memcpy(v, (int[]){10, -80, 30, 0, 0, 0}, sizeof v);
	domaxis_filter(&s.dom, v, 0);
	CHECK(v[1] == -80 && only(v, 1), "TY (-80) wins and keeps its sign");

	sim_init(&s);
	memcpy(v, (int[]){0, 0, 50, 0, 0, -50}, sizeof v);
	domaxis_filter(&s.dom, v, 0);
	CHECK(v[2] == 50 && only(v, 2), "a tie goes to the lower axis");

	sim_init(&s);
	memset(v, 0, sizeof v);
	domaxis_filter(&s.dom, v, 0);
	CHECK(s.dom.axis == -1 && only(v, -1), "an all zero frame has no dominant axis");
}

int main(void)
{
	test_ease_off();
	test_held_steady();
	test_other_axis_stays_out();
	test_clearly_stronger_takes_over();
	test_noise_first();
	test_passing_through_zero();
	test_rest_offsets();
	test_slow_pass_through_the_center();
	test_reversal_does_not_flicker();
	test_release_after_a_pause();
	test_no_stuck_axis();
	test_held_back_values_are_kept();
	test_first_frame_and_signs();

	if(failures) {
		printf("\n%d check(s) FAILED\n", failures);
		return 1;
	}
	printf("\nall dominant axis checks passed\n");
	return 0;
}
