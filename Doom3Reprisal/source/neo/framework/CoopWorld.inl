// Host-side cooperative world saves. The dedicated server owns the files; the
// host's own client only asks for them over the password-protected remote console.
static idCVar coop_hostData( "coop_hostData", "", CVAR_SYSTEM | CVAR_INIT, "local folder with the host's cooperative saves" );

static const int coopWorldMagic = 0x43574c44;	// CWLD

idStr idSessionLocal::CoopSavePath( const char *name ) const {
	if ( !name || !name[0] ) {
		return "coop/world.dat";
	}
	idStr file = name;
	ScrubSaveGameFileName( file );
	return "coop/saves/" + file + ".save";
}

bool idSessionLocal::CoopHost() const {
	return idAsyncNetwork::client.IsActive() && coop_hostData.GetString()[0] &&
		idAsyncNetwork::clientRemoteConsolePassword.GetString()[0] &&
		!idStr::Icmp( mapSpawnData.serverInfo.GetString( "si_gameType" ), "Coop" );
}

idStr idSessionLocal::CoopHostFile( const char *relative ) const {
	return va( "%s/%s", coop_hostData.GetString(), relative );
}

bool idSessionLocal::CoopRequest( const char *command, const char *name ) {
	if ( !CoopHost() ) {
		common->Printf( "Only the host can save or load a cooperative game.\n" );
		return false;
	}
	idStr file = name;
	ScrubSaveGameFileName( file );
	if ( !file.Length() ) {
		return false;
	}
	idAsyncNetwork::client.RemoteConsole( va( "%s \"%s\"", command, file.c_str() ) );
	return true;
}

// Newest first, like the campaign list.
void idSessionLocal::ListCoopSaves( idStrList &names, idList<int64_t> &times ) const {
	idStrList files;
	const idStr directory = CoopHostFile( "coop/saves" );
	Sys_ListFiles( directory, ".save", files );
	names.Clear();
	times.Clear();
	for ( int i = 0; i < files.Num(); ++i ) {
		const int64_t stamp = Sys_FileModificationTimeNS( va( "%s/%s", directory.c_str(), files[i].c_str() ), 0 );
		int at = 0;
		while ( at < times.Num() && times[at] >= stamp ) {
			++at;
		}
		files[i].StripFileExtension();
		names.Insert( files[i], at );
		times.Insert( stamp, at );
	}
}

void idSessionLocal::ReadCoopDescription( const char *name, idStr &title, idStr &map, idStr &shot ) const {
	title = name;
	map.Clear();
	shot = "guis/assets/blankLevelShot";
	idFile *file = fileSystem->OpenExplicitFileRead( CoopHostFile( va( "coop/saves/%s.txt", name ) ) );
	if ( !file ) {
		return;
	}
	char text[1024];
	const int bytes = file->Read( text, sizeof( text ) - 1 );
	fileSystem->CloseFile( file );
	if ( bytes <= 0 ) {
		return;
	}
	text[bytes] = '\0';
	idLexer lexer( LEXFL_NOERRORS | LEXFL_NOSTRINGCONCAT );
	lexer.LoadMemory( text, bytes, "cooperative save description" );
	idToken token;
	if ( lexer.ReadToken( &token ) ) title = token;
	if ( lexer.ReadToken( &token ) ) map = token;
	if ( lexer.ReadToken( &token ) && token.Length() ) shot = token;
}

// Validates the whole envelope before a running game is touched. On success the
// returned file is positioned at the game payload.
idFile *idSessionLocal::OpenCoopArchive( const char *name, idStr &map, int &time, int &frame ) const {
	const idStr path = CoopSavePath( name );
	idFile *file = fileSystem->OpenFileRead( path, false );
	if ( !file ) {
		common->Printf( "Cooperative save not found: %s\n", path.c_str() );
		return NULL;
	}
	const char *problem = NULL;
	int magic = 0, version = 0, footer = 0, length = 0, count = 0;
	time = frame = 0;
	if ( file->Length() < 1024 ) {
		problem = "truncated file";
	} else {
		file->Seek( -4, FS_SEEK_END );
		file->ReadInt( footer );
		file->Seek( 0, FS_SEEK_SET );
		file->ReadInt( magic );
		file->ReadInt( version );
		file->ReadInt( length );
		if ( magic != coopWorldMagic || footer != coopWorldMagic ) problem = "incomplete archive";
		else if ( version != 1 ) problem = "unsupported version";
		else if ( length < 6 || length > 128 ) problem = "invalid map name";
	}
	if ( !problem ) {
		file->Seek( -4, FS_SEEK_CUR );
		file->ReadString( map );
		file->ReadInt( time );
		file->ReadInt( frame );
		file->ReadInt( count );
		if ( map.Icmpn( "maps/", 5 ) || map.Find( ".." ) >= 0 || map.Find( ':' ) >= 0 ) problem = "invalid map name";
		else if ( time < 0 || time > 0x60000000 || frame < 0 || frame > 0x60000000 ) problem = "invalid clock";
		else if ( count < 0 || count > MAX_ASYNC_CLIENTS ) problem = "invalid player count";
	}
	idStrList identities;
	int usedSlots = 0;
	for ( int i = 0; !problem && i < count; ++i ) {
		int slot = -1;
		length = 0;
		file->ReadInt( slot );
		file->ReadInt( length );
		if ( slot < 0 || slot >= MAX_ASYNC_CLIENTS || ( usedSlots & ( 1 << slot ) ) || length < 1 || length > 256 ) {
			problem = "invalid player slot";
			break;
		}
		idStr identity;
		file->Seek( -4, FS_SEEK_CUR );
		file->ReadString( identity );
		usedSlots |= 1 << slot;
		if ( identities.FindIndex( identity ) >= 0 ) problem = "duplicate player identity";
		identities.Append( identity );
	}
	if ( !problem ) {
		map = map.Right( map.Length() - 5 );
		if ( fileSystem->FindFile( va( "maps/%s.map", map.c_str() ), false ) == FIND_NO ) problem = "map is not installed";
	}
	if ( problem ) {
		common->Printf( "Cannot load cooperative save %s: %s\n", path.c_str(), problem );
		fileSystem->CloseFile( file );
		return NULL;
	}
	return file;
}

// Called by the server right before the map change that restores the world.
bool idSessionLocal::BeginCoopRestore( int &time, int &frame ) {
	if ( coopRestoreFile ) {
		fileSystem->CloseFile( coopRestoreFile );
		coopRestoreFile = NULL;
	}
	if ( !coopRestorePending ) {
		return false;
	}
	coopRestorePending = false;
	idStr map;
	coopRestoreFile = OpenCoopArchive( coopRestoreName, map, time, frame );
	return coopRestoreFile != NULL;
}

void idSessionLocal::RestoreCoopWorld( const char *mapName ) {
	idFile *file = coopRestoreFile;
	coopRestoreFile = NULL;
	// The sound and render readers select their layout by the session save version.
	const int previousVersion = savegameVersion;
	savegameVersion = SAVEGAME_VERSION;
	const bool restored = game->InitFromSaveGame( mapName, rw, sw, file );
	savegameVersion = previousVersion;
	fileSystem->CloseFile( file );
	if ( !restored ) {
		common->Error( "The cooperative save does not match the installed game scripts. The file was not changed." );
	}
	// Current host choices win over the settings stored with the world.
	game->SetServerInfo( mapSpawnData.serverInfo );
	common->Printf( "Cooperative world restored: %s\n", mapName );
}

// coop_load [name]
static void CoopLoad_f( const idCmdArgs &args ) {
	sessLocal.LoadCoopWorld( args.Argv( 1 ) );
}

bool idSessionLocal::LoadCoopWorld( const char *name ) {
	if ( idAsyncNetwork::client.IsActive() ) {
		common->Printf( "Cooperative worlds are loaded by the server.\n" );
		return false;
	}
	idStr map;
	int time, frame;
	idFile *file = OpenCoopArchive( name, map, time, frame );
	if ( !file ) {
		return false;
	}
	fileSystem->CloseFile( file );
	// A world saved with other gameplay data would stop the running server halfway through.
	idStr description = CoopSavePath( name );
	description.SetFileExtension( ".txt" );
	idLexer lexer( LEXFL_NOERRORS | LEXFL_NOSTRINGCONCAT );
	idToken token;
	if ( lexer.LoadFile( description ) && lexer.ReadToken( &token ) && lexer.ReadToken( &token ) && lexer.ReadToken( &token ) &&
		lexer.ReadToken( &token ) && token.Icmp( cvarSystem->GetCVarString( "si_coopAddon" ) ) ) {
		common->Printf( "Cannot load cooperative save: it was made %s.\n", token.Length() ? va( "with addon %s", token.c_str() ) : "without the addon" );
		return false;
	}
	coopRestoreName = name;
	coopRestorePending = true;
	cvarSystem->SetCVarString( "si_map", map );
	cvarSystem->SetCVarString( "si_gameType", "Coop" );
	common->Printf( "Loading cooperative save on %s\n", map.c_str() );
	cmdSystem->BufferCommandText( CMD_EXEC_APPEND, idAsyncNetwork::server.IsActive() ? "nextMap\n" : "spawnServer\n" );
	return true;
}
