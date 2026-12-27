// Doom 3 Reprisal - GPL-3.0-or-later
#ifndef REPRISAL_PELLET_TRACE_H
#define REPRISAL_PELLET_TRACE_H

struct renderEntity_s;

// One pellet can traverse several actors. Limit the contact path to its
// synchronous physics queries, restoring the previous mode on every exit.
// Only the exact, stack-local volume probe can omit the final lighting pass.
class idScopedPelletTrace {
	static const idScopedPelletTrace *&Current() {
		static thread_local const idScopedPelletTrace *scope = NULL;
		return scope;
	}
	const idScopedPelletTrace *const previous;
	const renderEntity_s *const volume;
public:
	explicit idScopedPelletTrace( const renderEntity_s *probe = NULL ) :
			previous( Current() ), volume( probe ) {
		if ( !probe || Active() ) Current() = this;
	}
	~idScopedPelletTrace() { Current() = previous; }
	idScopedPelletTrace( const idScopedPelletTrace & ) = delete;
	static bool Active() { return Current() && !Current()->volume; }
	static bool Measuring( const renderEntity_s &pose ) { return Current() && Current()->volume == &pose; }
};

#endif
