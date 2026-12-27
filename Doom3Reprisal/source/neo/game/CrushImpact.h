#pragma once
// Called by the failed-push cleanup or after lethal stock mover damage.
// Do not spawn, trace or retain a pointer inside the physics push transaction.
inline void QueueCrushImpact( idEntity &victim ) {
	if ( gameLocal.isMultiplayer || !gameLocal.world || gameLocal.inCinematic ||
	     !g_bloodEffects.GetBool() || !g_goreExtras.GetBool() || victim.IsHidden() ||
	     victim.spawnArgs.GetBool("rp_crush_sent") || victim.spawnArgs.GetBool("boss") ||
	     victim.spawnArgs.GetBool("noDamage") || victim.spawnArgs.GetBool("noblood") ||
	     victim.spawnArgs.GetBool("ally") || victim.spawnArgs.GetBool("reprisal_hot_scrap") ) return;
	idDict &s=gameLocal.world->spawnArgs;
	if ( gameLocal.time<s.GetInt("rp_crush_next") ) return;
	s.SetVector("rp_crush_position",victim.GetPhysics()->GetAbsBounds().GetCenter());
	s.SetInt("rp_crush_at",gameLocal.time);
	s.SetInt("rp_crush_next",gameLocal.time+210);
	victim.spawnArgs.SetBool("rp_crush_sent",true);
}
