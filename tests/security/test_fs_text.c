/* files.c, extracted: FS_ListFilteredFiles with an empty path or no memory left;
 * a list path too long for FS_ReturnPath's buffer; the order FS_AddGameDirectory loads pk3s in, and how many; the download list
 * FS_ComparePaks makes; and the key files
 * (etkey, rtcwkey) refused by name in any letter case to the read guard, the
 * existence probe, FS_FOpenFileWrite, FS_FOpenFileAppend and FS_Rename, while
 * other names still pass. HFS opens "ETKEY" as etkey. The same writes refuse a
 * pk3, and FS_FOpenFileRead takes the files the game starts with from no pk3 but
 * its own. Run under ASan.
 * An argument runs one case only. argv[2] is a scratch directory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../src/game/q_shared.h"
#include "../../src/qcommon/qcommon.h"
#include "../../src/qcommon/unzip.h"

void QDECL Com_Error( int code, const char *fmt, ... ) { fprintf( stderr, "FAIL: unexpected Com_Error: %s\n", fmt ); exit( 2 ); }
static void ( *onPrint )( void );
void QDECL Com_Printf( const char *fmt, ... ) { if ( onPrint ) { onPrint(); } }
void QDECL Com_DPrintf( const char *fmt, ... ) {}
void Com_Memset( void *d, const int v, const size_t c ) { memset( d, v, c ); }
void Com_Memcpy( void *d, const void *s, const size_t c ) { memcpy( d, s, c ); }
#undef vsnprintf
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }

qboolean com_fullyInitialized;
gameInfo_t com_gameInfo;
static char home[MAX_OSPATH];
static cvar_t debugVar, homeVar, restrictVar;
static cvar_t *fs_debug = &debugVar, *fs_homepath = &homeVar, *fs_restrict = &restrictVar;
char fs_gamedir[MAX_OSPATH] = "etmain";
static int fs_numServerPaks;
static int copies;

char *FS_BuildOSPath( const char *base, const char *game, const char *qpath ) {
	static char ospath[2][MAX_OSPATH];
	static int toggle;

	toggle ^= 1;
	Com_sprintf( ospath[toggle], sizeof( ospath[0] ), "%s/%s/%s", base, game && game[0] ? game : fs_gamedir, qpath );
	return ospath[toggle];
}
int FS_CreatePath( const char *p ) { return 0; }
void FS_CopyFile( char *from, char *to ) { copies++; }
static void FS_Remove( const char *p ) { remove( p ); }
char *CopyString( const char *in ) { return strcpy( malloc( strlen( in ) + 1 ), in ); }
#ifdef ZONE_DEBUG
void *Z_MallocDebug( int size, char *label, char *file, int line ) { return calloc( 1, size ); }
#else
void *Z_Malloc( int size ) { return calloc( 1, size ); }
#endif
int Com_FilterPath( char *filter, char *name, int casesensitive ) { return 0; }
#include FS_TYPES_INC
static searchpath_t *fs_searchpaths;
static int memory = 1 << 20;
void *Z_TryContentMalloc( int size, int tag ) { return memory-- > 0 ? malloc( size ) : NULL; }
static char loaded[2048][32];
static int numLoaded, numRequired;
static pack_t *FS_LoadZipFile( char *zipfile, const char *basename, qboolean required ) {
	Q_strncpyz( loaded[numLoaded++], basename, sizeof( loaded[0] ) );
	numRequired += required;
	return NULL;
}
static int fs_numServerReferencedPaks, fs_serverReferencedPaks[MAX_SEARCH_PATHS];
static char *fs_serverReferencedPakNames[MAX_SEARCH_PATHS];
qboolean FS_SV_FileExists( const char *file ) { return !strcmp( file, "legacy/have.pk3" ); }
qboolean CL_WWWBadChecksum( const char *pakname ) { return qfalse; }
qboolean FS_PakIsPure( pack_t *p ) { return qtrue; }
static char **sysFiles;
static int numSysFiles;
char **Sys_ListFiles( const char *d, const char *e, char *f, int *n, qboolean w ) { *n = numSysFiles; return sysFiles; }
void Sys_FreeFileList( char **list ) {}

static int fs_filter_flag, fs_fakeChkSum;
static cvar_t *fs_copyfiles = &debugVar, *fs_basepath = &homeVar, *fs_cdpath = &homeVar, *fs_buildpath = &homeVar, *fs_buildgame = &homeVar;
char *FS_ShiftedStrStr( const char *string, const char *substring, int shift ) { return NULL; }
static int reopenFails;
unzFile unzReOpen( const char *path, unzFile file ) { return reopenFails ? NULL : file; }
int unzClose( unzFile file ) { return UNZ_OK; }
int unzOpenCurrentFile( unzFile file ) { return UNZ_OK; }
int unzSetCurrentFileInfoPosition( unzFile file, unsigned long pos ) { return UNZ_OK; }
int FS_filelength( fileHandle_t f ) { fclose( fsh[f].handleFiles.file.o ); return 1; }

#include FS_TEXT_INC

/* the console log as Com_VPrintf opens it, on the first print once logfile is set */
static char logMark;
static fileHandle_t logHandle;
static void OpenLog( void ) {
	if ( !logHandle ) {
		logHandle = FS_HandleForFile();
		fsh[logHandle].handleFiles.file.o = (FILE *)&logMark;
	}
}

static void Check( int ok, const char *what, const char *name ) {
	if ( !ok ) {
		printf( "FAIL: %s: \"%s\"\n", what, name );
		exit( 1 );
	}
}

static int Exists( const char *name ) {
	char p[MAX_OSPATH * 2];
	struct stat st;

	snprintf( p, sizeof( p ), "%s/etmain/%s", home, name );
	return !stat( p, &st );
}

static void ListEmpty( void ) {
	static fileInPack_t files[2] = { { "scripts/a.shader" }, { "b.cfg" } };
	static pack_t pak;
	static directory_t dir;
	static searchpath_t dirPath = { NULL, NULL, &dir }, pakPath = { &dirPath, &pak, NULL };
	char *empty = calloc( 1, 1 ), **list;  /* heap, so ASan sees path[-1] */
	int n, i;

	pak.numfiles = 2;
	pak.buildBuffer = files;
	fs_searchpaths = &pakPath;
	list = FS_ListFilteredFiles( empty, "cfg", NULL, &n );
	Check( n == 1 && !strcmp( list[0], "b.cfg" ), "empty path lists the top level", "" );
	for ( i = 0; i < n; i++ ) {
		free( list[i] );
	}
	free( list );
	list = FS_ListFilteredFiles( "scripts/", "shader", NULL, &n );
	Check( n == 1 && !strcmp( list[0], "a.shader" ), "trailing slash still trimmed", "scripts/" );
	free( list[0] );
	free( list );
	free( empty );
	printf( "list empty path: passed\n" );
}

/* a list path of MAX_ZPATH characters or more, from a module or "dir": FS_ReturnPath
 * strcpy'd it into its caller's 256-byte stack buffer. Such a path lists nothing; a
 * shorter one lists as before. FS_ReturnPath itself is bounded whatever it is given. */
static void ListLong( void ) {
	static fileInPack_t files[2] = { { "scripts/a.shader" }, { "b.cfg" } };
	static pack_t pak;
	static searchpath_t pakPath = { NULL, &pak, NULL };
	static const int lengths[] = { 255, 256, 400, 4096 };
	static const char *names[] = { "b.cfg", "scripts/a.shader", "a/b/c.txt", "/" };
	char *path, *zpath, **list;
	int n, i, len, depth;

	pak.numfiles = 2;
	pak.buildBuffer = files;
	fs_searchpaths = &pakPath;
	for ( i = 0; i < (int)( sizeof( lengths ) / sizeof( lengths[0] ) ); i++ ) {
		path = malloc( lengths[i] + 1 );
		memset( path, 'a', lengths[i] );
		memcpy( path, "scripts/", 8 );
		path[lengths[i]] = 0;
		list = FS_ListFilteredFiles( path, "shader", NULL, &n );
		Check( !list && !n, lengths[i] < MAX_ZPATH ? "a 255-character path lists no match" : "a long path lists nothing", "scripts/aaa..." );
		zpath = malloc( MAX_ZPATH );  /* exactly the caller's size, on the heap so ASan sees its end */
		memset( zpath, 'x', MAX_ZPATH );
		path[100] = '/';
		len = FS_ReturnPath( path, zpath, &depth );
		Check( len == 100 && depth == 2 && strlen( zpath ) == 100 && !strncmp( zpath, path, 100 ) && zpath[101] == 'x',
			   "only the directory part is copied", "scripts/aaa.../aaa" );
		path[lengths[i] - 1] = '/';
		len = FS_ReturnPath( path, zpath, &depth );
		Check( len == lengths[i] - 1 && depth == 3 && strlen( zpath ) == ( len < MAX_ZPATH ? len : MAX_ZPATH - 1 ),
			   "a directory part too long for zpath is cut", "scripts/aaa.../aaa/" );
		free( zpath );
		free( path );
	}
	zpath = malloc( MAX_ZPATH );
	for ( i = 0; i < (int)( sizeof( names ) / sizeof( names[0] ) ); i++ ) {
		len = FS_ReturnPath( names[i], zpath, &depth );
		Check( len == (int)( strrchr( names[i], '/' ) ? strrchr( names[i], '/' ) - names[i] : 0 ) && (int)strlen( zpath ) == len &&
			   !strncmp( zpath, names[i], len ), "a pk3 name's directory part", names[i] );
	}
	free( zpath );
	list = FS_ListFilteredFiles( "scripts", "shader", NULL, &n );
	Check( n == 1 && !strcmp( list[0], "a.shader" ), "a short path still lists", "scripts" );
	free( list[0] );
	free( list );
	printf( "list long path: passed\n" );
}

/* a pk3 can have more names than the zone has room for */
static void ListFull( void ) {
	static fileInPack_t files[3] = { { "scripts/a.shader" }, { "scripts/b.shader" }, { "scripts/c.shader" } };
	static pack_t pak;
	static searchpath_t pakPath = { NULL, &pak, NULL };
	char **list;
	int n;

	pak.numfiles = 3;
	pak.buildBuffer = files;
	fs_searchpaths = &pakPath;
	memory = 2;
	list = FS_ListFilteredFiles( "scripts", ".shader", NULL, &n );
	Check( n == 2 && !strcmp( list[1], "b.shader" ) && !list[2], "a full zone cuts the list", "scripts" );
	free( list[0] );
	free( list[1] );
	free( list );
	memory = 0;
	list = FS_ListFilteredFiles( "scripts", ".shader", NULL, &n );
	Check( n == 0 && !list, "or leaves none", "scripts" );
	memory = 1 << 20;
	fs_searchpaths = NULL;
	printf( "list without memory: passed\n" );
}

/* no number of pk3s keeps out the game's own */
static void Paks( void ) {
	static char names[1100][16], *list[1100];
	int i;

	for ( i = 0; i < 1100; i++ ) {
		snprintf( names[i], sizeof( names[i] ), i == 1098 ? "pak0.pk3" : i == 1099 ? "zz.pk3" : "a%04d.pk3", 1097 - i );
		list[i] = names[i];
	}
	sysFiles = list;
	numSysFiles = 1100;
	FS_AddGameDirectory( "base", "etmain" );
	Check( numLoaded == 1024 && numRequired == 1 && !strcmp( loaded[1023], "pak0.pk3" ), "pak0 loads among 1,100 pk3s", loaded[1023] );
	for ( i = 1; i < numLoaded; i++ ) {
		Check( strcmp( loaded[i - 1], loaded[i] ) < 0, "pk3s load in order", loaded[i] );
	}
	numSysFiles = numLoaded = numRequired = 0;
	FS_AddGameDirectory( "base", "empty" );
	Check( !numLoaded, "a folder with none", "empty" );
	strcpy( fs_gamedir, "etmain" );
	while ( fs_searchpaths ) {
		searchpath_t *next = fs_searchpaths->next;

		free( fs_searchpaths->dir );
		free( fs_searchpaths );
		fs_searchpaths = next;
	}
	printf( "pk3 loading: passed\n" );
}

/* the list of downloads never ends in part of a name */
static void Needed( void ) {
	static char filler[64][128], last[64];
	char needed[1024];
	int i, pad, whole = 0;

	fs_serverReferencedPakNames[0] = "etmain/pak0";
	fs_serverReferencedPakNames[1] = "legacy/have";
	fs_serverReferencedPaks[1] = 0x1234;
	fs_serverReferencedPakNames[2] = "etmain/map";
	fs_numServerReferencedPaks = 3;
	Check( FS_ComparePaks( needed, sizeof( needed ), qtrue ) &&
		   !strcmp( needed, "@legacy/have.pk3@legacy/have.00001234.pk3@etmain/map.pk3@etmain/map.pk3" ), "the download list", needed );

	/* a pak the list has room for only part of, wherever it is cut */
	for ( pad = 0; pad < 60; pad++ ) {
		for ( i = 0; i < 9; i++ ) {
			snprintf( filler[i], sizeof( filler[i] ), "etmain/%d%0*d", i, i == 8 ? 1 + pad : 42, 0 );
			fs_serverReferencedPakNames[i] = filler[i];
		}
		strcpy( last, "etmain/pak3.pk3x" );
		fs_serverReferencedPakNames[9] = last;
		fs_numServerReferencedPaks = 10;
		Check( FS_ComparePaks( needed, sizeof( needed ), qtrue ), "paks are needed", needed );
		i = strlen( needed );
		Check( i < 1023 && !strcmp( needed + i - 4, ".pk3" ), "the list is cut between pairs", needed );
		Check( strcmp( needed + i - 16, "@etmain/pak3.pk3" ), "a cut name is not another pak's", needed );
		for ( i = 0; needed[i]; i++ ) {
			whole += needed[i] == '@';
		}
		Check( !( whole & 1 ), "every name has its pair", needed );
	}
	fs_numServerReferencedPaks = 0;
	printf( "download list: passed\n" );
}

static const char *keys[] = {
	"etkey", "ETKEY", "EtKey", "eTkEy", "etmain/etkey", "etmain/ETKEY", "profiles/x/EtKey",
	"rtcwkey", "RTCWKEY", "etmain/RtCwKey", "etmain:etkey", "etmain\\ETKEY",
};
static const char *others[] = {
	"etconfig.cfg", "scripts/legacy_gfx_2d.shader", "maps/oasis.bsp", "profiles/x/etconfig.cfg", "et_key",
	"presetkey.cfg", "etkey.txt", "etkeys/a.cfg", "rtcwkey2",
};
#define N( a ) (int)( sizeof( a ) / sizeof( a[0] ) )

static void KeyRead( void ) {
	int i;

	com_fullyInitialized = qtrue;
	for ( i = 0; i < N( keys ); i++ ) {
		Check( ReadGuard( keys[i] ), "read guard lets a key file through", keys[i] );
	}
	for ( i = 0; i < N( keys ); i++ ) {
		Check( ProbeGuard( keys[i] ), "existence probe lets a key file through", keys[i] );
	}
	for ( i = 0; i < N( others ); i++ ) {
		Check( !ReadGuard( others[i] ) && !ProbeGuard( others[i] ), "read guard refuses an ordinary file", others[i] );
	}
	com_fullyInitialized = qfalse;
	for ( i = 0; i < N( keys ); i++ ) {
		Check( !ReadGuard( keys[i] ) && !ProbeGuard( keys[i] ), "start-up read of the key refused", keys[i] );
	}
	printf( "key read guard: passed\n" );
}

static void KeyWrite( void ) {
	static searchpath_t none;
	fileHandle_t f;
	FILE *o;
	int i;
	char p[MAX_OSPATH * 2];

	fs_searchpaths = &none;
	for ( i = 0; i < N( keys ); i++ ) {
		if ( strchr( keys[i], '/' ) ) {
			continue;
		}
		f = FS_FOpenFileWrite( keys[i] );
		Check( !f && !Exists( keys[i] ), "write to a key file", keys[i] );
		f = FS_FOpenFileAppend( keys[i] );
		Check( !f && !Exists( keys[i] ), "append to a key file", keys[i] );
	}
	f = FS_FOpenFileWrite( "notes.txt" );
	Check( f > 0 && Exists( "notes.txt" ), "ordinary write", "notes.txt" );
	fclose( fsh[f].handleFiles.file.o );
	memset( &fsh[f], 0, sizeof( fsh[f] ) );
	f = FS_FOpenFileAppend( "notes.txt" );
	Check( f > 0, "ordinary append", "notes.txt" );
	fclose( fsh[f].handleFiles.file.o );
	memset( &fsh[f], 0, sizeof( fsh[f] ) );
	FS_Rename( "notes.txt", "EtKey" );
	Check( Exists( "notes.txt" ) && !Exists( "EtKey" ), "rename onto a key file", "EtKey" );
	snprintf( p, sizeof( p ), "%s/etmain/etkey", home );
	o = fopen( p, "wb" );
	fputs( "0000001002", o );
	fclose( o );
	/* stands in for the etkey a case-insensitive HFS volume would open */
	snprintf( p, sizeof( p ), "%s/etmain/ETKEY", home );
	o = fopen( p, "wb" );
	fputs( "0000001002", o );
	fclose( o );
	FS_Rename( "ETKEY", "stolen.txt" );
	FS_Rename( "etkey", "stolen.txt" );
	Check( Exists( "etkey" ) && Exists( "ETKEY" ) && !Exists( "stolen.txt" ), "rename of a key file away", "ETKEY" );
	FS_Rename( "notes.txt", "notes2.txt" );
	Check( !Exists( "notes.txt" ) && Exists( "notes2.txt" ), "ordinary rename", "notes2.txt" );
	printf( "key write guard: passed\n" );
}

static void PakWrite( void ) {
	static const char *paks[] = { "x.pk3", "legacy_v2.86.2.PK3", "sub/pak0.pk3" };
	static searchpath_t none;
	char p[MAX_OSPATH * 2], cut[MAX_OSPATH * 2];
	fileHandle_t f;
	FILE *o;
	int i;

	fs_searchpaths = &none;
	snprintf( p, sizeof( p ), "%s/etmain/sub", home );
	mkdir( p, 0755 );
	for ( i = 0; i < N( paks ); i++ ) {
		Check( !FS_FOpenFileWrite( paks[i] ) && !Exists( paks[i] ), "write to a pk3", paks[i] );
		Check( !FS_FOpenFileAppend( paks[i] ) && !Exists( paks[i] ), "append to a pk3", paks[i] );
	}
	/* a path that is cut to a pk3's */
	i = MAX_OSPATH - 1 - ( strlen( home ) + strlen( "/etmain/" ) );
	memset( p, '/', i );
	strcpy( p + i - 5, "y.pk3x" );
	Check( !FS_FOpenFileWrite( p ) && !FS_FOpenFileAppend( p ) && !Exists( "y.pk3" ), "write to a cut path", p );
	strcpy( cut, p );
	for ( i = 0; i < 3; i++ ) {
		snprintf( p, sizeof( p ), "%s/etmain/%s", home, i == 2 ? "y.pk3" : i ? "own.pk3" : "pk3.txt" );
		o = fopen( p, "wb" );
		fclose( o );
	}
	FS_Rename( cut, "gone.txt" );
	Check( Exists( "y.pk3" ) && !Exists( "gone.txt" ), "rename of a cut path", "y.pk3" );
	snprintf( p, sizeof( p ), "%s/etmain/y.pk3", home );
	remove( p );
	FS_Rename( "pk3.txt", cut );
	Check( Exists( "pk3.txt" ) && !Exists( "y.pk3" ), "rename to a cut path", "y.pk3" );
	FS_Rename( "../etmain/pk3.txt", "down.txt" );
	Check( Exists( "pk3.txt" ) && !Exists( "down.txt" ), "rename from a bad path", "../etmain/pk3.txt" );
	FS_Rename( "pk3.txt", "../up.txt" );
	FS_Rename( "pk3.txt", "new.pk3/" );
	Check( Exists( "pk3.txt" ) && !Exists( "../up.txt" ), "rename to a bad path", "../up.txt" );
	FS_Rename( "own.pk3", "gone.txt" );
	FS_Rename( "pk3.txt", "new.pk3" );
	Check( Exists( "own.pk3" ) && !Exists( "gone.txt" ) && Exists( "pk3.txt" ) && !Exists( "new.pk3" ), "rename of a pk3", "own.pk3" );
	f = FS_FOpenFileWrite( "a.pk3.txt" );
	Check( f > 0 && Exists( "a.pk3.txt" ), "ordinary write", "a.pk3.txt" );
	fclose( fsh[f].handleFiles.file.o );
	memset( &fsh[f], 0, sizeof( fsh[f] ) );
	printf( "pk3 write guard: passed\n" );
}

/* the size says which of two pk3s a file came from */
static int Open( const char *name ) {
	fileHandle_t f;
	int size = FS_FOpenFileRead( name, &f, qtrue );

	memset( fsh, 0, sizeof( fsh ) );
	return size;
}

static void Configs( void ) {
	enum { OWN = 111, OTHER = 222, FOLDER = 1 };
	static const char *local[] = {
		"default.cfg", "language.cfg", "etconfig.cfg", "autoexec.cfg", "gameinfo.dat", "AutoExec.CFG", "/autoexec.cfg",
		"servercache.dat", "image.cache", "model.cache", "shader.cache", "preset_normal.cfg", "Preset_fastest_ui.cfg",
		"profiles/defaultprofile.dat", "profiles/x/etconfig.cfg", "Profiles/x/profile.pid", "profiles\\x\\etconfig.cfg",
	};
	static const char *any[] = { "weapons/default.cfg", "models/weapons2/mp40/weapon.cfg", "autoexec_oasis.cfg", "default_left.cfg", "profiles.txt", "scripts/a.shader" };
	static fileInPack_t files[2][2];
	static unz_s zip[2];
	static directory_t dir;
	static struct { pack_t pak; fileInPack_t *hash[1]; } packs[2];
	static searchpath_t dirPath = { NULL, NULL, &dir }, ownPath = { &dirPath }, otherPath = { &ownPath };
	char name[MAX_QPATH], p[MAX_OSPATH * 2];
	int i, k;
	FILE *o;

	for ( i = 0; i < 2; i++ ) {
		packs[i].pak.hashSize = 1;
		packs[i].pak.hashTable = packs[i].hash;
		packs[i].hash[0] = files[i];
		files[i][0].name = name;
		packs[i].pak.handle = (unzFile)&zip[i];
		packs[i].pak.required = !i;
		zip[i].cur_file_info.uncompressed_size = i ? OTHER : OWN;
	}
	ownPath.pack = &packs[0].pak;
	otherPath.pack = &packs[1].pak;
	Q_strncpyz( dir.path, home, sizeof( dir.path ) );
	strcpy( dir.gamedir, "etmain" );
	com_fullyInitialized = qtrue;

	for ( i = 0; i < N( local ); i++ ) {
		Q_strncpyz( name, local[i] + ( local[i][0] == '/' ), sizeof( name ) );
		fs_searchpaths = &otherPath;
		Check( Open( local[i] ) == OWN && FS_FOpenFileRead( local[i], NULL, qfalse ) == ( local[i][0] != '/' ), "the game's own pk3", local[i] );
		otherPath.next = &dirPath;
		Check( Open( local[i] ) == -1 && !FS_FOpenFileRead( local[i], NULL, qfalse ), "another pk3 replaces a start file", local[i] );
		otherPath.next = &ownPath;
	}
	for ( i = 0; i < N( any ); i++ ) {
		Q_strncpyz( name, any[i], sizeof( name ) );
		Check( Open( any[i] ) == OTHER && FS_FOpenFileRead( any[i], NULL, qfalse ), "any pk3", any[i] );
	}
	/* the player's own, past the pk3 that comes first */
	snprintf( p, sizeof( p ), "%s/etmain/autoexec.cfg", home );
	o = fopen( p, "wb" );
	fclose( o );
	strcpy( name, "autoexec.cfg" );
	otherPath.next = &dirPath;
	Check( Open( name ) == FOLDER && FS_FOpenFileRead( name, NULL, qfalse ), "the player's own", name );
	otherPath.next = &ownPath;

	/* a pk3 the system cannot open again is a missing file to a unique open, not a quit */
	strcpy( name, "sound/music/track.wav" );
	reopenFails = 1;
	{
		fileHandle_t f = 99;

		/* its warning may be the print that opens the console log */
		onPrint = OpenLog;
		Check( FS_FOpenFileRead( name, &f, qtrue ) == -1 && !f, "a failed reopen is a missing file", name );
		onPrint = NULL;
		Check( logHandle && fsh[logHandle].handleFiles.file.o == (FILE *)&logMark && !fsh[logHandle].zipFile,
			"the console log opened by its warning keeps its handle", name );
		for ( k = 0; k < MAX_FILE_HANDLES; k++ ) {
			Check( k == logHandle || ( !fsh[k].handleFiles.file.z && !fsh[k].zipFile ), "a failed reopen leaves no handle", name );
		}
		Check( FS_FOpenFileRead( name, &f, qfalse ) == OTHER && f, "a shared open needs no reopen", name );
		memset( fsh, 0, sizeof( fsh ) );
	}
	reopenFails = 0;
	fs_searchpaths = NULL;
	com_fullyInitialized = qfalse;
	printf( "start files: passed\n" );
}

int main( int argc, char **argv ) {
	static const struct { const char *name; void ( *run )( void ); } cases[] = {
		{ "list", ListEmpty }, { "listlong", ListLong }, { "listfull", ListFull }, { "paks", Paks }, { "needed", Needed }, { "keyread", KeyRead }, { "keywrite", KeyWrite },
		{ "pakwrite", PakWrite }, { "configs", Configs },
	};
	char p[MAX_OSPATH * 2];
	int i;

	if ( argc < 3 || strlen( argv[2] ) >= sizeof( home ) - 16 ) {
		printf( "usage: test_fs_text case|all scratchdir\n" );
		return 2;
	}
	strcpy( home, argv[2] );
	homeVar.string = home;
	snprintf( p, sizeof( p ), "%s/etmain", home );
	mkdir( p, 0755 );
	for ( i = 0; i < N( cases ); i++ ) {
		if ( !strcmp( argv[1], "all" ) || !strcmp( argv[1], cases[i].name ) ) {
			cases[i].run();
		}
	}
	return 0;
}
