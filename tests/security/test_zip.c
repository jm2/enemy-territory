// Hostile pk3 files: the reader must refuse them or read them within bounds.
#include "../../src/game/q_shared.h"
#include "../../src/qcommon/qcommon.h"
#include "../../src/qcommon/unzip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "zip_seed.h"
#undef vsnprintf
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }
void QDECL Com_Printf( const char *fmt, ... ) { (void)fmt; }
void QDECL Com_Error( int level, const char *fmt, ... ) { fprintf( stderr, "FAIL: Com_Error %s\n", fmt ); exit( 1 ); }
void Com_Memset( void *d, const int v, const size_t n ) { memset( d, v, n ); }
void Com_Memcpy( void *d, const void *s, const size_t n ) { memcpy( d, s, n ); }
static int biggest;
void *Z_Malloc( int size ) { void *p; if ( size > biggest ) biggest = size; if ( size < 0 ) { fprintf( stderr, "FAIL: negative alloc\n" ); exit( 1 ); } p = calloc( 1, size ? size : 1 ); if ( !p ) abort(); return p; }
void Z_Free( void *p ) { free( p ); }
// refuses its refuse'th call, or every one when refuse is negative; what it gives is not cleared
static int tries, refuse;
void *Z_TryTagMalloc( int size, int tag ) {
	void *p;
	(void)tag;
	if ( ++tries == refuse || refuse < 0 ) return NULL;
	if ( size > biggest ) biggest = size;
	if ( size < 0 ) { fprintf( stderr, "FAIL: negative alloc\n" ); exit( 1 ); }
	p = malloc( size ? size : 1 );
	if ( !p ) abort();
	memset( p, 0xa5, size );
	return p;
}
#ifdef ZONE_DEBUG
#error
#endif

static char path[512];

// FS_LoadZipFile and what it needs, cut from files.c by run.sh
int fs_checksumFeed, fs_packFiles, fs_packIndexBytes;
unsigned Com_BlockChecksum( const void *b, int n ) { (void)b; return n; }
unsigned Com_BlockChecksumKey( void *b, int n, int k ) { (void)b; (void)k; return n; }
#include ZIP_INC

// walk every entry as files.c does, and read each to its end
static int Walk( void ) {
	unzFile uf = unzOpen( path );
	unz_global_info gi;
	unz_file_info info;
	char name[256], buf[8192];
	unsigned long i;
	int total = 0, r, loops;

	if ( !uf ) return 0;
	if ( unzGetGlobalInfo( uf, &gi ) != UNZ_OK ) { unzClose( uf ); return 0; }
	if ( gi.number_entry && unzGoToFirstFile( uf ) == UNZ_OK ) {
		for ( i = 0; i < gi.number_entry && i < 64; i++ ) {
			if ( unzGetCurrentFileInfo( uf, &info, name, sizeof( name ), NULL, 0, NULL, 0 ) != UNZ_OK ) break;
			if ( unzOpenCurrentFile( uf ) == UNZ_OK ) {
				for ( loops = 0; loops < 4096; loops++ ) {
					r = unzReadCurrentFile( uf, buf, sizeof( buf ) );
					if ( r <= 0 ) break;
					total += r;
				}
				if ( loops == 4096 ) { fprintf( stderr, "FAIL: read does not end\n" ); exit( 1 ); }
				unzCloseCurrentFile( uf );
			}
			if ( unzGoToNextFile( uf ) != UNZ_OK ) break;
		}
	}
	unzClose( uf );
	return total;
}

// offset of a 4 byte signature, counted from the end when last is set
static int Find( const byte *d, int n, unsigned sig ) {
	int i;
	for ( i = 0; i + 4 <= n; i++ ) {
		if ( d[i] == ( sig & 255 ) && d[i + 1] == ( ( sig >> 8 ) & 255 ) && d[i + 2] == ( ( sig >> 16 ) & 255 ) && d[i + 3] == sig >> 24 ) return i;
	}
	fprintf( stderr, "FAIL: no signature\n" );
	exit( 1 );
}

static void Put( const byte *d, int n ) {
	FILE *f = fopen( path, "wb" );
	fwrite( d, 1, n, f );
	fclose( f );
}

// a pk3 of empty files: only the directory, which is all FS_LoadZipFile reads
static void PutDirectory( int count, int nameLength ) {
	FILE *f = fopen( path, "wb" );
	byte h[46], e[22];
	char name[256];
	int i, size = count * ( 46 + nameLength );

	for ( i = 0; i < count; i++ ) {
		memset( h, 0, sizeof( h ) );
		memcpy( h, "PK\1\2", 4 );
		h[28] = nameLength;
		memset( name, 'a', sizeof( name ) );
		name[0] += i & 15; name[1] += ( i >> 4 ) & 15; name[2] += ( i >> 8 ) & 15; name[3] += i >> 12;
		fwrite( h, 1, 46, f );
		fwrite( name, 1, nameLength, f );
	}
	memset( e, 0, sizeof( e ) );
	memcpy( e, "PK\5\6", 4 );
	e[8] = e[10] = count & 255; e[9] = e[11] = count >> 8;
	for ( i = 0; i < 4; i++ ) e[12 + i] = size >> ( 8 * i );
	fwrite( e, 1, 22, f );
	fclose( f );
}

static void FreePack( pack_t *pack ) {
	unzClose( pack->handle );
	Z_Free( pack->buildBuffer );
	Z_Free( pack );
}

// pk3s with more files than the zone can index, as a server's download may be
static void BigDirectories( void ) {
	static const struct { const char *pk3; int required; } names[] = {
		{ "etmain/pak0.pk3", 1 }, { "etmain/pak2.pk3", 1 }, { "etmain/mp_bin.pk3", 1 }, { "legacy/legacy_v2.86.2.pk3", 1 },
		{ "etmain/PAK0.PK3", 1 }, { "etmain/pak0.evil.pk3", 0 }, { "etmain/pak0", 0 }, { "legacy/pak0.pk3", 0 },
		{ "etmain/legacy_v2.86.2.pk3", 0 }, { "legacy/legacy_v2.86.2.0badf00d.pk3", 0 }, { "legacy/legacy_v2.86.3.pk3", 0 }, { "a/b", 0 }, { "", 0 } };
	pack_t *packs[64], *pack;
	int i, n;

	for ( i = 0; i < (int)( sizeof( names ) / sizeof( names[0] ) ); i++ ) {
		if ( FS_RequiredPak( names[i].pk3 ) != names[i].required ) { fprintf( stderr, "FAIL: required pak %s\n", names[i].pk3 ); exit( 1 ); }
	}
	fs_packIndexBytes = biggest = 0;
	PutDirectory( 65535, 100 );
	if ( FS_LoadZipFile( path, "big.pk3", qfalse ) || biggest > MAX_PACK_INDEX_BYTES || fs_packIndexBytes ) { fprintf( stderr, "FAIL: big directory\n" ); exit( 1 ); }
	// one pk3 may not take what all may
	PutDirectory( 1536 * 1024 / ( sizeof( fileInPack_t ) + sizeof( void * ) + 101 ), 100 );
	if ( FS_LoadZipFile( path, "big.pk3", qfalse ) || fs_packIndexBytes ) { fprintf( stderr, "FAIL: 1.5 MB directory\n" ); exit( 1 ); }
	PutDirectory( 65535, 100 );
	pack = FS_LoadZipFile( path, "pak0.pk3", qtrue );
	if ( !pack || !pack->required || pack->numfiles != 65535 || fs_packIndexBytes ) { fprintf( stderr, "FAIL: required pak\n" ); exit( 1 ); }
	FreePack( pack );

	PutDirectory( 8000, 20 );
	for ( n = 0; n < 64 && ( packs[n] = FS_LoadZipFile( path, "some.pk3", qfalse ) ) != NULL; n++ ) ;
	if ( n < 8 || n == 64 || fs_packIndexBytes > 4 << 20 || fs_packIndexBytes < 3 << 20 ) { fprintf( stderr, "FAIL: %d directories\n", n ); exit( 1 ); }
	Put( zip_seed, zip_seed_len );
	pack = FS_LoadZipFile( path, "small.pk3", qfalse );
	if ( !pack || pack->required ) { fprintf( stderr, "FAIL: a small pk3 fits after a big one did not\n" ); exit( 1 ); }
	FreePack( pack );
	while ( n-- ) FreePack( packs[n] );
	fs_packIndexBytes = 0;
}

// a zone with no block that large, as at a filesystem restart: a pk3 that is not
// required is left out, whichever of its three blocks is refused
static void NoMemory( void ) {
	pack_t *pack;
	int i, files = fs_packFiles, bytes = fs_packIndexBytes;

	Put( zip_seed, zip_seed_len );
	for ( i = 1; i <= 3; i++ ) {
		refuse = i;
		tries = 0;
		if ( FS_LoadZipFile( path, "some.pk3", qfalse ) || tries < i || fs_packFiles != files || fs_packIndexBytes != bytes ) {
			fprintf( stderr, "FAIL: a pk3 loaded without its block %d\n", i );
			exit( 1 );
		}
	}
	refuse = -1;
	pack = FS_LoadZipFile( path, "pak0.pk3", qtrue );
	if ( !pack || pack->numfiles != 4 || pack->referenced || !pack->buildBuffer[3].name[0] ) { fprintf( stderr, "FAIL: a required pk3 left out\n" ); exit( 1 ); }
	FreePack( pack );
	refuse = 0;
	pack = FS_LoadZipFile( path, "some.pk3", qfalse );
	if ( !pack || pack->numfiles != 4 || pack->referenced || pack->required || pack->pakGamename[0] ) { fprintf( stderr, "FAIL: a pk3 with room\n" ); exit( 1 ); }
	FreePack( pack );
}

int main( void ) {
	static byte m[1 << 20];
	int i, r, k, good;

	Swap_Init();
	snprintf( path, sizeof( path ), "%s/etzip%d.pk3", getenv( "TMPDIR" ) ? getenv( "TMPDIR" ) : "/var/tmp", (int)getpid() );
	Put( zip_seed, zip_seed_len );
	good = Walk();
	if ( good != ZIP_SEED_BYTES ) { fprintf( stderr, "FAIL: good file read %d of %d\n", good, ZIP_SEED_BYTES ); return 1; }

	for ( i = 0; i < zip_seed_len; i += 7 ) { Put( zip_seed, i ); Walk(); }

	// CVE-2002-0059: a tree error other than a data error freed the table twice
	Put( zip_bad_tree, zip_bad_tree_len );
	Walk();
	Walk();

	// a good file loads as a pack, with every name
	{
		pack_t *pack;
		Put( zip_seed, zip_seed_len );
		pack = FS_LoadZipFile( path, "test.pk3", qfalse );
		if ( !pack || pack->numfiles != 4 || !pack->buildBuffer[3].name[0] ) { fprintf( stderr, "FAIL: good pack\n" ); return 1; }
		FreePack( pack );
	}

	// a stored entry that declares more than it holds: the first entry is stored
	memcpy( m, zip_seed, zip_seed_len );
	i = Find( m, zip_seed_len, 0x02014b50 );
	m[i + 25]++;
	m[Find( m, zip_seed_len, 0x04034b50 ) + 23]++;
	Put( m, zip_seed_len );
	Walk();

	// a name longer than the loader's buffer is not left unterminated
	memcpy( m, zip_seed, zip_seed_len );
	i = Find( m, zip_seed_len, 0x02014b50 );
	m[i + 29] = 2;
	Put( m, zip_seed_len );
	if ( FS_LoadZipFile( path, "test.pk3", qfalse ) ) { fprintf( stderr, "FAIL: long name\n" ); return 1; }

	// more entries claimed than the directory holds
	memcpy( m, zip_seed, zip_seed_len );
	i = Find( m, zip_seed_len, 0x06054b50 );
	m[i + 8] = 200; m[i + 10] = 200;
	Put( m, zip_seed_len );
	if ( FS_LoadZipFile( path, "test.pk3", qfalse ) ) { fprintf( stderr, "FAIL: false entry count\n" ); return 1; }

	BigDirectories();
	NoMemory();
	srand( 7 );
	for ( r = 0; r < 60000; r++ ) {
		fs_packIndexBytes = 0;
		int tail = zip_seed_len > 200 ? zip_seed_len - 200 : 0;
		memcpy( m, zip_seed, zip_seed_len );
		for ( k = 1 + rand() % 6; k > 0; k-- ) {
			int at = rand() & 1 ? rand() % zip_seed_len : tail + rand() % ( zip_seed_len - tail );
			m[at] = rand() & 1 ? rand() : 0xff;
		}
		Put( m, zip_seed_len );
		Walk();
		{
			pack_t *pack = FS_LoadZipFile( path, "test.pk3", qfalse );
			if ( pack ) FreePack( pack );
		}
	}
	unlink( path );
	printf( "zip tests passed\n" );
	return 0;
}
