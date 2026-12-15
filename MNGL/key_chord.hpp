#pragma once

#include "detail/event/input_events.hpp"

#include <utility>

namespace mngl
{
	enum class key_repeat
	{
		ignore,
		allow
	};

	[[nodiscard]] constexpr keymod operator|(keymod left, keymod right) noexcept
	{
		return static_cast<keymod>(std::to_underlying(left) | std::to_underlying(right));
	}

	// Match a key-down event using the modifier snapshot carried by that event.
	// Required Ctrl, Shift, Alt and GUI each accept either side; individual side flags
	// match just that side. A forbidden modifier rejects any corresponding bit.
	struct key_chord
	{
		scancode code{};
		keymod required = keymod::none;
		keymod forbidden = keymod::none;
		key_repeat repeat = key_repeat::ignore;

		[[nodiscard]] constexpr bool matches(const key_down& event) const noexcept
		{
			auto modifiers = std::to_underlying(event.mod);
			if (event.code != code || (event.repeat && repeat == key_repeat::ignore) ||
			    (modifiers & std::to_underlying(forbidden)) != 0)
				return false;

			const auto required_bits = std::to_underlying(required);
			constexpr keymod groups[]{keymod::ctrl, keymod::shift, keymod::alt, keymod::gui};
			for (const keymod group : groups)
			{
				const auto mask = std::to_underlying(group);
				if ((required_bits & mask) == mask && (modifiers & mask) != 0)
					modifiers |= mask;
			}
			return (modifiers & required_bits) == required_bits;
		}
	};
} // namespace mngl
