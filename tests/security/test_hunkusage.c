/* hunkusage.dat, the loading bar's record of each map's memory. It is read from the
 * search path, so a pk3 a server sent can hold it: one of any size was read into the
 * zone, where running out ends the game, and one with an odd word dropped every map. */
#include "../../src/game/q_shared.h"
#include "../../src/qcommon/qcommon.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *file;            // what the search path finds
static int fileLength;
static char written[65536];         // the copy in the game folder
static int writtenLength, opens, blocks, biggest;
int com_expectedhunkusage;
static struct { char mapname[MAX_QPATH]; } cl;

static int failures;
static void Check( int ok, const char *what ) {
	if ( !ok ) {
		fprintf( stderr, "hunkusage regression failed: %s\n", what );
		failures++;
	}
}
#undef vsnprintf
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }
void QDECL Com_Printf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_Error( int level, const char *fmt, ... ) { fprintf( stderr, "hunkusage regression failed: Com_Error %d %s", level, fmt ); exit( 1 ); }
void *Z_Malloc( int size ) {
	blocks++;
	if ( size > biggest ) {
		biggest = size;
	}
	return calloc( 1, size );
}
void Z_Free( void *p ) { blocks--; free( p ); }
int Cvar_VariableIntegerValue( const char *name ) { return !strcmp( name, "com_hunkused" ) ? 1234 : 0; }

int FS_FOpenFileByMode( const char *name, fileHandle_t *f, fsMode_t mode ) {
	*f = mode == FS_READ ? 1 : 2;
	if ( mode == FS_READ && !file ) {
		*f = 0;
		return -1;
	}
	opens++;
	return mode == FS_READ ? fileLength : 0;
}
fileHandle_t FS_FOpenFileWrite( const char *name ) { opens++; writtenLength = 0; return 2; }
int FS_Read( void *buffer, int len, fileHandle_t f ) { memcpy( buffer, file, len ); return len; }
int FS_Write( const void *buffer, int len, fileHandle_t f ) {
	memcpy( written + writtenLength, buffer, len );
	writtenLength += len;
	written[writtenLength] = 0;
	return len;
}
void FS_FCloseFile( fileHandle_t f ) { opens--; }

#include HUNKUSAGE_INC

static void Use( const char *text, int length ) {
	file = text;
	fileLength = length;
	written[0] = 0;
	writtenLength = biggest = 0;
	com_expectedhunkusage = 0;
}

int main( void ) {
	static char big[1 << 20];

	Q_strncpyz( cl.mapname, "maps/oasis.bsp", sizeof( cl.mapname ) );

	Use( "maps/radar.bsp 11\nmaps/oasis.bsp 22\n", 36 );
	CL_SetExpectedHunkUsage( "maps/oasis.bsp" );
	Check( com_expectedhunkusage == 22, "the client reads a map's entry" );
	SV_SetExpectedHunkUsage( "maps/radar.bsp" );
	Check( com_expectedhunkusage == 11, "the server reads a map's entry" );
	CL_UpdateLevelHunkUsage();
	Check( !strcmp( written, "maps/radar.bsp 11\nmaps/oasis.bsp 1234\n" ), "an entry is replaced" );

	Use( NULL, 0 );
	CL_SetExpectedHunkUsage( "maps/oasis.bsp" );
	Check( com_expectedhunkusage == -1, "no file, no expectation" );
	CL_UpdateLevelHunkUsage();
	Check( !strcmp( written, "maps/oasis.bsp 1234\n" ), "a file is started" );

	Use( "maps/radar.bsp 11\nodd", 21 );
	CL_UpdateLevelHunkUsage();
	Check( strstr( written, "maps/radar.bsp 11\n" ) && strstr( written, "maps/oasis.bsp 1234\n" ), "a word too many drops nothing" );

	memset( big, ' ', sizeof( big ) );
	memcpy( big, "maps/oasis.bsp 22\n", 18 );
	Use( big, sizeof( big ) );
	CL_SetExpectedHunkUsage( "maps/oasis.bsp" );
	Check( com_expectedhunkusage == -1, "the client ignores a huge file" );
	com_expectedhunkusage = 0;
	SV_SetExpectedHunkUsage( "maps/oasis.bsp" );
	Check( com_expectedhunkusage == -1, "the server ignores a huge file" );
	writtenLength = 5;
	memcpy( written, "junk ", 6 );
	CL_UpdateLevelHunkUsage();
	Check( !strcmp( written, "maps/oasis.bsp 1234\n" ), "a huge file is started again" );
	Check( biggest <= MAX_HUNKUSAGE_FILE + 1, "no huge file is read" );

	Check( !opens && !blocks, "every file is closed and every block freed" );
	if ( failures ) {
		return 1;
	}
	puts( "hunkusage: passed" );
	return 0;
}
