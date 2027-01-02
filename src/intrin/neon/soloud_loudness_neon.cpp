/*
SoLoud audio engine - LUFS K-weighting (NEON-optimized)
Copyright (c) 2013-2020 Jari Komppa
Copyright (c) 2027 William Horvath

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
   distribution.
*/

#include "soloud_cpu.h"

#if defined(SOLOUD_SUPPORT_NEON)
#include "soloud_loudness_internal.h"

#include <arm_neon.h>

// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)

namespace SoLoud::Loudness
{
namespace
{
constexpr size_t NEON_LANES = 4; // floats per NEON register, and channels that are filtered at once

inline void transpose(float32x4_t (&aRows)[NEON_LANES])
{
	const float64x2_t evenLo = vreinterpretq_f64_f32(vtrn1q_f32(aRows[0], aRows[1]));
	const float64x2_t oddLo = vreinterpretq_f64_f32(vtrn2q_f32(aRows[0], aRows[1]));
	const float64x2_t evenHi = vreinterpretq_f64_f32(vtrn1q_f32(aRows[2], aRows[3]));
	const float64x2_t oddHi = vreinterpretq_f64_f32(vtrn2q_f32(aRows[2], aRows[3]));
	aRows[0] = vreinterpretq_f32_f64(vtrn1q_f64(evenLo, evenHi));
	aRows[1] = vreinterpretq_f32_f64(vtrn1q_f64(oddLo, oddHi));
	aRows[2] = vreinterpretq_f32_f64(vtrn2q_f64(evenLo, evenHi));
	aRows[3] = vreinterpretq_f32_f64(vtrn2q_f64(oddLo, oddHi));
}

// The same filter for several channels, whose states are in the lanes
struct Biquad
{
	float32x4_t x1, x2, y1, y2;

	Biquad(const BiquadState *aStates, size_t aChannels)
	{
		float32x4_t rows[NEON_LANES];
		for (size_t ch = 0; ch < NEON_LANES; ch++)
			rows[ch] = ch < aChannels ? vld1q_f32(&aStates[ch].x1) : vdupq_n_f32(0.0f);
		transpose(rows);
		x1 = rows[0];
		x2 = rows[1];
		y1 = rows[2];
		y2 = rows[3];
	}

	void store(BiquadState *aStates, size_t aChannels) const
	{
		float32x4_t rows[NEON_LANES]{x1, x2, y1, y2};
		transpose(rows);
		for (size_t ch = 0; ch < aChannels; ch++)
			vst1q_f32(&aStates[ch].x1, rows[ch]);
	}

	float32x4_t process(const BiquadCoeffs &aCoeffs, float32x4_t aX)
	{
		float32x4_t y = vmulq_n_f32(aX, aCoeffs.b0);
		y = vfmaq_n_f32(y, x1, aCoeffs.b1);
		y = vfmaq_n_f32(y, x2, aCoeffs.b2);
		y = vfmsq_n_f32(y, y2, aCoeffs.a2);
		y = vfmsq_n_f32(y, y1, aCoeffs.a1); // last, because the previous sample's y1 is what this has to wait for
		x2 = x1;
		x1 = aX;
		y2 = y1;
		y1 = y;
		return y;
	}
};
static_assert(sizeof(BiquadState) == NEON_LANES * sizeof(float));
} // namespace

void kWeightChunkNEON(const BiquadCoeffs &aPreCoeffs, const BiquadCoeffs &aRlbCoeffs, BiquadState *aPreState, BiquadState *aRlbState, const float *aBuffer,
                      unsigned int aSamplesRead, unsigned int aBufStride, unsigned int aChannels, float *aOut)
{
	const size_t simdCount = aSamplesRead & ~(NEON_LANES - 1);

	for (size_t first = 0; first < aChannels; first += NEON_LANES)
	{
		const size_t channels = aChannels - first < NEON_LANES ? aChannels - first : NEON_LANES;
		const float *src = aBuffer + first * aBufStride;
		float *dst = aOut + first * aBufStride;
		Biquad pre(aPreState + first, channels);
		Biquad rlb(aRlbState + first, channels);

		for (size_t i = 0; i < simdCount; i += NEON_LANES)
		{
			float32x4_t samples[NEON_LANES];
			for (size_t ch = 0; ch < NEON_LANES; ch++)
				samples[ch] = ch < channels ? vld1q_f32(src + ch * aBufStride + i) : vdupq_n_f32(0.0f);
			transpose(samples);

			for (float32x4_t &sample : samples)
				sample = rlb.process(aRlbCoeffs, pre.process(aPreCoeffs, sample));

			transpose(samples);
			for (size_t ch = 0; ch < channels; ch++)
				vst1q_f32(dst + ch * aBufStride + i, samples[ch]);
		}

		pre.store(aPreState + first, channels);
		rlb.store(aRlbState + first, channels);
		kWeightChunkScalar(aPreCoeffs, aRlbCoeffs, aPreState + first, aRlbState + first, src + simdCount, aSamplesRead - (unsigned int)simdCount, aBufStride,
		                   (unsigned int)channels, dst + simdCount);
	}
}
} // namespace SoLoud::Loudness

// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)
#endif
