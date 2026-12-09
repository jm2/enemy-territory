/* The mixer adds up a sound as it did a sample at a time, with AltiVec and
 * without. Actual S_PaintChannelFrom16 and S_PaintSamples_AltiVec. From
 * Quake III's port (its #593), for ET's mixer: its sounds loop back to their
 * first chunk, and its looping sounds can be too loud for 16 bits. */
#include "../../src/client/snd_mix.c"
#include <stdio.h>
#include <stdlib.h>

#define NUM_CHUNKS  4

static qboolean useAltiVec;

qboolean Com_UseAltiVec( void ) { return useAltiVec; }
void QDECL Com_Printf( const char *format, ... ) { (void)format; }
void QDECL Com_DPrintf( const char *format, ... ) { (void)format; }
void QDECL Com_Error( int level, const char *format, ... ) { (void)level; (void)format; exit( 1 ); }

/* S_PaintChannelFrom16 before the change, without Doppler */
static void Reference( channel_t *ch, const sfx_t *sc, int count, int sampleOffset, int bufferOffset ) {
	int data, leftvol, rightvol, i;
	portable_samplepair_t *samp = &paintbuffer[ bufferOffset ];
	sndBuffer *chunk = sc->soundData;
	short *samples;

	while ( sampleOffset >= SND_CHUNK_SIZE ) {
		chunk = chunk->next;
		sampleOffset -= SND_CHUNK_SIZE;
		if ( !chunk ) {
			chunk = sc->soundData;
		}
	}
	leftvol = ch->leftvol * snd_vol;
	rightvol = ch->rightvol * snd_vol;
	samples = chunk->sndChunk;
	for ( i = 0; i < count; i++ ) {
		if ( sampleOffset >= SND_CHUNK_SIZE ) {
			chunk = chunk->next;
			if ( chunk == NULL ) {
				chunk = sc->soundData;
			}
			samples = chunk->sndChunk;
			sampleOffset -= SND_CHUNK_SIZE;
		}
		data  = samples[sampleOffset++];
		samp[i].left += ( data * leftvol ) >> 8;
		samp[i].right += ( data * rightvol ) >> 8;
	}
}

int main( void ) {
	// 127 is a sound's usual volume, 255 a looping sound's most
	static const int volumes[] = { 0, 1, 127, 128, 255 };
	static portable_samplepair_t before[PAINTBUFFER_SIZE], expected[PAINTBUFFER_SIZE];
	static sndBuffer chunks[NUM_CHUNKS];
	static sfx_t sound;
	static channel_t channel;
	const int total = NUM_CHUNKS * SND_CHUNK_SIZE;
	int i, j, test, pass, vector = 0;

	srand( 1 );
	for ( i = 0 ; i < NUM_CHUNKS ; i++ ) {
		for ( j = 0 ; j < SND_CHUNK_SIZE ; j++ ) {
			chunks[i].sndChunk[j] = j % 64 == 0 ? -32768 : j % 64 == 1 ? 32767 : rand();
		}
		chunks[i].next = i + 1 < NUM_CHUNKS ? &chunks[i + 1] : NULL;
	}
	sound.soundData = chunks;

	for ( test = 0 ; test < 5000 ; test++ ) {
		const int first = test % 7 ? rand() % ( total + SND_CHUNK_SIZE ) : total - 1 - test % 40;
		const int paintTo = rand() % ( PAINTBUFFER_SIZE - 64 );
		// past the last chunk, it goes on from the first
		int count = test % 3 ? rand() % 64 : test % 5 ? total - first % total : 2 * total;

		if ( count > PAINTBUFFER_SIZE - paintTo ) {
			count = PAINTBUFFER_SIZE - paintTo;
		}
		// 204 is s_volume's default, 0.8: 255 of it is too loud for 16 bits
		snd_vol = test % 2 ? 204 : rand() % 257;
		channel.leftvol = volumes[rand() % 5];
		channel.rightvol = volumes[rand() % 5];
		if ( channel.leftvol * snd_vol == (short)( channel.leftvol * snd_vol ) &&
			 channel.rightvol * snd_vol == (short)( channel.rightvol * snd_vol ) ) {
			vector++;
		}
		for ( i = 0 ; i < PAINTBUFFER_SIZE ; i++ ) {
			before[i].left = rand() % 0x1000000 - 0x800000;
			before[i].right = rand() % 0x1000000 - 0x800000;
		}

		memcpy( paintbuffer, before, sizeof( before ) );
		Reference( &channel, &sound, count, first, paintTo );
		memcpy( expected, paintbuffer, sizeof( expected ) );

		for ( pass = 0 ; pass < 2 ; pass++ ) {
			memcpy( paintbuffer, before, sizeof( before ) );
			useAltiVec = pass;
			S_PaintChannelFrom16( &channel, &sound, count, first, paintTo );
			for ( i = 0 ; i < PAINTBUFFER_SIZE ; i++ ) {
				if ( paintbuffer[i].left != expected[i].left || paintbuffer[i].right != expected[i].right ) {
					fprintf( stderr, "%s mixer: %i samples from %i to %i, volumes %i %i of %i: at %i, %i %i, not %i %i\n",
						pass ? "AltiVec" : "C", count, first, paintTo, channel.leftvol, channel.rightvol, snd_vol,
						i, paintbuffer[i].left, paintbuffer[i].right, expected[i].left, expected[i].right );
					return 1;
				}
			}
		}
	}

	printf( "AltiVec mixer regression passed (%i of 5000 cases quiet enough for AltiVec)\n", vector );
	return 0;
}
