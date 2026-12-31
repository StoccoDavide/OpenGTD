/*
 * This file is part of OpenGTD, a fork of OpenTTD.
 * OpenGTD is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
 * OpenGTD is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details. You should have received a copy of the GNU General Public License along with OpenGTD. If not, see <https://www.gnu.org/licenses/old-licenses/gpl-2.0>.
 */

/**
 * @file grid_fixed.h Deterministic fixed point arithmetic for the power grid simulation.
 *
 * All numbers that influence the game state use a signed Q43.20 format stored
 * in an \c int64_t. Multiplication and division are split into an integer and
 * a fractional part, which makes them exact (identical to a 128 bit
 * computation followed by flooring) on every platform, without needing
 * 128 bit integer support.
 */

#ifndef GRID_FIXED_H
#define GRID_FIXED_H

/** Fixed point number with #FIX_FRAC_BITS fractional bits. */
using Fix = int64_t;

static constexpr int FIX_FRAC_BITS = 20; ///< Number of fractional bits.
static constexpr Fix FIX_ONE = Fix{1} << FIX_FRAC_BITS; ///< The value 1.0.
static constexpr Fix FIX_HALF = FIX_ONE / 2; ///< The value 0.5.
static constexpr Fix FIX_FRAC_MASK = FIX_ONE - 1; ///< Mask of the fractional bits.

/**
 * Convert an integer to fixed point.
 * @param v Integer value.
 * @return Fixed point value.
 */
constexpr Fix FixFromInt(int64_t v)
{
	return v * FIX_ONE;
}

/**
 * Convert a ratio of integers to fixed point.
 * @param num Numerator.
 * @param den Denominator, not zero.
 * @return Fixed point value of num / den, rounded towards zero.
 */
constexpr Fix FixFromRatio(int64_t num, int64_t den)
{
	return (num * FIX_ONE) / den;
}

/**
 * Convert fixed point to an integer, rounding to nearest (halves away from zero).
 * @param v Fixed point value.
 * @return Rounded integer.
 */
constexpr int64_t FixToInt(Fix v)
{
	return v >= 0 ? (v + FIX_HALF) >> FIX_FRAC_BITS : -((-v + FIX_HALF) >> FIX_FRAC_BITS);
}

/**
 * Multiply two fixed point numbers: floor(a * b / 2^20).
 * Exact as long as |b| < 2^43 and the result fits.
 * @param a First factor.
 * @param b Second factor.
 * @return The product.
 */
constexpr Fix FixMul(Fix a, Fix b)
{
	/* a = hi * 2^F + lo with 0 <= lo < 2^F (arithmetic shift floors). */
	const Fix hi = a >> FIX_FRAC_BITS;
	const Fix lo = a & FIX_FRAC_MASK;
	return hi * b + ((lo * b) >> FIX_FRAC_BITS);
}

/**
 * Divide two fixed point numbers: trunc(a * 2^20 / b).
 * Exact as long as |b| < 2^43 and the result fits.
 * @param a Dividend.
 * @param b Divisor, not zero.
 * @return The quotient.
 */
constexpr Fix FixDiv(Fix a, Fix b)
{
	const Fix q = a / b;
	const Fix r = a % b; // same sign as a, |r| < |b|
	return q * FIX_ONE + (r * FIX_ONE) / b;
}

/**
 * Absolute value of a fixed point number.
 * @param v Value.
 * @return |v|.
 */
constexpr Fix FixAbs(Fix v)
{
	return v < 0 ? -v : v;
}

/**
 * Integer square root of a fixed point number (for display and helpers).
 * @param v Non negative fixed point value.
 * @return sqrt(v) in fixed point.
 */
inline Fix FixSqrt(Fix v)
{
	if (v <= 0) return 0;
	/* sqrt(v * 2^F) gives the result in fixed point; Newton iteration on integers. */
	uint64_t n = static_cast<uint64_t>(v) << FIX_FRAC_BITS;
	if ((n >> FIX_FRAC_BITS) != static_cast<uint64_t>(v)) {
		/* Too large to shift; lose some precision. */
		uint64_t m = static_cast<uint64_t>(v);
		uint64_t x = m, y = (x + 1) / 2;
		while (y < x) { x = y; y = (x + m / x) / 2; }
		return static_cast<Fix>(x << (FIX_FRAC_BITS / 2));
	}
	uint64_t x = n, y = (x + 1) / 2;
	while (y < x) { x = y; y = (x + n / x) / 2; }
	return static_cast<Fix>(x);
}

#endif /* GRID_FIXED_H */
