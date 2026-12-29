// SaveJPG, the screenshot writer, with libjpeg's compressor: its output buffer holds 4 bytes a
// pixel, and noise at quality 95 can need more. The destination gave no new space when it filled.
#include "image_harness.h"
#define JPEG_INTERNALS
#include "../../src/jpeg-6/jpeglib.h"

static byte *tempBlock;
static int tempSize, written = -1, writes, warnings;
static byte writtenData[1 << 22];
static void *H_Temp( int size ) {
	// exact size, so that the sanitizer sees any write past the end
	tempBlock = malloc( size );
	tempSize = size;
	return tempBlock;
}
static void H_FreeTemp( void *p ) { free( p ); }
static void H_WriteFile( const char *name, const void *data, int length ) {
	writes++;
	written = length;
	if ( length > 0 && length <= (int)sizeof( writtenData ) ) {
		memcpy( writtenData, data, length );
	}
}
static void QDECL H_Warn( int level, const char *fmt, ... ) {
	if ( level == PRINT_WARNING ) {
		warnings++;
	}
}

#include SAVEJPG_INC

static int failures;
#define CHECK( c, ... ) do { if ( !( c ) ) { printf( "FAIL %s:%d: ", __FILE__, __LINE__ ); printf( __VA_ARGS__ ); printf( "\n" ); failures++; } } while ( 0 )

static unsigned int seed = 1;
static int Rand( void ) {
	seed = seed * 1103515245u + 12345u;
	return ( seed >> 16 ) & 0xff;
}

// smooth: a gradient that compresses well; else noise in every channel
static void Shot( int width, int height, int noise ) {
	byte *image = malloc( width * height * 4 );
	int i;

	for ( i = 0; i < width * height * 4; i++ ) {
		image[i] = noise ? Rand() : ( i / 4 % width ) * 255 / width;
	}
	written = -1;
	writes = warnings = 0;
	SaveJPG( "screenshots/shot.jpg", 95, width, height, image );
	free( image );
}

int main( void ) {
	H_Init();
	ri.Hunk_AllocateTempMemory = H_Temp;
	ri.Hunk_FreeTempMemory = H_FreeTemp;
	ri.FS_WriteFile = H_WriteFile;
	ri.Printf = H_Warn;
	ri.Z_Malloc = H_TryZone;  // the compressor allocates through Z_Malloc, as in the game
	setvbuf( stdout, NULL, _IONBF, 0 );

	// the headers alone take more than 4 bytes a pixel of a tiny screen
	Shot( 8, 8, 0 );
	CHECK( !writes && warnings == 1, "a screenshot that does not fit is not written: %d writes, %d warnings", writes, warnings );

	Shot( 64, 48, 0 );
	CHECK( writes == 1 && written > 0 && written < tempSize && !warnings, "a smooth screenshot is written whole: %d bytes", written );
	CHECK( written > 4 && writtenData[0] == 0xff && writtenData[1] == 0xd8 && writtenData[written - 2] == 0xff && writtenData[written - 1] == 0xd9,
		   "it starts and ends as a JPEG" );

	// noise takes about 1.4 bytes a pixel; a baseline JPEG at 4:2:0 needs at most 3, and 2 KB
	Shot( 320, 240, 1 );
	printf( "  noise: %d bytes for a buffer of %d\n", written, tempSize );
	CHECK( ( writes == 1 && written > 0 && written <= tempSize && !warnings ) || ( !writes && warnings == 1 ),
		   "noise is written whole or not at all: %d bytes of %d, %d writes", written, tempSize, writes );

	printf( failures ? "jpeg save: FAIL\n" : "jpeg save: ok\n" );
	return failures != 0;
}
