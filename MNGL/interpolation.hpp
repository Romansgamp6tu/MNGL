#pragma once

#include <chrono>
#include <cmath>
#include <concepts>

namespace mngl
{
	enum class easing
	{
		linear,
		smoothstep
	};

	// A non-positive duration completes immediately. Otherwise the result
	// stays at the start before the interval and at the end after it.
	template <typename ElapsedRep, typename ElapsedPeriod, typename DurationRep, typename DurationPeriod>
	[[nodiscard]] constexpr double interpolation_progress(
	    std::chrono::duration<ElapsedRep, ElapsedPeriod> elapsed,
	    std::chrono::duration<DurationRep, DurationPeriod> duration, easing curve = easing::linear) noexcept
	{
		using seconds = std::chrono::duration<double>;
		const double total = seconds(duration).count();
		if (!(total > 0.0))
			return 1.0;
		const double passed = seconds(elapsed).count();
		if (!(passed > 0.0))
			return 0.0;
		if (passed >= total)
			return 1.0;

		const double fraction = passed / total;
		if (curve == easing::smoothstep)
			return fraction * fraction * (3.0 - 2.0 * fraction);
		return fraction;
	}

	template <std::floating_point T, typename ElapsedRep, typename ElapsedPeriod, typename DurationRep,
	          typename DurationPeriod>
	[[nodiscard]] constexpr T interpolate_over_time(
	    T from, T to, std::chrono::duration<ElapsedRep, ElapsedPeriod> elapsed,
	    std::chrono::duration<DurationRep, DurationPeriod> duration, easing curve = easing::linear) noexcept
	{
		return std::lerp(from, to, static_cast<T>(interpolation_progress(elapsed, duration, curve)));
	}
} // namespace mngl
