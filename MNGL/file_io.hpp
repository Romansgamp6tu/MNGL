#pragma once

#include "detail/atomic_file.hpp"

#include <concepts>
#include <cstddef>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <format>
#include <functional>
#include <limits>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mngl
{
	struct process_result
	{
		int exit_code = 0;
		std::string output;
	};

	inline std::vector<std::uint8_t> read_binary_file(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary | std::ios::ate);
		if (!file.is_open()) [[unlikely]]
		{
			throw std::runtime_error(std::format("Failed to open file: {}", path.string()));
		}

		const auto size = static_cast<std::streamoff>(file.tellg());
		if (size < 0) [[unlikely]]
		{
			throw std::runtime_error(std::format("Failed to determine file size: {}", path.string()));
		}
		const auto unsigned_size = static_cast<std::uintmax_t>(size);
		if (unsigned_size > std::numeric_limits<std::size_t>::max() ||
		    unsigned_size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) [[unlikely]]
		{
			throw std::length_error(std::format("File is too large to read: {}", path.string()));
		}
		if (!file.seekg(0, std::ios::beg)) [[unlikely]]
		{
			throw std::runtime_error(std::format("Failed to seek in file: {}", path.string()));
		}

		std::vector<std::uint8_t> buffer(static_cast<std::size_t>(unsigned_size));
		if (!buffer.empty() &&
		    !file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()))) [[unlikely]]
		{
			throw std::runtime_error(std::format("Failed to read binary file: {}", path.string()));
		}

		return buffer;
	}

	// Serialize to a temporary file next to the destination and replace it only
	// after writing and closing succeed. The writer must not close or retain the stream.
	template <std::invocable<std::ostream&> Writer>
	void write_file_atomically(const std::filesystem::path& path, Writer&& writer)
	{
		if (path.empty())
		{
			throw std::invalid_argument("File path must not be empty");
		}
		const auto destination = std::filesystem::absolute(path);
		detail::atomic_temporary_file temporary(destination);
		std::invoke(std::forward<Writer>(writer), static_cast<std::ostream&>(temporary.stream()));
		temporary.replace(destination);
	}

	inline void write_file_atomically(const std::filesystem::path& path, std::string_view contents)
	{
		if (contents.size() > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max()))
		{
			throw std::length_error("File is too large to write");
		}
		const auto write = [contents](std::ostream& output)
		{
			if (!contents.empty())
			{
				output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
			}
		};
		write_file_atomically(path, write);
	}

} // namespace mngl
