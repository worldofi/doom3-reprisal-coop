// Optional, event-driven single-player scenery. No changes to the save layout.
#pragma once
extern const idEventDef EV_StationPulse;
class idAFEntity_Base;
namespace Station {
enum Greeting { ReturnSalute=7, Challenge, HandsUp, Shy, Accept, Flinch, Protest };
void Install();
bool Monitor(idPlayer &p,const renderView_t &view);
void KnockProp(idEntity &e,const idVec3 &at);
void TinContact(idEntity &can,const contactInfo_t &hit);
void StrikeScreen(idEntity &target,const contactInfo_t &hit,idPlayer &p);
void FoldSleeves(idAFEntity_Base &corpse);
void Hit(idEntity &target,const contactInfo_t &hit,const idVec3 &dir);
void Pulse(idEntity &target,int mode,const idVec3 &point,const idVec3 &axis);
void OnStep(idPlayer &p);
}
