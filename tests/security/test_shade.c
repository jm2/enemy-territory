/* The renderer's real draw-time code on finite but extreme numbers from shader text and
 * map geometry, under ASan, UBSan and float-cast-overflow: what does not fit an int must
 * come out as it does on PowerPC, and ordinary numbers must come out as id's code has them.
 * CASE=name runs one case. */
#include "../../src/game/q_shared.h"
/* the Mac's conversion, which float-cast-overflow sees; the host's is lrintf, which it does not */
#undef myftol
#define myftol( x ) ( (long)(int)( x ) )
#include "../../src/renderer/tr_local.h"
#include "../../src/renderer/tr_noise.c"
#include "../../src/renderer/tr_shade_calc.c"
#include "../../src/renderer/tr_shade.c"
#include "../../src/renderer/tr_sky.c"
#include "../../src/renderer/tr_light.c"

trGlobals_t tr;
backEndState_t backEnd;
glstate_t glState;
glconfig_t glConfig;
refimport_t ri;
glfog_t glfogsettings[NUM_FOGS];
static cvar_t zero;
cvar_t *r_debugLight = &zero, *r_znear = &zero, *r_ambientScale = &zero, *r_directedScale = &zero, *r_primitives = &zero;
static vec4hack_t xyzs[SHADER_MAX_VERTEXES], normals[SHADER_MAX_VERTEXES];
static vec2hack_t st0[SHADER_MAX_VERTEXES], st1[SHADER_MAX_VERTEXES];
static color4ubhack_t vertexColors[SHADER_MAX_VERTEXES];
static glIndex_t indexes[SHADER_MAX_INDEXES];
static shader_t shader;
static trRefEntity_t entity;
static image_t *bound;
static int fails, skyVerts;

static void Check( int ok, const char *what ) {
	if ( !ok ) {
		printf( "FAIL: %s\n", what );
		fails++;
	}
}
void QDECL Com_Error( int code, const char *fmt, ... ) { printf( "Com_Error: %s\n", fmt ); exit( 2 ); }
static void QDECL Error( int code, const char *fmt, ... ) { printf( "ri.Error: %s\n", fmt ); exit( 2 ); }
void QDECL Com_Printf( const char *fmt, ... ) {}
#undef vsnprintf
int Q_vsnprintf( char *d, int n, const char *f, va_list a ) { return vsnprintf( d, n, f, a ); }
#ifndef Com_Memset
void Com_Memset( void *d, const int v, const size_t c ) { memset( d, v, c ); }
#endif
void GL_Bind( image_t *image ) { bound = image; }
void GL_TexEnv( int env ) {}
void GL_State( unsigned long stateBits ) {}
void R_FogOff( void ) {}
void R_FogOn( void ) {}
void RB_CheckOverflow( int verts, int indexes ) {}
static void APIENTRY Begin( GLenum mode ) {}
static void APIENTRY End( void ) {}
static void APIENTRY TexCoord( const GLfloat *v ) {}
static void APIENTRY Vertex( const GLfloat *v ) { skyVerts++; }
static void APIENTRY Blend( GLenum s, GLenum d ) {}
static void APIENTRY Enable( GLenum cap ) {}
static void APIENTRY Pointer( GLint size, GLenum type, GLsizei stride, const GLvoid *p ) {}
void ( APIENTRY * qglBegin )( GLenum mode ) = Begin;
void ( APIENTRY * qglEnd )( void ) = End;
void ( APIENTRY * qglTexCoord2fv )( const GLfloat *v ) = TexCoord;
void ( APIENTRY * qglVertex3fv )( const GLfloat *v ) = Vertex;
void ( APIENTRY * qglBlendFunc )( GLenum s, GLenum d ) = Blend;
void ( APIENTRY * qglEnable )( GLenum cap ) = Enable;
void ( APIENTRY * qglDisable )( GLenum cap ) = Enable;
void ( APIENTRY * qglEnableClientState )( GLenum cap ) = Enable;
void ( APIENTRY * qglColorPointer )( GLint size, GLenum type, GLsizei stride, const GLvoid *p ) = Pointer;

/* linked but not called: nothing here is drawn as elements */
void ( APIENTRY * qglLockArraysEXT )( GLint, GLint );
void ( APIENTRY * qglDrawElements )( GLenum mode, GLsizei count, GLenum type, const GLvoid *p );
void ( APIENTRY * qglArrayElement )( GLint i );
void ( APIENTRY * qglColor4ubv )( const GLubyte *v );
void ( APIENTRY * qglMultiTexCoord2fARB )( GLenum target, GLfloat s, GLfloat t );

static const char *wanted;
static int Want( const char *name ) { return !wanted || !strcmp( wanted, name ); }

static unsigned int rng = 2463534242u;
static float Random( float range ) {
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return ( rng / 4294967296.0f * 2 - 1 ) * range;
}

/* fctiwz */
static int Ppc( double v ) {
	return v != v || v <= -2147483648.0 ? INT_MIN : v >= 2147483647.0 ? INT_MAX : (int)v;
}

static void Reset( void ) {
	int i;

	memset( &entity, 0, sizeof( entity ) );
	memset( &shader, 0, sizeof( shader ) );
	AxisClear( entity.e.axis );
	memset( tess.svars.colors, 200, sizeof( tess.svars.colors ) );
	tess.xyz = xyzs;
	tess.normal = normals;
	tess.texCoords0 = st0;
	tess.texCoords1 = st1;
	tess.vertexColors = vertexColors;
	tess.indexes = indexes;
	tess.maxShaderVerts = SHADER_MAX_VERTEXES;
	tess.maxShaderIndicies = SHADER_MAX_INDEXES;
	tess.shader = &shader;
	tess.shaderTime = 1000;
	tess.numVertexes = 3;
	tess.numIndexes = 3;
	for ( i = 0; i < 3; i++ ) {
		indexes[i] = i;
		VectorSet( xyzs[i].v, 10 * i, 20, 30 );
		VectorSet( normals[i].v, 0, 0, 1 );
		st0[i].v[0] = st0[i].v[1] = 0.25f * i;
	}
	backEnd.currentEntity = &entity;
	AxisClear( backEnd.orientation.axis );
	tr.identityLight = 1;
	tr.identityLightByte = 255;
	tr.world = NULL;
}

/* numbers a shader may hold, and what the vertexes may come to after a deform */
static const float extremes[] = { 1e10f, -1e10f, 1e30f, -1e30f, FLT_MAX, -FLT_MAX };
static const float vertexExtremes[] = { 1e10f, -1e10f, FLT_MAX, -FLT_MAX, INFINITY, -INFINITY, NAN };
#define COUNT( a ) ( (int)( sizeof( a ) / sizeof( *( a ) ) ) )

static void Conversion( void ) {
	static const double values[] = { 0, 0.9, -0.9, 1.5, -1.5, 8388607.5, 16777216, 2147483520, -2147483520, 2147483647,
									 2147483647.5, 2147483648.0, -2147483648.0, -2147483648.5, -2147483649.0, 1e300,
									 -1e300, INFINITY, -INFINITY, NAN };
	int i;

	for ( i = 0; i < COUNT( values ); i++ ) {
		Check( R_FloatToInt( values[i] ) == Ppc( values[i] ), "R_FloatToInt is PowerPC's conversion" );
		Check( R_Ftol( values[i] ) == Ppc( (float)values[i] ), "R_Ftol is PowerPC's conversion" );
	}
}

static void Wave( void ) {
	waveForm_t wf = { GF_SIN, 0.5f, 0.25f, 0, 0 };
	int i;

	for ( i = 0; i < 1000; i++ ) {
		wf.phase = Random( 10 );
		wf.frequency = Random( 100 );
		Check( EvalWaveForm( &wf ) == 0.5f + tr.sinTable[(int)( ( wf.phase + 1000 * wf.frequency ) * FUNCTABLE_SIZE ) & FUNCTABLE_MASK] * 0.25f, "ordinary wave" );
	}
	wf.phase = 0;
	for ( i = 0; i < COUNT( extremes ); i++ ) {
		wf.frequency = extremes[i];
		Check( EvalWaveForm( &wf ) == 0.5f + tr.sinTable[extremes[i] > 0 ? FUNCTABLE_MASK : 0] * 0.25f, "extreme wave" );
	}
}

static void Bulge( void ) {
	deformStage_t ds;
	float want;
	int i;

	memset( &ds, 0, sizeof( ds ) );
	ds.bulgeHeight = 2;
	backEnd.refdef.time = 5000;
	for ( i = 0; i < 1000; i++ ) {
		Reset();
		ds.bulgeWidth = Random( 10 );
		ds.bulgeSpeed = Random( 10 );
		st0[0].v[0] = Random( 4 );
		want = 5000 * ds.bulgeSpeed * 0.001f;
		want = 30 + tr.sinTable[(int)( (float)( FUNCTABLE_SIZE / ( M_PI * 2 ) ) * ( st0[0].v[0] * ds.bulgeWidth + want ) ) & FUNCTABLE_MASK] * 2;
		RB_CalcBulgeVertexes( &ds );
		Check( xyzs[0].v[2] == want, "ordinary bulge" );
	}
	for ( i = 0; i < COUNT( extremes ); i++ ) {
		Reset();
		ds.bulgeWidth = -extremes[i];
		ds.bulgeSpeed = extremes[i];
		RB_CalcBulgeVertexes( &ds );
		Check( xyzs[0].v[2] == 30 + tr.sinTable[extremes[i] > 0 ? FUNCTABLE_MASK : 0] * 2, "extreme bulge" );
	}
}

static void Turb( void ) {
	waveForm_t wf = { GF_SIN, 0, 0.5f, 0, 0 };
	float st[6], now;
	int i;

	for ( i = 0; i < 1000; i++ ) {
		Reset();
		memset( st, 0, sizeof( st ) );
		wf.phase = Random( 10 );
		wf.frequency = Random( 100 );
		xyzs[0].v[0] = Random( 8192 );
		xyzs[0].v[1] = Random( 8192 );
		now = wf.phase + tess.shaderTime * wf.frequency;
		RB_CalcTurbulentTexCoords( &wf, st );
		Check( st[0] == tr.sinTable[( (int)( ( ( xyzs[0].v[0] + xyzs[0].v[2] ) * 1.0 / 128 * 0.125 + now ) * FUNCTABLE_SIZE ) ) & FUNCTABLE_MASK] * 0.5f
			   && st[1] == tr.sinTable[( (int)( ( xyzs[0].v[1] * 1.0 / 128 * 0.125 + now ) * FUNCTABLE_SIZE ) ) & FUNCTABLE_MASK] * 0.5f, "ordinary turb" );
	}
	for ( i = 0; i < COUNT( extremes ); i++ ) {
		Reset();
		memset( st, 0, sizeof( st ) );
		wf.phase = 0;
		wf.frequency = extremes[i];
		RB_CalcTurbulentTexCoords( &wf, st );
		Check( st[0] == tr.sinTable[extremes[i] > 0 ? FUNCTABLE_MASK : 0] * 0.5f && st[0] == st[1], "extreme turb" );
	}
}

static void Rotate( void ) {
	float st[6], degs, sine, cosine, want;
	int i, index;

	for ( i = 0; i < 1000; i++ ) {
		degs = Random( 1000 );
		Reset();
		memset( st, 0, sizeof( st ) );
		index = -degs * tess.shaderTime * ( FUNCTABLE_SIZE / 360.0f );
		sine = tr.sinTable[index & FUNCTABLE_MASK];
		cosine = tr.sinTable[( index + FUNCTABLE_SIZE / 4 ) & FUNCTABLE_MASK];
		want = 0.5 - 0.5 * cosine + 0.5 * sine;
		RB_CalcRotateTexCoords( degs, st );
		Check( st[0] == want, "ordinary rotate" );
	}
	for ( i = 0; i < COUNT( extremes ); i++ ) {
		Reset();
		memset( st, 0, sizeof( st ) );
		index = extremes[i] < 0 ? FUNCTABLE_MASK : 0;
		sine = tr.sinTable[index];
		cosine = tr.sinTable[( index + FUNCTABLE_SIZE / 4 ) & FUNCTABLE_MASK];
		want = 0.5 - 0.5 * cosine + 0.5 * sine;
		RB_CalcRotateTexCoords( extremes[i], st );
		Check( st[0] == want, "extreme rotate" );
	}
}

/* id's R_NoiseGet4f */
static float IdNoise( float x, float y, float z, float t ) {
	int ix = (int)floor( x ), iy = (int)floor( y ), iz = (int)floor( z ), it = (int)floor( t ), i;
	float fx = x - ix, fy = y - iy, fz = z - iz, ft = t - it, front[4], back[4], fvalue, bvalue, value[2];

	for ( i = 0; i < 2; i++ ) {
		front[0] = GetNoiseValue( ix, iy, iz, it + i );
		front[1] = GetNoiseValue( ix + 1, iy, iz, it + i );
		front[2] = GetNoiseValue( ix, iy + 1, iz, it + i );
		front[3] = GetNoiseValue( ix + 1, iy + 1, iz, it + i );
		back[0] = GetNoiseValue( ix, iy, iz + 1, it + i );
		back[1] = GetNoiseValue( ix + 1, iy, iz + 1, it + i );
		back[2] = GetNoiseValue( ix, iy + 1, iz + 1, it + i );
		back[3] = GetNoiseValue( ix + 1, iy + 1, iz + 1, it + i );
		fvalue = LERP( LERP( front[0], front[1], fx ), LERP( front[2], front[3], fx ), fy );
		bvalue = LERP( LERP( back[0], back[1], fx ), LERP( back[2], back[3], fx ), fy );
		value[i] = LERP( fvalue, bvalue, fz );
	}
	return LERP( value[0], value[1], ft );
}

static void Noise( void ) {
	static const float ranges[] = { 4, 1000, 65536, 16777216, 2e9f };
	float x, y, z, t, v;
	int i, j;

	for ( i = 0; i < 20000; i++ ) {
		x = Random( ranges[i % COUNT( ranges )] );
		y = Random( ranges[( i / 5 ) % COUNT( ranges )] );
		z = Random( ranges[( i / 25 ) % COUNT( ranges )] );
		t = Random( ranges[( i / 125 ) % COUNT( ranges )] );
		Check( R_NoiseGet4f( x, y, z, t ) == IdNoise( x, y, z, t ), "ordinary noise" );
	}
	for ( i = 0; i < COUNT( vertexExtremes ); i++ ) {
		for ( j = 1; j < 16; j++ ) {
			v = R_NoiseGet4f( j & 1 ? vertexExtremes[i] : 0.5f, j & 2 ? vertexExtremes[i] : 0.5f,
							  j & 4 ? vertexExtremes[i] : 0.5f, j & 8 ? vertexExtremes[i] : 0.5f );
			Check( v >= -1 && v <= 1, "extreme noise is in range" );
			Check( v == IdNoise( j & 1 ? 0 : 0.5f, j & 2 ? 0 : 0.5f, j & 4 ? 0 : 0.5f, j & 8 ? 0 : 0.5f ), "extreme noise is cell 0's" );
		}
	}
}

static void WaveAlpha( void ) {
	waveForm_t wf = { GF_NOISE, 0, 1, 0, 0.1f };
	byte colors[12];
	int i, v;

	for ( i = 0; i < 1000; i++ ) {
		Reset();
		wf.base = Random( 1 );
		wf.amplitude = Random( 3 );
		wf.phase = Random( 100 );
		v = 255 * ( wf.base + IdNoise( 0, 0, 0, ( 1000 + wf.phase ) * 0.1f ) * wf.amplitude );
		RB_CalcWaveAlpha( &wf, colors );
		Check( colors[3] == (byte)v && colors[11] == (byte)v, "ordinary noise alpha" );
	}
	wf.amplitude = 1;
	for ( i = 0; i < COUNT( extremes ); i++ ) {
		wf.base = extremes[i];
		RB_CalcWaveAlpha( &wf, colors );
		Check( colors[3] == ( extremes[i] > 0 ? 255 : 0 ), "extreme noise alpha" );
	}
}

static void Fog( void ) {
	static world_t world;
	static fog_t fog;
	static bmodel_t bmodel;
	static void ( *const modulate[] )( unsigned char * ) = { RB_CalcModulateAlphasByFog, RB_CalcModulateColorsByFog, RB_CalcModulateRGBAsByFog };
	static const int changed[][4] = { { 0, 0, 0, 1 }, { 1, 1, 1, 0 }, { 1, 1, 1, 1 } };
	byte colors[12];
	float f;
	int i, k, c;

	for ( k = 0; k < 3; k++ ) {
		for ( i = -100; i < COUNT( vertexExtremes ); i++ ) {
			Reset();
			world.fogs = &fog;
			world.bmodels = &bmodel;
			tr.world = &world;
			fog.originalBrushNumber = -1;
			fog.shader = &shader;
			shader.fogParms.tcScale = 1;
			memset( &backEnd.orientation, 0, sizeof( backEnd.orientation ) );
			backEnd.orientation.modelMatrix[10] = -1;
			memset( colors, 200, sizeof( colors ) );
			f = xyzs[0].v[2] = i < 0 ? i / -100.0f : vertexExtremes[i];
			VectorSet( xyzs[1].v, 0, 0, NAN );
			modulate[k]( colors );
			f = 1.0f - f;
			for ( c = 0; c < 4; c++ ) {
				if ( i < 0 ) {
					Check( colors[c] == ( changed[k][c] ? f <= 0 ? 0 : (byte)( 200 * f ) : 200 ), "ordinary fogged color" );
				}
				Check( colors[4 + c] == ( changed[k][c] ? 0 : 200 ), "NaN fogged color" );
			}
		}
	}
}

static void Specular( void ) {
	byte colors[12];
	int i;

	Reset();
	VectorSet( backEnd.orientation.viewOrigin, -960, 1980, 96 );
	VectorSubtract( backEnd.orientation.viewOrigin, xyzs[0].v, normals[0].v );
	VectorNormalize( normals[0].v );
	RB_CalcSpecularAlpha( colors );
	Check( colors[3] >= 250, "ordinary highlight" );
	for ( i = 0; i < COUNT( vertexExtremes ); i++ ) {
		Reset();
		xyzs[0].v[1] = vertexExtremes[i];
		VectorSet( normals[1].v, vertexExtremes[i], 1, 1 );
		VectorSet( normals[2].v, 1e5f, 1e5f, 1e5f );
		RB_CalcSpecularAlpha( colors );
		Check( colors[11] == 255, "extreme highlight" );
	}
}

static void Diffuse( void ) {
	int colors[3], i;

	Reset();
	for ( i = 0; i < ENTITY_LIGHT_STEPS; i++ ) {
		entity.entityLightInt[i] = i;
	}
	VectorSet( entity.lightDir, 0, 0, 1 );
	for ( i = -100; i <= 100; i++ ) {
		normals[0].v[2] = i / 100.0f;
		RB_CalcDiffuseColor( (byte *)colors );
		Check( colors[0] == ( i <= 0 ? 0 : i == 100 ? ENTITY_LIGHT_STEPS - 1 : (int)( ENTITY_LIGHT_STEPS * normals[0].v[2] ) ), "ordinary diffuse" );
	}
	for ( i = 0; i < COUNT( vertexExtremes ); i++ ) {
		normals[0].v[2] = vertexExtremes[i];
		RB_CalcDiffuseColor( (byte *)colors );
		Check( colors[0] == ( vertexExtremes[i] > 0 ? ENTITY_LIGHT_STEPS - 1 : 0 ), "extreme diffuse" );
	}
}

static void AnimMap( void ) {
	textureBundle_t bundle;
	image_t image[3];
	int i;

	memset( &bundle, 0, sizeof( bundle ) );
	bundle.numImageAnimations = 3;
	for ( i = 0; i < 3; i++ ) {
		bundle.image[i] = &image[i];
	}
	Reset();
	for ( i = 0; i < 1000; i++ ) {
		bundle.imageAnimationSpeed = Random( 100 );
		R_BindAnimatedImage( &bundle );
		Check( bound == &image[bundle.imageAnimationSpeed < 0 ? 0 : ( (int)( 1000 * bundle.imageAnimationSpeed * FUNCTABLE_SIZE ) >> FUNCTABLE_SIZE2 ) % 3], "ordinary animMap" );
	}
	for ( i = 0; i < COUNT( extremes ); i++ ) {
		bundle.imageAnimationSpeed = extremes[i];
		R_BindAnimatedImage( &bundle );
		Check( bound == &image[extremes[i] > 0 ? ( INT_MAX >> FUNCTABLE_SIZE2 ) % 3 : 0], "extreme animMap" );
	}
}

static void Dlights( void ) {
	static dlight_t dl;
	static void ( *const pass[] )( void ) = { DynamicLightSinglePass, DynamicLightPass };
	int i, k;

	for ( k = 0; k < 4; k++ ) {
		Reset();
		backEnd.refdef.num_dlights = 1;
		backEnd.refdef.dlights = &dl;
		tess.dlightBits = 1;
		dl.radius = 100;
		dl.intensity = 1;
		dl.radiusInverseCubed = 1e-6f;
		VectorSet( dl.color, 1, 1, 1 );
		VectorSet( dl.origin, 0, 0, 1 );
		dl.flags = k & 2 ? REF_DIRECTED_DLIGHT : 0;
		for ( i = 0; i < 3; i++ ) {
			VectorSet( xyzs[i].v, NAN, NAN, NAN );
			VectorSet( normals[i].v, NAN, NAN, NAN );
		}
		pass[k & 1]();
		Check( *(int *)tess.svars.colors[0] == 0 && *(int *)tess.svars.colors[2] == 0, "NaN vertex is not lit" );
	}
	backEnd.refdef.num_dlights = 0;
}

static void ZFade( void ) {
	static shaderStage_t stage;

	Reset();
	stage.rgbGen = CGEN_IDENTITY;
	stage.alphaGen = AGEN_NORMALZFADE;
	stage.zFadeBounds[0] = -1000;
	entity.e.shaderRGBA[3] = 100;
	normals[1].v[2] = NAN;
	ComputeColors( &stage );
	Check( tess.svars.colors[0][3] == 100 && tess.svars.colors[1][3] == 0, "normalzfade alpha" );
}

static void Portal( void ) {
	static shaderStage_t stage;

	Reset();
	stage.rgbGen = CGEN_IDENTITY;
	stage.alphaGen = AGEN_PORTAL;
	VectorClear( backEnd.viewParms.orientation.origin );
	VectorClear( xyzs[0].v );
	VectorSet( xyzs[1].v, 0, 128, 0 );
	shader.portalRange = 256;
	ComputeColors( &stage );
	Check( tess.svars.colors[0][3] == 0 && tess.svars.colors[1][3] == 127, "ordinary portal alpha" );
	shader.portalRange = 0;
	ComputeColors( &stage );
	Check( tess.svars.colors[0][3] == 0 && tess.svars.colors[1][3] == 255, "portal alpha with no range" );
}

static void EntityLight( void ) {
	static world_t world;
	static byte grid[8];
	static trRefdef_t refdef;
	static const float muls[] = { 1, FLT_MAX, -FLT_MAX };
	static const int ambient[] = { 100, 255, 0 };
	static const int full[3][3] = { { 200, 255, 0 }, { 255, 255, 0 }, { 0, 0, 0 } };    // [directed][ambient]
	int i, k;

	world.lightGridData = grid;
	for ( i = 0; i < 3; i++ ) {
		world.lightGridBounds[i] = 1;
	}
	memset( grid, 100, 6 );
	zero.value = 1;
	for ( i = 0; i < 9; i++ ) {
		Reset();
		tr.world = &world;
		tr.lightGridMulAmbient = muls[i % 3];
		tr.lightGridMulDirected = muls[i / 3];
		R_SetupEntityLighting( &refdef, &entity );
		Check( ( (byte *)&entity.ambientLightInt )[0] == ambient[i % 3], "ambient light" );
		Check( abs( ( (byte *)&entity.entityLightInt[ENTITY_LIGHT_STEPS - 1] )[0] - full[i / 3][i % 3] ) <= 1, "full light" );
		for ( k = 0; k < ENTITY_LIGHT_STEPS && !i; k++ ) {
			Check( abs( ( (byte *)&entity.entityLightInt[k] )[0] - ( 100 + 100 * k / 15 ) ) <= 1, "ordinary entity light" );
		}
	}
	zero.value = 0;
	tr.lightGridMulAmbient = tr.lightGridMulDirected = 0;
}

static void SetSky( float mins, float maxs ) {
	int i;

	for ( i = 0; i < 6; i++ ) {
		sky_mins[0][i] = sky_mins[1][i] = mins;
		sky_maxs[0][i] = sky_maxs[1][i] = maxs;
	}
}

static void Sky( void ) {
	static const struct {
		float mins, maxs;
		int cells;
	} cases[] = { { -0.5f, 0.5f, 4 }, { -0.3f, 0.1f, 3 }, { -1e30f, 1e30f, 8 }, { -INFINITY, INFINITY, 8 }, { 1e30f, INFINITY, 0 }, { -INFINITY, -1e30f, 0 } };
	int i, n;

	for ( i = 0; i < COUNT( cases ); i++ ) {
		n = cases[i].cells;
		Reset();
		SetSky( cases[i].mins, cases[i].maxs );
		skyVerts = 0;
		DrawSkyBox( &shader );
		Check( skyVerts == 6 * 2 * n * ( n + 1 ), "outer sky box" );
		SetSky( cases[i].mins, cases[i].maxs );
		skyVerts = 0;
		DrawSkyBoxInner( &shader );
		Check( skyVerts == 6 * 2 * n * ( n + 1 ), "inner sky box" );
		SetSky( cases[i].mins, cases[i].maxs );
		tess.numVertexes = tess.numIndexes = 0;
		FillCloudBox( &shader, 0 );
		Check( tess.numVertexes == 5 * ( n + 1 ) * ( n + 1 ) && tess.numIndexes == 5 * n * n * 6, "clouds" );
	}
}

int main( void ) {
	static const struct {
		const char *name;
		void ( *run )( void );
	} cases[] = {
		{ "conversion", Conversion }, { "wave", Wave }, { "bulge", Bulge }, { "turb", Turb }, { "rotate", Rotate },
		{ "noise", Noise }, { "wavealpha", WaveAlpha }, { "fog", Fog }, { "specular", Specular }, { "diffuse", Diffuse },
		{ "animmap", AnimMap }, { "dlights", Dlights }, { "zfade", ZFade }, { "portal", Portal }, { "entitylight", EntityLight }, { "sky", Sky },
	};
	int i;

	wanted = getenv( "CASE" );
	ri.Error = Error;
	for ( i = 0; i < FUNCTABLE_SIZE; i++ ) {
		tr.sinTable[i] = sin( DEG2RAD( i * 360.0f / ( FUNCTABLE_SIZE - 1 ) ) );
	}
	R_NoiseInit();
	for ( i = 0; i < COUNT( cases ); i++ ) {
		if ( Want( cases[i].name ) ) {
			Reset();
			cases[i].run();
		}
	}
	if ( fails ) {
		printf( "shade: %d FAILED\n", fails );
		return 1;
	}
	printf( "shade: draw-time conversions passed\n" );
	return 0;
}
