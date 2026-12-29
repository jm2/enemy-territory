/* FS_ReadFile, FS_FreeFile, FS_FCloseFile and FS_Shutdown from files.c, over the
 * real temp hunk from common.c (Hunk_AllocateTempMemory and the code it shares),
 * extracted by run.sh: their files need the whole engine. The search path is one
 * pack, and FS_FOpenFileRead opens a file in it as files.c does, on the pack's
 * shared handle.
 *
 * A file too big for the temp hunk drops the game, as retail. The drop left the
 * file open and the load count raised: each time, one of the MAX_FILE_HANDLES
 * slots was lost, until every open dropped, and a size of INT_MAX overflowed
 * len + 1. FS_Shutdown closed only the game modules' handles, so a handle on a
 * pack's shared stream was left pointing at the pack it freed. Run under ASan. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/game/q_shared.h"
#include "../../src/qcommon/qcommon.h"
#include "../../src/qcommon/unzip.h"
#undef vsnprintf

static jmp_buf dropJump;
static int expectDrop;
static char lastError[256];
void QDECL Com_Error( int level, const char *fmt, ... ) {
	va_list args;
	va_start( args, fmt );
	vsnprintf( lastError, sizeof( lastError ), fmt, args );
	va_end( args );
	if ( !expectDrop || level != ERR_DROP ) {
		printf( "FAIL: unexpected error %d: %s\n", level, lastError );
		exit( 1 );
	}
	expectDrop = 0;
	longjmp( dropJump, 1 );
}
void QDECL Com_Printf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_DPrintf( const char *fmt, ... ) { (void)fmt; }
void Com_Memset( void *d, const int v, const size_t c ) { memset( d, v, c ); }
void Com_Memcpy( void *d, const void *s, const size_t c ) { memcpy( d, s, c ); }
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }
#ifdef ZONE_DEBUG
void *Z_MallocDebug( int size, char *label, char *file, int line ) { return calloc( 1, size ); }
#else
void *Z_Malloc( int size ) { return calloc( 1, size ); }
#endif
void Z_Free( void *p ) { free( p ); }
void Cmd_RemoveCommand( const char *name ) { (void)name; }
void Sys_EndStreamedFile( fileHandle_t f ) { (void)f; }

/* the real temp hunk, in a block of HUNK bytes */
#define HUNK ( 64 * 1024 )
#include HUNK_INC

#include FS_TYPES_INC
static searchpath_t *fs_searchpaths;
static int fs_loadStack, fs_loadCount;
cvar_t *com_journal;
fileHandle_t com_journalDataFile;

/* the pack: its shared stream, and whether it was closed */
static int packStream, packClosed, streamCloses, closedAfterPack;
int unzCloseCurrentFile( unzFile file ) {
	if ( file == (unzFile)&packStream ) {
		streamCloses++;
		closedAfterPack += packClosed;
	}
	return UNZ_OK;
}
int unzClose( unzFile file ) {
	if ( file == (unzFile)&packStream ) {
		packClosed = 1;
	} else {
		free( file );       // a unique open's own stream
	}
	return UNZ_OK;
}

/* FS_FOpenFileRead's pack branch: a handle on the shared stream, or a unique one on its own */
static int fileLength, shortRead;
static fileHandle_t FS_HandleForFile( void );
int FS_FOpenFileRead( const char *filename, fileHandle_t *file, qboolean uniqueFILE ) {
	*file = FS_HandleForFile();
	fsh[*file].handleFiles.file.z = uniqueFILE ? malloc( 1 ) : (unzFile)&packStream;
	fsh[*file].handleFiles.unique = uniqueFILE;
	fsh[*file].zipFile = qtrue;
	Q_strncpyz( fsh[*file].name, filename, sizeof( fsh[*file].name ) );
	return fileLength;
}
int FS_Read( void *buffer, int len, fileHandle_t f ) {
	(void)f;
	memset( buffer, 'x', len );
	return shortRead ? len / 2 : len;
}
int FS_Write( const void *buffer, int len, fileHandle_t f ) { (void)buffer; (void)f; return len; }
void FS_Flush( fileHandle_t f ) { (void)f; }

#include FS_READ_INC

static int failures;
static void Check( int ok, const char *what ) {
	if ( !ok ) {
		printf( "FAIL: %s\n", what );
		failures++;
	}
}

static int OpenHandles( void ) {
	int i, n = 0;
	for ( i = 0; i < MAX_FILE_HANDLES; i++ ) {
		n += fsh[i].handleFiles.file.o != NULL;
	}
	return n;
}

/* the drop FS_ReadFile gives for a file of len bytes, 1 if it dropped */
static int ReadDrops( int len, void **buffer ) {
	fileLength = len;
	*buffer = (void *)1;
	expectDrop = 1;
	if ( setjmp( dropJump ) ) {
		return 1;
	}
	FS_ReadFile( "maps/big.bsp", buffer );
	expectDrop = 0;
	return 0;
}

static void Reads( void ) {
	static const int lengths[] = { HUNK, INT_MAX, -5 };
	void *buffer, *second;
	char what[128];
	int i, j;

	/* a file that fits: read, closed, counted until freed */
	fileLength = 100;
	Check( FS_ReadFile( "maps/small.bsp", &buffer ) == 100 && buffer && ( (char *)buffer )[99] == 'x' && ( (char *)buffer )[100] == 0,
		   "a file that fits is read, with its trailing 0" );
	Check( OpenHandles() == 0 && FS_LoadStack() == 1, "its handle is closed and the load counted" );
	FS_FreeFile( buffer );
	Check( FS_LoadStack() == 0 && hunk_temp->temp == hunk_temp->permanent, "freed, the temp hunk is empty again" );

	/* too big, past INT_MAX's len + 1, or a negative length: a drop, with nothing left open */
	for ( i = 0; i < (int)( sizeof( lengths ) / sizeof( lengths[0] ) ); i++ ) {
		for ( j = 0; j < MAX_FILE_HANDLES + 2; j++ ) {
			if ( !ReadDrops( lengths[i], &buffer ) || buffer != NULL || OpenHandles() != 0 || FS_LoadStack() != 0 ) {
				snprintf( what, sizeof( what ), "a file of %d bytes drops with no handle left open, read %d", lengths[i], j + 1 );
				Check( 0, what );
				break;
			}
		}
		Check( strstr( lastError, "maps/big.bsp" ) != NULL, "the drop names the file" );
	}

	/* the slots are all still there, and the hunk as it was */
	fileLength = 10;
	Check( FS_ReadFile( "maps/a.bsp", &buffer ) == 10 && FS_ReadFile( "maps/b.bsp", &second ) == 10 && FS_LoadStack() == 2,
		   "after the drops, files are read as before" );
	FS_FreeFile( second );
	FS_FreeFile( buffer );
	Check( FS_LoadStack() == 0 && hunk_temp->temp == hunk_temp->permanent, "and freed as before" );

	/* a short read gives no buffer, as before */
	shortRead = 1;
	Check( FS_ReadFile( "maps/short.bsp", &buffer ) == -1 && buffer == NULL && OpenHandles() == 0 && FS_LoadStack() == 0, "a short read" );
	shortRead = 0;
	printf( "fsread: a file too big for the temp hunk drops with its handle closed, %d times over\n", MAX_FILE_HANDLES + 2 );
}

/* The temp allocation that does not drop: NULL where the other drops, nothing taken */
static void TryAllocate( void ) {
	int temp = hunk_temp->temp;
	void *p;

	Check( Hunk_TryAllocateTempMemory( HUNK ) == NULL && Hunk_TryAllocateTempMemory( -1 ) == NULL && Hunk_TryAllocateTempMemory( INT_MAX ) == NULL &&
		   hunk_temp->temp == temp, "a temp block too big is refused with nothing taken" );
	expectDrop = 1;
	if ( !setjmp( dropJump ) ) {
		Hunk_AllocateTempMemory( HUNK );
		expectDrop = 0;
		Check( 0, "Hunk_AllocateTempMemory still drops" );
	}
	Check( strstr( lastError, "Hunk_AllocateTempMemory: failed on" ) != NULL, "with its message" );
	p = Hunk_TryAllocateTempMemory( 1000 );
	Check( p && hunk_temp->temp > temp, "a block that fits is taken" );
	Hunk_FreeTempMemory( p );
	Check( hunk_temp->temp == temp, "and given back" );
	printf( "fsread: Hunk_TryAllocateTempMemory refuses what Hunk_AllocateTempMemory drops for\n" );
}

/* FS_Shutdown: the modules' handles and those on the pack's shared stream are closed
 * before the pack is; a unique stream, which owns its own, stays open, as retail. */
static void Shutdown( void ) {
	fileHandle_t shared, unique, module;

	fileLength = 10;
	FS_FOpenFileRead( "sound/a.wav", &shared, qfalse );
	FS_FOpenFileRead( "demos/a.dm_84", &unique, qtrue );
	FS_FOpenFileRead( "scripts/a.txt", &module, qfalse );
	fsh[module].fileSize = 10;          // as FS_FOpenFileByMode marks it
	streamCloses = 0;
	FS_Shutdown( qfalse );
	Check( packClosed && streamCloses == 2 && !closedAfterPack, "both shared handles closed, before the pack" );
	Check( !fsh[shared].handleFiles.file.z && !fsh[module].handleFiles.file.z, "their slots are free" );
	Check( fsh[unique].handleFiles.file.z && fsh[unique].handleFiles.unique, "a unique stream stays open" );
	free( fsh[unique].handleFiles.file.z );
	printf( "fsread: FS_Shutdown closes every handle on a pack it frees, and keeps unique streams\n" );
}

int main( void ) {
	static pack_t *pack;

	setvbuf( stdout, NULL, _IONBF, 0 );     // UBSan's abort loses what is buffered
	s_hunkData = calloc( 1, HUNK );
	s_hunkTotal = HUNK;
	hunk_permanent = &hunk_low;
	hunk_temp = &hunk_high;

	pack = calloc( 1, sizeof( *pack ) );
	pack->handle = (unzFile)&packStream;
	fs_searchpaths = calloc( 1, sizeof( *fs_searchpaths ) );
	fs_searchpaths->pack = pack;

	Reads();
	TryAllocate();
	Shutdown();
	free( s_hunkData );
	if ( failures ) {
		printf( "fsread: %d FAILED\n", failures );
		return 1;
	}
	printf( "fsread: all passed\n" );
	return 0;
}
