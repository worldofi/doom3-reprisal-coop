/*
===========================================================================

Doom 3 GPL Source Code
Copyright (C) 1999-2011 id Software LLC, a ZeniMax Media company.

This file is part of the Doom 3 GPL Source Code ("Doom 3 Source Code").

Doom 3 Source Code is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Doom 3 Source Code is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Doom 3 Source Code.  If not, see <http://www.gnu.org/licenses/>.

In addition, the Doom 3 Source Code is also subject to certain additional terms. You should have received a copy of these additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Doom 3 Source Code.  If not, please request a copy in writing from id Software at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.

===========================================================================
*/

#ifdef _WIN32
// The Remake runtime uses the Windows thread pool on Windows 7 and newer.
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0601
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#endif
#endif

#include "sys/platform.h"
#include "sys/parallel.h"
#include "framework/CVarSystem.h"

static idCVar r_renderWorkers( "r_renderWorkers", "0", CVAR_RENDERER | CVAR_INTEGER | CVAR_ARCHIVE,
	"CPU threads for parallel render work, including the caller (0 = automatic, 1 = serial)" );

#ifdef _WIN32
static int AvailableProcessors() {
	DWORD_PTR processMask, systemMask;
	if ( GetProcessAffinityMask( GetCurrentProcess(), &processMask, &systemMask ) && processMask &&
			( GetActiveProcessorGroupCount() == 1 || processMask != systemMask ) ) {
		int count = 0;
		while ( processMask ) {
			processMask &= processMask - 1;
			++count;
		}
		return count;
	}
	const DWORD count = GetActiveProcessorCount( ALL_PROCESSOR_GROUPS );
	return count ? (int)count : 1;
}

struct rangeBatch_t {
	rangeJob_t run;
	void *context;
	int count;
	int parts;
	volatile LONG next;
#if defined(_M_X64) || defined(__x86_64__)
	unsigned int mxcsr;
#endif
};

static void RunRanges( rangeBatch_t &batch ) {
	for ( LONG i = InterlockedIncrement( &batch.next ); i < batch.parts; i = InterlockedIncrement( &batch.next ) ) {
		const int begin = (int)( (int64_t)batch.count * i / batch.parts );
		const int end = (int)( (int64_t)batch.count * (i + 1) / batch.parts );
		batch.run( batch.context, begin, end );
	}
}

static void CALLBACK RunWorker( PTP_CALLBACK_INSTANCE, void *context, PTP_WORK ) {
	rangeBatch_t &batch = *static_cast<rangeBatch_t *>( context );
#if defined(_M_X64) || defined(__x86_64__)
	const unsigned int saved = _mm_getcsr();
	_mm_setcsr( batch.mxcsr );
#endif
	RunRanges( batch );
#if defined(_M_X64) || defined(__x86_64__)
	_mm_setcsr( saved );
#endif
}
#endif

int Sys_RenderWorkerCount() {
#ifdef _WIN32
	static const int available = AvailableProcessors();
	const int requested = r_renderWorkers.GetInteger();
	return requested > 0 && requested < available ? requested : available;
#else
	return 1;
#endif
}

void Sys_ParallelFor( int count, int grain, rangeJob_t run, void *context ) {
	if ( count <= 0 ) {
		return;
	}
#ifdef _WIN32
	assert( grain > 0 );
	const int parts = Min( Sys_RenderWorkerCount(), count / grain );
	if ( parts > 1 ) {
		rangeBatch_t batch = { run, context, count, parts, -1 };
#if defined(_M_X64) || defined(__x86_64__)
		batch.mxcsr = _mm_getcsr();
#endif
		PTP_WORK work = CreateThreadpoolWork( RunWorker, &batch, NULL );
		if ( work ) {
			for ( int i = 1; i < parts; ++i ) {
				SubmitThreadpoolWork( work );
			}
			RunRanges( batch );
			WaitForThreadpoolWorkCallbacks( work, TRUE );
			CloseThreadpoolWork( work );
			return;
		}
	}
#endif
	run( context, 0, count );
}
