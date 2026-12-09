/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
// tr_altivec.c -- the model position loop for a G4, from Quake III's port (its #593)
//
// Quake III's file also has its diffuse light and dlight loops. ET's
// RB_CalcDiffuseColor looks colors up in a table instead, and its dlight passes are
// other loops, so only this one carries over. tess.xyz has to be at a multiple of 16.

#include "tr_local.h"

#ifdef Q3_ALTIVEC

#include "../qcommon/q_altivec.h"

#define	VEC_SPLAT( x )	{ ( x ), ( x ), ( x ), ( x ) }

/*
=================
R_LerpMeshXyz_AltiVec

The positions of LerpMeshVertexes and LerpCMeshVertexes, before an MDC frame's
offsets, two at a time: old * oldScale + new * newScale. Each vertex's unused
fourth float is overwritten, and nothing is written past the last vertex.
=================
*/
void R_LerpMeshXyz_AltiVec( float *outXyz, const short *newXyz, float newScale,
						   const short *oldXyz, float oldScale, int numVerts ) {
	const vecFloat_t	newScales = VEC_SPLAT( newScale );
	const vecFloat_t	oldScales = VEC_SPLAT( oldScale );
	const vecByte_t		newAlign = vec_lvsl( 0, newXyz );
	const vecByte_t		oldAlign = vec_lvsl( 0, oldXyz );
	vecFloat_t			*out = (vecFloat_t *)outXyz;
	vecShort_t			newPair, oldPair;

	for ( ; numVerts > 1 ; numVerts -= 2, newXyz += 8, oldXyz += 8, out += 2 ) {
		newPair = vec_perm( vec_ld( 0, newXyz ), vec_ld( 15, newXyz ), newAlign );
		oldPair = vec_perm( vec_ld( 0, oldXyz ), vec_ld( 15, oldXyz ), oldAlign );
		out[0] = vec_madd( vec_ctf( vec_unpackh( newPair ), 0 ), newScales,
			vec_ctf( vec_unpackh( oldPair ), 0 ) * oldScales );
		out[1] = vec_madd( vec_ctf( vec_unpackl( newPair ), 0 ), newScales,
			vec_ctf( vec_unpackl( oldPair ), 0 ) * oldScales );
	}
	if ( numVerts > 0 ) {
		// the last one's eight bytes may be the last there are
		newPair = vec_perm( vec_ld( 0, newXyz ), vec_ld( 7, newXyz ), newAlign );
		oldPair = vec_perm( vec_ld( 0, oldXyz ), vec_ld( 7, oldXyz ), oldAlign );
		out[0] = vec_madd( vec_ctf( vec_unpackh( newPair ), 0 ), newScales,
			vec_ctf( vec_unpackh( oldPair ), 0 ) * oldScales );
	}
}

#endif
