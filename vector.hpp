// A re-implementation of std::vector: a raw aligned buffer, a size, and a
// pointer-sized iterator class that satisfies std::contiguous_iterator.
#pragma once

#include <algorithm>
#include <cassert>
#include <compare>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace koen {

template <typename T>
class vector {
    // owns the raw bytes, never constructs or destroys a T
    struct raw_buffer {
        T*          data = nullptr;
        std::size_t cap  = 0;

        raw_buffer() noexcept = default;
        explicit raw_buffer(std::size_t n) : data(allocate(n)), cap(n) {}
        ~raw_buffer() { deallocate(data); }

        raw_buffer(raw_buffer&& other) noexcept
            : data(std::exchange(other.data, nullptr)),
              cap (std::exchange(other.cap,  0)) {}

        raw_buffer& operator=(raw_buffer&& other) noexcept {
            raw_buffer temp{std::move(other)};
            swap(temp);
            return *this;
        }

        raw_buffer(const raw_buffer&)            = delete;
        raw_buffer& operator=(const raw_buffer&) = delete;

        void swap(raw_buffer& o) noexcept {
            std::swap(data, o.data);
            std::swap(cap,  o.cap);
        }

        // align_val_t so that alignas(64) types get what they asked for
        static T* allocate(std::size_t n) {
            if (n == 0) return nullptr;
            return static_cast<T*>(
                ::operator new(n * sizeof(T), std::align_val_t{alignof(T)}));
        }
        static void deallocate(T* p) noexcept {
            ::operator delete(p, std::align_val_t{alignof(T)});
        }
    };

public:
    // a pointer in a coat: same speed, but its own type and no forging
    template <bool IsConst>
    class basic_iterator {
    public:
        using iterator_category = std::random_access_iterator_tag;
        using value_type        = T;   // never const T, even for const_iterator
        using difference_type   = std::ptrdiff_t;
        using pointer           = std::conditional_t<IsConst, const T*, T*>;
        using reference         = std::conditional_t<IsConst, const T&, T&>;
        using iterator_concept  = std::contiguous_iterator_tag;
        using element_type      = std::conditional_t<IsConst, const T, T>;

        basic_iterator() noexcept = default;

        // iterator -> const_iterator, one way. Must be a template, or for
        // IsConst = false it would be the copy constructor and kill it.
        template <bool OtherConst>
            requires (IsConst && !OtherConst)
        basic_iterator(const basic_iterator<OtherConst>& other) noexcept
            : ptr_(other.base()) {}

        reference operator*()  const noexcept { return *ptr_; }
        pointer   operator->() const noexcept { return ptr_; }
        reference operator[](difference_type n) const noexcept { return ptr_[n]; }

        basic_iterator& operator++() noexcept { ++ptr_; return *this; }
        basic_iterator  operator++(int) noexcept { basic_iterator t = *this; ++ptr_; return t; }
        basic_iterator& operator--() noexcept { --ptr_; return *this; }
        basic_iterator  operator--(int) noexcept { basic_iterator t = *this; --ptr_; return t; }

        basic_iterator& operator+=(difference_type n) noexcept { ptr_ += n; return *this; }
        basic_iterator& operator-=(difference_type n) noexcept { ptr_ -= n; return *this; }

        friend basic_iterator operator+(basic_iterator it, difference_type n) noexcept { it += n; return it; }
        friend basic_iterator operator+(difference_type n, basic_iterator it) noexcept { it += n; return it; }
        friend basic_iterator operator-(basic_iterator it, difference_type n) noexcept { it -= n; return it; }
        friend difference_type operator-(const basic_iterator& a, const basic_iterator& b) noexcept {
            return a.ptr_ - b.ptr_;
        }

        friend bool operator==(const basic_iterator& a, const basic_iterator& b) noexcept {
            return a.ptr_ == b.ptr_;
        }
        friend std::strong_ordering operator<=>(const basic_iterator& a, const basic_iterator& b) noexcept {
            return a.ptr_ <=> b.ptr_;
        }

        pointer base() const noexcept { return ptr_; }

    private:
        friend class vector;
        explicit basic_iterator(pointer p) noexcept : ptr_(p) {}

        pointer ptr_ = nullptr;
    };

    using value_type             = T;
    using size_type              = std::size_t;
    using difference_type        = std::ptrdiff_t;
    using reference              = T&;
    using const_reference        = const T&;
    using pointer                = T*;
    using const_pointer          = const T*;
    using iterator               = basic_iterator<false>;
    using const_iterator         = basic_iterator<true>;
    using reverse_iterator       = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;

    // constructors. size_ is set last, so a throw halfway leaves us empty
    // and the uninitialized_* algorithms clean up what they built.
    vector() noexcept = default;

    vector(std::size_t count, const T& value) : buf_(count) {
        std::uninitialized_fill_n(buf_.data, count, value);
        size_ = count;
    }

    explicit vector(std::size_t count) : buf_(count) {
        std::uninitialized_value_construct_n(buf_.data, count);
        size_ = count;
    }

    // the input_iterator constraint keeps vector<int>(3, 0) away from here
    template <std::input_iterator InputIt>
    vector(InputIt first, InputIt last) {
        if constexpr (std::forward_iterator<InputIt>) {
            const auto n = static_cast<std::size_t>(std::distance(first, last));
            buf_ = raw_buffer(n);
            std::uninitialized_copy(first, last, buf_.data);
            size_ = n;
        } else {
            for (; first != last; ++first)   // single pass, unknown length
                emplace_back(*first);
        }
    }

    vector(std::initializer_list<T> init) : buf_(init.size()) {
        std::uninitialized_copy(init.begin(), init.end(), buf_.data);
        size_ = init.size();
    }

    // rule of five
    ~vector() {
        destroy_all();
    }

    vector(const vector& other) : buf_(other.size_) {
        std::uninitialized_copy_n(other.buf_.data, other.size_, buf_.data);
        size_ = other.size_;
    }

    // copy-and-swap: by-value argument is a copy or a move, then we swap
    vector& operator=(vector other) noexcept {
        swap(other);
        return *this;
    }

    vector(vector&& other) noexcept
        : buf_(std::move(other.buf_)),
          size_(other.size_) {
        other.size_ = 0;
    }

    // assign: build a fresh vector and swap it in. One allocation more than
    // std, but strong exception guarantee and safe with our own elements.
    void assign(std::size_t count, const T& value) {
        vector(count, value).swap(*this);
    }

    template <std::input_iterator InputIt>
    void assign(InputIt first, InputIt last) {
        vector(first, last).swap(*this);
    }

    void assign(std::initializer_list<T> init) {
        assign(init.begin(), init.end());
    }

    // capacity
    std::size_t size()     const noexcept { return size_;    }
    std::size_t capacity() const noexcept { return buf_.cap; }
    bool        empty()    const noexcept { return size_ == 0; }

    void reserve(std::size_t new_cap) {
        if (new_cap > buf_.cap)
            reallocate(new_cap);
    }

    void shrink_to_fit() {
        if (size_ < buf_.cap)
            reallocate(size_);
    }

    std::size_t max_size() const noexcept {
        return static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()) / sizeof(T);
    }

    void resize(std::size_t new_size) {
        if (new_size < size_) {
            std::destroy(buf_.data + new_size, buf_.data + size_);
            size_ = new_size;
        } else if (new_size > size_) {
            if (new_size > buf_.cap)   // geometric, not exact, or a resize loop reallocates every call
                reallocate(grown_capacity(new_size));
            std::size_t i = size_;
            try {
                for (; i < new_size; ++i)
                    std::construct_at(buf_.data + i);
            } catch (...) {
                std::destroy(buf_.data + size_, buf_.data + i);
                throw;
            }
            size_ = new_size;
        }
    }

    void resize(std::size_t new_size, const T& value) {
        if (new_size < size_) {
            std::destroy(buf_.data + new_size, buf_.data + size_);
            size_ = new_size;
        } else if (new_size > size_) {
            const T fill = value;   // value may live inside us; copy before reallocating
            if (new_size > buf_.cap)
                reallocate(grown_capacity(new_size));
            std::size_t i = size_;
            try {
                for (; i < new_size; ++i)
                    std::construct_at(buf_.data + i, fill);
            } catch (...) {
                std::destroy(buf_.data + size_, buf_.data + i);
                throw;
            }
            size_ = new_size;
        }
    }

    // modifiers at the end
    void push_back(const T& value) { emplace_back(value); }
    void push_back(T&& value)      { emplace_back(std::move(value)); }

    template <typename... Args>
    T& emplace_back(Args&&... args) {
        if (size_ == buf_.cap)
            return grow_and_emplace_back(std::forward<Args>(args)...);
        T* p = std::construct_at(buf_.data + size_, std::forward<Args>(args)...);
        ++size_;
        return *p;
    }

    void pop_back() {
        assert(!empty() && "pop_back() on an empty vector");
        --size_;
        std::destroy_at(buf_.data + size_);
    }

    void clear() noexcept {
        destroy_all();
        size_ = 0;
    }

    void swap(vector& other) noexcept {
        buf_.swap(other.buf_);
        std::swap(size_, other.size_);
    }

    // modifiers in the middle, O(n): the tail shifts to open or close a gap.
    // Rule: build the new element first, then move things. That way a
    // throwing constructor leaves us untouched, and args that point into
    // this vector are read before anything is overwritten or freed.
    template <typename... Args>
    iterator emplace(const_iterator pos, Args&&... args) {
        const std::size_t index = static_cast<std::size_t>(pos.base() - buf_.data);

        T tmp(std::forward<Args>(args)...);

        if (size_ == buf_.cap)
            reallocate(grown_capacity(size_ + 1));

        if (index == size_) {
            std::construct_at(buf_.data + size_, std::move(tmp));   // raw slot: construct
            ++size_;
        } else {
            const std::size_t old_size = size_;
            std::construct_at(buf_.data + old_size, std::move(buf_.data[old_size - 1]));
            ++size_;   // count it now, so a throw below still destroys it
            for (std::size_t i = old_size - 1; i > index; --i)
                buf_.data[i] = std::move(buf_.data[i - 1]);         // live slots: assign
            buf_.data[index] = std::move(tmp);
        }
        return iterator(buf_.data + index);
    }

    iterator insert(const_iterator pos, const T& value) { return emplace(pos, value); }
    iterator insert(const_iterator pos, T&& value)      { return emplace(pos, std::move(value)); }

    // bulk insert: materialise the new elements in a temporary vector, then
    // open the gap once. Costs an allocation, buys the strong guarantee,
    // input-only ranges, and inserting a vector into itself.
    iterator insert(const_iterator pos, std::size_t count, const T& value) {
        const std::size_t index = static_cast<std::size_t>(pos.base() - buf_.data);
        vector block(count, value);
        return insert_block(index, block);
    }

    template <std::input_iterator InputIt>
    iterator insert(const_iterator pos, InputIt first, InputIt last) {
        const std::size_t index = static_cast<std::size_t>(pos.base() - buf_.data);
        vector block(first, last);
        return insert_block(index, block);
    }

    iterator insert(const_iterator pos, std::initializer_list<T> init) {
        return insert(pos, init.begin(), init.end());
    }

    iterator erase(const_iterator pos) {
        std::size_t index = static_cast<std::size_t>(pos.base() - buf_.data);
        for (std::size_t i = index; i + 1 < size_; ++i)
            buf_.data[i] = std::move(buf_.data[i + 1]);
        --size_;
        std::destroy_at(buf_.data + size_);   // the moved-from leftover
        return iterator(buf_.data + index);
    }

    iterator erase(const_iterator first, const_iterator last) {
        std::size_t i     = static_cast<std::size_t>(first.base() - buf_.data);
        std::size_t j     = static_cast<std::size_t>(last.base()  - buf_.data);
        std::size_t count = j - i;
        if (count == 0) return iterator(buf_.data + i);
        for (std::size_t k = j; k < size_; ++k)
            buf_.data[k - count] = std::move(buf_.data[k]);
        std::destroy(buf_.data + (size_ - count), buf_.data + size_);
        size_ -= count;
        return iterator(buf_.data + i);
    }

    // element access
    T&       operator[](std::size_t i)       { return buf_.data[i]; }
    const T& operator[](std::size_t i) const { return buf_.data[i]; }

    T& at(std::size_t i) {
        if (i >= size_) throw std::out_of_range("koen::vector::at");
        return buf_.data[i];
    }
    const T& at(std::size_t i) const {
        if (i >= size_) throw std::out_of_range("koen::vector::at");
        return buf_.data[i];
    }

    T&       front()       { return buf_.data[0]; }
    const T& front() const { return buf_.data[0]; }
    T&       back()        { return buf_.data[size_ - 1]; }
    const T& back()  const { return buf_.data[size_ - 1]; }

    // iterators
    iterator       begin()        noexcept { return iterator(buf_.data); }
    const_iterator begin()  const noexcept { return const_iterator(buf_.data); }
    iterator       end()          noexcept { return iterator(buf_.data + size_); }
    const_iterator end()    const noexcept { return const_iterator(buf_.data + size_); }
    const_iterator cbegin() const noexcept { return begin(); }
    const_iterator cend()   const noexcept { return end(); }

    reverse_iterator       rbegin()        noexcept { return reverse_iterator(end()); }
    const_reverse_iterator rbegin()  const noexcept { return const_reverse_iterator(end()); }
    reverse_iterator       rend()          noexcept { return reverse_iterator(begin()); }
    const_reverse_iterator rend()    const noexcept { return const_reverse_iterator(begin()); }
    const_reverse_iterator crbegin() const noexcept { return rbegin(); }
    const_reverse_iterator crend()   const noexcept { return rend(); }

    T*       data()       noexcept { return buf_.data; }
    const T* data() const noexcept { return buf_.data; }

    // == and <=>; the compiler fills in the other four
    friend bool operator==(const vector& a, const vector& b) {
        if (a.size_ != b.size_) return false;
        for (std::size_t i = 0; i < a.size_; ++i)
            if (!(a.buf_.data[i] == b.buf_.data[i])) return false;
        return true;
    }

    friend auto operator<=>(const vector& a, const vector& b) {
        return std::lexicographical_compare_three_way(
            a.buf_.data, a.buf_.data + a.size_,
            b.buf_.data, b.buf_.data + b.size_);
    }

private:
    raw_buffer  buf_;
    std::size_t size_ = 0;

    void destroy_all() noexcept {
        std::destroy(buf_.data, buf_.data + size_);
    }

    // the one growth policy: at least double, at least `needed`
    std::size_t grown_capacity(std::size_t needed) const noexcept {
        const std::size_t doubled = (buf_.cap == 0 ? 1 : buf_.cap * 2);
        return needed > doubled ? needed : doubled;
    }

    // move (or copy, if moving can throw) everything into a bigger block
    void reallocate(std::size_t new_cap) {
        raw_buffer new_buf(new_cap);
        std::size_t i = 0;
        try {
            for (; i < size_; ++i)
                std::construct_at(new_buf.data + i,
                                  std::move_if_noexcept(buf_.data[i]));
        } catch (...) {
            std::destroy(new_buf.data, new_buf.data + i);
            throw;   // new_buf frees itself, *this is untouched
        }
        destroy_all();
        buf_.swap(new_buf);   // new_buf now holds the old block and frees it
    }

    // push_back when full: the new element goes into the new block first,
    // while the old block is still alive, so v.push_back(v[0]) is fine
    template <typename... Args>
    T& grow_and_emplace_back(Args&&... args) {
        raw_buffer new_buf(grown_capacity(size_ + 1));

        std::construct_at(new_buf.data + size_, std::forward<Args>(args)...);

        std::size_t i = 0;
        try {
            for (; i < size_; ++i)
                std::construct_at(new_buf.data + i,
                                  std::move_if_noexcept(buf_.data[i]));
        } catch (...) {
            std::destroy(new_buf.data, new_buf.data + i);
            std::destroy_at(new_buf.data + size_);
            throw;
        }

        destroy_all();
        buf_.swap(new_buf);
        return buf_.data[size_++];
    }

    // open a gap of src.size() at `index` and move src's elements into it.
    // Slots past the old end are raw (construct), the rest are live (assign).
    iterator insert_block(std::size_t index, vector& src) {
        const std::size_t n = src.size_;
        if (n == 0) return iterator(buf_.data + index);

        if (size_ + n > buf_.cap)
            reallocate(grown_capacity(size_ + n));

        T* const          d    = buf_.data;
        T* const          s    = src.buf_.data;
        const std::size_t old  = size_;
        const std::size_t tail = old - index;

        if (tail <= n) {
            // short tail: all of it ends up past the old end
            std::uninitialized_move(d + index, d + old, d + index + n);
            std::uninitialized_move(s + tail,  s + n,   d + old);
            size_ = old + n;
            for (std::size_t k = 0; k < tail; ++k)
                d[index + k] = std::move(s[k]);
        } else {
            // long tail: only its last n go past the end, the rest shift back to front
            std::uninitialized_move(d + old - n, d + old, d + old);
            size_ = old + n;
            for (std::size_t k = old - n; k-- > index; )
                d[k + n] = std::move(d[k]);
            for (std::size_t k = 0; k < n; ++k)
                d[index + k] = std::move(s[k]);
        }
        return iterator(d + index);
    }
};

template <typename T>
void swap(vector<T>& a, vector<T>& b) noexcept {
    a.swap(b);
}

}  // namespace koen
