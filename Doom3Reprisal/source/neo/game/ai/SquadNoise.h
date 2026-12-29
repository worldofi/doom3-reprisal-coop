#pragma once
#include "../Player.h"
// Local game-space cues. Store one fresh event per category on the player,
// not a permanent event stream on every actor.
namespace SquadNoise {
enum Kind { Alert=1,Glass,Explosion,Power };
static inline void Emit(Kind kind,const idVec3 &at) {
	if(!gameLocal.world || gameLocal.isMultiplayer || gameLocal.inCinematic)return;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if(!p || !p->spawnArgs.GetInt("rp_squad") || (at-p->GetPhysics()->GetOrigin()).LengthSqr()>Square(1080.f))return;
	auto &s=p->spawnArgs;
	const int now=gameLocal.time;
	if(kind==Alert && now<s.GetInt("rp_noise_quiet"))return;
	if(kind==Explosion) {
		s.SetInt("rp_blast_tick",now);s.SetVector("rp_blast_source",at);
	} else {
		s.SetInt("rp_noise_tick",now);s.SetVector("rp_noise_source",at);s.SetInt("rp_noise_kind",int(kind));
		s.SetInt("rp_noise_quiet",now+(kind==Alert?310:1160));
	}
}
}
