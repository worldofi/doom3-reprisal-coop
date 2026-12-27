#pragma once
class idEntity;
namespace MissionStats {
	void Add(const char *key,int n=1);
	void Threat(idEntity &actor,bool death,bool execution);
	void Found(const idEntity &e);
}
