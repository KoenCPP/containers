// A re-implementation of std::deque: elements live in fixed-size blocks, and
// a small array of block pointers (the "map") strings them together.
//
//     map_:   [ null | null |  p0  |  p1  |  p2  | null ]
//                              |      |      |
//     blocks:               [. a b c][d e f g][h . . .]
//
// Element i sits at global slot s = start_ + i, which is block s / BlockSize,
// cell s % BlockSize. Pushing at either end allocates a block or moves a
// pointer; elements themselves never move.
#pragma once

#include <algorithm>
#include <cassert>
#include <compare>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace koen {

// about 512 bytes per block, like libstdc++
template <typename T,
          std::size_t BlockSize = (sizeof(T) < 512 ? 512 / sizeof(T) : 1)>
class deque {
    static_assert(BlockSize >= 1, "a block must hold at least one element");

    T**         map_     = nullptr;   // array of block pointers
    std::size_t map_cap_ = 0;         // its length
    std::size_t start_   = 0;         // global slot of the first element
    std::size_t size_    = 0;

public:
    using value_type      = T;
    using size_type       = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference       = T&;
    using const_reference = const T&;

    deque() = default;

    // ": deque()" first, so if a push_back throws the destructor still runs
    deque(std::initializer_list<T> values) : deque() {
        for (const T& v : values)
            push_back(v);
    }

    deque(const deque& other) : deque() {
        for (std::size_t i = 0; i < other.size_; ++i)
            push_back(other[i]);
    }

    deque(deque&& other) noexcept
        : map_(std::exchange(other.map_, nullptr)),
          map_cap_(std::exchange(other.map_cap_, 0)),
          start_(std::exchange(other.start_, 0)),
          size_(std::exchange(other.size_, 0)) {}

    deque& operator=(deque other) noexcept {
        swap(other);
        return *this;
    }

    ~deque() {
        clear();
        delete[] map_;
    }

    void swap(deque& other) noexcept {
        std::swap(map_, other.map_);
        std::swap(map_cap_, other.map_cap_);
        std::swap(start_, other.start_);
        std::swap(size_, other.size_);
    }

    size_type size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    reference operator[](size_type i) {
        assert(i < size_ && "deque::operator[]: index out of range");
        return *address_of_slot(start_ + i);
    }
    const_reference operator[](size_type i) const {
        assert(i < size_ && "deque::operator[]: index out of range");
        return *address_of_slot(start_ + i);
    }

    reference at(size_type i) {
        if (i >= size_) throw std::out_of_range("koen::deque::at");
        return (*this)[i];
    }
    const_reference at(size_type i) const {
        if (i >= size_) throw std::out_of_range("koen::deque::at");
        return (*this)[i];
    }

    reference front()             { assert(!empty()); return (*this)[0]; }
    const_reference front() const { assert(!empty()); return (*this)[0]; }
    reference back()              { assert(!empty()); return (*this)[size_ - 1]; }
    const_reference back() const  { assert(!empty()); return (*this)[size_ - 1]; }

    // pushes: construct first, bump the counters after, so a throw changes nothing
    template <class... Args>
    reference emplace_back(Args&&... args) {
        make_room_at_back();
        const std::size_t slot  = start_ + size_;
        const std::size_t block = slot / BlockSize;

        const bool fresh_block = (map_[block] == nullptr);
        if (fresh_block)
            map_[block] = allocate_block();

        T* p;
        try {
            p = std::construct_at(map_[block] + slot % BlockSize,
                                  std::forward<Args>(args)...);
        } catch (...) {
            if (fresh_block) {   // give back the block we just took
                deallocate_block(map_[block]);
                map_[block] = nullptr;
            }
            throw;
        }
        ++size_;
        return *p;
    }

    template <class... Args>
    reference emplace_front(Args&&... args) {
        make_room_at_front();
        const std::size_t slot  = start_ - 1;
        const std::size_t block = slot / BlockSize;

        const bool fresh_block = (map_[block] == nullptr);
        if (fresh_block)
            map_[block] = allocate_block();

        T* p;
        try {
            p = std::construct_at(map_[block] + slot % BlockSize,
                                  std::forward<Args>(args)...);
        } catch (...) {
            if (fresh_block) {
                deallocate_block(map_[block]);
                map_[block] = nullptr;
            }
            throw;
        }
        --start_;
        ++size_;
        return *p;
    }

    void push_back(const T& v)  { emplace_back(v); }
    void push_back(T&& v)       { emplace_back(std::move(v)); }
    void push_front(const T& v) { emplace_front(v); }
    void push_front(T&& v)      { emplace_front(std::move(v)); }

    void pop_front() {
        assert(!empty() && "pop_front on empty deque");
        std::destroy_at(address_of_slot(start_));
        const std::size_t old_block = start_ / BlockSize;
        ++start_;
        --size_;
        release_block_if_unused(old_block);
    }

    void pop_back() {
        assert(!empty() && "pop_back on empty deque");
        const std::size_t slot = start_ + size_ - 1;
        std::destroy_at(address_of_slot(slot));
        --size_;
        release_block_if_unused(slot / BlockSize);
    }

    // destroys everything and frees the blocks, keeps the map array
    void clear() noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            std::destroy_at(address_of_slot(start_ + i));
        for (std::size_t b = 0; b < map_cap_; ++b) {
            if (map_[b] != nullptr) {
                deallocate_block(map_[b]);
                map_[b] = nullptr;
            }
        }
        size_  = 0;
        start_ = map_cap_ * BlockSize / 2;   // re-centre, room at both ends
    }

    // (deque*, index) pairs: simple, and every operation is a one-liner on
    // index_. Real deque iterators cache block pointers to skip the / and %.
    template <bool IsConst>
    class basic_iterator {
        friend deque;
        friend basic_iterator<!IsConst>;

        using parent_ptr = std::conditional_t<IsConst, const deque*, deque*>;

        parent_ptr  parent_ = nullptr;
        std::size_t index_  = 0;   // 0 .. size(), where size() is end()

        basic_iterator(parent_ptr parent, std::size_t index)
            : parent_(parent), index_(index) {}

    public:
        using value_type        = T;
        using difference_type   = std::ptrdiff_t;
        using reference         = std::conditional_t<IsConst, const T&, T&>;
        using pointer           = std::conditional_t<IsConst, const T*, T*>;
        using iterator_category = std::random_access_iterator_tag;

        basic_iterator() = default;

        // iterator -> const_iterator, one way; a template so it is never the copy constructor
        template <bool WasConst>
            requires (IsConst && !WasConst)
        basic_iterator(const basic_iterator<WasConst>& other)
            : parent_(other.parent_), index_(other.index_) {}

        reference operator*() const  { return (*parent_)[index_]; }
        pointer   operator->() const { return std::addressof(**this); }

        basic_iterator& operator++()    { ++index_; return *this; }
        basic_iterator  operator++(int) { auto old = *this; ++index_; return old; }
        basic_iterator& operator--()    { --index_; return *this; }
        basic_iterator  operator--(int) { auto old = *this; --index_; return old; }

        basic_iterator& operator+=(difference_type n) {
            index_ = static_cast<std::size_t>(
                         static_cast<difference_type>(index_) + n);
            return *this;
        }
        basic_iterator& operator-=(difference_type n) { return *this += -n; }

        friend basic_iterator operator+(basic_iterator it, difference_type n) { it += n; return it; }
        friend basic_iterator operator+(difference_type n, basic_iterator it) { it += n; return it; }
        friend basic_iterator operator-(basic_iterator it, difference_type n) { it -= n; return it; }

        friend difference_type operator-(const basic_iterator& a, const basic_iterator& b) {
            return static_cast<difference_type>(a.index_)
                 - static_cast<difference_type>(b.index_);
        }

        reference operator[](difference_type n) const { return *(*this + n); }

        auto operator<=>(const basic_iterator&) const = default;
    };

    using iterator       = basic_iterator<false>;
    using const_iterator = basic_iterator<true>;

    iterator begin()              { return iterator(this, 0); }
    iterator end()                { return iterator(this, size_); }
    const_iterator begin() const  { return const_iterator(this, 0); }
    const_iterator end() const    { return const_iterator(this, size_); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const   { return end(); }

    // middle inserts shift whichever side is shorter, since we can grow at
    // both ends. At the ends: strong guarantee. In the middle: basic.
    template <class... Args>
    iterator emplace(const_iterator pos, Args&&... args) {
        assert(pos.parent_ == this && "iterator belongs to another deque");
        const std::size_t p = pos.index_;
        assert(p <= size_ && "deque::emplace: position out of range");

        if (p == 0)     { emplace_front(std::forward<Args>(args)...); return begin(); }
        if (p == size_) { emplace_back (std::forward<Args>(args)...); return iterator(this, size_ - 1); }

        T tmp(std::forward<Args>(args)...);   // build first: a throw leaves us untouched

        const std::size_t n = size_;
        if (p <= n - p) {
            // front half is shorter: grow at the front, slide the front part down
            emplace_front(std::move(front()));
            for (std::size_t i = 1; i < p; ++i)
                (*this)[i] = std::move((*this)[i + 1]);
        } else {
            // back half is shorter: grow at the back, slide the back part up
            emplace_back(std::move(back()));
            for (std::size_t j = n - 1; j > p; --j)
                (*this)[j] = std::move((*this)[j - 1]);
        }
        (*this)[p] = std::move(tmp);
        return iterator(this, p);
    }

    iterator insert(const_iterator pos, const T& value) { return emplace(pos, value); }
    iterator insert(const_iterator pos, T&& value)      { return emplace(pos, std::move(value)); }

    // bulk inserts: append at the back, then std::rotate the run into place
    iterator insert(const_iterator pos, size_type count, const T& value) {
        assert(pos.parent_ == this && "iterator belongs to another deque");
        assert(pos.index_ <= size_ && "deque::insert: position out of range");
        const std::size_t p = pos.index_, n = size_;
        for (std::size_t k = 0; k < count; ++k)
            push_back(value);
        rotate_into_place(p, n);
        return iterator(this, p);
    }

    template <std::input_iterator InputIt>
    iterator insert(const_iterator pos, InputIt first, InputIt last) {
        assert(pos.parent_ == this && "iterator belongs to another deque");
        assert(pos.index_ <= size_ && "deque::insert: position out of range");
        const std::size_t p = pos.index_, n = size_;
        for (; first != last; ++first)
            push_back(*first);
        rotate_into_place(p, n);
        return iterator(this, p);
    }

    iterator insert(const_iterator pos, std::initializer_list<T> values) {
        return insert(pos, values.begin(), values.end());
    }

    iterator erase(const_iterator pos) {
        assert(pos.parent_ == this && "iterator belongs to another deque");
        assert(pos.index_ < size_ && "deque::erase: nothing at that position");
        const std::size_t p = pos.index_;

        if (p <= size_ - 1 - p) {
            for (std::size_t i = p; i > 0; --i)
                (*this)[i] = std::move((*this)[i - 1]);
            pop_front();
        } else {
            for (std::size_t i = p; i + 1 < size_; ++i)
                (*this)[i] = std::move((*this)[i + 1]);
            pop_back();
        }
        return iterator(this, p);
    }

    // rotate the doomed run to the back, then pop it off
    iterator erase(const_iterator first, const_iterator last) {
        assert(first.parent_ == this && last.parent_ == this);
        assert(first.index_ <= last.index_ && last.index_ <= size_ &&
               "deque::erase: not a valid range");
        const std::size_t p     = first.index_;
        const std::size_t count = last.index_ - p;
        if (count == 0)
            return iterator(this, p);

        std::rotate(begin() + static_cast<difference_type>(p),
                    begin() + static_cast<difference_type>(last.index_),
                    end());
        for (std::size_t k = 0; k < count; ++k)
            pop_back();
        return iterator(this, p);
    }

    // not std, just for watching the machinery
    size_type map_capacity() const noexcept { return map_cap_; }
    size_type allocated_blocks() const noexcept {
        size_type n = 0;
        for (std::size_t b = 0; b < map_cap_; ++b)
            if (map_[b] != nullptr) ++n;
        return n;
    }

private:
    static T* allocate_block() {
        return std::allocator<T>().allocate(BlockSize);
    }
    static void deallocate_block(T* block) noexcept {
        std::allocator<T>().deallocate(block, BlockSize);
    }

    void rotate_into_place(std::size_t p, std::size_t old_size) {
        if (size_ == old_size)
            return;
        std::rotate(begin() + static_cast<difference_type>(p),
                    begin() + static_cast<difference_type>(old_size),
                    end());
    }

    T* address_of_slot(std::size_t slot) const {
        assert(slot / BlockSize < map_cap_);
        assert(map_[slot / BlockSize] != nullptr);
        return map_[slot / BlockSize] + slot % BlockSize;
    }

    // double the map, copy the block pointers into its middle
    void grow_map() {
        const std::size_t new_cap = (map_cap_ == 0) ? 2 : map_cap_ * 2;
        T** new_map = new T*[new_cap]();   // () zeroes it
        const std::size_t shift = (new_cap - map_cap_) / 2;
        for (std::size_t b = 0; b < map_cap_; ++b)
            new_map[shift + b] = map_[b];
        delete[] map_;
        map_ = new_map;
        map_cap_ = new_cap;
        start_ += shift * BlockSize;
    }

    void make_room_at_front() { make_room(true); }
    void make_room_at_back()  { make_room(false); }

    // need a free slot at one end: re-centre the block pointers if the map
    // has spare room, otherwise grow it
    void make_room(bool at_front) {
        const bool blocked = at_front
            ? (start_ == 0)
            : (start_ + size_ == map_cap_ * BlockSize);
        if (!blocked)
            return;

        if (size_ == 0) {
            if (map_cap_ == 0)
                grow_map();
            start_ = map_cap_ * BlockSize / 2;
            return;
        }

        const std::size_t first_block = start_ / BlockSize;
        const std::size_t last_block  = (start_ + size_ - 1) / BlockSize;
        const std::size_t used_blocks = last_block - first_block + 1;

        if (map_cap_ >= used_blocks + 2) {
            const std::size_t target_first = (map_cap_ - used_blocks) / 2;
            std::memmove(map_ + target_first, map_ + first_block,
                         used_blocks * sizeof(T*));
            for (std::size_t b = 0; b < map_cap_; ++b)   // clear the stale copies
                if (b < target_first || b >= target_first + used_blocks)
                    map_[b] = nullptr;
            start_ = target_first * BlockSize + start_ % BlockSize;
        } else {
            grow_map();
        }
    }

    // after a pop: free the block if no live element is left in it
    void release_block_if_unused(std::size_t block) noexcept {
        assert(map_[block] != nullptr);
        const bool still_used =
            size_ > 0
            && start_ < (block + 1) * BlockSize
            && start_ + size_ > block * BlockSize;
        if (!still_used) {
            deallocate_block(map_[block]);
            map_[block] = nullptr;
        }
    }
};

}  // namespace koen
