/* The handle calls of files.c, extracted by run.sh: read, write, seek, tell, flush, length
 * and close. Only native code calls them, the engine and the linked modules, so a bad handle
 * is a bug there. Handle 64 passed FS_FileForHandle's range test and read past the table;
 * the other calls had no range test, read a closed slot's NULL FILE, and FS_Flush handed a
 * pk3 entry's decoder to fflush as a FILE (Q3A 1941de0c). Run under ASan. */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/game/q_shared.h"
#include "../../src/qcommon/qcommon.h"
#include "../../src/qcommon/unzip.h"
#undef vsnprintf

static jmp_buf dropJump;
static int drops;
void QDECL Com_Error( int level, const char *fmt, ... ) {
	if ( level != ERR_DROP ) {
		printf( "FAIL: unexpected error %d: %s\n", level, fmt );
		exit( 1 );
	}
	drops++;
	longjmp( dropJump, 1 );
}
void QDECL Com_Printf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_DPrintf( const char *fmt, ... ) { (void)fmt; }
void Com_Memset( void *d, const int v, const size_t c ) { memset( d, v, c ); }
void Com_Memcpy( void *d, const void *s, const size_t c ) { memcpy( d, s, c ); }
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }
void Sys_EndStreamedFile( fileHandle_t f ) { (void)f; }
int Sys_StreamedRead( void *buffer, int size, int count, fileHandle_t f ) { return 0; }
void Sys_StreamSeek( fileHandle_t f, int offset, int origin ) {}

/* a pk3 entry's decoder: a block the size of a pointer, which is no FILE */
static int zipCloses, zipReads;
int unzCloseCurrentFile( unzFile file ) { zipCloses++; return UNZ_OK; }
int unzClose( unzFile file ) { return UNZ_OK; }
int unzReadCurrentFile( unzFile file, void *buf, unsigned len ) { zipReads++; memset( buf, 'z', len ); return len; }
int unzSetCurrentFileInfoPosition( unzFile file, unsigned long pos ) { return UNZ_OK; }
int unzOpenCurrentFile( unzFile file ) { return UNZ_OK; }
long unztell( unzFile file ) { return 7; }

#include FS_TYPES_INC
static searchpath_t *fs_searchpaths;
static int fs_readCount, fs_writeCount;
#include FS_HANDLES_INC

static int failures;
static void Check( int ok, const char *what, int f ) {
	if ( !ok ) {
		printf( "FAIL: %s, handle %d\n", what, f );
		failures++;
	}
}

static int Drops( fileHandle_t f ) {
	int before = drops;

	if ( !setjmp( dropJump ) ) {
		FS_FileForHandle( f );
	}
	return drops - before;
}

int main( void ) {
	static const fileHandle_t bad[] = { -1, 0, MAX_FILE_HANDLES, MAX_FILE_HANDLES + 1, 5 };
	static searchpath_t search;
	char buf[16] = { 0 };
	fileHandleData_t before;
	void *zip = malloc( sizeof( void * ) );
	int i;

	setvbuf( stdout, NULL, _IONBF, 0 );
	fs_searchpaths = &search;

	/* out of range, or never opened */
	for ( i = 0; i < (int)( sizeof( bad ) / sizeof( bad[0] ) ); i++ ) {
		fileHandle_t f = bad[i];
		Check( FS_Read( buf, sizeof( buf ), f ) == 0, "FS_Read fails", f );
		Check( FS_Read2( buf, sizeof( buf ), f ) == 0, "FS_Read2 fails", f );
		Check( FS_Write( buf, sizeof( buf ), f ) == 0, "FS_Write fails", f );
		Check( FS_Seek( f, 0, FS_SEEK_SET ) == -1, "FS_Seek fails", f );
		Check( FS_FTell( f ) == -1, "FS_FTell fails", f );
		FS_Flush( f );
		FS_FCloseFile( f );
		Check( f == 0 || Drops( f ) == 1, "FS_FileForHandle drops", f );
	}

	/* an open file works, and closing frees its slot */
	fsh[3].handleFiles.file.o = tmpfile();
	Check( FS_Write( "abcdef", 6, 3 ) == 6, "FS_Write writes", 3 );
	FS_Flush( 3 );
	Check( FS_FTell( 3 ) == 6 && FS_filelength( 3 ) == 6, "the file has its length", 3 );
	Check( FS_Seek( 3, 2, FS_SEEK_SET ) == 0 && FS_Read( buf, 4, 3 ) == 4 && !memcmp( buf, "cdef", 4 ), "FS_Seek and FS_Read", 3 );
	FS_FCloseFile( 3 );
	Check( !fsh[3].handleFiles.file.o, "FS_FCloseFile frees the slot", 3 );
	Check( FS_Read( buf, 4, 3 ) == 0, "a closed handle reads nothing", 3 );

	/* a pk3 entry: no FILE to flush or write, and it closes once */
	fsh[4].handleFiles.file.z = zip;
	fsh[4].zipFile = qtrue;
	before = fsh[4];
	FS_Flush( 4 );
	Check( !memcmp( &before, &fsh[4], sizeof( before ) ), "FS_Flush leaves a pk3 entry alone", 4 );
	Check( FS_Read( buf, 4, 4 ) == 4 && zipReads == 1 && FS_FTell( 4 ) == 7, "a pk3 entry reads", 4 );
	Check( Drops( 4 ) == 1, "a pk3 entry has no FILE", 4 );
	FS_FCloseFile( 4 );
	FS_FCloseFile( 4 );
	Check( zipCloses == 1 && !fsh[4].handleFiles.file.z, "a pk3 entry closes once", 4 );
	free( zip );

	if ( failures ) {
		printf( "fshandles: %d FAILED\n", failures );
		return 1;
	}
	printf( "fshandles: bad and closed handles fail every call; open ones work\n" );
	return 0;
}
