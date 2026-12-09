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
// q_altivec.h -- the AltiVec operations that snd_altivec.c and tr_altivec.c use
//
// The Retro68 toolchain has no <altivec.h>, which gives GCC's built-in functions
// these names. Vectors also take C's own operators: a comparison gives all ones
// or all zeros in each element.
//
// No vector constants in memory: GCC puts in the constant pool any it can't make
// in a register with an instruction or two, and loads them with lvx. That needs
// them at a multiple of 16, and the XCOFF data section only promises 8. Quake III's
// first G4 run lost every fourth vertex's alpha that way. Make a small splat, hide it
// from GCC with VEC_KEEP, and work out the rest from it.

#ifndef Q_ALTIVEC_H
#define Q_ALTIVEC_H

typedef __vector unsigned char	vecByte_t;
typedef __vector signed short	vecShort_t;
typedef __vector signed int		vecInt_t;
typedef __vector unsigned int	vecUInt_t;
typedef __vector float			vecFloat_t;

#define vec_ld		__builtin_vec_ld		// the 16 bytes the address is in
#define vec_ste		__builtin_vec_ste
#define vec_lvsl	__builtin_vec_lvsl
#define vec_perm	__builtin_vec_perm
#define vec_sld		__builtin_vec_sld
#define vec_mergeh	__builtin_vec_mergeh
#define vec_mergel	__builtin_vec_mergel
#define vec_unpackh	__builtin_vec_unpackh
#define vec_unpackl	__builtin_vec_unpackl
#define vec_pack	__builtin_vec_pack
#define vec_packsu	__builtin_vec_packsu	// saturates: 0 for anything negative
#define vec_mule	__builtin_vec_mule
#define vec_mulo	__builtin_vec_mulo
#define vec_madd	__builtin_vec_madd
#define vec_abs		__builtin_vec_abs
#define vec_max		__builtin_vec_max
#define vec_min		__builtin_vec_min
#define vec_ctf		__builtin_vec_ctf
#define vec_cts		__builtin_vec_cts

// GCC can no longer see that v is a constant
#define	VEC_KEEP( v )	__asm__( "" : "+v" ( v ) )

#endif
