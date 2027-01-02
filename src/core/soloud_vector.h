/*
SoLoud audio engine - vector that can run out of memory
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

#ifndef SOLOUD_VECTOR_H
#define SOLOUD_VECTOR_H

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace SoLoud
{

// The parts of std::vector which are needed here, except that what may allocate returns false if there isn't enough memory, and doesn't change
// anything then. (With exceptions disabled, std::vector ends the program.)
template <typename T>
class Vector
{
	static_assert(std::is_trivially_copyable_v<T>);

public:
	Vector() = default;
	~Vector() { ::operator delete(mData); }
	Vector(const Vector &) = delete;
	Vector &operator=(const Vector &) = delete;
	Vector(Vector &&aOther) noexcept { swap(aOther); }
	Vector &operator=(Vector &&aOther) noexcept
	{
		swap(aOther);
		return *this;
	}

	[[nodiscard]] bool reserve(size_t aCapacity)
	{
		if (aCapacity <= mCapacity)
			return true;
		if (aCapacity > SIZE_MAX / sizeof(T))
			return false;
		T *data = static_cast<T *>(::operator new(aCapacity * sizeof(T), std::nothrow));
		if (!data)
			return false;
		std::uninitialized_copy(begin(), end(), data);
		::operator delete(mData);
		mData = data;
		mCapacity = aCapacity;
		return true;
	}
	[[nodiscard]] bool resize(size_t aSize)
	{
		if (!reserve(aSize))
			return false;
		for (size_t i = mSize; i < aSize; i++)
			new (mData + i) T();
		mSize = aSize;
		return true;
	}
	[[nodiscard]] bool push_back(const T &aValue)
	{
		const T value = aValue; // may be one of ours
		if (mSize == mCapacity && !reserve(mCapacity > 0 ? mCapacity * 2 : MIN_CAPACITY))
			return false;
		new (mData + mSize++) T(value);
		return true;
	}
	[[nodiscard]] bool assign(size_t aSize, const T &aValue)
	{
		const T value = aValue;
		if (!resize(aSize))
			return false;
		std::fill(begin(), end(), value);
		return true;
	}
	[[nodiscard]] bool assign(const T *aBegin, const T *aEnd)
	{
		if (!resize((size_t)(aEnd - aBegin)))
			return false;
		std::copy(aBegin, aEnd, mData);
		return true;
	}
	void clear() { mSize = 0; }
	void swap(Vector &aOther) noexcept
	{
		std::swap(mData, aOther.mData);
		std::swap(mSize, aOther.mSize);
		std::swap(mCapacity, aOther.mCapacity);
	}

	[[nodiscard]] size_t size() const { return mSize; }
	[[nodiscard]] bool empty() const { return mSize == 0; }
	[[nodiscard]] T *data() { return mData; }
	[[nodiscard]] const T *data() const { return mData; }
	[[nodiscard]] T *begin() { return mData; }
	[[nodiscard]] const T *begin() const { return mData; }
	[[nodiscard]] T *end() { return mData + mSize; }
	[[nodiscard]] const T *end() const { return mData + mSize; }
	[[nodiscard]] T &operator[](size_t aIndex) { return mData[aIndex]; }
	[[nodiscard]] const T &operator[](size_t aIndex) const { return mData[aIndex]; }
	[[nodiscard]] T &back() { return mData[mSize - 1]; }
	[[nodiscard]] const T &back() const { return mData[mSize - 1]; }

private:
	static constexpr size_t MIN_CAPACITY = 8;

	T *mData{nullptr};
	size_t mSize{0};
	size_t mCapacity{0};
};

} // namespace SoLoud

#endif
