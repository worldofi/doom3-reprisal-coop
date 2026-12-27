// Per-map counters live in the saved world dictionary. An ironman continuation
// or a normal save in the level resumes the very same counters.
namespace MissionStats {
void Add(const char *key,int n) {
	if ( gameLocal.world && !gameLocal.isMultiplayer && n>0 ) {
		idDict &s=gameLocal.world->spawnArgs;
		s.SetInt(key,s.GetInt(key)+n);
	}
}
void Threat(idEntity &actor,bool death,bool execution) {
	if ( gameLocal.isMultiplayer || !gameLocal.world || actor.spawnArgs.GetBool("rp_counted_dead") ||
		idStr::Icmpn(actor.GetEntityDefName(),"monster_",8) || actor.spawnArgs.GetBool("ally") ) return;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !p || static_cast<idAI &>(actor).team==p->team ) return;
	if ( !actor.spawnArgs.GetBool("rp_counted_enemy") ) {
		actor.spawnArgs.SetBool("rp_counted_enemy",true);
		Add("rp_seen");
	}
	if ( !death ) return;
	actor.spawnArgs.SetBool("rp_counted_dead",true);
	Add("rp_killed");
	if ( execution ) Add("rp_glory");
}

static void Setup() {
	idWorldspawn *w=gameLocal.world;
	if ( !w || gameLocal.isMultiplayer ) return;
	idDict &s=w->spawnArgs;
	const bool fresh=!s.FindKey("rp_level_start");
	if ( fresh ) {
		s.SetInt("rp_level_start",gameLocal.time);
		s.SetBool("rp_partial_report",gameLocal.time>2000);
	}
	// Count only physical pickups that actually exist in this run. Optional
	// expansion weapons and NG+ modules already owned never create impossible goals.
	for ( idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next() ) {
		const idDict &a=e->spawnArgs;
		if ( e->IsType(idItem::Type) ) {
			const char *key=a.GetString("module_owner",a.GetString("reprisal_lamp_owner"));
			if ( a.GetBool("remake_pistol_impact") ) key="remake_pistol_impact_owned";
			if ( a.GetBool("reprisal_smg_magazine") ) key="reprisal_smg_magazine_owned";
			if ( *key && !s.GetBool(va("rp_total_%s",key)) ) {
				s.SetBool(va("rp_total_%s",key),true); Add("rp_modules");
			}
		}
		if ( fresh && a.GetBool("rp_secret") && !a.FindKey("rp_secret_ref") ) {
			Add("rp_secrets");
			continue;
		}
		if ( !fresh || !a.GetString("gui_parm5")[0] || !a.GetString("gui_parm1")[0] ||
		     !a.GetString("gui_parm2")[0] || !a.GetString("gui_parm3")[0] ||
		     idStr::FindText(a.GetString("gui"),"cabinet",false)<0 || !a.GetString("target")[0] ) continue;
		e->spawnArgs.SetBool("rp_secret",true);
		Add("rp_secrets");
		if ( idEntity *relay=gameLocal.FindEntity(a.GetString("target")) ) {
			relay->spawnArgs.SetBool("rp_secret",true);
			relay->spawnArgs.Set("rp_secret_ref",e->GetName());
		}
	}
	if ( !fresh ) return;
	idStr map=gameLocal.GetMapName();
	map.StripFileExtension(); map.StripPath();
	// The stock maps lack a universal secrets counter. These are real discoveries,
	// not doors which happen to use the sound named 'secret_door'.
	if ( !map.Icmp("mc_underground") ) {
		s.SetBool("rp_check_storage",true);
		Add("rp_secrets");
	}
	const char *const scripts[]={"open_secrethatch","open_secretpanel","falling_floor_secret"};
	for ( const char *call : scripts ) {
		for ( idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next() ) {
			if ( e->spawnArgs.GetBool("rp_secret") ) continue;
			if ( idStr::FindText(e->spawnArgs.GetString("call"),call,false)<0 ) continue;
			e->spawnArgs.SetBool("rp_secret",true);
			Add("rp_secrets");
			break;
		}
	}
}
void Found(const idEntity &e) {
	if ( gameLocal.isMultiplayer || !gameLocal.world || !e.spawnArgs.GetBool("rp_secret") ) return;
	idDict &s=gameLocal.world->spawnArgs;
	const idStr tag=va("rp_opened_%s",e.spawnArgs.GetString("rp_secret_ref",e.GetName()));
	if ( s.GetBool(tag) ) return;
	s.SetBool(tag,true);
	Add("rp_discovered");
}
static void Storage(idPlayer *p) {
	if ( !p || !gameLocal.world || !gameLocal.world->spawnArgs.GetBool("rp_check_storage") ) return;
	const idVec3 at=p->GetPhysics()->GetOrigin();
	if ( at.x<2560 || at.x>2674 || at.y<-2338 || at.y>-2190 || at.z<76 || at.z>161 ) return;
	gameLocal.world->spawnArgs.Delete("rp_check_storage");
	Add("rp_discovered");
}

static int Input(const usercmd_t &cmd) {
	return (cmd.buttons & BUTTON_ATTACK) | (cmd.upmove>10?256:0);
}
}
