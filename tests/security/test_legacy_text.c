/* legacy's BG_FitTextToWidth_Ext and CG_ChatLines, extracted from the mod (its files
 * need the whole mod), with legacy's Q_IsColorString. The fitting adds a newline at
 * each break and a color code after it, and nothing kept the text inside the buffer:
 * a map's 1,023-character briefing ran past the 1,024-byte buffers of the loading
 * panel and the debriefing. The team chat's line count, a HUD's chat box over a font's
 * line height, indexes 128 lines modulo itself, and could be 0, negative or larger.
 * Run under ASan/UBSan. */
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { qfalse, qtrue } qboolean;
typedef struct { void *fontData; } fontHelper_t;
#define Q_COLOR_ESCAPE '^'
#define TEAMCHAT_MSG_MAX 128
#define Com_Memset memset
static void Q_strncpyz( char *dest, const char *src, int destsize ) {
	strncpy( dest, src, destsize - 1 );
	dest[destsize - 1] = 0;
}

/* each glyph this wide, color codes none, as legacy's CG_Text_Width_Ext measures */
static float glyphWidth;
static int TextWidth( const char *text, float scale, int limit, fontHelper_t *font );
static struct { int ( *textWidthExt )( const char *text, float scale, int limit, fontHelper_t *font ); } dc = { TextWidth }, *DC = &dc;

#include LEGACY_TEXT_INC

static int TextWidth( const char *text, float scale, int limit, fontHelper_t *font ) {
	float width = 0;
	while ( *text ) {
		if ( Q_IsColorString( text ) ) {
			text += 2;
			continue;
		}
		width += glyphWidth * scale;
		text++;
	}
	return (int)width;
}

static int fails;
static void Check( int ok, const char *what, const char *detail ) {
	if ( !ok ) {
		printf( "FAIL: %s (%s)\n", what, detail );
		fails++;
	}
}

/* fitted into a heap buffer of exactly size bytes, so ASan sees a write past it */
static char *Fit( const char *in, float width, float box, size_t size ) {
	char *out = malloc( size );
	memset( out, 0, size );
	strncpy( out, in, size - 1 );
	glyphWidth = width;
	BG_FitTextToWidth_Ext( out, 1.0f, box, size, NULL );
	return out;
}

int main( void ) {
	/* retail-sized briefings, as the old code fitted them */
	static const struct { const char *in; float glyph, box; const char *out; } retail[] = {
		{ "Allied forces must cross the river and destroy the ^1Axis^7 radar before time runs out.\nAxis must hold.", 7, 120,
		  "Allied forces\nmust cross the\nriver and destroy\nthe ^1Axis^7 radar\n^7before time runs\n^7out.\nAxis must hold.\n" },
		{ "Steal the gold.", 10, 600, "Steal the gold.\n" },
		{ "Abcdefghijklmnopqrstuvwxyz", 10, 60, "Abcdef\nghijkl\nmnopqr\nstuvwx\nyz\n" },
		{ "", 10, 60, "" },
	};
	static const float glyphs[] = { 3, 5, 7, 10, 20, 60, 120, 250 };
	static const float boxes[] = { 0, 16, 100, 200, 300, 600 };
	static const size_t sizes[] = { 1024, 1000, 256, 64, 9, 8, 7, 2, 1 };
	static char in[4][1024];
	char *out, detail[64];
	int i, j, k, n;

	for ( i = 0; i < (int)( sizeof( retail ) / sizeof( retail[0] ) ); i++ ) {
		out = Fit( retail[i].in, retail[i].glyph, retail[i].box, 1024 );
		Check( !strcmp( out, retail[i].out ), "a retail-sized text fits as before", retail[i].in );
		free( out );
	}

	/* 1,023 characters: no spaces, color codes, spaces, and both */
	for ( k = 0; k < 1023; k++ ) {
		in[0][k] = 'A';
		in[1][k] = k % 3 == 0 ? '^' : k % 3 == 1 ? '1' + k % 7 : 'A';
		in[2][k] = k % 7 == 6 ? ' ' : 'w';
		in[3][k] = k % 11 == 10 ? ' ' : k % 5 == 0 ? '^' : k % 5 == 1 ? '3' : 'm';
	}
	for ( i = 0; i < (int)( sizeof( glyphs ) / sizeof( glyphs[0] ) ); i++ ) {
		for ( j = 0; j < (int)( sizeof( boxes ) / sizeof( boxes[0] ) ); j++ ) {
			for ( k = 0; k < 4; k++ ) {
				for ( n = 0; n < (int)( sizeof( sizes ) / sizeof( sizes[0] ) ); n++ ) {
					out = Fit( in[k], glyphs[i], boxes[j], sizes[n] );
					snprintf( detail, sizeof( detail ), "glyph %g, box %g, text %d, size %d", glyphs[i], boxes[j], k, (int)sizes[n] );
					Check( strlen( out ) < sizes[n], "the fitted text stays in its buffer", detail );
					free( out );
				}
			}
		}
	}

	/* the team chat's line count: 1 to 128, whatever a font or HUD makes of it */
	Check( CG_ChatLines( 3.7f ) == 3 && CG_ChatLines( 1 ) == 1 && CG_ChatLines( 128 ) == 128, "line counts in range are kept", "" );
	Check( CG_ChatLines( 0 ) == 1 && CG_ChatLines( 0.5f ) == 1 && CG_ChatLines( -5 ) == 1 && CG_ChatLines( -INFINITY ) == 1,
		   "no line count below 1", "" );
	Check( CG_ChatLines( NAN ) == 1, "a NaN line count is 1", "" );
	Check( CG_ChatLines( 129 ) == 128 && CG_ChatLines( 1e9f ) == 128 && CG_ChatLines( INFINITY ) == 128, "no line count past the lines", "" );

	if ( fails ) {
		printf( "legacy text: %d FAILED\n", fails );
		return 1;
	}
	printf( "legacy text: fitted text stays in its buffer, retail text fits as before, chat lines 1 to %d\n", TEAMCHAT_MSG_MAX );
	return 0;
}
