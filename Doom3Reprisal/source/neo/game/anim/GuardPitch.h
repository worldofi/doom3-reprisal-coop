// The same clock drives the left hand, the armed projectile and the firing lock.
#ifndef REPRISAL_GUARD_PITCH_H
#define REPRISAL_GUARD_PITCH_H
namespace guardPitch {
	static constexpr int releaseMS = 950;
	static constexpr int durationMS = 1360;
	static constexpr int recoverMS = durationMS - releaseMS;
}
#endif
