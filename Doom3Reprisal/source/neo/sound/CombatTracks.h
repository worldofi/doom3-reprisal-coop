// Reprisal custom combat music. GPL-2.0-or-later.
#ifndef REPRISAL_COMBAT_TRACKS_H
#define REPRISAL_COMBAT_TRACKS_H
// idlib redirects these names after platform.h. Keep the CRT's own
// declarations intact, then restore the engine redirects.
#pragma push_macro("snprintf")
#pragma push_macro("vsnprintf")
#undef snprintf
#undef vsnprintf
#include <memory>
#include <string>
#include <vector>
#pragma pop_macro("vsnprintf")
#pragma pop_macro("snprintf")

class idSoundEmitter;

namespace CombatTracks {
struct Clip {
    std::vector<short> pcm;    // interleaved stereo, 44.1 kHz
    int loopStart = 0;         // first frame after the one-time lead-in
    int Frames() const { return static_cast<int>(pcm.size()/2); }
    void Gather(int offset, int count, float *out, bool loop) const;
};
using Audio = std::shared_ptr<const Clip>;

// Only the main thread controls the player. The audio thread owns an
// immutable reference per channel and never waits on the analysis worker.
void Start(const char *gameRoot, const char *profileRoot);
void Shutdown();
std::string Status();
Audio ForShader(const char *shader);
#ifndef GAME_DLL
int BeginFight(int savedId = 0);
void RestoreChannels(idSoundEmitter *emitter);
#else
inline int BeginFight(int = 0) { return 0; }
inline void RestoreChannels(idSoundEmitter *) {}
#endif
}
#endif
