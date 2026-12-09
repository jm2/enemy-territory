/* The model positions come out the same with AltiVec as without: exactly when
 * a frame is only copied, and but for rounding when two are blended. Actual
 * LerpMeshVertexes (MD3), LerpCMeshVertexes (MDC) and tr_altivec.c. From
 * Quake III's port (its #593); the MDC case is ET's own. */
#include "../../src/renderer/tr_surface.c"
#include "../../src/renderer/tr_altivec.c"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

trGlobals_t tr;
backEndState_t backEnd;
shaderCommands_t tess;
float r_anormals[NUMMDCVERTEXNORMALS][3];
static trRefEntity_t entity;
static qboolean useAltiVec;

qboolean Com_UseAltiVec( void ) { return useAltiVec; }
void QDECL Com_Error( int level, const char *format, ... ) { (void)level; (void)format; exit( 1 ); }
void QDECL Com_Printf( const char *format, ... ) { (void)format; }

static void Check( int ok, const char *what, int test, int i ) {
	if ( !ok ) {
		fprintf( stderr, "AltiVec renderer regression failed: %s, test %i, at %i\n", what, test, i );
		exit( 1 );
	}
}

static float Random( float least, float most ) {
	return least + ( most - least ) * ( rand() / (float)RAND_MAX );
}

/* Memory that ends where a page that can't be read starts */
static byte *BeforeGuard( size_t size, int back ) {
	static byte *pages;
	const size_t length = 1 << 20;

	if ( !pages ) {
		pages = mmap( NULL, length + 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
		Check( pages != MAP_FAILED && !mprotect( pages + length, 65536, PROT_NONE ), "guard page", 0, 0 );
	}
	Check( size + back < length, "room for the model", 0, (int)size );
	return pages + length - size - back;
}

static void ClearVertexes( void ) {
	int i, j;

	for ( i = 0 ; i < SHADER_MAX_VERTEXES ; i++ ) {
		for ( j = 0 ; j < 4 ; j++ ) {
			tess.xyz[i].v[j] = tess.normal[i].v[j] = i;
		}
	}
}

/* Both ways, then the positions and normals compared */
static void Compare( void ( *lerp )( void *surf, float backlerp ), void *surf, float backlerp,
					 int first, int numVerts, int test ) {
	static vec4hack_t xyz[SHADER_MAX_VERTEXES], normal[SHADER_MAX_VERTEXES];
	int i, j;

	tess.numVertexes = first;
	ClearVertexes();
	useAltiVec = qfalse;
	lerp( surf, backlerp );
	memcpy( xyz, tess.xyz, sizeof( xyz ) );
	memcpy( normal, tess.normal, sizeof( normal ) );
	ClearVertexes();
	useAltiVec = qtrue;
	lerp( surf, backlerp );

	for ( i = 0 ; i < SHADER_MAX_VERTEXES ; i++ ) {
		for ( j = 0 ; j < 3 ; j++ ) {
			// a copied frame is new * newScale + 0 either way
			Check( backlerp == 0 ? tess.xyz[i].v[j] == xyz[i].v[j] : fabs( tess.xyz[i].v[j] - xyz[i].v[j] ) <= 0.001f,
				   "a model's position", test, i );
			Check( tess.normal[i].v[j] == normal[i].v[j], "a model's normal", test, i );
		}
		if ( i < first || i >= first + numVerts ) {
			Check( tess.xyz[i].v[3] == i, "a position that isn't the model's", test, i );
		}
	}
}

static void LerpMD3( void *surf, float backlerp ) {
	LerpMeshVertexes( surf, backlerp );
}

static void LerpMDC( void *surf, float backlerp ) {
	LerpCMeshVertexes( surf, backlerp );
}

/* The surface is at a multiple of 4, its vertexes end back bytes before the
   guard page, and pad puts them at any even address */
static void TestMD3( int test, int numVerts, int first, int back, float backlerp ) {
	const size_t pad = back % 4;
	const size_t frameSize = numVerts * 4 * sizeof( short );
	const size_t size = sizeof( md3Surface_t ) + pad + 2 * frameSize;
	md3Surface_t *surf = (md3Surface_t *)BeforeGuard( size, back );
	short *in = (short *)( (byte *)( surf + 1 ) + pad );
	int i;

	memset( surf, 0, sizeof( *surf ) );
	surf->numVerts = numVerts;
	surf->ofsXyzNormals = sizeof( *surf ) + pad;
	for ( i = 0 ; i < numVerts * 8 ; i++ ) {
		in[i] = rand();
	}
	Compare( LerpMD3, surf, backlerp, first, numVerts, test );
}

/* Base frames last, so the last one's last vertex ends at the guard page */
static void TestMDC( int test, int numVerts, int first, int back, float backlerp ) {
	const int numFrames = 2;
	const qboolean compressed = test % 3 != 0;
	const size_t header = sizeof( mdcSurface_t ) + 2 * numFrames * sizeof( short );
	const size_t comps = compressed ? numFrames * numVerts * sizeof( mdcXyzCompressed_t ) : 0;
	const size_t bases = numFrames * numVerts * 4 * sizeof( short );
	const size_t pad = back % 4;
	const size_t size = header + comps + pad + bases;
	mdcSurface_t *surf = (mdcSurface_t *)BeforeGuard( size, back );
	short *baseFrames = (short *)( surf + 1 );
	short *compFrames = baseFrames + numFrames;
	mdcXyzCompressed_t *comp = (mdcXyzCompressed_t *)( (byte *)surf + header );
	short *in = (short *)( (byte *)surf + header + comps + pad );
	int i;

	memset( surf, 0, sizeof( *surf ) );
	surf->numVerts = numVerts;
	surf->numCompFrames = compressed ? numFrames : 0;
	surf->numBaseFrames = numFrames;
	surf->ofsFrameBaseFrames = sizeof( *surf );
	surf->ofsFrameCompFrames = sizeof( *surf ) + numFrames * sizeof( short );
	surf->ofsXyzCompressed = header;
	surf->ofsXyzNormals = header + comps + pad;
	for ( i = 0 ; i < numFrames ; i++ ) {
		baseFrames[i] = rand() % numFrames;
		// -1: a base frame itself, with no offsets
		compFrames[i] = rand() % 3 ? rand() % numFrames : -1;
	}
	for ( i = 0 ; i < numFrames * numVerts ; i++ ) {
		comp[i].ofsVec = ( (unsigned)rand() << 16 ) ^ rand();
	}
	for ( i = 0 ; i < numFrames * numVerts * 4 ; i++ ) {
		in[i] = rand();
	}
	Compare( LerpMDC, surf, backlerp, first, numVerts, test );
}

int main( void ) {
	void *xyz, *normal;
	int i, test;

	srand( 1 );
	// on the heap, so that ASan sees a write past the last vertex
	Check( !posix_memalign( &xyz, 16, SHADER_MAX_VERTEXES * sizeof( vec4hack_t ) ) &&
		   !posix_memalign( &normal, 16, SHADER_MAX_VERTEXES * sizeof( vec4hack_t ) ), "memory for the vertexes", 0, 0 );
	tess.xyz = xyz;
	tess.normal = normal;
	backEnd.currentEntity = &entity;
	for ( i = 0 ; i < FUNCTABLE_SIZE ; i++ ) {
		tr.sinTable[i] = sin( DEG2RAD( i * 360.0f / ( (float)( FUNCTABLE_SIZE - 1 ) ) ) );
	}
	for ( i = 0 ; i < NUMMDCVERTEXNORMALS ; i++ ) {
		r_anormals[i][0] = Random( -1, 1 );
		r_anormals[i][1] = Random( -1, 1 );
		r_anormals[i][2] = Random( -1, 1 );
	}

	for ( test = 0 ; test < 4000 ; test++ ) {
		const int numVerts = test < 128 ? 1 + test % 16 : 1 + rand() % 300;
		// up to the last vertex there is room for
		const int first = test % 5 ? rand() % 400 : SHADER_MAX_VERTEXES - numVerts;
		// vertexes at any even address, though md3 and mdc files keep their offsets to multiples of 4
		const int back = test / 2 % 8 * 2;
		const float backlerp = test % 2 ? Random( 0.01f, 0.99f ) : 0;

		entity.e.frame = test / 4 % 2;
		entity.e.oldframe = !entity.e.frame;
		if ( test % 4 < 2 ) {
			TestMD3( test, numVerts, first, back, backlerp );
		} else {
			TestMDC( test, numVerts, first, back, backlerp );
		}
	}

	puts( "AltiVec renderer regression passed" );
	return 0;
}
