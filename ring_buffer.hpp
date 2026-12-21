// A fixed-capacity circular buffer guarded by a mutex. push overwrites the
// oldest element when full; blocking_pop waits on a condition variable until
// there is something to take. Indices wrap with % Capacity.
#pragma once

#include <array>
#include <condition_variable>
#include <cstddef>
#include <initializer_list>
#include <mutex>
#include <stdexcept>

namespace koen {

template <typename ValueType, std::size_t Capacity> requires (Capacity > 0)
class ring_buffer
{
public:

    ring_buffer()
        : m_readIndex(0), m_writeIndex(0), m_size(0)
    {
    }

    ring_buffer(std::initializer_list<ValueType> data)
        : ring_buffer{}
    {
        for (const ValueType& value : data)
            push(value);
    }

    void push(const ValueType& value)
    {
        std::lock_guard<std::mutex> lck{ m_mtx };

        m_data[m_writeIndex] = value;
        m_writeIndex = (m_writeIndex + 1) % Capacity;

        if (m_size == Capacity)
            m_readIndex = (m_readIndex + 1) % Capacity;   // full: drop the oldest
        else
            ++m_size;

        m_nonEmptyCv.notify_one();
    }

    ValueType blocking_pop()
    {
        std::unique_lock<std::mutex> lck{ m_mtx };
        m_nonEmptyCv.wait(lck, [this]() {return m_size > 0; });

        const ValueType output{ m_data[m_readIndex] };
        m_readIndex = (m_readIndex + 1) % Capacity;
        --m_size;

        return output;
    }

    ValueType blocking_front() const
    {
        std::unique_lock<std::mutex> lck{ m_mtx };
        m_nonEmptyCv.wait(lck, [this]() {return m_size > 0; });
        return m_data[m_readIndex];
    }

    ValueType blocking_back() const
    {
        std::unique_lock<std::mutex> lck{ m_mtx };
        m_nonEmptyCv.wait(lck, [this]() {return m_size > 0; });
        return m_data[(m_readIndex + (m_size - 1)) % Capacity];
    }

    // By value: a reference could dangle once the lock is released.
    ValueType get_by_value(std::size_t index) const
    {
        std::lock_guard<std::mutex> lck{ m_mtx };

        if (index >= m_size)
            throw std::out_of_range{ "koen::ring_buffer::get_by_value" };

        return m_data[(m_readIndex + index) % Capacity];
    }

    void clear()
    {
        std::lock_guard<std::mutex> lck{ m_mtx };
        m_readIndex = m_writeIndex = m_size = 0;
    }

    bool empty() const
    {
        std::lock_guard<std::mutex> lck{ m_mtx };
        return m_size == 0;
    }

    bool full() const
    {
        std::lock_guard<std::mutex> lck{ m_mtx };
        return m_size == Capacity;
    }

    std::size_t size() const
    {
        std::lock_guard<std::mutex> lck{ m_mtx };
        return m_size;
    }

    static constexpr std::size_t capacity() noexcept
    {
        return Capacity;
    }

private:

    mutable std::mutex m_mtx;
    mutable std::condition_variable m_nonEmptyCv;
    std::array<ValueType, Capacity> m_data;
    std::size_t m_readIndex,
                m_writeIndex,
                m_size;
};

} // namespace koen
