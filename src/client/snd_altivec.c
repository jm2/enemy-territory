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
// snd_altivec.c -- the mixer's inner loop for a G4

#include "snd_local.h"

#ifdef Q3_ALTIVEC

#include "../qcommon/q_altivec.h"

/*
===================
S_PaintSamples_AltiVec

S_PaintSamples, eight samples at a time, with the same results. The volumes have
to fit in 16 bits.
===================
*/
void S_PaintSamples_AltiVec( portable_samplepair_t *samp, const short *samples, int count, int leftvol, int rightvol ) {
	const int			volume = leftvol * 0x10000 + ( rightvol & 0xffff );
	const vecShort_t	volumes = (vecShort_t)(vecInt_t){ volume, volume, volume, volume };

	// the paint buffer has to be at a multiple of 16
	for ( ; count > 0 && ( (unsigned long)samp & 15 ) ; count--, samp++, samples++ ) {
		samp->left += ( *samples * leftvol ) >> 8;
		samp->right += ( *samples * rightvol ) >> 8;
	}

	for ( ; count >= 8 ; count -= 8, samp += 8, samples += 8 ) {
		vecInt_t			*out = (vecInt_t *)samp;
		const vecShort_t	eight = vec_perm( vec_ld( 0, samples ), vec_ld( 15, samples ), vec_lvsl( 0, samples ) );
		const vecShort_t	first = vec_mergeh( eight, eight );		// each sample twice, for left and right
		const vecShort_t	second = vec_mergel( eight, eight );
		vecInt_t			left, right;

		left = vec_mule( first, volumes ) >> 8;
		right = vec_mulo( first, volumes ) >> 8;
		out[0] += vec_mergeh( left, right );
		out[1] += vec_mergel( left, right );

		left = vec_mule( second, volumes ) >> 8;
		right = vec_mulo( second, volumes ) >> 8;
		out[2] += vec_mergeh( left, right );
		out[3] += vec_mergel( left, right );
	}

	for ( ; count > 0 ; count--, samp++, samples++ ) {
		samp->left += ( *samples * leftvol ) >> 8;
		samp->right += ( *samples * rightvol ) >> 8;
	}
}

#endif
