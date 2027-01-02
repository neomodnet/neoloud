/*
SoLoud audio engine - low-level mixing (internal) (NEON-optimized)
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
#include "soloud.h"
#include "soloud_audiosource.h"
#include "soloud_ll_mixing.h"
#include "soloud_mixing_internal.h"

#include <arm_neon.h>

// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays, cppcoreguidelines-pro-type-member-init, hicpp-member-init)

namespace SoLoud::mixing
{

namespace
{
constexpr size_t NEON_LANES = 4;                              // floats per NEON register
constexpr size_t NEON_OPTIMAL_CHUNK_SAMPLES = NEON_LANES * 2; // two registers at a time, so that the volume ramps don't hold up the loops

// aStart, aStart + aDelta, aStart + 2 * aDelta, ...
inline float32x4_t makeRamp(float aStart, float aDelta)
{
	constexpr float STEPS[NEON_LANES]{0.0f, 1.0f, 2.0f, 3.0f};
	return vfmaq_n_f32(vdupq_n_f32(aStart), vld1q_f32(STEPS), aDelta);
}

// NEON_LANES positions, as whole numbers and what is left of each
struct Positions
{
	size_t mWhole[NEON_LANES];
	float32x4_t mFrac;

	Positions(float64x2_t aLo, float64x2_t aHi)
	{
		const uint64x2_t lo = vcvtq_u64_f64(aLo);
		const uint64x2_t hi = vcvtq_u64_f64(aHi);
		mWhole[0] = vgetq_lane_u64(lo, 0);
		mWhole[1] = vgetq_lane_u64(lo, 1);
		mWhole[2] = vgetq_lane_u64(hi, 0);
		mWhole[3] = vgetq_lane_u64(hi, 1);
		mFrac = vcvt_high_f32_f64(vcvt_f32_f64(vsubq_f64(aLo, vcvtq_f64_u64(lo))), vsubq_f64(aHi, vcvtq_f64_u64(hi)));
	}
};
} // namespace

void MixerNEON::interlace_samples(void *outputBuffer, const float *const rawBuffer, unsigned int aSamples, unsigned int stride, unsigned int aChannels,
                                  SAMPLE_FORMAT aFormat)
{
	// Only the most common formats are accelerated. Delegate to the base implementation otherwise.
	if (aChannels != 2 || (aFormat != SAMPLE_FLOAT32 && aFormat != SAMPLE_SIGNED16))
	{
		return Mixer::interlace_samples(outputBuffer, rawBuffer, aSamples, stride, aChannels, aFormat);
	}

	const float *left = rawBuffer;
	const float *right = rawBuffer + stride;
	size_t i = 0;

	if (aFormat == SAMPLE_FLOAT32)
	{
		float *buffer = static_cast<float *>(outputBuffer);
		for (; i + NEON_LANES <= aSamples; i += NEON_LANES)
		{
			vst2q_f32(buffer + i * 2, (float32x4x2_t{
			                              {vld1q_f32(left + i), vld1q_f32(right + i)}
            }));
		}
		for (; i < aSamples; i++)
		{
			buffer[i * 2] = left[i];
			buffer[i * 2 + 1] = right[i];
		}
	}
	else
	{
		short *buffer = static_cast<short *>(outputBuffer);
		const float scale = 0x7fff;
		for (; i + NEON_LANES <= aSamples; i += NEON_LANES)
		{
			const int32x4_t l = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(left + i), scale));
			const int32x4_t r = vcvtnq_s32_f32(vmulq_n_f32(vld1q_f32(right + i), scale));
			vst2_s16(buffer + i * 2, (int16x4x2_t{
			                             {vqmovn_s32(l), vqmovn_s32(r)}
            }));
		}
		for (; i < aSamples; i++)
		{
			buffer[i * 2] = (short)(left[i] * scale);
			buffer[i * 2 + 1] = (short)(right[i] * scale);
		}
	}
}

void MixerNEON::clip_samples(const float *const aBuffer, float *aDestBuffer, unsigned int aSamples, unsigned int aChannels, float aVolume0, float aVolume1,
                             float aScaler, bool aRoundoff)
{
	using namespace ClippingConstants;

	const float volumeDelta = (aVolume1 - aVolume0) / aSamples;
	const size_t chunks = (aSamples + NEON_OPTIMAL_CHUNK_SAMPLES - 1) / NEON_OPTIMAL_CHUNK_SAMPLES; // Round up to process in SIMD groups

	// The roundoff curve meets its walls at the thresholds, so limiting its input is enough
	const float32x4_t minInput = vdupq_n_f32(aRoundoff ? ROUNDOFF_NEG_THRESHOLD : HARD_CLIP_MIN);
	const float32x4_t maxInput = vdupq_n_f32(aRoundoff ? ROUNDOFF_POS_THRESHOLD : HARD_CLIP_MAX);
	const float32x4_t linearScale = vdupq_n_f32(ROUNDOFF_LINEAR_SCALE);
	const float32x4_t cubicScale = vdupq_n_f32(ROUNDOFF_CUBIC_SCALE);

	const float32x4_t volDelta = vdupq_n_f32(volumeDelta * NEON_OPTIMAL_CHUNK_SAMPLES);
	const float *src = aBuffer;
	float *dst = aDestBuffer;

	for (size_t channel = 0; channel < aChannels; channel++)
	{
		float32x4_t volLo = makeRamp(aVolume0, volumeDelta);
		float32x4_t volHi = vaddq_f32(volLo, vdupq_n_f32(volumeDelta * NEON_LANES));

		for (size_t chunk = 0; chunk < chunks; chunk++)
		{
			float32x4_t lo = vminq_f32(vmaxq_f32(vmulq_f32(vld1q_f32(src), volLo), minInput), maxInput);
			float32x4_t hi = vminq_f32(vmaxq_f32(vmulq_f32(vld1q_f32(src + NEON_LANES), volHi), minInput), maxInput);

			if (aRoundoff)
			{
				// linear + cubic term
				lo = vmulq_f32(lo, vfmaq_f32(linearScale, cubicScale, vmulq_f32(lo, lo)));
				hi = vmulq_f32(hi, vfmaq_f32(linearScale, cubicScale, vmulq_f32(hi, hi)));
			}

			vst1q_f32(dst, vmulq_n_f32(lo, aScaler));
			vst1q_f32(dst + NEON_LANES, vmulq_n_f32(hi, aScaler));

			volLo = vaddq_f32(volLo, volDelta);
			volHi = vaddq_f32(volHi, volDelta);
			src += NEON_OPTIMAL_CHUNK_SAMPLES;
			dst += NEON_OPTIMAL_CHUNK_SAMPLES;
		}
	}
}

void MixerNEON::panAndExpand(AudioSourceInstance *aVoice, float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize, float *aScratch,
                             unsigned int aChannels)
{
	// Only stereo output from 1 or 2 channels is currently accelerated. Delegate to the base implementation otherwise.
	if (aChannels != 2 || aVoice->mChannels > 2)
	{
		return Mixer::panAndExpand(aVoice, aBuffer, aSamplesToRead, aBufferSize, aScratch, aChannels);
	}

	for (size_t ch = 0; ch < 2; ch++)
	{
		// A mono voice goes to both outputs
		const float *src = aScratch + (ch < aVoice->mChannels ? ch * aBufferSize : 0);
		float *dst = aBuffer + ch * aBufferSize;

		// Ramp the volume for smooth transitions
		const float currentPan = aVoice->mCurrentChannelVolume[ch];
		const float targetPan = aVoice->mChannelVolume[ch] * aVoice->mOverallVolume;
		const float panDelta = (targetPan - currentPan) / aSamplesToRead;

		const float32x4_t delta = vdupq_n_f32(panDelta * NEON_OPTIMAL_CHUNK_SAMPLES);
		float32x4_t panLo = makeRamp(currentPan + panDelta, panDelta);
		float32x4_t panHi = vaddq_f32(panLo, vdupq_n_f32(panDelta * NEON_LANES));

		size_t i = 0;
		for (; i + NEON_OPTIMAL_CHUNK_SAMPLES <= aSamplesToRead; i += NEON_OPTIMAL_CHUNK_SAMPLES)
		{
			vst1q_f32(dst + i, vfmaq_f32(vld1q_f32(dst + i), vld1q_f32(src + i), panLo));
			vst1q_f32(dst + i + NEON_LANES, vfmaq_f32(vld1q_f32(dst + i + NEON_LANES), vld1q_f32(src + i + NEON_LANES), panHi));
			panLo = vaddq_f32(panLo, delta);
			panHi = vaddq_f32(panHi, delta);
		}
		for (; i < aSamplesToRead; i++)
		{
			dst[i] += src[i] * (currentPan + panDelta * (float)(i + 1));
		}

		aVoice->mCurrentChannelVolume[ch] = targetPan;
	}
}

void MixerNEON::resample_channels(float **srcChannels, float *outputBuffer, unsigned int outputStride, unsigned int numChannels, unsigned int outputSamples,
                                  double srcPosition, double stepSize, unsigned int availableInput, unsigned int lookahead)
{
	using namespace ResamplingConstants;

	SOLOUD_ASSERT(srcChannels != nullptr);
	SOLOUD_ASSERT(outputBuffer != nullptr);
	SOLOUD_ASSERT(numChannels > 0);
	SOLOUD_ASSERT(availableInput >= lookahead);

	// the caller only asks for output samples that have all of the source samples they need, so nothing has to be clamped to availableInput
	const size_t simdCount = outputSamples & ~(NEON_LANES - 1);

	// the sinc resampler counts in phases, which there is a power of two of, so this is exact
	const double unit = lookahead == SINC_LOOKAHEAD ? SINC_PHASES : 1.0;
	const float64x2_t step = vdupq_n_f64(stepSize * unit * NEON_LANES);
	float64x2_t posLo = vcombine_f64(vdup_n_f64(srcPosition * unit), vdup_n_f64((srcPosition + stepSize) * unit));
	float64x2_t posHi = vaddq_f64(posLo, vdupq_n_f64(2.0 * stepSize * unit));

	for (size_t i = 0; i < simdCount; i += NEON_LANES)
	{
		// the positions are the same for all channels
		const Positions pos(posLo, posHi);
		const size_t *idx = pos.mWhole;
		const float32x4_t t = pos.mFrac;
		posLo = vaddq_f64(posLo, step);
		posHi = vaddq_f64(posHi, step);

		if (lookahead == POINT_LOOKAHEAD)
		{
			for (size_t ch = 0; ch < numChannels; ch++)
			{
				const float *src = srcChannels[ch];
				float *dst = outputBuffer + ch * outputStride + i;
				for (size_t k = 0; k < NEON_LANES; k++)
					dst[k] = src[idx[k]];
			}
		}
		else if (lookahead == LINEAR_LOOKAHEAD)
		{
			for (size_t ch = 0; ch < numChannels; ch++)
			{
				// each pair has the samples on both sides of a position
				const float *src = srcChannels[ch];
				const float32x4_t pairsLo = vcombine_f32(vld1_f32(src + idx[0]), vld1_f32(src + idx[1]));
				const float32x4_t pairsHi = vcombine_f32(vld1_f32(src + idx[2]), vld1_f32(src + idx[3]));
				const float32x4_t s0 = vuzp1q_f32(pairsLo, pairsHi);
				const float32x4_t s1 = vuzp2q_f32(pairsLo, pairsHi);
				vst1q_f32(outputBuffer + ch * outputStride + i, vfmaq_f32(s0, vsubq_f32(s1, s0), t));
			}
		}
		else if (lookahead == CATMULLROM_LOOKAHEAD)
		{
			for (size_t ch = 0; ch < numChannels; ch++)
			{
				// load the four samples around each position, and transpose them
				const float *prev = srcChannels[ch] - 1;
				const float32x4_t v0 = vld1q_f32(prev + idx[0]);
				const float32x4_t v1 = vld1q_f32(prev + idx[1]);
				const float32x4_t v2 = vld1q_f32(prev + idx[2]);
				const float32x4_t v3 = vld1q_f32(prev + idx[3]);
				const float64x2_t evenLo = vreinterpretq_f64_f32(vtrn1q_f32(v0, v1));
				const float64x2_t oddLo = vreinterpretq_f64_f32(vtrn2q_f32(v0, v1));
				const float64x2_t evenHi = vreinterpretq_f64_f32(vtrn1q_f32(v2, v3));
				const float64x2_t oddHi = vreinterpretq_f64_f32(vtrn2q_f32(v2, v3));
				const float32x4_t p0 = vreinterpretq_f32_f64(vtrn1q_f64(evenLo, evenHi));
				const float32x4_t p1 = vreinterpretq_f32_f64(vtrn1q_f64(oddLo, oddHi));
				const float32x4_t p2 = vreinterpretq_f32_f64(vtrn2q_f64(evenLo, evenHi));
				const float32x4_t p3 = vreinterpretq_f32_f64(vtrn2q_f64(oddLo, oddHi));

				float32x4_t quad = vmulq_n_f32(p0, CATMULLROM_QUAD_COEFFS[0]);
				quad = vfmaq_n_f32(quad, p1, CATMULLROM_QUAD_COEFFS[1]);
				quad = vfmaq_n_f32(quad, p2, CATMULLROM_QUAD_COEFFS[2]);
				quad = vfmaq_n_f32(quad, p3, CATMULLROM_QUAD_COEFFS[3]);

				float32x4_t cubic = vmulq_n_f32(p0, CATMULLROM_CUBIC_COEFFS[0]);
				cubic = vfmaq_n_f32(cubic, p1, CATMULLROM_CUBIC_COEFFS[1]);
				cubic = vfmaq_n_f32(cubic, p2, CATMULLROM_CUBIC_COEFFS[2]);
				cubic = vfmaq_n_f32(cubic, p3, CATMULLROM_CUBIC_COEFFS[3]);

				float32x4_t result = vfmaq_f32(quad, cubic, t);
				result = vfmaq_f32(vsubq_f32(p2, p0), result, t);
				result = vfmaq_f32(vmulq_n_f32(p1, CATMULLROM_LINEAR_COEFF), result, t);
				vst1q_f32(outputBuffer + ch * outputStride + i, vmulq_n_f32(result, CATMULLROM_SCALE));
			}
		}
		else // SINC_LOOKAHEAD
		{
			alignas(NEON_ALIGNMENT_BYTES) float rowFrac[NEON_LANES];
			vst1q_f32(rowFrac, t);

			// so are the coefficients
			float32x4_t coeffsLo[NEON_LANES];
			float32x4_t coeffsHi[NEON_LANES];
			for (size_t k = 0; k < NEON_LANES; k++)
			{
				const size_t row = idx[k] % SINC_PHASES;
				const float *c0 = SINC_TABLE.mRows[row];
				const float *c1 = SINC_TABLE.mRows[row + 1];
				const float32x4_t c0Lo = vld1q_f32(c0);
				const float32x4_t c0Hi = vld1q_f32(c0 + NEON_LANES);
				coeffsLo[k] = vfmaq_n_f32(c0Lo, vsubq_f32(vld1q_f32(c1), c0Lo), rowFrac[k]);
				coeffsHi[k] = vfmaq_n_f32(c0Hi, vsubq_f32(vld1q_f32(c1 + NEON_LANES), c0Hi), rowFrac[k]);
			}

			for (size_t ch = 0; ch < numChannels; ch++)
			{
				const float *taps = srcChannels[ch] - SINC_LOOKBACK;
				float32x4_t sum[NEON_LANES];
				for (size_t k = 0; k < NEON_LANES; k++)
				{
					const float *first = taps + idx[k] / SINC_PHASES;
					sum[k] = vfmaq_f32(vmulq_f32(vld1q_f32(first), coeffsLo[k]), vld1q_f32(first + NEON_LANES), coeffsHi[k]);
				}

				// add up the products of each output sample
				vst1q_f32(outputBuffer + ch * outputStride + i, vpaddq_f32(vpaddq_f32(sum[0], sum[1]), vpaddq_f32(sum[2], sum[3])));
			}
		}
	}

	// handle remainder after SIMD (delegate to base)
	for (size_t ch = 0; ch < numChannels; ch++)
	{
		Mixer::handleResampleRemainder((unsigned int)simdCount, srcChannels[ch], outputBuffer + ch * outputStride, outputSamples, srcPosition, stepSize,
		                               availableInput, lookahead);
	}
}

} // namespace SoLoud::mixing

// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays, cppcoreguidelines-pro-type-member-init, hicpp-member-init)
#endif
