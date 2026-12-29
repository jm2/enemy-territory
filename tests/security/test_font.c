/* The real tr_font.c against pk3 font files (fonts/*.dat): numbers out of range or not
 * finite, an unterminated glyph name, the file freed after it is read, every glyph's
 * handle registered, and a font already registered still found once the table is
 * full. Run under ASan/UBSan. */
#include "../../src/renderer/tr_font.c"
#include <stdio.h>
#include <stdlib.h>

refimport_t ri;
static int fails, reads, frees, registers, glyph255;
static unsigned char file[sizeof( fontInfo_t )];
static int fileLength = sizeof( file );

static void Check( int ok, const char *what ) {
	if ( !ok ) {
		printf( "FAIL: %s\n", what );
		fails++;
	}
}
void QDECL Com_Error( int code, const char *fmt, ... ) { printf( "Com_Error\n" ); exit( 2 ); }
void QDECL Com_Printf( const char *fmt, ... ) {}
static void QDECL Print( int level, const char *fmt, ... ) {}
#undef vsnprintf
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }
#ifndef Com_Memset
void Com_Memset( void *d, const int v, const size_t c ) { memset( d, v, c ); }
#endif
#ifndef Com_Memcpy
void Com_Memcpy( void *d, const void *s, const size_t c ) { memcpy( d, s, c ); }
#endif
void R_SyncRenderThread( void ) {}
qhandle_t RE_RegisterShaderNoMip( const char *name ) {
	registers++;
	if ( !strcmp( name, "fonts/last" ) ) {
		glyph255++;
	}
	return name[0] ? 7 : 0;
}
static int ReadFile( const char *name, void **buf ) {
	if ( !buf ) {
		return fileLength;
	}
	reads++;
	*buf = malloc( fileLength );  /* exactly the file's size, so ASan sees a read past it */
	memcpy( *buf, file, fileLength );
	return fileLength;
}
static void FreeFile( void *buf ) {
	frees++;
	free( buf );
}

/* little-endian, as id's generator wrote them */
static void PutWord( int offset, unsigned int word ) {
	file[offset] = word;
	file[offset + 1] = word >> 8;
	file[offset + 2] = word >> 16;
	file[offset + 3] = word >> 24;
}
static void PutFloat( int offset, float value ) {
	unsigned int word;
	memcpy( &word, &value, sizeof( word ) );
	PutWord( offset, word );
}
#define GLYPH( i, field ) ( ( i ) * 80 + ( field ) * 4 )
enum { F_HEIGHT, F_TOP, F_BOTTOM, F_PITCH, F_XSKIP, F_WIDTH, F_IMAGEHEIGHT, F_S, F_T, F_S2, F_T2, F_HANDLE, F_NAME };
#define SCALE ( 256 * 80 )

/* a font as id's generator makes them: 27 pixels, glyphs in 256-pixel pages */
static void Retail( void ) {
	int i;
	memset( file, 0, sizeof( file ) );
	for ( i = 0; i < 256; i++ ) {
		PutWord( GLYPH( i, F_HEIGHT ), 20 );
		PutWord( GLYPH( i, F_TOP ), i == '_' ? -3 : 19 );
		PutWord( GLYPH( i, F_BOTTOM ), -5 );
		PutWord( GLYPH( i, F_PITCH ), 16 );
		PutWord( GLYPH( i, F_XSKIP ), 17 );
		PutWord( GLYPH( i, F_WIDTH ), 16 );
		PutWord( GLYPH( i, F_IMAGEHEIGHT ), 20 );
		PutFloat( GLYPH( i, F_S ), ( i % 16 ) / 16.0f );
		PutFloat( GLYPH( i, F_T ), ( i / 16 ) / 16.0f );
		PutFloat( GLYPH( i, F_S2 ), ( i % 16 + 1 ) / 16.0f );
		PutFloat( GLYPH( i, F_T2 ), ( i / 16 + 1 ) / 16.0f );
		PutWord( GLYPH( i, F_HANDLE ), 0x12345 );  /* the generating renderer's handle */
		if ( i >= 32 ) {
			strcpy( (char *)file + GLYPH( i, F_NAME ), i == 255 ? "fonts/last" : "fonts/ariblk_27_0" );
		}
	}
	PutFloat( SCALE, 48.0f / 27 );
	strcpy( (char *)file + SCALE + 4, "fonts/fontImage_27.dat" );
}

static int Zeroed( const fontInfo_t *font ) {
	static const fontInfo_t zero;
	return !memcmp( font, &zero, sizeof( zero ) );
}

int main( void ) {
	static const struct { const char *what; int offset; unsigned int word; } bad[] = {
		{ "a NaN scale", SCALE, 0x7fc00000u },
		{ "an infinite scale", SCALE, 0x7f800000u },
		{ "a zero scale", SCALE, 0 },
		{ "a negative scale", SCALE, 0xbf800000u },
		{ "a huge scale", SCALE, 0x7f000000u },
		{ "a NaN texture coordinate", GLYPH( 'A', F_S ), 0x7fc00000u },
		{ "an infinite texture coordinate", GLYPH( 200, F_T2 ), 0xff800000u },
		{ "a huge height", GLYPH( 'A', F_HEIGHT ), 1000000 },
		{ "a negative height", GLYPH( 'A', F_HEIGHT ), 0xffffffffu },
		{ "a huge advance", GLYPH( 'W', F_XSKIP ), 100000 },
		{ "a negative advance", GLYPH( 'W', F_XSKIP ), 0x80000000u },
		{ "a huge top", GLYPH( 0, F_TOP ), 0x7fffffffu },
		{ "a huge bottom", GLYPH( 0, F_BOTTOM ), 0x80000000u },
		{ "a huge pitch", GLYPH( 7, F_PITCH ), 257 },
		{ "a huge image width", GLYPH( 255, F_WIDTH ), 4096 },
		{ "a huge image height", GLYPH( 255, F_IMAGEHEIGHT ), 4096 },
	};
	fontInfo_t font;
	char name[32];
	int i;

	ri.Printf = Print;
	ri.FS_ReadFile = ReadFile;
	ri.FS_FreeFile = FreeFile;

	/* a retail-style font: kept, its file freed, every glyph registered */
	Retail();
	RE_RegisterFont( "ariblk", 27, &font );
	Check( reads == 1 && frees == 1, "the font file is freed" );
	Check( font.glyphScale == 48.0f / 27 && font.glyphs['A'].xSkip == 17 && font.glyphs['_'].top == -3 &&
		   !strcmp( font.name, "fonts/ariblk_27.dat" ), "a retail-style font is kept" );
	Check( glyph255 == 1 && font.glyphs[255].glyph == 7, "glyph 255 is registered, not the file's handle" );
	Check( font.glyphs[31].glyph == 0 && font.glyphs[32].glyph == 7, "every glyph's handle is this renderer's" );
	RE_RegisterFont( "ariblk", 27, &font );
	Check( reads == 1 && font.glyphs['A'].xSkip == 17, "registered once, then found" );

	/* each out of range: refused, the caller's font zeroed, the file still freed, not kept */
	for ( i = 0; i < (int)( sizeof( bad ) / sizeof( bad[0] ) ); i++ ) {
		Retail();
		PutWord( bad[i].offset, bad[i].word );
		memset( &font, 0xa5, sizeof( font ) );
		reads = frees = 0;
		snprintf( name, sizeof( name ), "bad%d", i );
		RE_RegisterFont( name, 27, &font );
		Check( reads == 1 && frees == 1 && Zeroed( &font ), bad[i].what );
	}
	Retail();
	memset( file + GLYPH( 'B', F_NAME ), 'x', 32 );
	RE_RegisterFont( "unterminated", 27, &font );
	Check( Zeroed( &font ), "a glyph name with no terminator" );
	Check( registeredFontCount == 1, "no refused font is kept" );

	/* a font of the wrong size is not read, as before */
	fileLength = sizeof( file ) - 1;
	reads = 0;
	RE_RegisterFont( "short", 27, &font );
	Check( reads == 0 && registeredFontCount == 1, "a file of another size is not read" );
	fileLength = sizeof( file );

	/* a full table: a new font is refused, one already registered is still found */
	Retail();
	for ( i = 1; registeredFontCount < MAX_FONTS; i++ ) {
		RE_RegisterFont( "ariblk", 27 + i, &font );
	}
	memset( &font, 0, sizeof( font ) );
	reads = 0;
	RE_RegisterFont( "ariblk", 27, &font );
	Check( reads == 0 && font.glyphs['A'].xSkip == 17, "a registered font is found once the table is full" );
	RE_RegisterFont( "courbd", 21, &font );
	Check( reads == 0, "a new font is refused once the table is full" );

	if ( fails ) {
		printf( "font: %d FAILED\n", fails );
		return 1;
	}
	printf( "font: out-of-range fonts refused, files freed, every glyph registered, the cache used when full\n" );
	return 0;
}
