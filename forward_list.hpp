// A singly linked list where ownership is in the type: head_ owns the first
// node and every node owns its successor. tail_ just watches the last one.
//
//     head_ ==owns==> [1] ==owns==> [2] ==owns==> [3]   tail_ --observes--> [3]
//
// The catch: destroying a unique_ptr chain naively is recursive, one stack
// frame per node, so every place a whole chain can die goes through clear().
#pragma once

#include <cassert>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>

namespace koen {

template <typename T>
class forward_list {
private:
    struct node {   // make_unique<node>(a, b) can paren-init an aggregate since C++20
        T                     value;
        std::unique_ptr<node> next;
    };

    std::unique_ptr<node> head_ = nullptr;
    node*                 tail_ = nullptr;   // non-owning: the last node already has an owner
    std::size_t           size_ = 0;

public:
    forward_list() noexcept = default;

    forward_list(std::initializer_list<T> init) : forward_list() {
        forward_list temp;
        for (const T& v : init) temp.push_back(v);
        swap(temp);
    }

    forward_list(const forward_list& other) : forward_list() {
        try {
            for (const T& v : other) push_back(v);
        } catch (...) {
            clear();
            throw;
        }
    }

    forward_list& operator=(const forward_list& other) {
        forward_list tmp(other);
        swap(tmp);
        return *this;
    }

    // a defaulted move would copy tail_ and size_, leaving other broken
    forward_list(forward_list&& other) noexcept
        : head_(std::move(other.head_)),
          tail_(std::exchange(other.tail_, nullptr)),
          size_(std::exchange(other.size_, 0)) {}

    forward_list& operator=(forward_list&& other) noexcept {
        if (this != &other) {
            clear();   // not redundant: without it our old chain dies recursively
            head_ = std::move(other.head_);
            tail_ = std::exchange(other.tail_, nullptr);
            size_ = std::exchange(other.size_, 0);
        }
        return *this;
    }

    ~forward_list() { clear(); }   // = default would recurse

    void swap(forward_list& other) noexcept {
        std::swap(head_, other.head_);
        std::swap(tail_, other.tail_);
        std::swap(size_, other.size_);
    }

    [[nodiscard]] bool        empty() const noexcept { return size_ == 0; }
    [[nodiscard]] std::size_t size()  const noexcept { return size_; }

    T&       front()       { assert(head_ != nullptr); return head_->value; }
    const T& front() const { assert(head_ != nullptr); return head_->value; }
    T&       back()        { assert(tail_ != nullptr); return tail_->value; }
    const T& back()  const { assert(tail_ != nullptr); return tail_->value; }

    // O(1): the new node adopts the whole old chain
    void push_front(T value) {
        auto n = std::make_unique<node>(std::move(value), std::move(head_));
        if (tail_ == nullptr) tail_ = n.get();
        head_ = std::move(n);
        ++size_;
    }

    // O(1) thanks to tail_
    void push_back(T value) {
        auto n = std::make_unique<node>(std::move(value), nullptr);
        node* raw = n.get();   // grab the address before n is moved away
        if (tail_ == nullptr) {
            head_ = std::move(n);
        } else {
            tail_->next = std::move(n);
        }
        tail_ = raw;
        ++size_;
    }

    void pop_front() {
        assert(head_ != nullptr);
        head_ = std::move(head_->next);   // exactly one node dies, see clear()
        if (head_ == nullptr) tail_ = nullptr;
        --size_;
    }

    // O(n): singly linked, so we have to walk to the one before the last
    void pop_back() {
        assert(head_ != nullptr);
        node* current = head_.get();
        node* previous = nullptr;
        while (current->next) {
            previous = current;
            current = current->next.get();
        }
        if (previous == nullptr) head_ = nullptr;
        else previous->next = nullptr;
        tail_ = previous;
        --size_;
    }

    // one node per loop pass. `head_ = std::move(head_->next)` is
    // reset(release()): the old head lets go of its successor before it is
    // deleted, so nothing cascades.
    void clear() noexcept {
        while (head_ != nullptr) {
            head_ = std::move(head_->next);
        }
        tail_ = nullptr;
        size_ = 0;
    }

    // relinks only; no T is copied or moved
    void reverse() noexcept {
        std::unique_ptr<node> prev;
        std::unique_ptr<node> curr = std::move(head_);
        tail_ = curr.get();   // the old first node ends up last
        while (curr != nullptr) {
            std::unique_ptr<node> next = std::move(curr->next);
            curr->next = std::move(prev);
            prev       = std::move(curr);
            curr       = std::move(next);
        }
        head_ = std::move(prev);
    }

private:
    // iterators observe, so a raw node* is the right thing inside them
    template <bool IsConst>
    class basic_iterator {
        using node_ptr = std::conditional_t<IsConst, const node*, node*>;

        node_ptr node_ = nullptr;

        explicit basic_iterator(node_ptr n) : node_(n) {}
        friend forward_list;

    public:
        using value_type        = T;
        using reference         = std::conditional_t<IsConst, const T&, T&>;
        using pointer           = std::conditional_t<IsConst, const T*, T*>;
        using difference_type   = std::ptrdiff_t;
        using iterator_category = std::forward_iterator_tag;

        basic_iterator() = default;

        reference operator*()  const { assert(node_ != nullptr); return node_->value; }
        pointer   operator->() const { assert(node_ != nullptr); return &node_->value; }

        basic_iterator& operator++() {
            assert(node_ != nullptr);
            node_ = node_->next.get();
            return *this;
        }
        basic_iterator operator++(int) {
            basic_iterator old = *this;
            ++*this;
            return old;
        }

        bool operator==(const basic_iterator&) const = default;
    };

public:
    using iterator       = basic_iterator<false>;
    using const_iterator = basic_iterator<true>;

    iterator       begin()        noexcept { return iterator(head_.get()); }
    iterator       end()          noexcept { return iterator(nullptr); }
    const_iterator begin()  const noexcept { return const_iterator(head_.get()); }
    const_iterator end()    const noexcept { return const_iterator(nullptr); }
    const_iterator cbegin() const noexcept { return begin(); }
    const_iterator cend()   const noexcept { return end(); }
};

}  // namespace koen
