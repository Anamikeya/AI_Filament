#pragma once
// Plain values and lists of them as bytes, for the files that are made on a PC and read on a phone. Both ends are
// little-endian (x64, arm64).
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace aif {

struct Writer {
	std::vector<char> out;
	template <typename T>
	void value(const T &v)
	{
		static_assert(std::is_trivially_copyable_v<T> && !std::is_same_v<T, bool>);
		const auto *p = reinterpret_cast<const char *>(&v);
		out.insert(out.end(), p, p + sizeof v);
	}
	void flag(bool v) { value(std::uint32_t(v)); }
	template <typename T>
	void list(const std::vector<T> &v)
	{
		value(std::uint32_t(v.size()));
		const auto *p = reinterpret_cast<const char *>(v.data());
		out.insert(out.end(), p, p + v.size() * sizeof(T));
	}
};

struct Reader {
	const char *at, *end;
	void take(void *to, std::size_t n)
	{
		if (std::size_t(end - at) < n) {
			throw std::runtime_error("the file is cut short");
		}
		if (n) {
			std::memcpy(to, at, n);
		}
		at += n;
	}
	template <typename T>
	void value(T &v)
	{
		static_assert(std::is_trivially_copyable_v<T> && !std::is_same_v<T, bool>);
		take(&v, sizeof v);
	}
	void flag(bool &v)
	{
		std::uint32_t n = 0;
		value(n);
		v = n != 0;
	}
	template <typename T>
	void list(std::vector<T> &v)
	{
		std::uint32_t n = 0;
		value(n);
		if (std::size_t(end - at) / sizeof(T) < n) {
			throw std::runtime_error("the file is cut short");
		}
		v.resize(n);
		take(v.data(), n * sizeof(T));
	}
};

} // namespace aif
