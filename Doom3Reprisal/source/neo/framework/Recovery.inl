// Keep one previous, overwritten campaign save. Never copy a one-life continuation.
extern const char *FS_ReprisalLoadOrder();
static idCVar rpBackup("com_saveRecovery","1",CVAR_SYSTEM|CVAR_ARCHIVE|CVAR_BOOL,"Keep previous overwritten campaign save");
static void KeepPreviousSlot(const idStr &source,const idStr &dest,const idStr &suffix) {
	const char *slot="savegames/rp_previous_21.save";
	if (!rpBackup.GetBool() || !source.Icmp(slot) || idStr::Icmp(cvarSystem->GetCVarString("fs_game"),"Doom3Reprisal")) return;
	const idStr file=fileSystem->RelativePathToOSPath(slot,"fs_savepath");
	idStr txt=file; txt.SetFileExtension("txt");
	idStr preview=file; preview.SetFileExtension("tga");
	const idStr gameTemp=file+suffix,txtTemp=txt+suffix;
	if (FILE *f=fopen(file,"rb")) {
		fclose(f);
		f=fopen(txt,"rb"); if (!f) return;
		char tag[32]={}; bool ours=fgets(tag,sizeof(tag),f) && !idStr::Cmpn(tag,"\"[RP Backup] ",13);
		fclose(f);
		if (!ours) return;
	}
	FILE *from=fopen(dest,"rb"); if(!from) return;
	fseek(from,0,SEEK_END); long bytes=ftell(from); rewind(from);
	if (bytes<64 || bytes>64*1024*1024 || Sys_GetDriveFreeSpace(cvarSystem->GetCVarString("fs_savepath"))<bytes/1048576+48) {
		fclose(from); return;
	}
	FILE *to=fopen(gameTemp,"wb");
	if (!to) { fclose(from); return; }
	char data[32768]; long left=bytes;
	while (left>0) {
		size_t n=Min(left,(long)sizeof(data));
		if (fread(data,1,n,from)!=n || fwrite(data,1,n,to)!=n) break;
		left-=n;
	}
	fclose(from);
	bool ok=fclose(to)==0 && !left;
	idStr name; source.ExtractFileBase(name); name.CapLength(41);
	FILE *desc=fopen(txtTemp,"wb");
	if (desc) {
		bool written=fprintf(desc,"\"[RP Backup] %s\"\n\"Reprisal\"\n\"\"\n",name.c_str())>0;
		ok=fclose(desc)==0 && written && ok;
	} else ok=false;
	if(!ok || !Sys_CommitSaveSlot(gameTemp,file,txtTemp,txt,NULL,preview)){
		remove(gameTemp);remove(txtTemp);
		common->Warning("Could not rotate Reprisal recovery slot");
	} else common->Printf("Reprisal backup of %s\n",name.c_str());
}
static bool CheckOverlaySet(const idDict &data) {
	const char *old=data.GetString("rp_overlays_21");
	if(!*old || idStr::Icmp(cvarSystem->GetCVarString("fs_game"),"Doom3Reprisal")) return true;
	const idStr current=*FS_ReprisalLoadOrder()?FS_ReprisalLoadOrder():"|";
	if(!idStr::Cmp(old,current)) return true;
	idStr msg=common->GetLanguageDict()->GetString("#str_94100");
	idStr missing;
	for(const char *p=old+1;*p;){
		const char *end=strchr(p,'|'); if(!end) break;
		idStr entry(p,0,int(end-p));
		if(entry.Length() && current.Find(va("|%s|",entry.c_str()))<0) {
			if(missing.Length()) missing+=", ";
			entry.RemoveColors(); missing+=entry;
		}
		p=end+1;
	}
	common->Printf("Reprisal save add-ons %s current %s\n",old,current.c_str());
	if(missing.Length()) {
		msg=common->GetLanguageDict()->GetString("#str_94101"); msg+=" ";
		if(missing.Length()>72){missing.CapLength(69);missing+="...";}
		msg+=missing;
	}
	msg+="\n";msg+=common->GetLanguageDict()->GetString("#str_94102");
	const char *answer=session->MessageBox(MSG_YESNO,msg,"Reprisal",true,"yes");
	return answer && *answer;
}
