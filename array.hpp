// A fixed-size array in the spirit of std::array<T, N>. N is part of the
// type, the elements live inside the object, and there is no destructor,
// copy or move to write: the compiler-generated ones are right (rule of zero).
#pragma once

#include <cassert>
#include <cstddef>
#include <stdexcept>

namespace koen {

template <typename T, std::size_t N>
struct array
{
    static_assert(N > 0, "array<T, 0> is not supported");

    // Public and constructor-less so it stays an aggregate: array<int, 3> a{1, 2, 3};
    T elements[N];

    // Unchecked, index < N is a precondition like in std::array.
    constexpr T& operator[](std::size_t index)
    {
        assert(index < N);
        return elements[index];
    }

    constexpr const T& operator[](std::size_t index) const
    {
        assert(index < N);
        return elements[index];
    }

    // Checked: throws instead. That is the whole difference from [].
    constexpr T& at(std::size_t index)
    {
        if (index >= N)
        {
            throw std::out_of_range{"koen::array::at"};
        }

        return elements[index];
    }

    constexpr const T& at(std::size_t index) const
    {
        if (index >= N)
        {
            throw std::out_of_range{"koen::array::at"};
        }

        return elements[index];
    }

    constexpr T& front() noexcept
    {
        return elements[0];
    }

    constexpr const T& front() const noexcept
    {
        return elements[0];
    }

    constexpr T& back() noexcept
    {
        return elements[N - 1];
    }

    constexpr const T& back() const noexcept
    {
        return elements[N - 1];
    }

    constexpr T* data() noexcept
    {
        return elements;
    }

    constexpr const T* data() const noexcept
    {
        return elements;
    }

    // For contiguous storage a plain pointer is a perfectly good iterator.
    constexpr T* begin() noexcept
    {
        return elements;
    }

    constexpr const T* begin() const noexcept
    {
        return elements;
    }

    constexpr T* end() noexcept
    {
        return elements + N;
    }

    constexpr const T* end() const noexcept
    {
        return elements + N;
    }

    [[nodiscard]] constexpr std::size_t size() const noexcept
    {
        return N;
    }

    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return N == 0;
    }

    constexpr void fill(const T& value)
    {
        for (T& element : elements)
        {
            element = value;
        }
    }

    friend bool operator==(const array&, const array&) = default;
};

} // namespace koen
